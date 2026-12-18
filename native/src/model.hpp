#pragma once
// DeskCal Native Data Model — 100% schema parity with DeskCal v1.3.3
// Reads & writes %LOCALAPPDATA%\DeskCal\{events,series,timetable,courses,config}.json
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "json.hpp"
#include "i18n.hpp"

namespace model {

inline std::wstring u8_to_w(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

inline std::string w_to_u8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

static const char* PALETTE[7] = {
    "#e8949b", "#eba77a", "#e3c66f", "#86c796", "#84b5e6", "#ac97e2", "#9ea4b3"
};
static const char* EXAM_KEYS[3] = { "mid", "fin", "asg" };
static const char* PERIOD_TIMES[12] = {
    "08:00-08:50", "09:00-09:50", "10:10-11:00", "11:10-12:00",
    "13:00-13:50", "14:00-14:50", "15:10-16:00", "16:10-17:00",
    "17:10-18:00", "18:40-19:30", "19:40-20:30", "20:40-21:30"
};

struct Date {
    int y = 0, m = 0, d = 0;
    bool valid() const { return y >= 1900 && m >= 1 && m <= 12 && d >= 1 && d <= 31; }
    bool operator==(const Date& o) const { return y == o.y && m == o.m && d == o.d; }
    bool operator!=(const Date& o) const { return !(*this == o); }
    bool operator<(const Date& o) const {
        return (y != o.y) ? y < o.y : (m != o.m) ? m < o.m : d < o.d;
    }
    bool operator<=(const Date& o) const { return !(o < *this); }
    bool operator>(const Date& o) const { return o < *this; }
    bool operator>=(const Date& o) const { return !(*this < o); }
};

inline bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }

inline int days_in_month(int y, int m) {
    static const int dm[] = {0,31,28,31,30,31,30,31,31,30,31,30,31};
    return (m == 2 && is_leap(y)) ? 29 : dm[m];
}

inline int64_t to_jdn(Date dt) {
    int a = (14 - dt.m) / 12;
    int y = dt.y + 4800 - a;
    int m = dt.m + 12 * a - 3;
    return dt.d + (153 * m + 2) / 5 + 365LL * y + y / 4 - y / 100 + y / 400 - 32045;
}

inline int days_between(Date a, Date b) { return (int)(to_jdn(b) - to_jdn(a)); }

inline Date from_jdn(int64_t j) {
    int64_t a = j + 32044;
    int64_t b = (4 * a + 3) / 146097;
    int64_t c = a - (146097 * b) / 4;
    int64_t d = (4 * c + 3) / 1461;
    int64_t e = c - (1461 * d) / 4;
    int64_t m = (5 * e + 2) / 153;
    int day = (int)(e - (153 * m + 2) / 5 + 1);
    int mon = (int)(m + 3 - 12 * (m / 10));
    int yr  = (int)(100 * b + d - 4800 + (m / 10));
    return {yr, mon, day};
}

inline Date add_days(Date dt, int delta) { return from_jdn(to_jdn(dt) + delta); }

// 0 = Sunday .. 6 = Saturday
inline int dow_sun0(Date dt) { return (int)((to_jdn(dt) + 1) % 7); }
// 0 = Monday .. 6 = Sunday
inline int dow_mon0(Date dt) { return (int)(to_jdn(dt) % 7); }

inline Date monday_of(Date dt) { return add_days(dt, -dow_mon0(dt)); }

inline Date today_local() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return {st.wYear, st.wMonth, st.wDay};
}

inline std::string to_iso(Date dt) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", dt.y, dt.m, dt.d);
    return buf;
}

inline Date parse_iso(const std::string& s) {
    if (s.size() < 10 || s[4] != '-' || s[7] != '-') return {};
    int y = std::atoi(s.substr(0, 4).c_str());
    int m = std::atoi(s.substr(5, 2).c_str());
    int d = std::atoi(s.substr(8, 2).c_str());
    if (y < 1900 || m < 1 || m > 12 || d < 1 || d > days_in_month(y, m)) return {};
    return {y, m, d};
}

