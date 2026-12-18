#pragma once
// Native C++ PKU ISOP Timetable Client, DPAPI Vault, Parser & Diff Engine.
// 100% compatible with DeskCal v1.3.3 isop.json (DPAPI), isop_throttle.json, and timetable/courses schemas.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincrypt.h>
#include <winhttp.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "json.hpp"
#include "model.hpp"
#include "i18n.hpp"

#if __has_include("isop_secret_local.hpp")
#include "isop_secret_local.hpp"
#define DESKCAL_HAS_LOCAL_ISOP_SECRET 1
#else
#define DESKCAL_HAS_LOCAL_ISOP_SECRET 0
#endif

namespace pku {

static const char* ISOP_SVC = "STUDENT_COURSE_TABLE_ROOM";
static const int ISOP_MAIL_COOLDOWN = 60;
static const int ISOP_MAIL_DAILY_CAP = 5;

// ---------- Hex & DPAPI ----------
inline std::string to_hex(const std::vector<unsigned char>& bytes) {
    static const char* h = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char b : bytes) {
        out.push_back(h[(b >> 4) & 0xF]);
        out.push_back(h[b & 0xF]);
    }
    return out;
}

inline bool from_hex(const std::string& hex, std::vector<unsigned char>& out) {
    if (hex.size() % 2 != 0) return false;
    out.clear();
    out.reserve(hex.size() / 2);
    auto val = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (size_t i = 0; i < hex.size(); i += 2) {
        int a = val(hex[i]), b = val(hex[i + 1]);
        if (a < 0 || b < 0) return false;
        out.push_back((unsigned char)((a << 4) | b));
    }
    return true;
}

inline std::string dpapi_protect_hex(const std::string& plain) {
    DATA_BLOB in = { (DWORD)plain.size(), reinterpret_cast<BYTE*>(const_cast<char*>(plain.data())) };
    DATA_BLOB out = {};
    if (!CryptProtectData(&in, nullptr, nullptr, nullptr, nullptr, 0, &out)) {
        return plain;
    }
    std::vector<unsigned char> buf(out.pbData, out.pbData + out.cbData);
    LocalFree(out.pbData);
    return to_hex(buf);
}

inline std::string dpapi_unprotect_hex(const std::string& hex) {
    std::vector<unsigned char> raw;
    if (!from_hex(hex, raw) || raw.empty()) return "";
    DATA_BLOB in = { (DWORD)raw.size(), raw.data() };
    DATA_BLOB out = {};
    if (CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, 0, &out)) {
        std::string plain(reinterpret_cast<char*>(out.pbData), out.cbData);
        LocalFree(out.pbData);
        return plain;
    }
    // Fallback if stored as 32-char plaintext hex authCode
    if (hex.size() == 32) return hex;
    return "";
}

// ---------- URL Encoding ----------
inline std::string url_encode(const std::string& s) {
    static const char* h = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back((char)c);
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(h[(c >> 4) & 0xF]);
            out.push_back(h[c & 0xF]);
        }
    }
    return out;
}

inline std::string encode_pairs(const std::vector<std::pair<std::string, std::string>>& pairs) {
    std::string q;
    for (size_t i = 0; i < pairs.size(); ++i) {
        if (i) q.push_back('&');
        q += url_encode(pairs[i].first) + "=" + url_encode(pairs[i].second);
    }
    return q;
}

