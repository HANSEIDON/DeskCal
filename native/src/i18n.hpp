#pragma once
// Exact ko / en / zh localization table matching DeskCal v1.3.3.
#include <string>
#include <unordered_map>
#include <vector>

namespace i18n {

struct LangPack {
    std::wstring lang_name;
    std::wstring cal, tt, today, settings, compact, close, add, upcoming, no_events;
    std::wstring dday_today, dday_past, classes;
    std::wstring odd, even, odd_s, even_s;
    std::wstring chip_all, chip_odd, chip_even;
    std::wstring lang, theme, dark, light;
    std::wstring glass, glass_bare, glass_tint, glass_clear, glass_soft, glass_off;
    std::wstring size_lbl, week_now, week_ranges, weekend_tt, autostart, upd_check;
    std::wstring event_hint, course, room, weeks, color, del_class, saved;
    std::wstring exams, exam_mid, exam_fin, exam_asg, ddl_add, ddl_hint, pick_date, time_hint;
    std::wstring part_am, part_pm, part_eve;
    std::wstring rep_none, rep_weekly, rep_biweekly, rep_monthly;
    std::wstring up_this_week, up_next_week, up_later;
    std::wstring open_data, quit, pku_import;
    std::vector<std::wstring> wd_cal; // Sun..Sat
    std::vector<std::wstring> wd;     // Mon..Sun
    std::vector<std::wstring> sizes;
};

inline const LangPack& pack(const std::string& lang) {
    static const LangPack ko = {
        L"한국어",
        L"달력", L"시간표", L"오늘", L"설정", L"컴팩트", L"닫기", L"추가", L"다가오는 일정", L"일정 없음",
        L"오늘", L"지남", L"수업",
        L"单周", L"双周", L"单", L"双",
        L"매주", L"单周", L"双周",
        L"언어", L"테마", L"다크 모드", L"라이트 모드",
        L"배경", L"완전 투명", L"반투명", L"유리 (선명하게)", L"유리 (은은하게)", L"단색",
        L"크기", L"이번 주 (학기 몇 번째 주인지)", L"주차 범위 쓰기 (반 학기 수업 1-8)",
        L"주말 시간표 (토·일)", L"윈도우 시작 시 실행", L"새 버전 확인 (하루 한 번)",
        L"새 일정을 적고 Enter", L"과목", L"강의실", L"주차", L"색", L"이 수업 지우기", L"자동 저장됨",
        L"시험 · 과제 마감", L"期中", L"期末", L"최종과제", L"+ DDL 추가", L"예: Pre, 보고서", L"날짜 고르기", L"시간·비고",
        L"오전", L"오후", L"저녁",
        L"반복 없음", L"매주", L"격주", L"매월",
        L"이번 주", L"다음 주", L"그 이후",
        L"데이터 폴더 열기", L"종료", L"학교 课表 가져오기",
        {L"일", L"월", L"화", L"수", L"목", L"금", L"토"},
        {L"월", L"화", L"수", L"목", L"금", L"토", L"일"},
        {L"아주 작게", L"작게", L"보통", L"크게", L"아주 크게"}
    };
    static const LangPack en = {
        L"English",
        L"Calendar", L"Timetable", L"Today", L"Settings", L"Compact", L"Close", L"Add", L"Upcoming", L"No events",
        L"Today", L"Past", L"Classes",
        L"Odd week", L"Even week", L"O", L"E",
        L"Every", L"Odd", L"Even",
        L"Language", L"Theme", L"Dark", L"Light",
        L"Background", L"Fully transparent", L"Semi-transparent", L"Glass (clear)", L"Glass (subtle)", L"Solid",
        L"Size", L"This week (week of the semester)", L"Week ranges (half-semester classes 1-8)",
        L"Show Weekend (Sat/Sun)", L"Start with Windows", L"Check for updates (once a day)",
        L"Type a new event, then Enter", L"Course", L"Room", L"Weeks", L"Color", L"Remove this class", L"Saved",
        L"Exams · Deadlines", L"Midterm", L"Final", L"Final project", L"+ Add DDL", L"e.g. Pre, Essay", L"Pick a date", L"Time",
        L"Morning", L"Afternoon", L"Evening",
        L"Once", L"Weekly", L"Biweekly", L"Monthly",
        L"This week", L"Next week", L"Later",
        L"Open data folder", L"Quit", L"Import school timetable",
        {L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat"},
        {L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat", L"Sun"},
        {L"Tiny", L"Small", L"Medium", L"Large", L"Huge"}
    };
    static const LangPack zh = {
        L"中文",
        L"日历", L"课表", L"今天", L"设置", L"紧凑", L"关闭", L"添加", L"即将到来", L"暂无日程",
        L"今天", L"已过", L"课程",
        L"单周", L"双周", L"单", L"双",
        L"每周", L"单周", L"双周",
        L"语言", L"主题", L"深色", L"浅色",
        L"背景", L"全透明", L"半透明", L"毛玻璃（清透）", L"毛玻璃（柔和）", L"纯色",
        L"大小", L"本周（学期第几周）", L"使用周次范围（半学期课程 1-8）",
        L"显示周末课表（周六/日）", L"开机自动启动", L"检查更新（每天一次）",
        L"输入新日程后按回车", L"课程", L"教室", L"周次", L"颜色", L"删除此课程", L"已自动保存",
        L"考试 · DDL", L"期中", L"期末", L"大作业", L"+ 添加 DDL", L"如 Pre、小论文", L"选择日期", L"时间/备注",
        L"上午", L"下午", L"晚上",
        L"不重复", L"每周", L"每两周", L"每月",
        L"本周", L"下周", L"以后",
        L"打开数据文件夹", L"退出", L"导入学校课表",
        {L"日", L"一", L"二", L"三", L"四", L"五", L"六"},
        {L"周一", L"周二", L"周三", L"周四", L"周五", L"周六", L"周日"},
        {L"极小", L"小", L"中", L"大", L"极大"}
    };
    if (lang == "ko") return ko;
    if (lang == "zh") return zh;
    return en;
}

inline std::wstring month_title(const std::string& lang, int y, int m) {
    static const wchar_t* months_en[] = {
        L"", L"January", L"February", L"March", L"April", L"May", L"June",
        L"July", L"August", L"September", L"October", L"November", L"December"
    };
    if (lang == "ko") return std::to_wstring(y) + L"년 " + std::to_wstring(m) + L"월";
    if (lang == "zh") return std::to_wstring(y) + L"年" + std::to_wstring(m) + L"月";
    return std::wstring(months_en[m]) + L" " + std::to_wstring(y);
}

inline std::wstring day_title(const std::string& lang, int m, int d, int mon0_dow) {
    static const wchar_t* mon_en[] = {
        L"", L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun",
        L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"
    };
    const auto& p = pack(lang);
    const auto& wd = p.wd[mon0_dow % 7];
    if (lang == "ko") return std::to_wstring(m) + L"월 " + std::to_wstring(d) + L"일 " + wd + L"요일";
    if (lang == "zh") return std::to_wstring(m) + L"月" + std::to_wstring(d) + L"日 " + wd;
    return wd + L", " + mon_en[m] + L" " + std::to_wstring(d);
}

inline std::wstring short_date(const std::string& lang, int m, int d, int mon0_dow) {
    static const wchar_t* mon_en[] = {
        L"", L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun",
        L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"
    };
    const auto& p = pack(lang);
    const auto& wd = p.wd[mon0_dow % 7];
    if (lang == "ko") return std::to_wstring(m) + L"/" + std::to_wstring(d) + L" (" + wd + L")";
    if (lang == "zh") return std::to_wstring(m) + L"/" + std::to_wstring(d) + L" " + wd;
    return std::wstring(mon_en[m]) + L" " + std::to_wstring(d) + L" " + wd;
}

inline std::wstring week_n(const std::string& lang, int n) {
    if (lang == "ko") return std::to_wstring(n) + L"주차";
    if (lang == "zh") return L"第" + std::to_wstring(n) + L"周";
    return L"Week " + std::to_wstring(n);
}

inline std::wstring note_out(const std::string& lang, const std::wstring& s) {
    const auto& p = pack(lang);
    if (s == L"上午") return p.part_am;
    if (s == L"下午") return p.part_pm;
    if (s == L"晚上") return p.part_eve;
    return s;
}

} // namespace i18n
