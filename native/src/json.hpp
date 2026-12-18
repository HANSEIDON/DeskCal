#pragma once
// Zero-dependency RFC-8259 UTF-8 JSON parser and serializer for DeskCal Native.
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace json {

enum class Type { Null, Bool, Number, String, Array, Object };

struct Value {
    Type type = Type::Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<Value> arr;
    std::map<std::string, Value> obj;

    Value() = default;
    Value(std::nullptr_t) : type(Type::Null) {}
    Value(bool v) : type(Type::Bool), b(v) {}
    Value(int v) : type(Type::Number), num((double)v) {}
    Value(int64_t v) : type(Type::Number), num((double)v) {}
    Value(double v) : type(Type::Number), num(v) {}
    Value(const char* s) : type(Type::String), str(s ? s : "") {}
    Value(std::string s) : type(Type::String), str(std::move(s)) {}
    Value(std::vector<Value> a) : type(Type::Array), arr(std::move(a)) {}
    Value(std::map<std::string, Value> o) : type(Type::Object), obj(std::move(o)) {}

    static Value array() { Value v; v.type = Type::Array; return v; }
    static Value object() { Value v; v.type = Type::Object; return v; }

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_number() const { return type == Type::Number; }
    bool is_string() const { return type == Type::String; }
    bool is_array() const { return type == Type::Array; }
    bool is_object() const { return type == Type::Object; }

    std::string as_str(const std::string& def = "") const {
        return type == Type::String ? str : def;
    }
    bool as_bool(bool def = false) const {
        return type == Type::Bool ? b : def;
    }
    int as_int(int def = 0) const {
        return type == Type::Number ? (int)std::llround(num) : def;
    }
    double as_double(double def = 0.0) const {
        return type == Type::Number ? num : def;
    }

    bool has(const std::string& k) const {
        return type == Type::Object && obj.find(k) != obj.end();
    }
    const Value& get(const std::string& k) const {
        static const Value kNull;
        if (type != Type::Object) return kNull;
        auto it = obj.find(k);
        return it == obj.end() ? kNull : it->second;
    }
    Value& operator[](const std::string& k) {
        if (type != Type::Object) { type = Type::Object; obj.clear(); }
        return obj[k];
    }
    void push(Value v) {
        if (type != Type::Array) { type = Type::Array; arr.clear(); }
        arr.push_back(std::move(v));
    }
};

namespace detail {

inline void append_utf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back((char)cp);
    } else if (cp <= 0x7FF) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

struct Parser {
    const std::string& s;
    size_t p = 0;

    void skip_ws() {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) ++p;
    }

    uint32_t parse_hex4() {
        if (p + 4 > s.size()) throw std::runtime_error("truncated unicode escape");
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s[p++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
            else throw std::runtime_error("invalid hex");
        }
        return v;
    }

    std::string parse_string() {
        if (p >= s.size() || s[p] != '"') throw std::runtime_error("expected '\"'");
        ++p;
        std::string out;
        while (p < s.size()) {
            char c = s[p++];
            if (c == '"') return out;
            if (c == '\\') {
                if (p >= s.size()) throw std::runtime_error("truncated escape");
                char e = s[p++];
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = parse_hex4();
                    if (cp >= 0xD800 && cp <= 0xDBFF && p + 6 <= s.size() && s[p] == '\\' && s[p + 1] == 'u') {
                        p += 2;
                        uint32_t lo = parse_hex4();
                        if (lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                        }
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: throw std::runtime_error("invalid escape");
                }
            } else {
                out.push_back(c);
            }
        }
        throw std::runtime_error("unterminated string");
    }

    Value parse_number() {
        size_t start = p;
        if (p < s.size() && s[p] == '-') ++p;
        while (p < s.size() && std::isdigit((unsigned char)s[p])) ++p;
        if (p < s.size() && s[p] == '.') {
            ++p;
            while (p < s.size() && std::isdigit((unsigned char)s[p])) ++p;
        }
        if (p < s.size() && (s[p] == 'e' || s[p] == 'E')) {
            ++p;
            if (p < s.size() && (s[p] == '+' || s[p] == '-')) ++p;
            while (p < s.size() && std::isdigit((unsigned char)s[p])) ++p;
        }
        char* end = nullptr;
        double v = std::strtod(s.c_str() + start, &end);
        if (end != s.c_str() + p) throw std::runtime_error("invalid number");
        return Value(v);
    }

    Value parse_value() {
        skip_ws();
        if (p >= s.size()) throw std::runtime_error("unexpected end");
        char c = s[p];
        if (c == '"') return Value(parse_string());
        if (c == '{') {
            ++p;
            Value obj = Value::object();
            skip_ws();
            if (p < s.size() && s[p] == '}') { ++p; return obj; }
            while (true) {
                skip_ws();
                std::string k = parse_string();
                skip_ws();
                if (p >= s.size() || s[p] != ':') throw std::runtime_error("expected ':'");
                ++p;
                obj.obj[std::move(k)] = parse_value();
                skip_ws();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == '}') { ++p; return obj; }
                throw std::runtime_error("expected ',' or '}'");
            }
        }
        if (c == '[') {
            ++p;
            Value arr = Value::array();
            skip_ws();
            if (p < s.size() && s[p] == ']') { ++p; return arr; }
            while (true) {
                arr.arr.push_back(parse_value());
                skip_ws();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == ']') { ++p; return arr; }
                throw std::runtime_error("expected ',' or ']'");
            }
        }
        if (s.compare(p, 4, "true") == 0) { p += 4; return Value(true); }
        if (s.compare(p, 5, "false") == 0) { p += 5; return Value(false); }
        if (s.compare(p, 4, "null") == 0) { p += 4; return Value(nullptr); }
        if (c == '-' || std::isdigit((unsigned char)c)) return parse_number();
        throw std::runtime_error("unexpected token");
    }
};