// ---------- Signer Bridge (Compile-time native OR existing local _isop_client.pyd) ----------
inline bool run_silent_cmd(const std::wstring& cmdLine, std::string& outStr) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return false;
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;

    PROCESS_INFORMATION pi = {};
    std::wstring mutCmd = cmdLine;
    BOOL ok = CreateProcessW(nullptr, &mutCmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(hWrite);
    if (!ok) {
        CloseHandle(hRead);
        return false;
    }

    outStr.clear();
    char buf[512];
    DWORD n = 0;
    while (ReadFile(hRead, buf, sizeof(buf), &n, nullptr) && n > 0) {
        outStr.append(buf, n);
    }
    WaitForSingleObject(pi.hProcess, 8000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(hRead);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return exitCode == 0;
}

inline std::wstring find_isop_pyd_dir() {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring d(exe);
    size_t pos = d.find_last_of(L"\\/");
    if (pos != std::wstring::npos) {
        std::wstring same = d.substr(0, pos);
        if (GetFileAttributesW((same + L"\\_isop_client.pyd").c_str()) != INVALID_FILE_ATTRIBUTES) return same;
    }
    if (GetFileAttributesW(L"C:\\Users\\haki0\\deskcal\\_isop_client.pyd") != INVALID_FILE_ATTRIBUTES) {
        return L"C:\\Users\\haki0\\deskcal";
    }
    return L"";
}

inline std::wstring find_python_exe(const std::wstring& pydDir) {
    if (!pydDir.empty()) {
        std::wstring venv = pydDir + L"\\.build-venv\\Scripts\\python.exe";
        if (GetFileAttributesW(venv.c_str()) != INVALID_FILE_ATTRIBUTES) return venv;
    }
    return L"python";
}

inline bool isop_get_key_and_sign(const std::string& qs, std::string& outKey, std::string& outSig, std::string& err) {
#if DESKCAL_HAS_LOCAL_ISOP_SECRET
    outKey = isop_local::get_app_key();
    if (!qs.empty()) outSig = isop_local::sign(qs);
    return !outKey.empty();
#else
    std::wstring dir = find_isop_pyd_dir();
    if (dir.empty()) {
        err = "Secure ISOP module (_isop_client.pyd) not found";
        return false;
    }
    std::wstring py = find_python_exe(dir);
    // Pass query via environment variable to avoid any shell escaping issues
    SetEnvironmentVariableW(L"DESKCAL_ISOP_DIR", dir.c_str());
    SetEnvironmentVariableW(L"DESKCAL_ISOP_QS", model::u8_to_w(qs).c_str());
    std::wstring cmd = L"\"" + py + L"\" -c \"import os,sys; sys.path.insert(0, os.environ['DESKCAL_ISOP_DIR']); "
                       L"import _isop_client as c; k=c.get_app_key(); q=os.environ.get('DESKCAL_ISOP_QS',''); "
                       L"print(k); print(c.sign(q) if q else '')\"";
    std::string out;
    bool ok = run_silent_cmd(cmd, out);
    SetEnvironmentVariableW(L"DESKCAL_ISOP_QS", nullptr);
    if (!ok) {
        err = "ISOP signer error: " + model::trim(out);
        return false;
    }
    size_t nl = out.find('\n');
    if (nl == std::string::npos) {
        outKey = model::trim(out);
        outSig.clear();
    } else {
        outKey = model::trim(out.substr(0, nl));
        outSig = model::trim(out.substr(nl + 1));
    }
    if (outKey.empty()) {
        err = "Empty ISOP appKey";
        return false;
    }
    return true;
#endif
}

// ---------- Local IP & WinHTTP HTTPS Client ----------
inline std::string client_ip() {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return "127.0.0.1";
    std::string res = "127.0.0.1";
    SOCKET sk = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sk != INVALID_SOCKET) {
        sockaddr_in dst = {};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(443);
        inet_pton(AF_INET, "162.105.120.174", &dst.sin_addr);
        if (connect(sk, reinterpret_cast<sockaddr*>(&dst), sizeof(dst)) == 0) {
            sockaddr_in loc = {};
            int len = sizeof(loc);
            if (getsockname(sk, reinterpret_cast<sockaddr*>(&loc), &len) == 0) {
                char buf[64] = {};
                if (inet_ntop(AF_INET, &loc.sin_addr, buf, sizeof(buf))) res = buf;
            }
        }
        closesocket(sk);
    }
    WSACleanup();
    return res;
}