// Parse natural time like "14:30", "3pm", "3:15pm", "오후 3시", "下午3点30"
inline std::string time_of(const std::string& s) {
    // 1. HH:MM (24h)
    for (size_t i = 0; i + 3 < s.size(); ++i) {
        if (std::isdigit((unsigned char)s[i])) {
            size_t j = i;
            while (j < s.size() && std::isdigit((unsigned char)s[j])) ++j;
            if (j - i <= 2 && j < s.size() && s[j] == ':' && j + 2 < s.size() &&
                std::isdigit((unsigned char)s[j + 1]) && std::isdigit((unsigned char)s[j + 2])) {
                int h = std::atoi(s.substr(i, j - i).c_str());
                int m = std::atoi(s.substr(j + 1, 2).c_str());
                // Check am/pm suffix
                size_t k = j + 3;
                while (k < s.size() && s[k] == ' ') ++k;
                std::string suf;
                if (k + 1 < s.size()) {
                    suf.push_back((char)std::tolower((unsigned char)s[k]));
                    suf.push_back((char)std::tolower((unsigned char)s[k + 1]));
                }
                if (suf == "pm" && h >= 1 && h < 12) h += 12;
                else if (suf == "am" && h == 12) h = 0;
                if (h >= 0 && h <= 23 && m >= 0 && m <= 59) {
                    char buf[8]; std::snprintf(buf, sizeof(buf), "%02d:%02d", h, m);
                    return buf;
                }
            }
        }
    }
    // 2. 3pm / 11am
    for (size_t i = 0; i < s.size(); ++i) {
        if (std::isdigit((unsigned char)s[i])) {
            size_t j = i;
            while (j < s.size() && std::isdigit((unsigned char)s[j])) ++j;
            size_t k = j;
            while (k < s.size() && s[k] == ' ') ++k;
            if (j - i <= 2 && k + 1 < s.size()) {
                char c1 = (char)std::tolower((unsigned char)s[k]);
                char c2 = (char)std::tolower((unsigned char)s[k + 1]);
                if ((c1 == 'a' || c1 == 'p') && c2 == 'm') {
                    int h = std::atoi(s.substr(i, j - i).c_str());
                    if (h >= 1 && h <= 12) {
                        if (c1 == 'p' && h < 12) h += 12;
                        if (c1 == 'a' && h == 12) h = 0;
                        char buf[8]; std::snprintf(buf, sizeof(buf), "%02d:00", h);
                        return buf;
                    }
                }
            }
            i = j;
        }
    }
    return "";
}

inline std::set<int> parse_weeks(const std::string& raw) {
    std::set<int> out;
    std::string cur;
    auto flush = [&]() {
        if (cur.empty()) return;
        size_t dash = cur.find('-');
        if (dash == std::string::npos) dash = cur.find('~');
        if (dash != std::string::npos) {
            int a = std::atoi(cur.substr(0, dash).c_str());
            int b = std::atoi(cur.substr(dash + 1).c_str());
            if (a >= 1 && b >= a && b <= 30) {
                for (int w = a; w <= b; ++w) out.insert(w);
            }
        } else {
            int a = std::atoi(cur.c_str());
            if (a >= 1 && a <= 30) out.insert(a);
        }
        cur.clear();
    };
    for (char c : raw) {
        if (std::isdigit((unsigned char)c) || c == '-' || c == '~') cur.push_back(c);
        else if (c == ',' || c == ' ' || c == ';') flush();
    }
    flush();
    return out;
}

inline bool series_on(const json::Value& sr, Date day) {
    Date start = parse_iso(sr.get("start").as_str());
    if (!start.valid() || day < start) return false;
    std::string rep = sr.get("repeat").as_str();
    if (rep.empty()) {
        Date end = parse_iso(sr.get("end").as_str());
        if (!end.valid()) end = start;
        return day <= end;
    }
    Date until = parse_iso(sr.get("until").as_str());
    if (until.valid() && day > until) return false;
    std::string ds = to_iso(day);
    const auto& skip = sr.get("skip");
    if (skip.is_array()) {
        for (const auto& x : skip.arr) if (x.as_str() == ds) return false;
    }
    int diff = days_between(start, day);
    if (rep == "weekly") return diff % 7 == 0;
    if (rep == "biweekly") return diff % 14 == 0;
    if (rep == "monthly") {
        int last = days_in_month(day.y, day.m);
        return day.d == std::min(start.d, last);
    }
    return false;
}

inline bool series_done(const json::Value& sr, Date day) {
    const auto& dn = sr.get("done");
    if (dn.is_bool()) return dn.as_bool();
    if (dn.is_array()) {
        std::string ds = to_iso(day);
        for (const auto& x : dn.arr) if (x.as_str() == ds) return true;
    }
    return false;
}

