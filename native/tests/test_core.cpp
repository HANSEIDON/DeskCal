// Unit tests for DeskCal Native C++ core (json, model, date/week/repeat/undo/schema parity)
#include <cassert>
#include <cstdio>
#include <iostream>
#include "../src/json.hpp"
#include "../src/model.hpp"
#include "../src/export_ics.hpp"

static int passed = 0, failed = 0;

static void check(bool cond, const char* msg) {
    if (cond) { ++passed; std::cout << "PASS - " << msg << "\n"; }
    else      { ++failed; std::cout << "FAIL - " << msg << "\n"; }
}

int main() {
    // 1. JSON UTF-8 roundtrip (Korean + Chinese + escapes)
    {
        std::string raw = R"({"title":"高等数学（B）","note":"오후 3시 \"발표\"","n":12,"ok":true,"arr":[1,2,3]})";
        json::Value v;
        check(json::parse(raw, v), "JSON parses CJK + escaped quotes");
        check(v.get("title").as_str() == "高等数学（B）", "JSON preserves Chinese UTF-8");
        check(v.get("note").as_str() == "오후 3시 \"발표\"", "JSON preserves Korean + quotes");
        check(v.get("n").as_int() == 12 && v.get("ok").as_bool(), "JSON preserves int & bool");
        json::Value v2;
        check(json::parse(json::dump(v, 2), v2) && v2.get("title").as_str() == "高等数学（B）",
              "JSON dump -> parse roundtrip");
    }

    // 2. Date & Week math
    {
        model::Date d{2026, 12, 17}; // Thursday
        check(model::to_iso(d) == "2026-12-17", "Date to_iso");
        check(model::parse_iso("2026-12-17") == d, "Date parse_iso");
        check(model::dow_mon0(d) == 3 && model::dow_sun0(d) == 4, "Date weekday (Thu)");
        check(model::monday_of(d) == model::Date{2026, 12, 14}, "Monday of week");
        check(model::days_between({2026, 12, 14}, d) == 3, "days_between");
    }

    // 3. Natural time parsing
    {
        check(model::time_of("Dentist 3pm") == "15:00", "time_of 3pm -> 15:00");
        check(model::time_of("Meeting 14:30") == "14:30", "time_of 14:30");
        check(model::time_of("Morning 9:05am") == "09:05", "time_of 9:05am");
    }

    // 4. Week ranges parsing
    {
        auto ws = model::parse_weeks("1-3, 5, 7-8");
        check(ws.size() == 6 && ws.count(1) && ws.count(3) && ws.count(5) && ws.count(8) && !ws.count(4),
              "parse_weeks handles ranges and lists");
    }

    // 5. Store save/load + Undo + Custom DDL parity
    {
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        std::wstring dir = std::wstring(tmp) + L"deskcal_cpp_test_" + std::to_wstring(GetTickCount());
        model::Store st;
        st.load_all(dir);
        model::Date d{2026, 12, 20};
        st.add_event(d, "Lab Report 3pm", model::PALETTE[1]);
        check(st.events.get("2026-12-20").arr.size() == 1, "add_event stores event");
        check(st.events.get("2026-12-20").arr[0].get("time").as_str() == "15:00", "add_event extracts time");

        st.toggle_event_done(d, 0);
        check(st.events.get("2026-12-20").arr[0].get("done").as_bool(), "toggle_event_done marks done");
        check(st.undo() && !st.events.get("2026-12-20").arr[0].get("done").as_bool(), "undo reverts done");

        // Custom DDL in courses.json
        json::Value cinfo = json::Value::object();
        cinfo["fin_date"] = "2026-12-28";
        cinfo["fin_time"] = "晚上";
        json::Value cust = json::Value::array();
        json::Value cd = json::Value::object();
        cd["id"] = "c1"; cd["name"] = "Pre"; cd["date"] = "2026-12-22"; cd["time"] = "15:00";
        cust.push(cd);
        cinfo["custom"] = cust;
        st.courses["线性代数"] = cinfo;
        st.save_courses();

        // Reload from disk to verify persistence & schema
        model::Store st2;
        st2.load_all(dir);
        auto ex = st2.exams_on({2026, 12, 22});
        check(ex.size() == 1 && ex[0].label == "Pre" && ex[0].course == "线性代数",
              "courses.json custom DDL roundtrip");
        st2.toggle_exam("线性代数", "c:c1");
        check(st2.exams_on({2026, 12, 22})[0].done, "toggle_exam marks custom DDL done");
        auto up = st2.upcoming_rows({2026, 12, 17});
        check(up.size() == 2, "upcoming_rows includes event + undone final, excludes done custom DDL");

        // 6. Timetable CRUD + Card Stacking + Series + .ics Export
        st2.save_class({"0-1", "0-2"}, "微积分", "二教101", "odd", "1-8", model::PALETTE[4], false);
        st2.save_class({"0-1", "0-2"}, "英语", "三教202", "even", "", model::PALETTE[1], true);
        auto ci = model::cell_items(st2.tt, "0-1");
        check(ci.size() == 2 && ci[0].get("title").as_str() == "英语" && ci[1].get("title").as_str() == "微积分",
              "Timetable card stacking preserves both classes");
        st2.add_series({2026, 12, 18}, {}, "weekly", "Gym 6pm", model::PALETTE[3]);
        check(model::series_on(st2.series.arr[0], {2026, 12, 25}), "Weekly repeating series matches next week");
        st2.add_series({2026, 12, 19}, {2026, 12, 21}, "", "Trip", model::PALETTE[2]);
        check(model::series_on(st2.series.arr[1], {2026, 12, 20}) && !model::series_on(st2.series.arr[1], {2026, 12, 22}),
              "Multi-day series spans start..end");
        std::string ics = features::build_ics(st2, {2026, 12, 17});
        check(ics.find("BEGIN:VCALENDAR") == 0 && ics.find("SUMMARY:Lab Report 3pm") != std::string::npos
              && ics.find("SUMMARY:Pre · 线性代数") != std::string::npos && ics.find("SUMMARY:Gym 6pm") != std::string::npos,
              ".ics export includes events, custom DDLs, repeating series, and classes");
        std::string cid = st2.add_custom_ddl("微积分");
        st2.set_custom_ddl_name("微积分", cid, "Quiz 1");
        st2.set_exam_date("微积分", "c:" + cid, {2026, 12, 24});
        st2.set_exam_time("微积分", "c:" + cid, "오후");
        check(st2.exams_on({2026, 12, 24}).size() == 1 && st2.exams_on({2026, 12, 24})[0].time == "下午",
              "Custom DDL CRUD + localized note_in normalization");
        st2.del_custom_ddl("微积分", cid);
        check(st2.exams_on({2026, 12, 24}).empty(), "del_custom_ddl removes entry");
    }

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