inline bool https_get_isop(const std::wstring& pathAndQuery, bool noProxy, std::string& body, std::string& err) {
    HINTERNET hSes = WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) DeskCal/2.0",
        noProxy ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSes) { err = "WinHttpOpen failed"; return false; }
    WinHttpSetTimeouts(hSes, 8000, 10000, 10000, 15000);

    HINTERNET hCon = WinHttpConnect(hSes, L"isop.pku.edu.cn", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hCon) { WinHttpCloseHandle(hSes); err = "Cannot connect to isop.pku.edu.cn"; return false; }

    HINTERNET hReq = WinHttpOpenRequest(hCon, L"GET", pathAndQuery.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) { WinHttpCloseHandle(hCon); WinHttpCloseHandle(hSes); err = "WinHttpOpenRequest failed"; return false; }

    // Match deskcal.py TLS handling for campus PKI certs
    DWORD secFlags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                     SECURITY_FLAG_IGNORE_CERT_DATE_INVALID | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
    WinHttpSetOption(hReq, WINHTTP_OPTION_SECURITY_FLAGS, &secFlags, sizeof(secFlags));

    bool ok = false;
    body.clear();
    if (WinHttpSendRequest(hReq, L"Accept: application/json, text/plain, */*\r\n", (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (WinHttpReadData(hReq, &chunk[0], avail, &read) && read > 0) body.append(chunk.data(), read);
        }
        ok = !body.empty();
        if (!ok) err = "Empty response from server";
    } else {
        DWORD e = GetLastError();
        err = "HTTPS error (" + std::to_string(e) + ")";
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hCon);
    WinHttpCloseHandle(hSes);
    return ok;
}

inline bool isop_call(const std::string& path,
                      std::vector<std::pair<std::string, std::string>> pairs,
                      bool sortPairs,
                      json::Value& outJson,
                      std::string& err) {
    if (sortPairs) {
        std::sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b) {
            return a.first < b.first;
        });
    }
    std::string qs = encode_pairs(pairs);
    std::string dummyKey, sig;
    if (!isop_get_key_and_sign(qs, dummyKey, sig, err)) return false;

    pairs.push_back({"msg", sig});
    std::string fullQ = encode_pairs(pairs);
    std::wstring wPath = model::u8_to_w("/svcpub/svc/" + path + "?" + fullQ);

    std::string raw;
    if (!https_get_isop(wPath, false, raw, err)) {
        std::string err2;
        if (!https_get_isop(wPath, true, raw, err2)) return false;
    }
    if (json::parse(raw, outJson)) {
        return true;
    }
    err = raw.substr(0, std::min<size_t>(120, raw.size()));
    return false;
}

inline bool isop_ok(const json::Value& resp) {
    if (!resp.is_object()) return false;
    const auto& f = resp.get("flag");
    if (f.is_bool()) return f.b;
    if (f.is_string()) return f.str == "success" || f.str == "true";
    return false;
}

inline json::Value load_local_json(const std::wstring& path) {
    std::string raw;
    json::Value out = json::Value::object();
    if (model::Store::read_file_u8(path, raw)) {
        json::Value parsed;
        if (json::parse(raw, parsed) && parsed.is_object()) return parsed;
    }
    return out;
}

inline void save_local_json(const std::wstring& path, const json::Value& j) {
    std::string data = json::dump(j, 2);
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr);
        CloseHandle(h);
        MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

// ---------- ISOP Config & Throttle ----------
struct IsopConf {
    std::string user;
    std::string authCode;
    std::string authDate;
};

inline IsopConf load_isop_conf(const std::wstring& dataDir) {
    IsopConf c;
    auto j = load_local_json(dataDir + L"\\isop.json");
    c.user = j.get("user").as_str();
    c.authDate = j.get("authDate").as_str();
    std::string raw = j.get("authCode").as_str();
    if (!raw.empty()) c.authCode = dpapi_unprotect_hex(raw);
    return c;
}

inline void save_isop_conf(const std::wstring& dataDir, const IsopConf& c) {
    json::Value j = json::Value::object();
    j["user"] = c.user;
    j["authCode"] = dpapi_protect_hex(c.authCode);
    j["authDate"] = c.authDate;
    save_local_json(dataDir + L"\\isop.json", j);
}

