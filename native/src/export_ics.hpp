#pragma once
// RFC-5545 .ics export, full JSON backup/restore, Windows Registry autostart, and WinHTTP GitHub update check.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <shlobj.h>
#include <commdlg.h>
#include <cstdio>
#include <string>
#include <vector>
#include "model.hpp"

namespace features {

// ---------- Windows Autostart Registry ----------
static const wchar_t* RUN_KEY  = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* RUN_NAME = L"DeskCal";

inline bool autostart_enabled() {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return false;
    DWORD type = 0, sz = 0;
    bool ok = (RegQueryValueExW(k, RUN_NAME, nullptr, &type, nullptr, &sz) == ERROR_SUCCESS);
    RegCloseKey(k);
    return ok;
}

inline void set_autostart(bool on) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring cmd = std::wstring(L"\"") + exe + L"\" --autostart";
        RegSetValueExW(k, RUN_NAME, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                       (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, RUN_NAME);
    }
    RegCloseKey(k);
}

// ---------- .ics Export (RFC 5545) ----------
inline std::string ics_esc(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == ';') out += "\\;";
        else if (c == ',') out += "\\,";
        else if (c == '\n') out += "\\n";
        else if (c != '\r') out.push_back(c);
    }
    return out;
}

inline std::string ics_date(model::Date d) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d", d.y, d.m, d.d);
    return buf;
}

inline std::string build_ics(const model::Store& st, model::Date today) {
    std::string out = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//DeskCal//Native 2.0//EN\r\nCALSCALE:GREGORIAN\r\n";
    int uid_seq = 1;
    auto add_vevent = [&](const std::string& summary, model::Date start, model::Date end_incl,
                          const std::string& tm, const std::string& rrule = "", const std::string& loc = "") {
        out += "BEGIN:VEVENT\r\n";
        out += "UID:deskcal-" + std::to_string(uid_seq++) + "@deskcal.local\r\n";
        if (tm.size() == 5 && tm[2] == ':') {
            std::string t0 = tm.substr(0, 2) + tm.substr(3, 2) + "00";
            out += "DTSTART:" + ics_date(start) + "T" + t0 + "\r\n";
            int hh = std::atoi(tm.substr(0, 2).c_str());
            int mm = std::atoi(tm.substr(3, 2).c_str()) + 60;
            hh = (hh + mm / 60) % 24; mm %= 60;
            char t1[16]; std::snprintf(t1, sizeof(t1), "%02d%02d00", hh, mm);
            out += "DTEND:" + ics_date(start) + "T" + t1 + "\r\n";
        } else {
            out += "DTSTART;VALUE=DATE:" + ics_date(start) + "\r\n";
            out += "DTEND;VALUE=DATE:" + ics_date(model::add_days(end_incl, 1)) + "\r\n";
        }
        if (!rrule.empty()) out += "RRULE:" + rrule + "\r\n";
        out += "SUMMARY:" + ics_esc(summary) + "\r\n";
        if (!loc.empty()) out += "LOCATION:" + ics_esc(loc) + "\r\n";
        out += "END:VEVENT\r\n";
    };

    // 1. One-off events
    for (const auto& kv : st.events.obj) {
        model::Date d = model::parse_iso(kv.first);
        if (!d.valid() || !kv.second.is_array()) continue;
        for (const auto& it : kv.second.arr) {
            if (!it.is_object()) continue;
            add_vevent(it.get("title").as_str(), d, d, it.get("time").as_str());
        }
    }
    // 2. Repeating & multi-day series
    for (const auto& sr : st.series.arr) {
        if (!sr.is_object()) continue;
        model::Date s = model::parse_iso(sr.get("start").as_str());
        if (!s.valid()) continue;
        std::string rep = sr.get("repeat").as_str();
        std::string rrule;
        if (rep == "weekly") rrule = "FREQ=WEEKLY";
        else if (rep == "biweekly") rrule = "FREQ=WEEKLY;INTERVAL=2";
        else if (rep == "monthly") rrule = "FREQ=MONTHLY";
        model::Date e = model::parse_iso(sr.get("end").as_str());
        if (!e.valid()) e = s;
        add_vevent(sr.get("title").as_str(), s, rep.empty() ? e : s, sr.get("time").as_str(), rrule);
    }
    // 3. Exams & Custom DDLs
    const auto& lp = i18n::pack(st.lang());
    for (const auto& kv : st.courses.obj) {
        const std::string& course = kv.first;
        const auto& info = kv.second;
        if (!info.is_object()) continue;
        for (const char* k : model::EXAM_KEYS) {
            std::string ks(k);
            model::Date d = model::parse_iso(info.get(ks + "_date").as_str());
            if (!d.valid()) continue;
            std::wstring lbl = (ks == "mid") ? lp.exam_mid : (ks == "fin") ? lp.exam_fin : lp.exam_asg;
            std::string note = info.get(ks + "_time").as_str();
            bool is_tm = (note.size() == 5 && note[2] == ':');
            std::string sum = model::w_to_u8(lbl) + " · " + course + ((!is_tm && !note.empty()) ? (" (" + note + ")") : "");
            add_vevent(sum, d, d, is_tm ? note : "");
        }
        const auto& cust = info.get("custom");
        if (cust.is_array()) {
            for (const auto& c : cust.arr) {
                if (!c.is_object()) continue;
                model::Date d = model::parse_iso(c.get("date").as_str());
                if (!d.valid()) continue;
                std::string nm = model::trim(c.get("name").as_str());
                if (nm.empty()) nm = "DDL";
                std::string note = c.get("time").as_str();
                bool is_tm = (note.size() == 5 && note[2] == ':');
                std::string sum = nm + " · " + course + ((!is_tm && !note.empty()) ? (" (" + note + ")") : "");
                add_vevent(sum, d, d, is_tm ? note : "");
            }
        }
    }
    // 4. Weekly classes (next 16 weeks)
    model::Date mon = model::monday_of(today);
    for (int d = 0; d < 7; ++d) {
        for (int p = 1; p <= 12; ++p) {
            auto items = model::cell_items(st.tt, std::to_string(d) + "-" + std::to_string(p));
            for (const auto& it : items) {
                std::string title = it.get("title").as_str();
                if (title.empty()) continue;
                std::string startTm = std::string(model::PERIOD_TIMES[p - 1]).substr(0, 5);
                std::string wk = it.get("week").as_str("all");
                std::string rrule = (wk == "all") ? "FREQ=WEEKLY;COUNT=16" : "FREQ=WEEKLY;INTERVAL=2;COUNT=8";
                model::Date first = model::add_days(mon, d);
                if (wk == "odd" && !st.is_odd_week(first, today)) first = model::add_days(first, 7);
                if (wk == "even" && st.is_odd_week(first, today)) first = model::add_days(first, 7);
                add_vevent(title, first, first, startTm, rrule, it.get("room").as_str());
            }
        }
    }
    out += "END:VCALENDAR\r\n";
    return out;
}