inline void escape_str(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out.push_back((char)c);
            }
        }
    }
    out.push_back('"');
}

inline void dump_impl(std::string& out, const Value& v, int indent, int depth) {
    auto nl = [&]() {
        if (indent >= 0) {
            out.push_back('\n');
            out.append((size_t)(depth * indent), ' ');
        }
    };
    switch (v.type) {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += (v.b ? "true" : "false"); break;
    case Type::Number: {
        if (std::isfinite(v.num) && std::floor(v.num) == v.num && std::fabs(v.num) < 1e15) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%lld", (long long)v.num);
            out += buf;
        } else {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.15g", v.num);
            out += buf;
        }
        break;
    }
    case Type::String: escape_str(out, v.str); break;
    case Type::Array: {
        out.push_back('[');
        if (!v.arr.empty()) {
            for (size_t i = 0; i < v.arr.size(); ++i) {
                if (i > 0) out.push_back(',');
                if (indent >= 0) { out.push_back('\n'); out.append((size_t)((depth + 1) * indent), ' '); }
                dump_impl(out, v.arr[i], indent, depth + 1);
            }
            nl();
        }
        out.push_back(']');
        break;
    }
    case Type::Object: {
        out.push_back('{');
        if (!v.obj.empty()) {
            size_t i = 0;
            for (const auto& kv : v.obj) {
                if (i++ > 0) out.push_back(',');
                if (indent >= 0) { out.push_back('\n'); out.append((size_t)((depth + 1) * indent), ' '); }
                escape_str(out, kv.first);
                out += (indent >= 0 ? ": " : ":");
                dump_impl(out, kv.second, indent, depth + 1);
            }
            nl();
        }
        out.push_back('}');
        break;
    }
    }
}

} // namespace detail

inline bool parse(const std::string& text, Value& out) {
    try {
        // Strip UTF-8 BOM if present
        size_t off = (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
                      (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) ? 3 : 0;
        detail::Parser p{text, off};
        Value v = p.parse_value();
        p.skip_ws();
        if (p.p != text.size()) return false;
        out = std::move(v);
        return true;
    } catch (...) {
        return false;
    }
}

inline std::string dump(const Value& v, int indent = 2) {
    std::string out;
    out.reserve(512);
    detail::dump_impl(out, v, indent, 0);
    return out;
}

} // namespace json