inline std::wstring check_mail_gate(const std::wstring& dataDir, const std::string& user, model::Date today, const std::string& lang) {
    auto j = load_local_json(dataDir + L"\\isop_throttle.json");
    double now = (double)std::time(nullptr);
    double last = j.get("last").as_double(0.0);
    double left = ISOP_MAIL_COOLDOWN - (now - last);
    if (left > 0) {
        int s = (int)left + 1;
        if (lang == "ko") return L"인증번호는 " + std::to_wstring(s) + L"초 뒤에 다시 요청할 수 있어요.";
        if (lang == "zh") return L"请 " + std::to_wstring(s) + L" 秒后再请求验证码。";
        return L"You can request another code in " + std::to_wstring(s) + L" seconds.";
    }
    if (j.get("day").as_str() == model::to_iso(today)) {
        int cnt = j.get("counts").get(user).as_int(0);
        if (cnt >= ISOP_MAIL_DAILY_CAP) {
            if (lang == "ko") return L"오늘은 이 학번으로 인증번호를 너무 여러 번 요청했어요 (하루 5회).";
            if (lang == "zh") return L"该学号今天请求验证码次数过多（每日 5 次），请明天再试。";
            return L"This ID has requested too many codes today (max 5). Try again tomorrow.";
        }
    }
    return L"";
}

inline void record_mail_sent(const std::wstring& dataDir, const std::string& user, model::Date today) {
    auto j = load_local_json(dataDir + L"\\isop_throttle.json");
    std::string iso = model::to_iso(today);
    if (j.get("day").as_str() != iso) {
        j["day"] = iso;
        j["counts"] = json::Value::object();
    }
    j["last"] = (double)std::time(nullptr);
    if (!j.has("counts") || !j.get("counts").is_object()) j["counts"] = json::Value::object();
    j["counts"][user] = j["counts"].get(user).as_int(0) + 1;
    save_local_json(dataDir + L"\\isop_throttle.json", j);
}

inline std::string now_ms_str() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli;
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    unsigned long long ms = (uli.QuadPart - 116444736000000000ULL) / 10000ULL;
    return std::to_string(ms);
}

// ---------- High-level ISOP API Calls ----------
inline bool send_validcode(const std::string& user, std::string& err) {
    std::string appKey, dummySig;
    if (!isop_get_key_and_sign("", appKey, dummySig, err)) return false;
    json::Value resp;
    std::vector<std::pair<std::string, std::string>> pairs = {
        {"appKey", appKey},
        {"clientIp", client_ip()},
        {"svcId", ISOP_SVC},
        {"timestamp", now_ms_str()},
        {"user", user}
    };
    if (!isop_call("oauth/validcode2mail/v2", pairs, true, resp, err)) return false;
    if (!resp.get("success").as_bool(false)) {
        err = resp.get("msg").as_str("Failed to send verification code");
        return false;
    }
    return true;
}

inline bool exchange_authcode(const std::string& user, const std::string& code, std::string& outAuthCode, std::string& err) {
    std::string appKey, dummySig;
    if (!isop_get_key_and_sign("", appKey, dummySig, err)) return false;
    json::Value resp;
    std::vector<std::pair<std::string, std::string>> pairs = {
        {"appKey", appKey},
        {"clientIp", client_ip()},
        {"svcId", ISOP_SVC},
        {"timestamp", now_ms_str()},
        {"user", user},
        {"validCode", model::trim(code)}
    };
    if (!isop_call("oauth/authcode/v2", pairs, true, resp, err)) return false;
    outAuthCode = resp.get("authCode").as_str();
    if (!resp.get("success").as_bool(false) || outAuthCode.empty()) {
        err = resp.get("msg").as_str("Invalid verification code");
        return false;
    }
    return true;
}