inline bool export_ics_dialog(HWND owner, const model::Store& st, model::Date today) {
    wchar_t path[MAX_PATH] = L"DeskCal.ics";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"iCalendar (*.ics)\0*.ics\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"ics";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return false;
    std::string ics = build_ics(st, today);
    FILE* f = _wfopen(path, L"wb");
    if (!f) return false;
    fwrite(ics.data(), 1, ics.size(), f);
    fclose(f);
    return true;
}

// ---------- Backup Export / Import (JSON Bundle) ----------
inline bool export_backup_dialog(HWND owner, const model::Store& st) {
    wchar_t path[MAX_PATH] = L"DeskCal-backup.json";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"DeskCal Backup (*.json)\0*.json\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"json";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return false;
    json::Value bundle = json::Value::object();
    bundle["deskcal_backup"] = 2;
    bundle["events"] = st.events;
    bundle["series"] = st.series;
    bundle["timetable"] = st.tt;
    bundle["courses"] = st.courses;
    bundle["config"] = st.conf;
    return model::Store::write_json_atomic(path, bundle);
}

inline bool import_backup_dialog(HWND owner, model::Store& st) {
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"DeskCal Backup (*.json)\0*.json\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return false;
    std::string raw;
    if (!model::Store::read_file_u8(path, raw)) return false;
    json::Value b;
    if (!json::parse(raw, b) || !b.is_object() || !b.has("events") || !b.has("timetable")) return false;
    st.push_undo();
    if (b.get("events").is_object()) st.events = b["events"];
    if (b.get("series").is_array()) st.series = b["series"];
    if (b.get("timetable").is_object()) st.tt = b["timetable"];
    if (b.get("courses").is_object()) st.courses = b["courses"];
    st.save_events(); st.save_series(); st.save_tt(); st.save_courses();
    return true;
}

// ---------- Lightweight GitHub Release Version Check (WinHTTP) ----------
inline std::string fetch_latest_github_version() {
    HINTERNET hSes = WinHttpOpen(L"DeskCal/2.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSes) return "";
    WinHttpSetTimeouts(hSes, 4000, 4000, 4000, 4000);
    HINTERNET hCon = WinHttpConnect(hSes, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    std::string resp;
    if (hCon) {
        HINTERNET hReq = WinHttpOpenRequest(hCon, L"GET", L"/repos/HANSEIDON/DeskCal/releases/latest",
                                            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            WINHTTP_FLAG_SECURE);
        if (hReq) {
            if (WinHttpSendRequest(hReq, L"Accept: application/vnd.github+json\r\n", -1, nullptr, 0, 0, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0 && resp.size() < 200000) {
                    std::string chunk(avail, '\0');
                    DWORD got = 0;
                    if (WinHttpReadData(hReq, &chunk[0], avail, &got) && got > 0) resp.append(chunk.data(), got);
                    else break;
                }
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hCon);
    }
    WinHttpCloseHandle(hSes);
    json::Value v;
    if (!json::parse(resp, v)) return "";
    std::string tag = v.get("tag_name").as_str();
    while (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(tag.begin());
    return tag;
}

} // namespace features