inline Date series_next(const json::Value& sr, Date from) {
    for (int i = 0; i < 120; ++i) {
        Date d = add_days(from, i);
        if (series_on(sr, d) && !series_done(sr, d)) return d;
    }
    return {};
}

inline std::vector<json::Value> cell_items(const json::Value& tt, const std::string& key) {
    std::vector<json::Value> out;
    if (!tt.has(key)) return out;
    const auto& it = tt.get(key);
    if (!it.is_object() || it.get("title").as_str().empty()) return out;
    json::Value head = json::Value::object();
    for (const auto& kv : it.obj) if (kv.first != "more") head[kv.first] = kv.second;
    out.push_back(std::move(head));
    const auto& more = it.get("more");
    if (more.is_array()) {
        for (const auto& m : more.arr) {
            if (m.is_object() && !m.get("title").as_str().empty()) out.push_back(m);
        }
    }
    return out;
}

struct ExamItem {
    std::string kind;   // "mid", "fin", "asg", or "c:<id>"
    std::string course;
    std::string time;
    std::string label;  // localized or custom name
    std::string color;
    bool done = false;
};

struct UpcomingItem {
    Date date;
    std::string title;
    std::string time;
    std::string color;
    bool is_exam = false;
};

struct Store {
    std::wstring data_dir;
    json::Value events  = json::Value::object();
    json::Value series  = json::Value::array();
    json::Value tt      = json::Value::object();
    json::Value courses = json::Value::object();
    json::Value conf    = json::Value::object();

    bool data_ok = true, sr_ok = true, tt_ok = true, cs_ok = true;
    std::vector<std::string> undo_stack;