inline bool fetch_timetable(const std::string& authCode, json::Value& outResp, std::string& err) {
    std::string appKey, dummySig;
    if (!isop_get_key_and_sign("", appKey, dummySig, err)) return false;
    std::vector<std::pair<std::string, std::string>> pairs = {
        {"user", authCode},
        {"appKey", appKey},
        {"timestamp", now_ms_str()}
    };
    return isop_call("pro/student/coursetableroom", pairs, false, outResp, err);
}

// ---------- ISOP Course & Exam Parser ----------
inline int isop_day(const std::string& raw) {
    std::string s = model::trim(raw);
    if (s.empty()) return -1;
    bool allDig = true;
    for (char c : s) if (!std::isdigit((unsigned char)c)) { allDig = false; break; }
    if (allDig) {
        int n = std::atoi(s.c_str());
        return (n >= 1 && n <= 7) ? (n - 1) : -1;
    }
    if (s.find("一") != std::string::npos) return 0;
    if (s.find("二") != std::string::npos) return 1;
    if (s.find("三") != std::string::npos) return 2;
    if (s.find("四") != std::string::npos) return 3;
    if (s.find("五") != std::string::npos) return 4;
    if (s.find("六") != std::string::npos) return 5;
    if (s.find("日") != std::string::npos || s.find("天") != std::string::npos) return 6;
    return -1;
}

inline bool isop_periods(const std::string& a, const std::string& b, int& lo, int& hi) {
    std::string txt = a + " " + b;
    if (txt.find(':') != std::string::npos || txt.find("：") != std::string::npos) return false;
    std::vector<int> nums;
    int cur = -1;
    for (char c : txt) {
        if (std::isdigit((unsigned char)c)) cur = (cur < 0 ? 0 : cur * 10) + (c - '0');
        else if (cur >= 0) { nums.push_back(cur); cur = -1; }
    }
    if (cur >= 0) nums.push_back(cur);
    if (nums.empty()) return false;
    lo = *std::min_element(nums.begin(), nums.end());
    hi = *std::max_element(nums.begin(), nums.end());
    lo = std::max(1, lo);
    hi = std::min(12, hi);
    return lo <= hi;
}

inline std::string map_pku_week(const std::string& dsz) {
    std::string s = model::trim(dsz);
    if (s == "单" || s == "单周" || s == "odd") return "odd";
    if (s == "双" || s == "双周" || s == "even") return "even";
    return "all";
}

struct CellVal {
    std::string room;
    std::string week;
    std::string weeks;
    bool operator==(const CellVal& o) const { return room == o.room && week == o.week && weeks == o.weeks; }
    bool operator!=(const CellVal& o) const { return !(*this == o); }
};

struct PkuChange {
    std::string kind; // "set" | "exam" | "gone"
    std::string title;
    std::map<std::pair<int, int>, CellVal> cells;
    std::string examDate;
    std::string examTime;
    std::wstring text;
    bool on = true;
};

inline std::wstring fmt_cells(const std::map<std::pair<int, int>, CellVal>& cells, const std::string& lang) {
    const auto& lp = i18n::pack(lang);
    std::map<int, std::vector<int>> byDay;
    for (const auto& kv : cells) byDay[kv.first.first].push_back(kv.first.second);
    std::wstring out;
    for (auto& kv : byDay) {
        auto& ps = kv.second;
        std::sort(ps.begin(), ps.end());
        int start = ps[0], prev = ps[0];
        for (size_t i = 1; i <= ps.size(); ++i) {
            if (i < ps.size() && ps[i] == prev + 1) { prev = ps[i]; continue; }
            if (!out.empty()) out += L", ";
            std::wstring rng = std::to_wstring(start) + (start == prev ? L"" : L"–" + std::to_wstring(prev));
            if (lang == "ko") out += lp.wd[kv.first % 7] + L" " + rng + L"교시";
            else if (lang == "zh") out += lp.wd[kv.first % 7] + L" 第" + rng + L"节";
            else out += lp.wd[kv.first % 7] + L" P" + rng;
            if (i < ps.size()) start = prev = ps[i];
        }
    }
    return out;
}

inline std::vector<PkuChange> compute_pku_changes(model::Store& store, const json::Value& resp,
                                                  int& outReceived, int& outSkipped, bool& outHasWeekend) {
    outReceived = 0; outSkipped = 0; outHasWeekend = false;
    const std::string lang = store.lang();
    const auto& lp = i18n::pack(lang);

    struct SlotEntry { std::string title, room, week, weeks, examDate, examTime; };
    std::map<std::pair<int, int>, std::vector<SlotEntry>> slots;

    if (resp.has("list") && resp.get("list").is_array()) {
        const auto& list = resp.get("list").arr;
        outReceived = (int)list.size();

        // Find usual week span (e.g. 1-16)
        std::map<std::pair<int, int>, int> spanCounts;
        for (const auto& c : list) {
            if (!c.has("jsap") || !c.get("jsap").is_array()) continue;
            for (const auto& j : c.get("jsap").arr) {
                int lo, hi;
                if (isop_day(j.get("xq").as_str()) < 0 || !isop_periods(j.get("kssj").as_str(), j.get("jssj").as_str(), lo, hi)) continue;
                int a = std::atoi(j.get("qsz").as_str().c_str());
                int b = std::atoi(j.get("jsz").as_str().c_str());
                if (a > 0 && b >= a) spanCounts[{a, b}]++;
            }
        }
        std::pair<int, int> usual = {0, 0};
        int bestCnt = 0;
        for (const auto& kv : spanCounts) if (kv.second > bestCnt) { bestCnt = kv.second; usual = kv.first; }

        for (const auto& c : list) {
            std::string title = model::trim(c.get("kcmc").as_str());
            if (title.empty()) continue;
            std::string exDate, exTime;
            if (c.has("ksap") && c.get("ksap").is_array()) {
                for (const auto& e : c.get("ksap").arr) {
                    std::string d = model::trim(e.get("ksrq").as_str());
                    if (d.size() == 8) {
                        bool dig = true;
                        for (char ch : d) if (!std::isdigit((unsigned char)ch)) dig = false;
                        if (dig) {
                            exDate = d.substr(0, 4) + "-" + d.substr(4, 2) + "-" + d.substr(6, 2);
                            exTime = model::trim(e.get("kssj").as_str());
                            break;
                        }
                    }
                }
            }
            if (!c.has("jsap") || !c.get("jsap").is_array()) continue;
            for (const auto& j : c.get("jsap").arr) {
                int di = isop_day(j.get("xq").as_str());
                int lo = 0, hi = 0;
                if (di < 0 || !isop_periods(j.get("kssj").as_str(), j.get("jssj").as_str(), lo, hi)) continue;
                if (di >= 5) outHasWeekend = true;
                int qa = std::atoi(j.get("qsz").as_str().c_str());
                int qb = std::atoi(j.get("jsz").as_str().c_str());
                std::string wks;
                if (qa > 0 && qb >= qa && std::make_pair(qa, qb) != usual) {
                    wks = std::to_string(qa) + "-" + std::to_string(qb);
                }
                for (int p = lo; p <= hi; ++p) {
                    slots[{di, p}].push_back({
                        title, model::trim(j.get("skjs").as_str()),
                        map_pku_week(j.get("dsz").as_str()), wks, exDate, exTime
                    });
                }
            }
        }
    }

    struct PortalCourse {
        std::map<std::pair<int, int>, CellVal> cells;
        std::string examDate, examTime;
    };
    std::map<std::string, PortalCourse> portal;
    for (const auto& kv : slots) {
        std::set<std::string> seen;
        for (const auto& s : kv.second) {
            if (seen.count(s.title)) { ++outSkipped; continue; }
            seen.insert(s.title);
            auto& pc = portal[s.title];
            pc.cells[kv.first] = { s.room, s.week, s.weeks };
            if (pc.examDate.empty() && !s.examDate.empty()) {
                pc.examDate = s.examDate;
                pc.examTime = s.examTime;
            }
        }
    }

    // Current local timetable
    std::map<std::string, std::map<std::pair<int, int>, CellVal>> mine;
    for (const auto& kv : store.tt.obj) {
        int d = 0, p = 0;
        if (std::sscanf(kv.first.c_str(), "%d-%d", &d, &p) != 2) continue;
        for (const auto& it : model::cell_items(store.tt, kv.first)) {
            std::string t = it.get("title").as_str();
            if (!t.empty()) {
                mine[t][{d, p}] = { it.get("room").as_str(), it.get("week").as_str("all"), it.get("weeks").as_str() };
            }
        }
    }

    std::vector<PkuChange> out;
    for (auto& kv : portal) {
        const std::string& title = kv.first;
        auto& pc = kv.second;
        auto itOld = mine.find(title);
        if (itOld != mine.end()) {
            // Keep user-entered room if school room is empty
            std::string fallbackRoom;
            for (const auto& cv : itOld->second) if (!cv.second.room.empty()) { fallbackRoom = cv.second.room; break; }
            for (auto& cv : pc.cells) {
                if (cv.second.room.empty()) {
                    auto itC = itOld->second.find(cv.first);
                    cv.second.room = (itC != itOld->second.end() && !itC->second.room.empty()) ? itC->second.room : fallbackRoom;
                }
            }
        }
        std::wstring wt = model::u8_to_w(title);
        if (itOld == mine.end()) {
            std::wstring txt = (lang == "ko") ? (L"[새 수업] " + wt + L" (" + fmt_cells(pc.cells, lang) + L")")
                             : (lang == "zh") ? (L"[新增] " + wt + L" (" + fmt_cells(pc.cells, lang) + L")")
                             : (L"[New] " + wt + L" (" + fmt_cells(pc.cells, lang) + L")");
            out.push_back({"set", title, pc.cells, "", "", txt, true});
        } else if (pc.cells != itOld->second) {
            std::wstring txt = (lang == "ko") ? (L"[변경] " + wt + L" → " + fmt_cells(pc.cells, lang))
                             : (lang == "zh") ? (L"[更新] " + wt + L" → " + fmt_cells(pc.cells, lang))
                             : (L"[Update] " + wt + L" → " + fmt_cells(pc.cells, lang));
            out.push_back({"set", title, pc.cells, "", "", txt, true});
        }
        if (!pc.examDate.empty()) {
            model::Date dNew = model::parse_iso(pc.examDate);
            std::string dCurStr = store.courses.has(title) ? store.courses.get(title).get("fin_date").as_str() : "";
            model::Date dCur = model::parse_iso(dCurStr);
            if (!dCur.valid() && dNew.valid()) {
                std::wstring ds = i18n::short_date(lang, dNew.m, dNew.d, model::dow_mon0(dNew));
                std::wstring tm = i18n::note_out(lang, model::u8_to_w(pc.examTime));
                std::wstring txt = (lang == "ko") ? (L"[기말] " + wt + L": " + ds + (tm.empty() ? L"" : L" " + tm))
                                 : (lang == "zh") ? (L"[期末] " + wt + L": " + ds + (tm.empty() ? L"" : L" " + tm))
                                 : (L"[Final] " + wt + L": " + ds + (tm.empty() ? L"" : L" " + tm));
                out.push_back({"exam", title, {}, pc.examDate, pc.examTime, txt, true});
            } else if (dCur.valid() && dNew.valid() && dCur != dNew) {
                std::wstring dsA = i18n::short_date(lang, dCur.m, dCur.d, model::dow_mon0(dCur));
                std::wstring dsB = i18n::short_date(lang, dNew.m, dNew.d, model::dow_mon0(dNew));
                std::wstring txt = (lang == "ko") ? (L"[기말 변경] " + wt + L": " + dsA + L" → " + dsB)
                                 : (lang == "zh") ? (L"[期末变更] " + wt + L": " + dsA + L" → " + dsB)
                                 : (L"[Final diff] " + wt + L": " + dsA + L" → " + dsB);
                out.push_back({"exam", title, {}, pc.examDate, pc.examTime, txt, false});
            }
        }
    }
    for (const auto& kv : mine) {
        if (!portal.count(kv.first)) {
            std::wstring wt = model::u8_to_w(kv.first);
            std::wstring txt = (lang == "ko") ? (L"[학교 목록에 없음] " + wt + L" (" + fmt_cells(kv.second, lang) + L")")
                             : (lang == "zh") ? (L"[学校课表无此课] " + wt + L" (" + fmt_cells(kv.second, lang) + L")")
                             : (L"[Not in school] " + wt + L" (" + fmt_cells(kv.second, lang) + L")");
            out.push_back({"gone", kv.first, {}, "", "", txt, false});
        }
    }
    return out;
}