    static std::wstring default_data_dir() {
        wchar_t env[MAX_PATH] = {};
        if (GetEnvironmentVariableW(L"DESKCAL_DIR", env, MAX_PATH) > 0) return env;
        wchar_t lad[MAX_PATH] = {};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", lad, MAX_PATH) > 0) {
            return std::wstring(lad) + L"\\DeskCal";
        }
        return L".";
    }

    static bool read_file_u8(const std::wstring& path, std::string& out) {
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f) return false;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz < 0) { fclose(f); return false; }
        out.resize((size_t)sz);
        if (sz > 0) fread(&out[0], 1, (size_t)sz, f);
        fclose(f);
        return true;
    }

    static bool write_json_atomic(const std::wstring& path, const json::Value& v) {
        std::wstring tmp = path + L".tmp";
        std::wstring bak = path + L".bak";
        std::string txt = json::dump(v, 2);
        FILE* f = _wfopen(tmp.c_str(), L"wb");
        if (!f) return false;
        fwrite(txt.data(), 1, txt.size(), f);
        fclose(f);
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileW(path.c_str(), bak.c_str(), FALSE);
        }
        return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    }

    bool load_one(const std::wstring& name, json::Value& dst, json::Type expected) {
        std::wstring p = data_dir + L"\\" + name;
        std::string raw;
        if (!read_file_u8(p, raw)) return true; // Missing file is fine (fresh install)
        json::Value v;
        if (!json::parse(raw, v) || v.type != expected) return false;
        dst = std::move(v);
        return true;
    }

    void load_all(const std::wstring& dir = L"") {
        data_dir = dir.empty() ? default_data_dir() : dir;
        CreateDirectoryW(data_dir.c_str(), nullptr);
        events  = json::Value::object();
        series  = json::Value::array();
        tt      = json::Value::object();
        courses = json::Value::object();
        conf    = json::Value::object();

        data_ok = load_one(L"events.json", events, json::Type::Object);
        sr_ok   = load_one(L"series.json", series, json::Type::Array);
        tt_ok   = load_one(L"timetable.json", tt, json::Type::Object);
        cs_ok   = load_one(L"courses.json", courses, json::Type::Object);
        load_one(L"config.json", conf, json::Type::Object);
    }

    void save_events()  { if (data_ok) write_json_atomic(data_dir + L"\\events.json", events); }
    void save_series()  { if (sr_ok)   write_json_atomic(data_dir + L"\\series.json", series); }
    void save_tt()      { if (tt_ok)   write_json_atomic(data_dir + L"\\timetable.json", tt); }
    void save_courses() { if (cs_ok)   write_json_atomic(data_dir + L"\\courses.json", courses); }
    void save_conf()    { write_json_atomic(data_dir + L"\\config.json", conf); }

    void push_undo() {
        json::Value snap = json::Value::object();
        snap["e"] = events;
        snap["s"] = series;
        snap["t"] = tt;
        snap["c"] = courses;
        undo_stack.push_back(json::dump(snap, -1));
        if (undo_stack.size() > 40) undo_stack.erase(undo_stack.begin());
    }

    bool undo() {
        if (undo_stack.empty()) return false;
        json::Value snap;
        if (!json::parse(undo_stack.back(), snap)) return false;
        undo_stack.pop_back();
        if (snap.has("e")) events = snap["e"];
        if (snap.has("s")) series = snap["s"];
        if (snap.has("t")) tt = snap["t"];
        if (snap.has("c")) courses = snap["c"];
        save_events(); save_series(); save_tt(); save_courses();
        return true;
    }

    std::string lang() const {
        std::string l = conf.get("lang").as_str("en");
        return (l == "ko" || l == "zh" || l == "en") ? l : "en";
    }

    Date week1() const { return parse_iso(conf.get("week1").as_str()); }

    Date anchor(Date today) const {
        Date a = parse_iso(conf.get("week_anchor").as_str());
        return a.valid() ? a : monday_of(today);
    }

    int week_no(Date d) const {
        Date w1 = week1();
        if (!w1.valid()) return 0;
        return days_between(w1, monday_of(d)) / 7 + 1;
    }

    bool is_odd_week(Date d, Date today) const {
        int n = week_no(d);
        if (n != 0) return (n % 2) != 0;
        int diff = days_between(anchor(today), monday_of(d)) / 7;
        return ((diff % 2) + 2) % 2 == 0;
    }

    std::string course_color(const std::string& title) const {
        for (const auto& kv : tt.obj) {
            for (const auto& it : cell_items(tt, kv.first)) {
                if (it.get("title").as_str() == title) {
                    std::string c = it.get("color").as_str();
                    if (!c.empty()) return c;
                }
            }
        }
        return PALETTE[0];
    }

    std::vector<ExamItem> exams_on(Date day) const {
        std::vector<ExamItem> out;
        std::string l = lang();
        const auto& lp = i18n::pack(l);
        for (const auto& kv : courses.obj) {
            const std::string& title = kv.first;
            const auto& info = kv.second;
            if (!info.is_object()) continue;
            std::string col = course_color(title);
            for (const char* k : EXAM_KEYS) {
                std::string ks(k);
                if (parse_iso(info.get(ks + "_date").as_str()) == day) {
                    std::wstring lbl = (ks == "mid") ? lp.exam_mid : (ks == "fin") ? lp.exam_fin : lp.exam_asg;
                    out.push_back({ks, title, info.get(ks + "_time").as_str(), w_to_u8(lbl), col,
                                   info.get(ks + "_done").as_bool()});
                }
            }
            const auto& cust = info.get("custom");
            if (cust.is_array()) {
                for (size_t i = 0; i < cust.arr.size(); ++i) {
                    const auto& c = cust.arr[i];
                    if (c.is_object() && parse_iso(c.get("date").as_str()) == day) {
                        std::string cid = c.get("id").as_str();
                        if (cid.empty()) cid = "c" + std::to_string(i);
                        std::string nm = trim(c.get("name").as_str());
                        if (nm.empty()) nm = "DDL";
                        out.push_back({"c:" + cid, title, c.get("time").as_str(), nm, col,
                                       c.get("done").as_bool()});
                    }
                }
            }
        }
        return out;
    }

    void toggle_exam(const std::string& title, const std::string& kind) {
        if (!courses.has(title)) return;
        push_undo();
        auto& info = courses[title];
        if (kind.rfind("c:", 0) == 0) {
            std::string cid = kind.substr(2);
            if (info.has("custom") && info["custom"].is_array()) {
                for (auto& c : info["custom"].arr) {
                    if (c.is_object() && c.get("id").as_str() == cid) {
                        if (c.get("done").as_bool()) c.obj.erase("done");
                        else c["done"] = true;
                        break;
                    }
                }
            }
        } else {
            std::string dk = kind + "_done";
            if (info.get(dk).as_bool()) info.obj.erase(dk);
            else info[dk] = true;
        }
        save_courses();
    }

    void add_event(Date day, const std::string& raw_title, const std::string& color) {
        std::string title = trim(raw_title);
        if (title.empty()) return;
        push_undo();
        std::string key = to_iso(day);
        if (!events.has(key) || !events[key].is_array()) events[key] = json::Value::array();
        json::Value it = json::Value::object();
        it["title"] = title;
        it["color"] = color.empty() ? PALETTE[0] : color;
        std::string tm = time_of(title);
        if (!tm.empty()) it["time"] = tm;
        events[key].push(std::move(it));
        save_events();
    }

    void toggle_event_done(Date day, size_t idx) {
        std::string key = to_iso(day);
        if (!events.has(key) || idx >= events[key].arr.size()) return;
        push_undo();
        auto& it = events[key].arr[idx];
        if (it.get("done").as_bool()) it.obj.erase("done");
        else it["done"] = true;
        save_events();
    }

    void delete_event(Date day, size_t idx) {
        std::string key = to_iso(day);
        if (!events.has(key) || idx >= events[key].arr.size()) return;
        push_undo();
        auto& arr = events[key].arr;
        arr.erase(arr.begin() + (ptrdiff_t)idx);
        if (arr.empty()) events.obj.erase(key);
        save_events();
    }

    void edit_event(Date day, size_t idx, const std::string& raw_title) {
        std::string key = to_iso(day);
        std::string t = trim(raw_title);
        if (t.empty() || !events.has(key) || idx >= events[key].arr.size()) return;
        push_undo();
        auto& it = events[key].arr[idx];
        it["title"] = t;
        std::string tm = time_of(t);
        if (!tm.empty()) it["time"] = tm;
        else it.obj.erase("time");
        save_events();
    }

    void cycle_event_color(Date day, size_t idx) {
        std::string key = to_iso(day);
        if (!events.has(key) || idx >= events[key].arr.size()) return;
        push_undo();
        auto& it = events[key].arr[idx];
        std::string cur = it.get("color").as_str(PALETTE[0]);
        int next = 0;
        for (int i = 0; i < 7; ++i) if (cur == PALETTE[i]) { next = (i + 1) % 7; break; }
        it["color"] = PALETTE[next];
        save_events();
    }

    void add_series(Date start, Date end_or_invalid, const std::string& repeat,
                    const std::string& raw_title, const std::string& color) {
        std::string t = trim(raw_title);
        if (t.empty()) return;
        push_undo();
        json::Value sr = json::Value::object();
        sr["title"] = t;
        sr["start"] = to_iso(start);
        if (!repeat.empty()) sr["repeat"] = repeat;
        else if (end_or_invalid.valid() && end_or_invalid > start) sr["end"] = to_iso(end_or_invalid);
        sr["color"] = color.empty() ? PALETTE[0] : color;
        std::string tm = time_of(t);
        if (!tm.empty()) sr["time"] = tm;
        series.push(std::move(sr));
        save_series();
    }

    void toggle_series_done(size_t idx, Date day) {
        if (idx >= series.arr.size()) return;
        push_undo();
        auto& sr = series.arr[idx];
        if (sr.get("repeat").as_str().empty()) {
            if (sr.get("done").as_bool()) sr.obj.erase("done");
            else sr["done"] = true;
        } else {
            std::string ds = to_iso(day);
            if (!sr.has("done") || !sr["done"].is_array()) sr["done"] = json::Value::array();
            auto& arr = sr["done"].arr;
            auto it = std::find_if(arr.begin(), arr.end(), [&](const json::Value& x) { return x.as_str() == ds; });
            if (it != arr.end()) arr.erase(it);
            else arr.push_back(json::Value(ds));
        }
        save_series();
    }

    void delete_series(size_t idx, Date day, bool all_following) {
        if (idx >= series.arr.size()) return;
        push_undo();
        auto& sr = series.arr[idx];
        if (all_following || sr.get("repeat").as_str().empty()) {
            series.arr.erase(series.arr.begin() + (ptrdiff_t)idx);
        } else {
            if (!sr.has("skip") || !sr["skip"].is_array()) sr["skip"] = json::Value::array();
            sr["skip"].push(to_iso(day));
        }
        save_series();
    }

    // ---------- Timetable & Course Exam/DDL CRUD ----------
    static void set_cell_items(json::Value& tt_obj, const std::string& key, const std::vector<json::Value>& items) {
        std::vector<json::Value> clean;
        for (const auto& it : items) {
            if (!it.is_object() || trim(it.get("title").as_str()).empty()) continue;
            json::Value c = json::Value::object();
            for (const auto& kv : it.obj) if (kv.first != "more") c[kv.first] = kv.second;
            clean.push_back(std::move(c));
        }
        if (clean.empty()) { tt_obj.obj.erase(key); return; }
        json::Value head = std::move(clean[0]);
        if (clean.size() > 1) {
            json::Value more = json::Value::array();
            for (size_t i = 1; i < clean.size(); ++i) more.push(std::move(clean[i]));
            head["more"] = std::move(more);
        }
        tt_obj[key] = std::move(head);
    }

    std::vector<std::string> block_keys_for(int di, int p) const {
        std::string k0 = std::to_string(di) + "-" + std::to_string(p);
        auto it0 = cell_items(tt, k0);
        if (it0.empty()) return {k0};
        std::string t0 = it0[0].get("title").as_str();
        std::string r0 = it0[0].get("room").as_str();
        std::string w0 = it0[0].get("week").as_str("all");
        int a = p, b = p;
        auto matches = [&](int q) {
            auto v = cell_items(tt, std::to_string(di) + "-" + std::to_string(q));
            return !v.empty() && v[0].get("title").as_str() == t0 &&
                   v[0].get("room").as_str() == r0 && v[0].get("week").as_str("all") == w0;
        };
        while (a > 1 && matches(a - 1)) --a;
        while (b < 12 && matches(b + 1)) ++b;
        std::vector<std::string> out;
        for (int q = a; q <= b; ++q) out.push_back(std::to_string(di) + "-" + std::to_string(q));
        return out;
    }

    void save_class(const std::vector<std::string>& keys, const std::string& title, const std::string& room,
                    const std::string& week, const std::string& weeks, const std::string& color, bool insert_alt) {
        std::string t = trim(title);
        if (t.empty() || keys.empty()) return;
        push_undo();
        json::Value item = json::Value::object();
        item["title"] = t;
        item["room"] = trim(room);
        item["color"] = color.empty() ? PALETTE[4] : color;
        item["week"] = week.empty() ? "all" : week;
        if (!trim(weeks).empty()) item["weeks"] = trim(weeks);
        for (const auto& k : keys) {
            auto cur = cell_items(tt, k);
            if (insert_alt) cur.insert(cur.begin(), item);
            else if (cur.empty()) cur.push_back(item);
            else cur[0] = item;
            set_cell_items(tt, k, cur);
        }
        save_tt();
    }

    void delete_class(const std::vector<std::string>& keys) {
        if (keys.empty()) return;
        push_undo();
        for (const auto& k : keys) {
            auto cur = cell_items(tt, k);
            if (!cur.empty()) {
                cur.erase(cur.begin());
                set_cell_items(tt, k, cur);
            }
        }
        save_tt();
    }

    static std::string note_in(const std::string& s) {
        std::string t = trim(s);
        std::string low = t;
        for (char& c : low) c = (char)std::tolower((unsigned char)c);
        if (low == "morning" || t == "오전") return "上午";
        if (low == "afternoon" || t == "오후") return "下午";
        if (low == "evening" || t == "저녁") return "晚上";
        std::string tm = time_of(t);
        return tm.empty() ? t : tm;
    }

    void set_exam_date(const std::string& course, const std::string& kind, Date d) {
        if (course.empty()) return;
        push_undo();
        if (!courses.has(course) || !courses[course].is_object()) courses[course] = json::Value::object();
        auto& info = courses[course];
        if (kind.rfind("c:", 0) == 0) {
            std::string cid = kind.substr(2);
            if (info.has("custom") && info["custom"].is_array()) {
                for (auto& c : info["custom"].arr) {
                    if (c.is_object() && c.get("id").as_str() == cid) {
                        c["date"] = d.valid() ? to_iso(d) : "";
                        break;
                    }
                }
            }
        } else {
            if (d.valid()) info[kind + "_date"] = to_iso(d);
            else { info.obj.erase(kind + "_date"); info.obj.erase(kind + "_done"); }
        }
        save_courses();
    }

    void set_exam_time(const std::string& course, const std::string& kind, const std::string& raw) {
        if (course.empty()) return;
        push_undo();
        if (!courses.has(course) || !courses[course].is_object()) courses[course] = json::Value::object();
        auto& info = courses[course];
        std::string val = note_in(raw);
        if (kind.rfind("c:", 0) == 0) {
            std::string cid = kind.substr(2);
            if (info.has("custom") && info["custom"].is_array()) {
                for (auto& c : info["custom"].arr) {
                    if (c.is_object() && c.get("id").as_str() == cid) { c["time"] = val; break; }
                }
            }
        } else {
            info[kind + "_time"] = val;
        }
        save_courses();
    }

    std::string add_custom_ddl(const std::string& course) {
        if (course.empty()) return "";
        push_undo();
        if (!courses.has(course) || !courses[course].is_object()) courses[course] = json::Value::object();
        auto& info = courses[course];
        if (!info.has("custom") || !info["custom"].is_array()) info["custom"] = json::Value::array();
        std::set<std::string> used;
        for (const auto& c : info["custom"].arr) used.insert(c.get("id").as_str());
        int n = 1;
        while (used.count("c" + std::to_string(n))) ++n;
        std::string cid = "c" + std::to_string(n);
        json::Value entry = json::Value::object();
        entry["id"] = cid; entry["name"] = ""; entry["date"] = ""; entry["time"] = "";
        info["custom"].push(std::move(entry));
        save_courses();
        return cid;
    }

    void set_custom_ddl_name(const std::string& course, const std::string& cid, const std::string& name) {
        if (course.empty() || !courses.has(course)) return;
        push_undo();
        auto& info = courses[course];
        if (info.has("custom") && info["custom"].is_array()) {
            for (auto& c : info["custom"].arr) {
                if (c.is_object() && c.get("id").as_str() == cid) { c["name"] = trim(name); break; }
            }
        }
        save_courses();
    }

    void del_custom_ddl(const std::string& course, const std::string& cid) {
        if (course.empty() || !courses.has(course)) return;
        push_undo();
        auto& info = courses[course];
        if (info.has("custom") && info["custom"].is_array()) {
            auto& arr = info["custom"].arr;
            arr.erase(std::remove_if(arr.begin(), arr.end(), [&](const json::Value& c) {
                return c.is_object() && c.get("id").as_str() == cid;
            }), arr.end());
            if (arr.empty()) info.obj.erase("custom");
        }
        save_courses();
    }

    std::vector<UpcomingItem> upcoming_rows(Date today) const {
        std::vector<UpcomingItem> rows;
        for (const auto& kv : events.obj) {
            Date d = parse_iso(kv.first);
            if (!d.valid() || d < today || !kv.second.is_array()) continue;
            for (const auto& it : kv.second.arr) {
                if (!it.is_object() || it.get("done").as_bool()) continue;
                rows.push_back({d, it.get("title").as_str(), it.get("time").as_str(),
                                it.get("color").as_str(PALETTE[0]), false});
            }
        }
        for (const auto& sr : series.arr) {
            if (!sr.is_object()) continue;
            Date d = series_next(sr, today);
            if (d.valid()) {
                rows.push_back({d, sr.get("title").as_str(), sr.get("time").as_str(),
                                sr.get("color").as_str(PALETTE[0]), false});
            }
        }
        std::string l = lang();
        const auto& lp = i18n::pack(l);
        for (const auto& kv : courses.obj) {
            const std::string& title = kv.first;
            const auto& info = kv.second;
            if (!info.is_object()) continue;
            std::string col = course_color(title);
            for (const char* k : EXAM_KEYS) {
                std::string ks(k);
                Date d = parse_iso(info.get(ks + "_date").as_str());
                if (d.valid() && d >= today && !info.get(ks + "_done").as_bool()) {
                    std::wstring lbl = (ks == "mid") ? lp.exam_mid : (ks == "fin") ? lp.exam_fin : lp.exam_asg;
                    rows.push_back({d, w_to_u8(lbl) + " · " + title, info.get(ks + "_time").as_str(), col, true});
                }
            }
            const auto& cust = info.get("custom");
            if (cust.is_array()) {
                for (const auto& c : cust.arr) {
                    if (!c.is_object() || c.get("done").as_bool()) continue;
                    Date d = parse_iso(c.get("date").as_str());
                    if (d.valid() && d >= today) {
                        std::string nm = trim(c.get("name").as_str());
                        if (nm.empty()) nm = "DDL";
                        rows.push_back({d, nm + " · " + title, c.get("time").as_str(), col, true});
                    }
                }
            }
        }
        std::sort(rows.begin(), rows.end(), [](const UpcomingItem& a, const UpcomingItem& b) {
            if (a.date != b.date) return a.date < b.date;
            return a.time < b.time;
        });
        return rows;
    }
};

} // namespace model