inline void apply_pku_changes(model::Store& store, const std::vector<PkuChange>& changes, bool& outEnabledWeekRanges) {
    outEnabledWeekRanges = false;
    bool any = false;
    for (const auto& c : changes) if (c.on) { any = true; break; }
    if (!any) return;

    store.push_undo();
    std::map<std::string, std::string> colors;
    std::set<std::string> usedColors;
    for (const auto& kv : store.tt.obj) {
        for (const auto& it : model::cell_items(store.tt, kv.first)) {
            std::string t = it.get("title").as_str(), col = it.get("color").as_str();
            if (!t.empty() && !col.empty() && !colors.count(t)) {
                colors[t] = col;
                usedColors.insert(col);
            }
        }
    }
    std::vector<std::string> freeCols;
    for (int i = 0; i < 7; ++i) if (!usedColors.count(model::PALETTE[i])) freeCols.push_back(model::PALETTE[i]);
    if (freeCols.empty()) for (int i = 0; i < 7; ++i) freeCols.push_back(model::PALETTE[i]);
    int nNew = 0;
    std::map<std::string, int> placed;

    for (const auto& ch : changes) {
        if (!ch.on) continue;
        if (ch.kind == "set" || ch.kind == "gone") {
            std::vector<std::string> keys;
            for (const auto& kv : store.tt.obj) keys.push_back(kv.first);
            for (const auto& k : keys) {
                auto items = model::cell_items(store.tt, k);
                std::vector<json::Value> kept;
                for (const auto& x : items) if (x.get("title").as_str() != ch.title) kept.push_back(x);
                if (kept.size() != items.size()) model::Store::set_cell_items(store.tt, k, kept);
            }
            if (ch.kind == "gone") store.courses.obj.erase(ch.title);
        }
        if (ch.kind == "set") {
            if (!colors.count(ch.title)) colors[ch.title] = freeCols[(nNew++) % freeCols.size()];
            for (const auto& cv : ch.cells) {
                json::Value item = json::Value::object();
                item["title"] = ch.title;
                item["room"]  = cv.second.room;
                item["color"] = colors[ch.title];
                item["week"]  = cv.second.week;
                if (!cv.second.weeks.empty()) {
                    item["weeks"] = cv.second.weeks;
                    store.conf["week_ranges"] = true;
                    outEnabledWeekRanges = true;
                }
                std::string k = std::to_string(cv.first.first) + "-" + std::to_string(cv.first.second);
                auto items = model::cell_items(store.tt, k);
                int idx = std::min((int)items.size(), placed[k]);
                items.insert(items.begin() + idx, item);
                placed[k]++;
                model::Store::set_cell_items(store.tt, k, items);
            }
        } else if (ch.kind == "exam") {
            if (!store.courses.has(ch.title) || !store.courses.get(ch.title).is_object())
                store.courses[ch.title] = json::Value::object();
            store.courses[ch.title]["fin_date"] = ch.examDate;
            store.courses[ch.title]["fin_time"] = ch.examTime;
            store.courses[ch.title].obj.erase("fin_done");
        }
    }
    store.save_tt();
    store.save_courses();
    store.save_conf();
}

} // namespace pku
