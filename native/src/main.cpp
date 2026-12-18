// DeskCal v2.0 Native C++17 (Win32 + Direct2D + DirectWrite + Per-Pixel Layered Window)
// Full 1:1 feature, visual, and data parity with DeskCal v1.3.3.

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <objbase.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "json.hpp"
#include "i18n.hpp"
#include "model.hpp"
#include "desktop_pin.hpp"
#include "font_loader.hpp"
#include "export_ics.hpp"
#include "pku_isop.hpp"

using model::Date;
using model::u8_to_w;
using model::w_to_u8;

static const char* APP_VERSION = "2.0.0";

static D2D1_COLOR_F hex_color(const std::string& hex, float alpha = 1.0f) {
    unsigned int v = 0;
    const char* s = hex.c_str();
    if (*s == '#') ++s;
    std::sscanf(s, "%x", &v);
    return D2D1::ColorF(((v >> 16) & 0xFF) / 255.0f, ((v >> 8) & 0xFF) / 255.0f, (v & 0xFF) / 255.0f, alpha);
}

static D2D1_COLOR_F mix_color(D2D1_COLOR_F a, D2D1_COLOR_F b, float t, float alpha = 1.0f) {
    return D2D1::ColorF(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, alpha);
}

static const int SIZES[5][2] = {
    {520, 400}, {640, 490}, {780, 590}, {940, 710}, {1120, 850}
};
static const char* REPEATS[4] = { "", "weekly", "biweekly", "monthly" };

enum class HitKind {
    None, HeaderBtn, CalDay, EventCheck, EventEdit, EventDel,
    SeriesCheck, SeriesDel, ExamCheck, ExamGoto,
    Swatch, RepeatBtn, AddBtn, InputField, UpcomingHeader, UpcomingRow,
    TtCell, TtWeekChip, TtColorSwatch, TtAddBtn, TtDelBtn, TtAddAltBtn,
    ExamDateBtn, CustomDdlAdd, CustomDdlDel,
    PickerPrev, PickerNext, PickerDay, PickerClear, PickerClose,
    PkuImport, ModalOk, ModalCancel, ReviewToggle, ReviewAll, ReviewNone, ReviewApply,
    SettingBtn, SettingToggle, WeekStep, ExportIcs, BackupOut, BackupIn, OpenData, OpenRelease, QuitApp
};

enum class EditTarget {
    None, NewEvent, InlineEvent, TtTitle, TtRoom, TtWeeks, ExamTime, CustomDdlName, CustomDdlTime, ModalInput
};

struct HitZone {
    D2D1_RECT_F rc;
    HitKind kind = HitKind::None;
    int i1 = 0;
    int i2 = 0;
    std::string s1;
    std::string s2;
    Date dt;
};

struct DeskCalApp {
    HWND hwnd = nullptr;
    HWND editHwnd = nullptr;
    HFONT editFont = nullptr;
    HBRUSH editBrush = nullptr;
    WNDPROC origEditProc = nullptr;

    ID2D1Factory* d2d = nullptr;
    ID2D1DCRenderTarget* rt = nullptr;
    IDWriteFactory* dw = nullptr;
    IDWriteFontCollection* notoCol = nullptr;
    ID2D1StrokeStyle* dashedStroke = nullptr;

    IDWriteTextFormat *fTitle = nullptr, *fBtn = nullptr, *fHdr = nullptr;
    IDWriteTextFormat *fDay = nullptr, *fDayBold = nullptr, *fPanelTitle = nullptr;
    IDWriteTextFormat *fBody = nullptr, *fBodyBold = nullptr, *fPre = nullptr;
    IDWriteTextFormat *fSmall = nullptr, *fSmallBold = nullptr, *fTiny = nullptr, *fTinyLeft = nullptr;
    IDWriteTextFormat *fWrapBody = nullptr, *fWrapSmall = nullptr;

    model::Store store;
    desktop::DesktopPin pin;

    float dpi = 96.0f;
    int winW = 780, winH = 590;

    Date today = model::today_local();
    int shownY = 2026, shownM = 12;
    Date selected = today;
    Date rangeTo = {};

    std::string view = "cal";        // "cal" | "tt"
    std::string panelMode = "day";   // "day" | "upcoming" | "settings"
    std::string theme = "dark";      // "dark" | "light"
    std::string glass = "bare";      // "bare" | "tint" | "clear" | "soft" | "off"
    int sizeIdx = 2;
    bool compact = false;
    bool weekendTt = false;
    bool weekRanges = false;
    bool updateCheck = true;
    std::string updateVer;
    std::string activeColor = model::PALETTE[0];
    int repeatIdx = 0;

    // Timetable state
    int ttDay = 0, ttPeriod = 1;
    bool ttAddingAlt = false;
    std::string ttDraftTitle, ttDraftRoom, ttDraftWeeks, ttDraftWeek = "all", ttDraftColor = model::PALETTE[4];
    std::set<std::pair<int, int>> ttMulti, ttBase;
    bool ttHasAnchor = false, ttDragging = false;
    std::pair<int, int> ttAnchor = {0, 1};
    POINT ttPressPt = {};
    D2D1_RECT_F ttGridRc = {};
    float ttGut = 0, ttHdrH = 0, ttCw = 0, ttCh = 0;
    struct TtStack { int di, p, span; D2D1_RECT_F front, full; };
    std::vector<TtStack> ttStacks;

    // Scrollable right panel
    D2D1_RECT_F panelCardRc = {};
    float panelScroll = 0.0f;
    float panelContentH = 0.0f;

    // Active inline IME editor state
    EditTarget editTarget = EditTarget::None;
    D2D1_RECT_F editRc = {};
    int editIdx = 0;
    std::string editS1, editS2;
    Date editDt;
    std::wstring inputDraft; // for NewEvent box
    DWORD savedFlashTick = 0;

    // Date Picker Popup Overlay (drawn in Direct2D on top of everything!)
    bool pickerOpen = false;
    int pickerY = 2026, pickerM = 12;
    std::string pickerCourse, pickerKind;
    D2D1_RECT_F pickerRc = {};

    // PKU ISOP Modal Overlay State (Notice / Prompt / Diff Review)
    enum class ModalKind { None, Busy, Notice, PromptUser, PromptCode, Review };
    ModalKind modalKind = ModalKind::None;
    int modalTone = 0; // 0=info, 1=ok, 2=error
    std::wstring modalTitle, modalBody, modalDraft;
    std::string pkuPendingUser;
    std::vector<pku::PkuChange> pkuChanges;
    int pkuReceived = 0, pkuSkipped = 0;
    float reviewScroll = 0.0f;
    std::mutex pkuMtx;
    struct PkuAsyncResult {
        int action = 0; // 1=fetch_ok, 2=need_auth, 3=code_sent, 4=error
        json::Value resp;
        std::wstring msg;
    } pkuRes;

    // Hover & drag state
    std::vector<HitZone> hits;
    D2D1_RECT_F activeClip = {};
    bool hasClip = false;
    int hoverIdx = -1;
    bool trackingMouse = false;
    bool dragging = false;
    POINT dragStartScreen = {};
    POINT dragStartWin = {};

    // Touchpad / MouseWheel 1-swipe = 1-month gesture recognizer (ported 1:1 from deskcal.py)
    struct WheelGesture {
        static constexpr double BUCKET = 0.06;
        static constexpr double PAUSE  = 0.15;
        static constexpr double STALL  = 0.05;
        double last = 0.0, stall = 0.0, peak = 0.0, low = -1.0, b_start = 0.0;
        int way = 0, acc = 0, b_sum = 0;
        bool lock = false, b_bad = false;

        void reset(double now, int w) {
            way = w; acc = 0; lock = false;
            peak = 0.0; low = -1.0;
            b_start = now; b_sum = 0; b_bad = false;
        }
        int feed(double now, int delta) {
            if (delta == 0) return 0;
            double gap = now - last;
            last = now;
            int w = (delta > 0) ? 1 : -1;
            double st = stall; stall = 0.0;
            bool blocked = (st > 0.0);
            bool newGesture = false;
            if (gap < 0.0 || gap > PAUSE + st) {
                newGesture = true;
            } else if (w != way) {
                newGesture = true;
            } else {
                if (blocked || gap > STALL) b_bad = true;
                b_sum += std::abs(delta);
                double dur = now - b_start;
                if (dur >= BUCKET) {
                    double rate = (double)b_sum / dur;
                    if (lock && !b_bad) {
                        if (low < 0.0) {
                            if (rate > peak) peak = rate;
                            else if (rate < 0.5 * peak) low = rate;
                        } else if (rate > 2.2 * low && rate > std::max(0.15 * peak, 12000.0)) {
                            newGesture = true;
                        } else {
                            low = std::min(low, rate);
                        }
                    }
                    b_start = now; b_sum = 0; b_bad = false;
                }
            }
            if (newGesture) reset(now, w);
            if (lock) return 0;
            acc += delta;
            if (std::abs(acc) >= 120) {
                acc = 0; lock = true;
                stall = 0.05;
                return w;
            }
            return 0;
        }
    } wheelGesture;

    float u() const { return compact ? (dpi / 96.0f) : ((float)winW / 780.0f); }
    float px(float v) const { return std::max(1.0f, std::round(v * u())); }
    float fpx(float v) const { return std::max(9.0f, std::round(v * u())); }
    float dpx(float v) const { return v * (dpi / 96.0f); }
    bool dark() const { return theme == "dark"; }

    void load_tt_draft() {
        ttAddingAlt = false;
        auto items = model::cell_items(store.tt, std::to_string(ttDay) + "-" + std::to_string(ttPeriod));
        if (!items.empty()) {
            ttDraftTitle = items[0].get("title").as_str();
            ttDraftRoom  = items[0].get("room").as_str();
            ttDraftWeeks = items[0].get("weeks").as_str();
            ttDraftWeek  = items[0].get("week").as_str("all");
            ttDraftColor = items[0].get("color").as_str(model::PALETTE[4]);
        } else {
            ttDraftTitle.clear(); ttDraftRoom.clear(); ttDraftWeeks.clear();
            ttDraftWeek = "all";
        }
    }

    std::vector<std::string> current_tt_keys() const {
        if (!ttMulti.empty()) {
            std::vector<std::string> ks;
            for (const auto& p : ttMulti) ks.push_back(std::to_string(p.first) + "-" + std::to_string(p.second));
            return ks;
        }
        return store.block_keys_for(ttDay, ttPeriod);
    }

    void load_from_store() {
        store.load_all();
        auto& c = store.conf;
        theme = (c.get("theme").as_str("dark") == "light") ? "light" : "dark";
        std::string gl = c.get("glass").as_str("bare");
        glass = (gl == "bare" || gl == "tint" || gl == "clear" || gl == "soft" || gl == "off") ? gl : "bare";
        sizeIdx = std::max(0, std::min(4, c.get("size").as_int(2)));
        compact = c.get("compact").as_bool(false);
        view = compact ? "cal" : (c.get("view").as_str("cal") == "tt" ? "tt" : "cal");
        weekendTt = c.get("weekend_tt").as_bool(false);
        weekRanges = c.get("week_ranges").as_bool(false);
        updateCheck = c.get("update_check").as_bool(true);
        activeColor = c.get("color").as_str(model::PALETTE[0]);
        shownY = today.y; shownM = today.m; selected = today;
        load_tt_draft();
    }

    void save_conf() {
        store.conf["theme"] = theme;
        store.conf["glass"] = glass;
        store.conf["size"] = sizeIdx;
        store.conf["compact"] = compact;
        store.conf["view"] = view;
        store.conf["weekend_tt"] = weekendTt;
        store.conf["week_ranges"] = weekRanges;
        store.conf["update_check"] = updateCheck;
        store.conf["color"] = activeColor;
        if (hwnd) {
            RECT rc; GetWindowRect(hwnd, &rc);
            store.conf["x"] = (int)rc.left;
            store.conf["y"] = (int)rc.top;
        }
        store.save_conf();
    }

    void release_fonts() {
        auto rel = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
        rel(fTitle); rel(fBtn); rel(fHdr); rel(fDay); rel(fDayBold);
        rel(fPanelTitle); rel(fBody); rel(fBodyBold); rel(fPre);
        rel(fSmall); rel(fSmallBold); rel(fTiny); rel(fTinyLeft);
        rel(fWrapBody); rel(fWrapSmall);
    }

    IDWriteTextFormat* make_font(float sz, DWRITE_FONT_WEIGHT w,
                                 DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING,
                                 bool wrap = false, bool useEllipsis = true) {
        IDWriteTextFormat* f = nullptr;
        if (notoCol) {
            dw->CreateTextFormat(L"Noto Sans CJK SC", notoCol, w, DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, fpx(sz), L"", &f);
        }
        if (!f) {
            const wchar_t* fam = (store.lang() == "ko") ? L"Malgun Gothic" : L"Microsoft YaHei UI";
            dw->CreateTextFormat(fam, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, fpx(sz), L"", &f);
        }
        if (f) {
            f->SetTextAlignment(align);
            if (wrap) {
                f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                f->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                f->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_PROPORTIONAL, 1.42f, 0.80f);
            } else {
                f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                DWRITE_TRIMMING trim = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                if (useEllipsis) {
                    IDWriteInlineObject* ell = nullptr;
                    if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(f, &ell)) && ell) {
                        f->SetTrimming(&trim, ell);
                        ell->Release();
                    }
                } else {
                    f->SetTrimming(&trim, nullptr);
                }
                f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            }
        }
        return f;
    }

    float measure_wrapped_h(const std::wstring& txt, IDWriteTextFormat* fmt, float maxW) const {
        if (txt.empty() || !dw || !fmt || maxW <= 4.0f) return 0.0f;
        IDWriteTextLayout* lay = nullptr;
        if (FAILED(dw->CreateTextLayout(txt.c_str(), (UINT32)txt.size(), fmt, maxW, 2000.0f, &lay)) || !lay)
            return px(24.0f);
        DWRITE_TEXT_METRICS m = {};
        lay->GetMetrics(&m);
        lay->Release();
        return std::ceil(m.height) + px(2.0f);
    }

    float measure_text_w(const std::wstring& txt, IDWriteTextFormat* fmt) const {
        if (txt.empty() || !dw || !fmt) return 0.0f;
        IDWriteTextLayout* lay = nullptr;
        if (FAILED(dw->CreateTextLayout(txt.c_str(), (UINT32)txt.size(), fmt, 2000.0f, 100.0f, &lay)) || !lay)
            return px(10.0f * (float)txt.size());
        DWRITE_TEXT_METRICS m = {};
        lay->GetMetrics(&m);
        lay->Release();
        return std::ceil(m.width);
    }

    void init_fonts() {
        release_fonts();
        fTitle      = make_font(compact ? 17.0f : 21.0f, DWRITE_FONT_WEIGHT_BOLD);
        fBtn        = make_font(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        fHdr        = make_font(11.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
        fDay        = make_font(15.0f, DWRITE_FONT_WEIGHT_NORMAL);
        fDayBold    = make_font(15.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        fPanelTitle = make_font(16.0f, DWRITE_FONT_WEIGHT_BOLD);
        fBody       = make_font(12.5f, DWRITE_FONT_WEIGHT_NORMAL);
        fBodyBold   = make_font(12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fPre        = make_font(9.8f,  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, false, false);
        fSmall      = make_font(11.0f, DWRITE_FONT_WEIGHT_NORMAL);
        fSmallBold  = make_font(10.2f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        fTiny       = make_font(9.5f,  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
        fTinyLeft   = make_font(9.8f,  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
        fWrapBody   = make_font(12.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, true);
        fWrapSmall  = make_font(11.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, true);
    }

    void compute_window_size() {
        if (compact) { winW = (int)dpx(330); winH = (int)dpx(490); }
        else { winW = (int)dpx((float)SIZES[sizeIdx][0]); winH = (int)dpx((float)SIZES[sizeIdx][1]); }
    }

    static bool is_newer_ver(const std::string& remote, const std::string& local) {
        int r1=0,r2=0,r3=0, l1=0,l2=0,l3=0;
        std::sscanf(remote.c_str(), "%d.%d.%d", &r1, &r2, &r3);
        std::sscanf(local.c_str(), "%d.%d.%d", &l1, &l2, &l3);
        if (r1 != l1) return r1 > l1;
        if (r2 != l2) return r2 > l2;
        return r3 > l3;
    }

    bool init(HINSTANCE hInst) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        load_from_store();

        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d);
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&dw));
        notoCol = fontloader::load_noto_collection(dw);

        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f, D2D1_RENDER_TARGET_USAGE_NONE, D2D1_FEATURE_LEVEL_DEFAULT
        );
        if (d2d) {
            d2d->CreateDCRenderTarget(&props, &rt);
            float dashes[] = { 3.0f, 3.0f };
            d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                D2D1_LINE_JOIN_MITER, 10.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f),
                dashes, 2, &dashedStroke);
        }

        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = wnd_proc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
        wc.hIconSm = wc.hIcon;
        wc.lpszClassName = L"DeskCalNativeV2";
        RegisterClassExW(&wc);

        HDC scr = GetDC(nullptr);
        dpi = (float)GetDeviceCaps(scr, LOGPIXELSX);
        ReleaseDC(nullptr, scr);

        compute_window_size();
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        int x = store.conf.has("x") ? store.conf.get("x").as_int((sw - winW) / 2) : (sw - winW) / 2;
        int y = store.conf.has("y") ? store.conf.get("y").as_int((sh - winH) / 2) : (sh - winH) / 2;
        x = std::max(0, std::min(x, std::max(0, sw - winW)));
        y = std::max(0, std::min(y, std::max(0, sh - winH)));

        hwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TOOLWINDOW,
            wc.lpszClassName, L"DeskCal",
            WS_POPUP | WS_VISIBLE,
            x, y, winW, winH, nullptr, nullptr, hInst, this
        );
        if (!hwnd || !rt || !dw) return false;

        pin.hwnd = hwnd;
        pin.summon_tick = GetTickCount();
        pin.fg_start = GetForegroundWindow();

        init_fonts();
        render();
        SetTimer(hwnd, 1, 60, nullptr);
        SetTimer(hwnd, 2, 30000, nullptr);

        if (updateCheck) {
            HWND h = hwnd;
            std::thread([this, h]() {
                std::string latest = features::fetch_latest_github_version();
                if (!latest.empty() && is_newer_ver(latest, APP_VERSION)) {
                    updateVer = latest;
                    PostMessageW(h, WM_APP + 2, 0, 0);
                }
            }).detach();
        }
        return true;
    }

    // ---------- Universal Native IME Edit Overlay ----------
    static LRESULT CALLBACK edit_sub_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        DeskCalApp* app = reinterpret_cast<DeskCalApp*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (!app) return DefWindowProcW(h, msg, wp, lp);
        if (msg == WM_KEYDOWN) {
            if (wp == VK_RETURN) { app->commit_edit(true); return 0; }
            if (wp == VK_ESCAPE) { app->close_edit(false); return 0; }
        } else if (msg == WM_KILLFOCUS) {
            app->commit_edit(false);
            return 0;
        }
        return CallWindowProcW(app->origEditProc, h, msg, wp, lp);
    }

    void begin_edit(EditTarget target, D2D1_RECT_F rc, const std::wstring& initial,
                    int idx = 0, std::string s1 = "", std::string s2 = "", Date dt = {}) {
        close_edit(false);
        editTarget = target;
        editRc = rc;
        editIdx = idx;
        editS1 = std::move(s1);
        editS2 = std::move(s2);
        editDt = dt;
        // Post to open cleanly after WM_LBUTTONDOWN finishes
        std::wstring* copy = new std::wstring(initial);
        PostMessageW(hwnd, WM_APP + 1, 0, reinterpret_cast<LPARAM>(copy));
    }

    void open_edit_now(const std::wstring& initial) {
        if (editTarget == EditTarget::None || editRc.right <= editRc.left) return;
        RECT wr; GetWindowRect(hwnd, &wr);
        int ex = wr.left + (int)editRc.left + (int)px(5);
        int ey = wr.top  + (int)editRc.top  + (int)px(4);
        int ew = std::max(36, (int)(editRc.right - editRc.left) - (int)px(10));
        int eh = std::max(18, (int)(editRc.bottom - editRc.top) - (int)px(8));

        editHwnd = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
            L"EDIT", initial.c_str(),
            WS_POPUP | WS_VISIBLE | ES_AUTOHSCROLL,
            ex, ey, ew, eh, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr
        );
        if (!editHwnd) { editTarget = EditTarget::None; return; }
        if (editFont) DeleteObject(editFont);
        const wchar_t* fam = (store.lang() == "ko") ? L"Malgun Gothic" : L"Microsoft YaHei UI";
        editFont = CreateFontW(-(int)fpx(12.0f), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, fam);
        SendMessageW(editHwnd, WM_SETFONT, (WPARAM)editFont, TRUE);
        SetWindowLongPtrW(editHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        origEditProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(editHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(edit_sub_proc)));
        SetForegroundWindow(editHwnd);
        SetFocus(editHwnd);
        SendMessageW(editHwnd, EM_SETSEL, (WPARAM)initial.size(), (LPARAM)initial.size());
        render();
    }

    void close_edit(bool keep_draft) {
        if (editHwnd) {
            if (keep_draft) {
                int len = GetWindowTextLengthW(editHwnd);
                std::wstring buf(len, L'\0');
                if (len > 0) GetWindowTextW(editHwnd, &buf[0], len + 1);
                if (editTarget == EditTarget::NewEvent) inputDraft = buf;
                else if (editTarget == EditTarget::ModalInput) modalDraft = buf;
                else if (editTarget == EditTarget::TtTitle) ttDraftTitle = model::trim(w_to_u8(buf));
                else if (editTarget == EditTarget::TtRoom)  ttDraftRoom  = model::trim(w_to_u8(buf));
                else if (editTarget == EditTarget::TtWeeks) ttDraftWeeks = model::trim(w_to_u8(buf));
            }
            HWND h = editHwnd;
            editHwnd = nullptr;
            editTarget = EditTarget::None;
            DestroyWindow(h);
            render();
        } else {
            editTarget = EditTarget::None;
        }
    }

    void commit_edit(bool via_enter) {
        if (!editHwnd) return;
        int len = GetWindowTextLengthW(editHwnd);
        std::wstring text(len, L'\0');
        if (len > 0) GetWindowTextW(editHwnd, &text[0], len + 1);
        std::string u8 = model::trim(w_to_u8(text));
        EditTarget tgt = editTarget;
        int idx = editIdx;
        std::string s1 = editS1, s2 = editS2;
        Date dt = editDt;

        HWND h = editHwnd;
        editHwnd = nullptr;
        editTarget = EditTarget::None;
        DestroyWindow(h);

        if (tgt == EditTarget::NewEvent) {
            if (via_enter && !u8.empty()) {
                inputDraft.clear();
                add_new_event_or_series(u8);
            } else {
                inputDraft = text;
            }
        } else if (tgt == EditTarget::InlineEvent) {
            if (!u8.empty()) store.edit_event(dt, (size_t)idx, u8);
        } else if (tgt == EditTarget::TtTitle) {
            ttDraftTitle = u8;
            if (!ttDraftTitle.empty() && (!ttAddingAlt && ttMulti.empty())) {
                store.save_class(current_tt_keys(), ttDraftTitle, ttDraftRoom, ttDraftWeek, ttDraftWeeks, ttDraftColor, false);
                savedFlashTick = GetTickCount();
            } else if (via_enter && !ttDraftTitle.empty()) {
                commit_tt_new();
            }
        } else if (tgt == EditTarget::TtRoom) {
            ttDraftRoom = u8;
            if (!ttDraftTitle.empty() && !ttAddingAlt && ttMulti.empty()) {
                store.save_class(current_tt_keys(), ttDraftTitle, ttDraftRoom, ttDraftWeek, ttDraftWeeks, ttDraftColor, false);
                savedFlashTick = GetTickCount();
            }
        } else if (tgt == EditTarget::TtWeeks) {
            ttDraftWeeks = u8;
            if (!ttDraftTitle.empty() && !ttAddingAlt && ttMulti.empty()) {
                store.save_class(current_tt_keys(), ttDraftTitle, ttDraftRoom, ttDraftWeek, ttDraftWeeks, ttDraftColor, false);
                savedFlashTick = GetTickCount();
            }
        } else if (tgt == EditTarget::ExamTime) {
            store.set_exam_time(s1, s2, u8);
            savedFlashTick = GetTickCount();
        } else if (tgt == EditTarget::CustomDdlName) {
            store.set_custom_ddl_name(s1, s2, u8);
            savedFlashTick = GetTickCount();
        } else if (tgt == EditTarget::CustomDdlTime) {
            store.set_exam_time(s1, "c:" + s2, u8);
            savedFlashTick = GetTickCount();
        } else if (tgt == EditTarget::ModalInput) {
            modalDraft = text;
            if (via_enter) submit_pku_prompt();
        }
        render();
    }

    // ---------- PKU ISOP Async Import Flow ----------
    void show_notice(const std::wstring& title, const std::wstring& body, int tone = 0) {
        modalKind = ModalKind::Notice;
        modalTone = tone;
        modalTitle = title;
        modalBody = body;
        render();
    }

    void open_pku_prompt(ModalKind kind, const std::wstring& title, const std::wstring& body, const std::wstring& initial) {
        modalKind = kind;
        modalTone = 0;
        modalTitle = title;
        modalBody = body;
        modalDraft = initial;
        render();
    }

    void start_pku_import() {
        const std::string lang = store.lang();
        auto conf = pku::load_isop_conf(store.data_dir);
        pkuPendingUser = conf.user;
        if (conf.authCode.empty()) {
            open_pku_prompt(
                ModalKind::PromptUser,
                lang == "ko" ? L"학교 课表 가져오기" : lang == "zh" ? L"导入学校课表" : L"Import PKU Timetable",
                lang == "ko" ? L"학번을 입력하세요. 북대 메일로 인증번호를 보내드려요."
              : lang == "zh" ? L"请输入学号，验证码将发送到你的北大邮箱。"
                             : L"Enter your PKU student ID. A code will be sent to your PKU email.",
                u8_to_w(conf.user));
            return;
        }
        modalKind = ModalKind::Busy;
        modalTitle = lang == "ko" ? L"학교 课表 가져오기" : lang == "zh" ? L"导入学校课表" : L"Import PKU Timetable";
        modalBody  = lang == "ko" ? L"북대 서버에서 课表를 가져오는 중..." : lang == "zh" ? L"正在从北大服务器获取课表..." : L"Fetching timetable from PKU ISOP...";
        render();

        HWND h = hwnd;
        std::string authCode = conf.authCode;
        std::thread([this, h, authCode, lang]() {
            json::Value resp;
            std::string err;
            bool ok = pku::fetch_timetable(authCode, resp, err);
            {
                std::lock_guard<std::mutex> lk(pkuMtx);
                if (ok && pku::isop_ok(resp)) {
                    pkuRes = { 1, std::move(resp), L"" };
                } else if (ok) {
                    // authCode expired -> ask to re-authorize
                    pkuRes = { 2, json::Value(), u8_to_w(resp.get("msg").as_str()) };
                } else {
                    std::wstring netMsg = (lang == "ko") ? L"북대 서버에 연결하지 못했어요. 교외라면 VPN을 켜고 다시 시도해 주세요.\n("
                                        : (lang == "zh") ? L"无法连接北大服务器。如在校外，请连接 VPN 后重试。\n("
                                        : L"Couldn't reach PKU server. Turn on VPN if off campus.\n(";
                    pkuRes = { 4, json::Value(), netMsg + u8_to_w(err) + L")" };
                }
            }
            PostMessageW(h, WM_APP + 3, 0, 0);
        }).detach();
    }

    void submit_pku_prompt() {
        const std::string lang = store.lang();
        std::string val = model::trim(w_to_u8(modalDraft));
        if (val.empty()) return;

        if (modalKind == ModalKind::PromptUser) {
            std::wstring gate = pku::check_mail_gate(store.data_dir, val, today, lang);
            if (!gate.empty()) { show_notice(modalTitle, gate); return; }
            pkuPendingUser = val;
            modalKind = ModalKind::Busy;
            modalBody = lang == "ko" ? L"북대 메일로 인증번호를 보내는 중..." : lang == "zh" ? L"正在发送验证码到北大邮箱..." : L"Sending verification code...";
            render();

            HWND h = hwnd;
            std::wstring dataDir = store.data_dir;
            Date tdy = today;
            std::thread([this, h, val, dataDir, tdy]() {
                std::string err;
                bool ok = pku::send_validcode(val, err);
                if (ok) pku::record_mail_sent(dataDir, val, tdy);
                {
                    std::lock_guard<std::mutex> lk(pkuMtx);
                    pkuRes = ok ? PkuAsyncResult{ 3, json::Value(), L"" }
                                : PkuAsyncResult{ 4, json::Value(), u8_to_w(err) };
                }
                PostMessageW(h, WM_APP + 3, 0, 0);
            }).detach();
        } else if (modalKind == ModalKind::PromptCode) {
            modalKind = ModalKind::Busy;
            modalBody = lang == "ko" ? L"인증 확인 및 课表를 가져오는 중..." : lang == "zh" ? L"正在验证并获取课表..." : L"Verifying code & fetching timetable...";
            render();

            HWND h = hwnd;
            std::string user = pkuPendingUser;
            std::wstring dataDir = store.data_dir;
            Date tdy = today;
            std::thread([this, h, user, val, dataDir, tdy]() {
                std::string authCode, err;
                bool ok = pku::exchange_authcode(user, val, authCode, err);
                json::Value resp;
                if (ok) {
                    pku::save_isop_conf(dataDir, { user, authCode, model::to_iso(tdy) });
                    ok = pku::fetch_timetable(authCode, resp, err) && pku::isop_ok(resp);
                    if (!ok && err.empty()) err = resp.get("msg").as_str("Failed to fetch timetable");
                }
                {
                    std::lock_guard<std::mutex> lk(pkuMtx);
                    pkuRes = ok ? PkuAsyncResult{ 1, std::move(resp), L"" }
                                : PkuAsyncResult{ 4, json::Value(), u8_to_w(err) };
                }
                PostMessageW(h, WM_APP + 3, 0, 0);
            }).detach();
        }
    }

    void on_pku_async_done() {
        PkuAsyncResult res;
        {
            std::lock_guard<std::mutex> lk(pkuMtx);
            res = std::move(pkuRes);
            pkuRes = {};
        }
        const std::string lang = store.lang();
        std::wstring hdr = lang == "ko" ? L"학교 课表 가져오기" : lang == "zh" ? L"导入学校课表" : L"Import PKU Timetable";
        if (res.action == 1) {
            bool hasWknd = false;
            pkuChanges = pku::compute_pku_changes(store, res.resp, pkuReceived, pkuSkipped, hasWknd);
            if (hasWknd && !weekendTt) {
                weekendTt = true;
                save_conf();
            }
            if (pkuChanges.empty()) {
                std::wstring msg = (lang == "ko") ? (L"학교 课表와 같아요. 바꿀 곳이 없어요.\n학교에서 받은 과목: " + std::to_wstring(pkuReceived) + L"개")
                                 : (lang == "zh") ? (L"当前课表与学校课表一致，无需更新。\n从学校获取到 " + std::to_wstring(pkuReceived) + L" 门课")
                                 : (L"Your timetable is already up to date.\nCourses received from school: " + std::to_wstring(pkuReceived));
                show_notice(hdr, msg, 1);
            } else {
                if (view != "tt" && !compact) { view = "tt"; panelMode = "day"; load_tt_draft(); save_conf(); }
                reviewScroll = 0.0f;
                modalKind = ModalKind::Review;
                modalTone = 0;
                modalTitle = (lang == "ko") ? (L"학교 课表와 다른 곳이 " + std::to_wstring(pkuChanges.size()) + L"개 있어요")
                           : (lang == "zh") ? (L"与学校课表相比，有 " + std::to_wstring(pkuChanges.size()) + L" 处变化")
                           : (std::to_wstring(pkuChanges.size()) + L" changes from school timetable");
                render();
            }
        } else if (res.action == 2) {
            open_pku_prompt(
                ModalKind::PromptUser, hdr,
                lang == "ko" ? L"권한이 만료되어 재인증이 필요해요.\n학번을 입력하면 북대 메일로 인증번호를 보내드려요."
              : lang == "zh" ? L"授权已过期，请重新输入学号，\n验证码将发送到你的北大邮箱。"
                             : L"Authorization expired. Enter your student ID to receive a new verification code.",
                u8_to_w(pkuPendingUser));
        } else if (res.action == 3) {
            open_pku_prompt(
                ModalKind::PromptCode, hdr,
                lang == "ko" ? L"북대 메일로 인증번호를 보냈어요.\n5분 안에 입력해 주세요."
              : lang == "zh" ? L"验证码已发送到你的北大邮箱，\n请在 5 分钟内输入。"
                             : L"We sent a verification code to your PKU email.\nEnter it within 5 minutes.",
                L"");
        } else if (res.action == 4) {
            show_notice(hdr, res.msg.empty() ? L"Failed" : res.msg, 2);
        }
    }

    void add_new_event_or_series(const std::string& u8) {
        if (u8.empty()) return;
        if (rangeTo.valid() && rangeTo != selected) {
            Date a = std::min(selected, rangeTo), b = std::max(selected, rangeTo);
            store.add_series(a, b, "", u8, activeColor);
            rangeTo = {};
        } else if (repeatIdx > 0) {
            store.add_series(selected, {}, REPEATS[repeatIdx], u8, activeColor);
            repeatIdx = 0;
        } else {
            store.add_event(selected, u8, activeColor);
        }
    }

    void commit_tt_new() {
        if (model::trim(ttDraftTitle).empty()) return;
        store.save_class(current_tt_keys(), ttDraftTitle, ttDraftRoom, ttDraftWeek, ttDraftWeeks, ttDraftColor, ttAddingAlt);
        ttAddingAlt = false;
        if (!ttMulti.empty()) {
            ttDay = ttMulti.begin()->first;
            ttPeriod = ttMulti.begin()->second;
            ttMulti.clear();
        }
        savedFlashTick = GetTickCount();
        load_tt_draft();
    }

    // ---------- Direct2D Primitives ----------
    void fill_rect(D2D1_RECT_F rc, D2D1_COLOR_F col) {
        ID2D1SolidColorBrush* br = nullptr;
        rt->CreateSolidColorBrush(col, &br);
        rt->FillRectangle(rc, br);
        br->Release();
    }
    void stroke_rect(D2D1_RECT_F rc, D2D1_COLOR_F col, float w = 1.0f, bool dashed = false) {
        ID2D1SolidColorBrush* br = nullptr;
        rt->CreateSolidColorBrush(col, &br);
        rt->DrawRectangle(rc, br, w, dashed ? dashedStroke : nullptr);
        br->Release();
    }
    void fill_round(D2D1_RECT_F rc, float r, D2D1_COLOR_F col) {
        if (r <= 0.5f) { fill_rect(rc, col); return; }
        ID2D1SolidColorBrush* br = nullptr;
        rt->CreateSolidColorBrush(col, &br);
        rt->FillRoundedRectangle(D2D1::RoundedRect(rc, r, r), br);
        br->Release();
    }
    void stroke_round(D2D1_RECT_F rc, float r, D2D1_COLOR_F col, float w = 1.0f, bool dashed = false) {
        if (r <= 0.5f) { stroke_rect(rc, col, w, dashed); return; }
        ID2D1SolidColorBrush* br = nullptr;
        rt->CreateSolidColorBrush(col, &br);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(rc, r, r), br, w, dashed ? dashedStroke : nullptr);
        br->Release();
    }
    void draw_line(float x0, float y0, float x1, float y1, D2D1_COLOR_F col, float w = 1.0f, bool dashed = false) {
        ID2D1SolidColorBrush* br = nullptr;
        rt->CreateSolidColorBrush(col, &br);
        rt->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), br, w, dashed ? dashedStroke : nullptr);
        br->Release();
    }
    void draw_text(const std::wstring& txt, IDWriteTextFormat* fmt, D2D1_RECT_F rc,
                   D2D1_COLOR_F fg, bool shadow = false, bool strike = false) {
        if (txt.empty()) return;
        if (shadow) {
            ID2D1SolidColorBrush* sb = nullptr;
            D2D1_COLOR_F sc = dark() ? D2D1::ColorF(0, 0, 0, 0.72f) : D2D1::ColorF(1, 1, 1, 0.78f);
            rt->CreateSolidColorBrush(sc, &sb);
            rt->DrawText(txt.c_str(), (UINT32)txt.size(), fmt, {rc.left + 1, rc.top + 1, rc.right + 1, rc.bottom + 1}, sb);
            sb->Release();
        }
        ID2D1SolidColorBrush* br = nullptr;
        rt->CreateSolidColorBrush(fg, &br);
        rt->DrawText(txt.c_str(), (UINT32)txt.size(), fmt, rc, br);
        if (strike) {
            float midY = (rc.top + rc.bottom) * 0.5f;
            float tw = measure_text_w(txt, fmt);
            rt->DrawLine(D2D1::Point2F(rc.left, midY), D2D1::Point2F(std::min(rc.right, rc.left + tw), midY), br, 1.0f);
        }
        br->Release();
    }
    void draw_gear(float cx, float cy, float r, D2D1_COLOR_F col) {
        ID2D1SolidColorBrush* br = nullptr;
        rt->CreateSolidColorBrush(col, &br);
        for (int i = 0; i < 8; ++i) {
            float ang = i * 3.14159265f / 4.0f;
            rt->DrawLine(D2D1::Point2F(cx + std::cos(ang) * r * 0.62f, cy + std::sin(ang) * r * 0.62f),
                         D2D1::Point2F(cx + std::cos(ang) * r, cy + std::sin(ang) * r), br, r * 0.28f);
        }
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r * 0.58f, r * 0.58f), br, r * 0.24f);
        br->Release();
    }
    void draw_checkbox(float cx, float cy, float r, D2D1_COLOR_F col, bool done, bool square, bool hovered = false) {
        if (hovered && !done) {
            ID2D1SolidColorBrush* hb = nullptr;
            D2D1_COLOR_F hcol = col;
            hcol.a = 0.26f;
            rt->CreateSolidColorBrush(hcol, &hb);
            if (square) rt->FillRectangle({ cx - r, cy - r, cx + r, cy + r }, hb);
            else rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), hb);
            hb->Release();
        }
        ID2D1SolidColorBrush* br = nullptr;
        rt->CreateSolidColorBrush(col, &br);
        float sw = hovered ? 2.0f : 1.6f;
        if (square) {
            D2D1_RECT_F rc = { cx - r, cy - r, cx + r, cy + r };
            if (done) rt->FillRectangle(rc, br);
            else rt->DrawRectangle(rc, br, sw);
            if (hovered && done) rt->DrawRectangle({ cx - r - 2.0f, cy - r - 2.0f, cx + r + 2.0f, cy + r + 2.0f }, br, 1.0f);
        } else {
            D2D1_ELLIPSE el = D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r);
            if (done) rt->FillEllipse(el, br);
            else rt->DrawEllipse(el, br, sw);
            if (hovered && done) rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r + 2.0f, r + 2.0f), br, 1.0f);
        }
        br->Release();
        if (done || hovered) {
            ID2D1SolidColorBrush* ck = nullptr;
            D2D1_COLOR_F ckCol = done
                ? (dark() ? D2D1::ColorF(0.08f, 0.09f, 0.12f, 1.0f) : D2D1::ColorF(1, 1, 1, 1))
                : D2D1::ColorF(col.r, col.g, col.b, 0.78f);
            rt->CreateSolidColorBrush(ckCol, &ck);
            rt->DrawLine(D2D1::Point2F(cx - r * 0.45f, cy), D2D1::Point2F(cx - r * 0.1f, cy + r * 0.38f), ck, 1.6f);
            rt->DrawLine(D2D1::Point2F(cx - r * 0.1f, cy + r * 0.38f), D2D1::Point2F(cx + r * 0.5f, cy - r * 0.35f), ck, 1.6f);
            ck->Release();
        }
    }

    struct Colors {
        D2D1_COLOR_F bg, card, sunk, fg, mut, dim, sun, sat, acc, accInk, ok, grid, bd;
        D2D1_COLOR_F priBg, priHov, priInk;
        D2D1_COLOR_F rim, track, segActive, sunWash, satWash, otherWash, hairline;
        bool shadow;
    };

    Colors colors() const {
        // Exact DeskCal v1.3.3 calm muted palette (BASE #14161c / FG #eceef4 / SEL_BG mix(BASE, ACCENT, 0.32))
        float bgA = 0.04f, cardA = 0.22f, lineA = 0.13f;
        if (glass == "tint") {
            bgA = 0.24f; cardA = 0.38f; lineA = 0.12f;
        } else if (glass == "clear") {
            bgA = 0.58f; cardA = 0.74f; lineA = 0.095f;
        } else if (glass == "soft") {
            bgA = 0.80f; cardA = 0.90f; lineA = 0.085f;
        } else if (glass == "off") {
            bgA = 0.98f; cardA = 1.00f; lineA = 0.08f;
        }

        Colors c;
        c.shadow = (glass == "bare" || glass == "tint");
        if (dark()) {
            c.bg          = hex_color("#14161c", bgA);
            c.card        = hex_color("#1c1f27", cardA);
            c.sunk        = D2D1::ColorF(1, 1, 1, c.shadow ? 0.11f : 0.075f);
            c.fg          = hex_color("#eceef4", 0.94f);
            c.mut         = hex_color("#a3a8b8", 0.90f);
            c.dim         = hex_color("#727788", 0.72f);
            c.sun         = hex_color("#f0a3a3"); c.sat = hex_color("#9cc2f2");
            c.acc         = hex_color("#8fb3ff"); c.accInk = hex_color("#0f1420");
            c.ok          = hex_color("#8fd6a3");
            // DeskCal signature calm muted primary button (SEL_BG = mix(#14161c, #8fb3ff, 0.32))
            c.priBg       = hex_color("#3b4865", 0.94f);
            c.priHov      = hex_color("#48577a", 0.98f);
            c.priInk      = hex_color("#eceef4", 1.0f);
            c.grid        = D2D1::ColorF(1, 1, 1, lineA);
            c.bd          = D2D1::ColorF(1, 1, 1, glass == "bare" ? 0.20f : 0.14f);
            c.rim         = D2D1::ColorF(1, 1, 1, glass == "bare" ? 0.16f : 0.11f);
            c.track       = D2D1::ColorF(1, 1, 1, c.shadow ? 0.10f : 0.065f);
            c.segActive   = hex_color("#3b4865", 0.88f);
            c.sunWash     = hex_color("#f0a3a3", glass == "bare" ? 0.055f : 0.04f);
            c.satWash     = hex_color("#9cc2f2", glass == "bare" ? 0.055f : 0.04f);
            c.otherWash   = D2D1::ColorF(0, 0, 0, glass == "bare" ? 0.13f : 0.15f);
            c.hairline    = D2D1::ColorF(1, 1, 1, lineA);
        } else {
            c.bg          = hex_color("#f3f4f7", bgA);
            c.card        = hex_color("#fafbfc", cardA);
            c.sunk        = D2D1::ColorF(0, 0, 0, c.shadow ? 0.085f : 0.055f);
            c.fg          = hex_color("#1d2027", 0.96f);
            c.mut         = hex_color("#565c6b", 0.90f);
            c.dim         = hex_color("#848a98", 0.72f);
            c.sun         = hex_color("#c95454"); c.sat = hex_color("#3567c4");
            c.acc         = hex_color("#3f6fd1"); c.accInk = hex_color("#ffffff");
            c.ok          = hex_color("#2d8a4e");
            c.priBg       = hex_color("#dce6fa", 0.96f);
            c.priHov      = hex_color("#ccdcf8", 1.0f);
            c.priInk      = hex_color("#2750a8", 1.0f);
            c.grid        = D2D1::ColorF(0, 0, 0, lineA);
            c.bd          = D2D1::ColorF(0, 0, 0, glass == "bare" ? 0.16f : 0.11f);
            c.rim         = D2D1::ColorF(0, 0, 0, glass == "bare" ? 0.13f : 0.09f);
            c.track       = D2D1::ColorF(0, 0, 0, c.shadow ? 0.075f : 0.05f);
            c.segActive   = D2D1::ColorF(1, 1, 1, 0.90f);
            c.sunWash     = hex_color("#c95454", glass == "bare" ? 0.045f : 0.032f);
            c.satWash     = hex_color("#3567c4", glass == "bare" ? 0.045f : 0.032f);
            c.otherWash   = D2D1::ColorF(0, 0, 0, glass == "bare" ? 0.035f : 0.03f);
            c.hairline    = D2D1::ColorF(0, 0, 0, lineA);
        }
        return c;
    }

    int add_hit(D2D1_RECT_F rc, HitKind k, int i1 = 0, int i2 = 0,
                std::string s1 = "", std::string s2 = "", Date dt = {}) {
        if (hasClip) {
            rc.left   = std::max(rc.left,   activeClip.left);
            rc.top    = std::max(rc.top,    activeClip.top);
            rc.right  = std::min(rc.right,  activeClip.right);
            rc.bottom = std::min(rc.bottom, activeClip.bottom);
            if (rc.right <= rc.left || rc.bottom <= rc.top) return -2;
        }
        int idx = (int)hits.size();
        hits.push_back({rc, k, i1, i2, std::move(s1), std::move(s2), dt});
        return idx;
    }

    std::wstring week_label_w(Date d) const {
        std::string l = store.lang();
        const auto& lp = i18n::pack(l);
        std::wstring par = store.is_odd_week(d, today) ? lp.odd : lp.even;
        int wn = store.week_no(d);
        return (wn >= 1 && wn <= 30) ? (i18n::week_n(l, wn) + L" · " + par) : par;
    }

    // ---------- Main Render ----------
    void render() {
        if (!hwnd || !rt) return;
        HDC scrDC = GetDC(nullptr);
        HDC memDC = CreateCompatibleDC(scrDC);

        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = winW;
        bmi.bmiHeader.biHeight = -winH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HBITMAP dib = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ oldBmp = SelectObject(memDC, dib);

        RECT bindRc = { 0, 0, winW, winH };
        rt->BindDC(memDC, &bindRc);
        rt->BeginDraw();
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        rt->Clear(D2D1::ColorF(0, 0, 0, 0));

        hits.clear();
        auto col = colors();
        const std::string lang = store.lang();
        const auto& lp = i18n::pack(lang);

        float pad = px(compact ? 12.0f : 18.0f);
        float headH = px(compact ? 54.0f : 62.0f);
        float winRad = px(16.0f);
        float panelRad = px(14.0f);

        // macOS Sonoma glass window with subtle specular perimeter rim
        D2D1_RECT_F outerRc = { 0.5f, 0.5f, (float)winW - 0.5f, (float)winH - 0.5f };
        fill_round(outerRc, winRad, col.bg);
        stroke_round(outerRc, winRad, col.rim, 1.0f);

        // Header title
        std::wstring hdrTitle;
        if (compact) {
            hdrTitle = i18n::day_title(lang, selected.m, selected.d, model::dow_mon0(selected));
            int wn = store.week_no(selected);
            if (wn >= 1 && wn <= 30) hdrTitle += L" · " + i18n::week_n(lang, wn);
        } else if (view == "tt") {
            hdrTitle = lp.tt + L"  ·  " + week_label_w(today);
        } else {
            hdrTitle = i18n::month_title(lang, shownY, shownM);
        }
        draw_text(hdrTitle, fTitle, { pad + px(2), 0, (float)winW - px(290), headH }, col.fg, col.shadow);

        // macOS Unified Toolbar Controls (Segmented Controls + Gear Button)
        float bx = (float)winW - pad;
        float bh = px(28);
        float by0 = (headH - bh) * 0.5f;
        float ctrlR = px(7.0f);
        float segPad = px(2.5f);

        // 1. Settings gear button
        {
            float gw = px(32);
            D2D1_RECT_F grc = { bx - gw, by0, bx, by0 + bh };
            int gIdx = add_hit(grc, HitKind::HeaderBtn, 10);
            bool on = (panelMode == "settings");
            bool hov = (hoverIdx == gIdx);
            fill_round(grc, ctrlR, on ? col.segActive : (hov ? col.bd : col.track));
            if (on) stroke_round(grc, ctrlR, col.rim, 1.0f);
            draw_gear((grc.left + grc.right) * 0.5f, (grc.top + grc.bottom) * 0.5f, px(7.0f), on ? col.fg : col.mut);
            if (!updateVer.empty()) {
                ID2D1SolidColorBrush* ab = nullptr;
                rt->CreateSolidColorBrush(col.acc, &ab);
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(grc.right - px(6), grc.top + px(6)), px(3.2f), px(3.2f)), ab);
                ab->Release();
            }
            bx -= (gw + px(10));
        }

        if (!compact) {
            // 2. View Switcher Segmented Control: [ 日历 | 课表 ]
            float segW = std::max(px(52), std::max(measure_text_w(lp.cal, fBtn), measure_text_w(lp.tt, fBtn)) + px(18));
            float trackW = segW * 2 + segPad * 2;
            D2D1_RECT_F trc = { bx - trackW, by0, bx, by0 + bh };
            fill_round(trc, ctrlR, col.track);
            stroke_round(trc, ctrlR, col.hairline, 0.8f);

            D2D1_RECT_F calRc = { trc.left + segPad, trc.top + segPad, trc.left + segPad + segW, trc.bottom - segPad };
            D2D1_RECT_F ttRc  = { calRc.right, trc.top + segPad, trc.right - segPad, trc.bottom - segPad };
            int calIdx = add_hit(calRc, HitKind::HeaderBtn, 4);
            int ttIdx  = add_hit(ttRc,  HitKind::HeaderBtn, 5);
            if (view == "cal") {
                fill_round(calRc, px(5.0f), col.segActive);
                stroke_round(calRc, px(5.0f), col.rim, 0.8f);
            } else if (hoverIdx == calIdx) {
                fill_round(calRc, px(5.0f), col.sunk);
            }
            if (view == "tt") {
                fill_round(ttRc, px(5.0f), col.segActive);
                stroke_round(ttRc, px(5.0f), col.rim, 0.8f);
            } else if (hoverIdx == ttIdx) {
                fill_round(ttRc, px(5.0f), col.sunk);
            }
            draw_text(lp.cal, fBtn, calRc, view == "cal" ? col.fg : col.mut, col.shadow);
            draw_text(lp.tt,  fBtn, ttRc,  view == "tt"  ? col.fg : col.mut, col.shadow);
            bx -= (trackW + px(10));

            // 3. Calendar Navigation Segmented Group: [ ‹ | 今天 | › ]
            if (view == "cal") {
                float wArr = px(26), wTod = px(46);
                float navW = wArr * 2 + wTod;
                D2D1_RECT_F nrc = { bx - navW, by0, bx, by0 + bh };
                fill_round(nrc, ctrlR, col.track);
                stroke_round(nrc, ctrlR, col.hairline, 0.8f);

                D2D1_RECT_F pRc = { nrc.left, nrc.top, nrc.left + wArr, nrc.bottom };
                D2D1_RECT_F tRc = { pRc.right, nrc.top, pRc.right + wTod, nrc.bottom };
                D2D1_RECT_F xRc = { tRc.right, nrc.top, nrc.right, nrc.bottom };
                int pIdx = add_hit(pRc, HitKind::HeaderBtn, 1);
                int tIdx = add_hit(tRc, HitKind::HeaderBtn, 2);
                int xIdx = add_hit(xRc, HitKind::HeaderBtn, 3);
                if (hoverIdx == pIdx) fill_round({pRc.left + 1, pRc.top + 1, pRc.right - 1, pRc.bottom - 1}, px(5.5f), col.segActive);
                if (hoverIdx == tIdx) fill_round({tRc.left + 1, tRc.top + 1, tRc.right - 1, tRc.bottom - 1}, px(5.5f), col.segActive);
                if (hoverIdx == xIdx) fill_round({xRc.left + 1, xRc.top + 1, xRc.right - 1, xRc.bottom - 1}, px(5.5f), col.segActive);
                draw_line(pRc.right, nrc.top + px(6), pRc.right, nrc.bottom - px(6), col.hairline, 1.0f);
                draw_line(tRc.right, nrc.top + px(6), tRc.right, nrc.bottom - px(6), col.hairline, 1.0f);
                draw_text(L"‹", fBtn, pRc, hoverIdx == pIdx ? col.fg : col.mut, col.shadow);
                draw_text(lp.today, fBtn, tRc, hoverIdx == tIdx ? col.fg : col.mut, col.shadow);
                draw_text(L"›", fBtn, xRc, hoverIdx == xIdx ? col.fg : col.mut, col.shadow);
            }
        } else if (selected != today) {
            float tw = px(48);
            D2D1_RECT_F trc = { bx - tw, by0, bx, by0 + bh };
            int tIdx = add_hit(trc, HitKind::HeaderBtn, 2);
            fill_round(trc, ctrlR, hoverIdx == tIdx ? col.segActive : col.track);
            draw_text(lp.today, fBtn, trc, col.fg, col.shadow);
        }

        // Main layout (balanced DeskCal proportions with generous calendar cell width)
        float gap = px(16);
        if (compact) {
            panelCardRc = { pad, headH, (float)winW - pad, (float)winH - pad };
        } else {
            float panelW = (float)winW * 0.348f;
            D2D1_RECT_F leftRc = { pad, headH, (float)winW - pad - panelW - gap, (float)winH - pad };
            panelCardRc = { leftRc.right + gap, headH, (float)winW - pad, (float)winH - pad };
            if (view == "cal") draw_calendar(leftRc, col, lp);
            else               draw_timetable(leftRc, col, lp);
        }

        // Right Inspector Card: macOS frosted glass card with specular hairline rim
        fill_round(panelCardRc, panelRad, col.card);
        stroke_round(panelCardRc, panelRad, col.rim, 1.0f);

        // Clip right panel content for smooth scrolling (reserve clean pinned footer in Timetable panel)
        bool ttFooter = (panelMode == "day" && view == "tt" && !compact);
        float footH = ttFooter ? px(48) : 0.0f;
        D2D1_RECT_F clipRc = { panelCardRc.left + px(2), panelCardRc.top + px(6), panelCardRc.right - px(2), panelCardRc.bottom - px(6) - footH };
        rt->PushAxisAlignedClip(clipRc, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        activeClip = clipRc; hasClip = true;
        if (panelMode == "settings")       draw_settings_panel(panelCardRc, col, lp);
        else if (panelMode == "upcoming")  draw_upcoming_panel(panelCardRc, col, lp);
        else if (view == "tt" && !compact) draw_tt_panel(panelCardRc, col, lp);
        else                               draw_day_panel(panelCardRc, col, lp);
        hasClip = false;
        rt->PopAxisAlignedClip();

        // Pinned footer for Timetable panel: clean full-width understated DeskCal action button
        if (ttFooter) {
            float pp = px(16);
            float bh = px(28);
            float by = panelCardRc.bottom - px(14) - bh;
            D2D1_RECT_F brc = { panelCardRc.left + pp, by, panelCardRc.right - pp, by + bh };
            int pIdx = add_hit(brc, HitKind::PkuImport);
            fill_round(brc, px(7), hoverIdx == pIdx ? col.bd : col.sunk);
            stroke_round(brc, px(7), col.hairline, 0.8f);
            std::wstring pkuLbl = (lang == "ko") ? L"학교 课表 가져오기" : (lang == "zh") ? L"导入学校课表" : L"Import school timetable";
            draw_text(pkuLbl, fSmallBold, brc, hoverIdx == pIdx ? col.fg : col.mut, false);
        }

        // Thin scrollbar thumb if panel overflows
        float viewH = (panelCardRc.bottom - panelCardRc.top) - footH;
        if (panelContentH > viewH + 4.0f) {
            float maxScr = panelContentH - viewH;
            panelScroll = std::max(0.0f, std::min(panelScroll, maxScr));
            float th = std::max(px(24), viewH * (viewH / panelContentH));
            float ty = panelCardRc.top + px(8) + (viewH - px(16) - th) * (panelScroll / maxScr);
            fill_round({ panelCardRc.right - px(5), ty, panelCardRc.right - px(2), ty + th }, px(1.5f), col.bd);
        } else {
            panelScroll = 0.0f;
        }

        // Date Picker Overlay & PKU ISOP Modal Overlay (on top of everything!)
        if (pickerOpen) draw_date_picker(col, lp);
        if (modalKind != ModalKind::None) draw_pku_modal(col, lp);

        rt->EndDraw();

        RECT wr; GetWindowRect(hwnd, &wr);
        POINT ptDst = { wr.left, wr.top };
        POINT ptSrc = { 0, 0 };
        SIZE sz = { winW, winH };
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        UpdateLayeredWindow(hwnd, scrDC, &ptDst, &sz, memDC, &ptSrc, 0, &bf, ULW_ALPHA);

        SelectObject(memDC, oldBmp);
        DeleteObject(dib);
        DeleteDC(memDC);
        ReleaseDC(nullptr, scrDC);
    }

    // ---------- Calendar View (Apple Calendar / Notion Calendar Hairline Matrix) ----------
    void draw_calendar(D2D1_RECT_F rc, const Colors& col, const i18n::LangPack& lp) {
        float gut = px(16), hdrH = px(24);
        int firstDow = model::dow_sun0({shownY, shownM, 1});
        int dim = model::days_in_month(shownY, shownM);
        int rows = (firstDow + dim + 6) / 7;
        float gx0 = rc.left + gut;
        float gy0 = rc.top + hdrH;
        float cw = (rc.right - gx0) / 7.0f;
        float ch = (rc.bottom - gy0) / (float)rows;

        // Subtle warm/cool weekend column tints (Sun = soft rose, Sat = soft sky)
        fill_rect({ gx0, gy0, gx0 + cw, rc.bottom }, col.sunWash);
        fill_rect({ gx0 + 6 * cw, gy0, rc.right, rc.bottom }, col.satWash);

        // Weekday header
        for (int i = 0; i < 7; ++i) {
            D2D1_RECT_F hrc = { gx0 + i * cw, rc.top, gx0 + (i + 1) * cw, gy0 - px(2) };
            draw_text(lp.wd_cal[i], fHdr, hrc, (i == 0) ? col.sun : (i == 6) ? col.sat : col.mut, col.shadow);
        }

        // Single-pass ultra-fine 1px hairline matrix (zero double-borders, zero chunky tiles!)
        for (int r = 0; r < rows; ++r) {
            float y = std::floor(gy0 + r * ch) + 0.5f;
            draw_line(gx0, y, rc.right, y, col.hairline, 1.0f);
        }
        for (int c = 1; c < 7; ++c) {
            float x = std::floor(gx0 + c * cw) + 0.5f;
            draw_line(x, gy0, x, rc.bottom, col.hairline, 1.0f);
        }

        float cpad = px(6.0f);
        float selIns = px(2.5f);
        float selRad = px(7.0f);
        bool hasSpan = rangeTo.valid() && rangeTo != selected;
        Date spanA = hasSpan ? std::min(selected, rangeTo) : Date{};
        Date spanB = hasSpan ? std::max(selected, rangeTo) : Date{};

        Date startDt = model::add_days({shownY, shownM, 1}, -firstDow);
        for (int r = 0; r < rows; ++r) {
            Date mon = model::add_days(startDt, r * 7 + 1);
            int wn = store.week_no(mon);
            bool odd = store.is_odd_week(mon, today);
            std::wstring wl = (wn >= 1 && wn <= 30) ? std::to_wstring(wn) : (odd ? lp.odd_s : lp.even_s);
            draw_text(wl, fTiny, { rc.left, gy0 + r * ch + px(4), gx0 - px(3), gy0 + r * ch + px(22) },
                      odd ? col.mut : col.dim, col.shadow);

            for (int c = 0; c < 7; ++c) {
                Date dt = model::add_days(startDt, r * 7 + c);
                float x0 = gx0 + c * cw, y0 = gy0 + r * ch;
                float x1 = x0 + cw,      y1 = y0 + ch;
                D2D1_RECT_F cellRc = { x0, y0, x1, y1 };
                D2D1_RECT_F selRc  = { x0 + selIns, y0 + selIns, x1 - selIns, y1 - selIns };
                int hIdx = add_hit(cellRc, HitKind::CalDay, 0, 0, "", "", dt);

                // Subtle tonal wash for out-of-month or today
                if (dt.m != shownM) {
                    fill_rect({ x0 + 0.5f, y0 + 0.5f, x1 - 0.5f, y1 - 0.5f }, col.otherWash);
                } else if (dt == today) {
                    D2D1_COLOR_F tw = col.acc; tw.a = dark() ? 0.08f : 0.06f;
                    fill_rect({ x0 + 0.5f, y0 + 0.5f, x1 - 0.5f, y1 - 0.5f }, tw);
                }

                // Selection / range / hover highlight
                if (hasSpan && dt >= spanA && dt <= spanB) {
                    bool endPt = (dt == selected || dt == rangeTo);
                    fill_round(selRc, selRad, endPt
                        ? (dark() ? D2D1::ColorF(0.50f, 0.66f, 1.0f, 0.24f) : D2D1::ColorF(0.20f, 0.41f, 0.84f, 0.18f))
                        : (dark() ? D2D1::ColorF(0.50f, 0.66f, 1.0f, 0.11f) : D2D1::ColorF(0.20f, 0.41f, 0.84f, 0.08f)));
                } else if (dt == selected) {
                    fill_round(selRc, selRad, dark() ? D2D1::ColorF(0.50f, 0.66f, 1.0f, 0.18f) : D2D1::ColorF(0.20f, 0.41f, 0.84f, 0.12f));
                    D2D1_COLOR_F ring = col.acc; ring.a = 0.72f;
                    stroke_round(selRc, selRad, ring, 1.2f);
                } else if (hoverIdx == hIdx) {
                    fill_round(selRc, selRad, dark() ? D2D1::ColorF(1, 1, 1, 0.06f) : D2D1::ColorF(0, 0, 0, 0.045f));
                }

                // Date number (Apple Calendar crisp typography)
                std::wstring num = std::to_wstring(dt.d);
                float ny = y0 + px(13.5f);
                if (dt == today) {
                    float cx = x0 + cpad + px(8.0f), rr = px(10.0f);
                    ID2D1SolidColorBrush* ab = nullptr;
                    rt->CreateSolidColorBrush(col.acc, &ab);
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, ny), rr, rr), ab);
                    ab->Release();
                    draw_text(num, fDayBold, { cx - rr, ny - rr, cx + rr, ny + rr }, col.accInk, false);
                } else {
                    D2D1_COLOR_F dc = (dt.m != shownM) ? col.dim : (c == 0) ? col.sun : (c == 6) ? col.sat : col.fg;
                    draw_text(num, fDay, { x0 + cpad, y0 + px(3.5f), x1 - px(4), y0 + px(23.5f) }, dc, col.shadow);
                }

                // Collect marks & multi-day bands
                struct Mark { bool sq; D2D1_COLOR_F col; std::wstring title; bool done; };
                struct Band { D2D1_COLOR_F col; bool first, last; };
                std::vector<Mark> marks;
                std::vector<Band> bands;
                for (const auto& ex : store.exams_on(dt)) {
                    marks.push_back({true, hex_color(ex.color), u8_to_w(ex.label + " " + ex.course), ex.done});
                }
                std::string dk = model::to_iso(dt);
                if (store.events.has(dk) && store.events.get(dk).is_array()) {
                    for (const auto& ev : store.events.get(dk).arr) {
                        marks.push_back({false, hex_color(ev.get("color").as_str(model::PALETTE[0])),
                                         u8_to_w(ev.get("title").as_str()), ev.get("done").as_bool()});
                    }
                }
                for (const auto& sr : store.series.arr) {
                    if (!sr.is_object() || !model::series_on(sr, dt)) continue;
                    D2D1_COLOR_F sc = hex_color(sr.get("color").as_str(model::PALETTE[0]));
                    bool dn = model::series_done(sr, dt);
                    if (!sr.get("repeat").as_str().empty()) {
                        marks.push_back({false, sc, u8_to_w(sr.get("title").as_str()), dn});
                    } else if (bands.size() < 3) {
                        std::string s0 = sr.get("start").as_str(), s1 = sr.get("end").as_str();
                        if (s1.empty()) s1 = s0;
                        bands.push_back({dn ? col.dim : sc, s0 == dk, s1 == dk});
                    }
                }

                float curY = y0 + px(26.5f);
                // Sleek continuous multi-day bars
                if (!bands.empty()) {
                    float bh = std::max(2.5f, px(2.8f));
                    float bstep = bh + px(2.0f);
                    for (size_t k = 0; k < bands.size(); ++k) {
                        if (curY + bh > y1 - px(3)) break;
                        D2D1_RECT_F brc = {
                            bands[k].first ? (x0 + cpad) : x0, curY,
                            bands[k].last  ? (x1 - cpad) : x1, curY + bh
                        };
                        fill_round(brc, bh * 0.5f, bands[k].col);
                        curY += bstep;
                    }
                    curY += px(2.0f);
                }

                // Compact high-density boxless event lines (sizeIdx >= 3: fits 6-7+ CJK chars cleanly!)
                if (sizeIdx >= 3 && !marks.empty()) {
                    float rowH = px(14.0f);
                    float rowGap = px(1.2f);
                    float avail = y1 - px(3.5f) - curY;
                    int maxLines = std::max(0, (int)((avail + rowGap) / (rowH + rowGap)));
                    if (maxLines >= 1) {
                        int showN = (int)marks.size(), more = 0;
                        if (showN > maxLines) {
                            more = showN - (maxLines - 1);
                            showN = std::max(0, maxLines - 1);
                        }
                        float barW = px(2.0f);
                        float barX = x0 + px(3.5f);
                        float sqSize = px(4.2f);
                        for (int k = 0; k < showN; ++k) {
                            float cy = curY + rowH * 0.5f;
                            D2D1_COLOR_F mc = marks[k].done ? col.dim : marks[k].col;
                            float tx = 0.0f;
                            if (marks[k].sq) {
                                float sr = sqSize * 0.5f;
                                D2D1_RECT_F sq = { barX, cy - sr, barX + sqSize, cy + sr };
                                if (marks[k].done) stroke_rect(sq, mc, 1.0f); else fill_rect(sq, mc);
                                tx = barX + sqSize + px(4.0f);
                            } else {
                                float bh = px(8.5f);
                                D2D1_RECT_F bar = { barX, cy - bh * 0.5f, barX + barW, cy + bh * 0.5f };
                                fill_round(bar, barW * 0.5f, mc);
                                tx = barX + barW + px(4.0f);
                            }
                            draw_text(marks[k].title, fPre,
                                      { tx, curY, x1 - px(2.0f), curY + rowH },
                                      marks[k].done ? col.dim : col.fg, col.shadow, marks[k].done);
                            curY += rowH + rowGap;
                        }
                        if (more > 0) {
                            draw_text(L"+" + std::to_wstring(more), fTinyLeft,
                                      { barX + barW + px(4.0f), curY, x1 - px(2.0f), std::min(y1 - px(2), curY + px(12)) },
                                      col.mut, col.shadow);
                        }
                        continue;
                    }
                }

                // Crisp indicator dots/squares for compact sizes (sizeIdx <= 2)
                float dr = px(2.8f);
                float mx = x0 + cpad + dr, my = std::min(curY + px(5), y1 - px(8));
                for (const auto& m : marks) {
                    if (mx + dr > x1 - px(4)) break;
                    ID2D1SolidColorBrush* br = nullptr;
                    rt->CreateSolidColorBrush(m.done ? col.dim : m.col, &br);
                    if (m.sq) {
                        D2D1_RECT_F sq = { mx - dr, my - dr, mx + dr, my + dr };
                        if (m.done) rt->DrawRectangle(sq, br, 1.2f); else rt->FillRectangle(sq, br);
                    } else {
                        D2D1_ELLIPSE el = D2D1::Ellipse(D2D1::Point2F(mx, my), dr, dr);
                        if (m.done) rt->DrawEllipse(el, br, 1.2f); else rt->FillEllipse(el, br);
                    }
                    br->Release();
                    mx += dr * 2.9f;
                }
            }
        }
    }

    // ---------- Timetable View ----------
    struct PeriodState { int kind = 0; int period = 0; float frac = 0.0f; };

    PeriodState period_state() const {
        SYSTEMTIME st; GetLocalTime(&st);
        int wd = model::dow_mon0(today);
        if (wd >= (weekendTt ? 7 : 5)) return {};
        float m = st.wHour * 60.0f + st.wMinute + st.wSecond / 60.0f;
        for (int i = 0; i < 12; ++i) {
            int ah=0, am=0, bh=0, bm=0;
            std::sscanf(model::PERIOD_TIMES[i], "%d:%d-%d:%d", &ah, &am, &bh, &bm);
            float a = ah * 60.0f + am, b = bh * 60.0f + bm;
            if (m >= a && m < b) return {1, i + 1, (m - a) / (b - a)};
            if (m < a) return (a - m <= 30.0f) ? PeriodState{2, i + 1, 0.0f} : PeriodState{};
        }
        return {};
    }

    void bring_front(const std::string& key, bool to_back) {
        auto items = model::cell_items(store.tt, key);
        if (items.size() <= 1) return;
        if (to_back) { auto f = items.front(); items.erase(items.begin()); items.push_back(f); }
        model::Store::set_cell_items(store.tt, key, items);
        store.save_tt();
    }

    bool tt_cell_at(float x, float y, bool clamp, int& outD, int& outP) const {
        if (view != "tt" || ttCw <= 0 || ttCh <= 0) return false;
        int nDays = weekendTt ? 7 : 5;
        int di = (int)std::floor((x - (ttGridRc.left + ttGut)) / ttCw);
        int p  = (int)std::floor((y - (ttGridRc.top + ttHdrH)) / ttCh) + 1;
        if (clamp) { outD = std::max(0, std::min(nDays - 1, di)); outP = std::max(1, std::min(12, p)); return true; }
        if (x < ttGridRc.left + ttGut || y < ttGridRc.top + ttHdrH || di < 0 || di >= nDays || p < 1 || p > 12) return false;
        outD = di; outP = p; return true;
    }

    void draw_timetable(D2D1_RECT_F rc, const Colors& col, const i18n::LangPack& lp) {
        int nDays = weekendTt ? 7 : 5;
        float W = rc.right - rc.left, H = rc.bottom - rc.top;
        ttGridRc = rc;
        ttGut = std::max(28.0f, W * 0.10f);
        ttHdrH = std::max(18.0f, H * 0.06f);
        ttCw = (W - ttGut) / (float)nDays;
        ttCh = (H - ttHdrH) / 12.0f;
        float rad = px(6.5f);
        int todayCol = model::dow_mon0(today);
        auto st = period_state();

        // Subtle today column wash (Apple Calendar Week View style)
        if (todayCol >= 0 && todayCol < nDays) {
            D2D1_COLOR_F tw = col.acc; tw.a = dark() ? 0.055f : 0.045f;
            fill_rect({ rc.left + ttGut + todayCol * ttCw, rc.top + ttHdrH,
                        rc.left + ttGut + (todayCol + 1) * ttCw, rc.bottom }, tw);
        }

        for (int i = 0; i < nDays; ++i) {
            D2D1_RECT_F hrc = { rc.left + ttGut + i * ttCw, rc.top, rc.left + ttGut + (i + 1) * ttCw, rc.top + ttHdrH };
            if (i == todayCol) fill_round({hrc.left + px(4), hrc.top + px(2), hrc.right - px(4), hrc.bottom - px(3)}, px(6), col.sunk);
            draw_text(lp.wd[i], (i == todayCol) ? fBtn : fHdr, hrc, (i == todayCol) ? col.acc : col.mut, col.shadow);
            if (i > 0) {
                float vx = std::floor(rc.left + ttGut + i * ttCw) + 0.5f;
                draw_line(vx, rc.top + ttHdrH, vx, rc.bottom, col.hairline, 1.0f);
            }
        }
        draw_line(rc.left + ttGut, std::floor(rc.top + ttHdrH) + 0.5f, rc.right, std::floor(rc.top + ttHdrH) + 0.5f, col.hairline, 1.0f);
        for (int p = 1; p <= 12; ++p) {
            float y0 = rc.top + ttHdrH + (p - 1) * ttCh;
            bool hot = (st.kind == 1 && st.period == p);
            if (ttCh > px(24)) {
                draw_text(std::to_wstring(p), hot ? fSmallBold : fSmall, { rc.left, y0 + px(1), rc.left + ttGut - px(4), y0 + ttCh * 0.55f }, hot ? col.acc : col.mut, col.shadow);
                draw_text(u8_to_w(std::string(model::PERIOD_TIMES[p - 1]).substr(0, 5)), fTiny, { rc.left, y0 + ttCh * 0.48f, rc.left + ttGut - px(4), y0 + ttCh }, hot ? col.acc : col.dim, col.shadow);
            } else {
                draw_text(std::to_wstring(p), hot ? fSmallBold : fTiny, { rc.left, y0, rc.left + ttGut - px(4), y0 + ttCh }, hot ? col.acc : col.mut, col.shadow);
            }
            if (p > 1) {
                float hy = std::floor(y0) + 0.5f;
                D2D1_COLOR_F hcol = col.hairline; hcol.a *= 0.72f;
                draw_line(rc.left + ttGut, hy, rc.right, hy, hcol, 1.0f);
            }
            for (int d = 0; d < nDays; ++d) {
                add_hit({ rc.left + ttGut + d * ttCw + 1, y0 + 1, rc.left + ttGut + (d + 1) * ttCw - 1, y0 + ttCh - 1 }, HitKind::TtCell, d, p);
            }
        }
        if (st.kind == 1 && todayCol >= 0 && todayCol < nDays) {
            float ly = rc.top + ttHdrH + (st.period - 1 + st.frac) * ttCh;
            float lx0 = rc.left + ttGut + todayCol * ttCw;
            draw_line(lx0 + 2, ly, lx0 + ttCw - 2, ly, col.acc, 2.0f);
        }

        float pad = px(nDays == 7 ? 2.0f : 3.0f);
        float peek = std::max(6.0f, std::min(ttCw * 0.10f, ttCh * 0.24f));
        D2D1_COLOR_F tone = dark() ? hex_color("#14161c") : hex_color("#ffffff");
        bool oddNow = store.is_odd_week(today, today);
        int wnNow = weekRanges ? store.week_no(today) : 0;

        auto item_active = [&](const json::Value& it) {
            std::string wk = it.get("week").as_str("all");
            if (wk == "odd" && !oddNow) return false;
            if (wk == "even" && oddNow) return false;
            if (wnNow > 0 && !it.get("weeks").as_str().empty()) {
                auto ws = model::parse_weeks(it.get("weeks").as_str());
                if (!ws.empty() && !ws.count(wnNow)) return false;
            }
            return true;
        };

        std::map<std::pair<int,int>, D2D1_RECT_F> boxes, nowBoxes;
        ttStacks.clear();
        for (int d = 0; d < nDays; ++d) {
            int p = 1;
            while (p <= 12) {
                auto items = model::cell_items(store.tt, std::to_string(d) + "-" + std::to_string(p));
                if (items.empty()) { ++p; continue; }
                const auto& head = items[0];
                std::string t0 = head.get("title").as_str(), r0 = head.get("room").as_str();
                int span = 1;
                while (p + span <= 12) {
                    auto nxt = model::cell_items(store.tt, std::to_string(d) + "-" + std::to_string(p + span));
                    if (nxt.empty() || nxt[0].get("title").as_str() != t0 || nxt[0].get("room").as_str() != r0) break;
                    ++span;
                }
                float x0 = rc.left + ttGut + d * ttCw + pad, y0 = rc.top + ttHdrH + (p - 1) * ttCh + pad;
                float x1 = rc.left + ttGut + (d + 1) * ttCw - pad, y1 = rc.top + ttHdrH + (p - 1 + span) * ttCh - pad;
                int nb = std::min(2, (int)items.size() - 1);
                if (nb > 0) {
                    D2D1_RECT_F full = {x0, y0, x1, y1};
                    for (int k = nb - 1; k >= 0; --k) {
                        const auto& b = items[k + 1];
                        D2D1_COLOR_F bc = hex_color(b.get("color").as_str(model::PALETTE[4]));
                        D2D1_RECT_F br = { x0 + (k + 1) * peek, y0 + (k + 1) * peek, x1 - (nb - 1 - k) * peek, y1 - (nb - 1 - k) * peek };
                        if (item_active(b)) {
                            D2D1_COLOR_F bf = mix_color(bc, tone, dark() ? 0.62f : 0.72f, 0.92f);
                            fill_round(br, rad, bf);
                            stroke_round(br, rad, mix_color(bc, bf, 0.25f, 1.0f), 1.4f);
                        } else {
                            fill_round(br, rad, mix_color(bc, tone, 0.78f, 0.70f));
                            stroke_round(br, rad, mix_color(bc, tone, 0.20f, 0.9f), 1.1f, true);
                        }
                    }
                    x1 -= nb * peek; y1 -= nb * peek;
                    ttStacks.push_back({d, p, span, {x0, y0, x1, y1}, full});
                }

                D2D1_RECT_F brc = {x0, y0, x1, y1};
                D2D1_COLOR_F baseC = hex_color(head.get("color").as_str(model::PALETTE[4]));
                bool active = item_active(head);
                if (active) {
                    // Clean full-tint rounded card (symmetric, no left accent stripe)
                    D2D1_COLOR_F fillC = mix_color(baseC, tone, dark() ? 0.62f : 0.74f, glass == "bare" ? 0.84f : 0.94f);
                    fill_round(brc, rad, fillC);
                    D2D1_COLOR_F rimC = mix_color(baseC, fillC, 0.25f, 0.90f);
                    stroke_round(brc, rad, rimC, 1.2f);
                    for (int p2 = p; p2 < p + span; ++p2) nowBoxes[{d, p2}] = brc;
                } else {
                    if (nb > 0) fill_round(brc, rad, mix_color(baseC, tone, 0.86f, 0.78f));
                    stroke_round(brc, rad, mix_color(baseC, tone, 0.35f, 0.75f), 1.1f, true);
                }
                for (int p2 = p; p2 < p + span; ++p2) boxes[{d, p2}] = brc;

                std::wstring wt = u8_to_w(t0), extra = u8_to_w(r0);
                std::string wk = head.get("week").as_str("all");
                if (wk == "odd")  extra = (extra.empty() ? L"" : extra + L" · ") + lp.chip_odd;
                if (wk == "even") extra = (extra.empty() ? L"" : extra + L" · ") + lp.chip_even;
                if (weekRanges && !head.get("weeks").as_str().empty())
                    extra = (extra.empty() ? L"" : extra + L" · ") + u8_to_w(head.get("weeks").as_str());
                float bh = y1 - y0, cy = (y0 + y1) * 0.5f;
                D2D1_COLOR_F inkC = active ? col.fg : col.mut, subC = active ? col.mut : col.dim;
                if (!extra.empty() && bh > px(36)) {
                    draw_text(wt, fSmallBold, { x0 + px(4), cy - px(16), x1 - px(4), cy + px(2) }, inkC, false);
                    draw_text(extra, fTiny, { x0 + px(4), cy + px(1), x1 - px(4), cy + px(17) }, subC, false);
                } else {
                    draw_text(wt, fSmallBold, { x0 + px(4), y0 + 2, x1 - px(4), y1 - 2 }, inkC, false);
                }
                p += span;
            }
        }
        if (!ttMulti.empty()) {
            // Merge contiguous selected cells into big combined boxes!
            struct SpanBox { int d0, d1, p0, p1; };
            std::vector<SpanBox> runs;
            for (int d = 0; d < nDays; ++d) {
                int p = 1;
                while (p <= 12) {
                    if (!ttMulti.count({d, p})) { ++p; continue; }
                    int p0 = p;
                    while (p + 1 <= 12 && ttMulti.count({d, p + 1})) ++p;
                    runs.push_back({d, d, p0, p});
                    ++p;
                }
            }
            // Also merge adjacent days sharing the exact same [p0, p1] period span (2D drag)
            std::vector<SpanBox> merged;
            for (const auto& r : runs) {
                bool joined = false;
                for (auto& m : merged) {
                    if (m.d1 + 1 == r.d0 && m.p0 == r.p0 && m.p1 == r.p1) {
                        m.d1 = r.d1;
                        joined = true;
                        break;
                    }
                }
                if (!joined) merged.push_back(r);
            }
            D2D1_COLOR_F selFill = col.acc;
            selFill.a = dark() ? 0.22f : 0.16f;
            for (const auto& m : merged) {
                D2D1_RECT_F mrc = {
                    rc.left + ttGut + m.d0 * ttCw + pad,
                    rc.top  + ttHdrH + (m.p0 - 1) * ttCh + pad,
                    rc.left + ttGut + (m.d1 + 1) * ttCw - pad,
                    rc.top  + ttHdrH + m.p1 * ttCh - pad
                };
                fill_round(mrc, rad, selFill);
                stroke_round(mrc, rad, col.acc, 2.0f);
            }
        } else {
            auto itB = boxes.find({ttDay, ttPeriod});
            D2D1_RECT_F sbox = (itB != boxes.end()) ? itB->second : D2D1_RECT_F{
                rc.left + ttGut + ttDay * ttCw + pad, rc.top + ttHdrH + (ttPeriod - 1) * ttCh + pad,
                rc.left + ttGut + (ttDay + 1) * ttCw - pad, rc.top + ttHdrH + ttPeriod * ttCh - pad
            };
            stroke_round({sbox.left + 2, sbox.top + 2, sbox.right - 2, sbox.bottom - 2}, std::max(2.0f, rad - 2.0f), col.fg, 1.8f);
        }
        if (st.kind != 0 && todayCol >= 0 && todayCol < nDays) {
            auto itN = nowBoxes.find({todayCol, st.period});
            D2D1_RECT_F nbox = (itN != nowBoxes.end()) ? itN->second : D2D1_RECT_F{
                rc.left + ttGut + todayCol * ttCw + pad, rc.top + ttHdrH + (st.period - 1) * ttCh + pad,
                rc.left + ttGut + (todayCol + 1) * ttCw - pad, rc.top + ttHdrH + st.period * ttCh - pad
            };
            if (st.kind == 1) {
                stroke_round({nbox.left - 2, nbox.top - 2, nbox.right + 2, nbox.bottom + 2}, rad + 2, col.acc, 2.4f);
            } else {
                stroke_round({nbox.left - 1, nbox.top - 1, nbox.right + 1, nbox.bottom + 1}, rad + 1, col.acc, 2.0f, true);
            }
            std::wstring lbl = (st.kind == 1) ? ((store.lang() == "ko") ? L"지금" : (store.lang() == "zh") ? L"现在" : L"Now")
                                              : ((store.lang() == "ko") ? L"다음" : (store.lang() == "zh") ? L"下节" : L"Next");
            float tw = px(32), th = px(16);
            D2D1_RECT_F tagRc = { nbox.right - tw - px(3), nbox.top + px(3), nbox.right - px(3), nbox.top + px(3) + th };
            fill_round(tagRc, th * 0.5f, col.acc);
            draw_text(lbl, fTiny, tagRc, col.accInk, false);
        }
    }

    // ---------- Right Panel: Day View ----------
    void draw_day_panel(D2D1_RECT_F cardRc, const Colors& col, const i18n::LangPack& lp) {
        float pp = px(16), x0 = cardRc.left + pp, x1 = cardRc.right - pp;
        float y = cardRc.top + pp - panelScroll;
        float startY = y;
        const std::string lang = store.lang();
        bool hasSpan = rangeTo.valid() && rangeTo != selected;

        if (!compact) {
            std::wstring title = hasSpan
                ? (i18n::short_date(lang, std::min(selected, rangeTo).m, std::min(selected, rangeTo).d, model::dow_mon0(std::min(selected, rangeTo)))
                   + L" – " + i18n::short_date(lang, std::max(selected, rangeTo).m, std::max(selected, rangeTo).d, model::dow_mon0(std::max(selected, rangeTo))))
                : i18n::day_title(lang, selected.m, selected.d, model::dow_mon0(selected));
            draw_text(title, fPanelTitle, { x0, y, x1, y + px(24) }, col.fg, col.shadow);
            y += px(24);
            std::wstring sub;
            if (hasSpan) {
                int nd = model::days_between(std::min(selected, rangeTo), std::max(selected, rangeTo)) + 1;
                sub = std::to_wstring(nd) + (lang == "ko" ? L"일간" : lang == "zh" ? L"天" : L" days");
            } else {
                int diff = model::days_between(today, selected);
                sub = (diff == 0) ? lp.dday_today : (diff > 0 ? L"D-" + std::to_wstring(diff) : L"D+" + std::to_wstring(-diff));
                int wn = store.week_no(selected);
                if (wn >= 1 && wn <= 30) sub += L" · " + week_label_w(selected);
            }
            draw_text(sub, fSmall, { x0, y, x1, y + px(18) }, col.mut, col.shadow);
            y += px(26);
        }

        // Exams & Custom DDLs
        auto exams = store.exams_on(selected);
        for (size_t i = 0; i < exams.size(); ++i) {
            const auto& ex = exams[i];
            D2D1_RECT_F chk = { x0, y, x0 + px(22), y + px(24) };
            D2D1_RECT_F row = { x0 + px(22), y, x1, y + px(24) };
            int cIdx = add_hit(chk, HitKind::ExamCheck, (int)i, 0, ex.course, ex.kind);
            int rIdx = add_hit(row, HitKind::ExamGoto, 0, 0, ex.course);
            if (hoverIdx == cIdx || hoverIdx == rIdx) fill_rect({x0, y, x1, y + px(24)}, col.sunk);
            draw_checkbox(x0 + px(9), y + px(12), px(5.5f), hex_color(ex.color), ex.done, true, hoverIdx == cIdx);
            std::wstring tm = i18n::note_out(lang, u8_to_w(ex.time));
            draw_text(u8_to_w(ex.label + " · " + ex.course), ex.done ? fBody : fBodyBold,
                      { x0 + px(24), y, tm.empty() ? x1 : x1 - px(52), y + px(24) },
                      ex.done ? col.dim : col.fg, col.shadow, ex.done);
            if (!tm.empty()) draw_text(tm, fSmall, { x1 - px(50), y, x1, y + px(24) }, col.mut, col.shadow);
            y += px(25);
        }

        // Events & Series on selected day
        int nItems = (int)exams.size();
        std::string dk = model::to_iso(selected);
        if (store.events.has(dk) && store.events.get(dk).is_array()) {
            const auto& arr = store.events.get(dk).arr;
            for (size_t i = 0; i < arr.size(); ++i) {
                ++nItems;
                const auto& ev = arr[i];
                bool done = ev.get("done").as_bool();
                D2D1_RECT_F chk = { x0, y, x0 + px(22), y + px(24) };
                D2D1_RECT_F txtRc = { x0 + px(22), y, x1 - px(22), y + px(24) };
                D2D1_RECT_F del = { x1 - px(20), y, x1, y + px(24) };
                int cIdx = add_hit(chk, HitKind::EventCheck, (int)i, 0, "", "", selected);
                int eIdx = add_hit(txtRc, HitKind::EventEdit, (int)i, 0, ev.get("title").as_str(), "", selected);
                int dIdx = add_hit(del, HitKind::EventDel, (int)i, 0, "", "", selected);
                if (hoverIdx == cIdx || hoverIdx == eIdx || hoverIdx == dIdx) fill_rect({x0, y, x1, y + px(24)}, col.sunk);
                draw_checkbox(x0 + px(9), y + px(12), px(5.5f), hex_color(ev.get("color").as_str(model::PALETTE[0])), done, false, hoverIdx == cIdx);
                if (!(editTarget == EditTarget::InlineEvent && editIdx == (int)i && editDt == selected)) {
                    draw_text(u8_to_w(ev.get("title").as_str()), fBody, txtRc, done ? col.dim : col.fg, col.shadow, done);
                }
                draw_text(L"×", fBtn, del, hoverIdx == dIdx ? col.sun : col.dim, false);
                y += px(25);
            }
        }
        for (size_t i = 0; i < store.series.arr.size(); ++i) {
            const auto& sr = store.series.arr[i];
            if (!sr.is_object() || !model::series_on(sr, selected)) continue;
            ++nItems;
            bool done = model::series_done(sr, selected);
            D2D1_RECT_F chk = { x0, y, x0 + px(22), y + px(24) };
            D2D1_RECT_F del = { x1 - px(20), y, x1, y + px(24) };
            int cIdx = add_hit(chk, HitKind::SeriesCheck, (int)i, 0, "", "", selected);
            int dIdx = add_hit(del, HitKind::SeriesDel, (int)i, 0, "", "", selected);
            if (hoverIdx == cIdx || hoverIdx == dIdx) fill_rect({x0, y, x1, y + px(24)}, col.sunk);
            draw_checkbox(x0 + px(9), y + px(12), px(5.5f), hex_color(sr.get("color").as_str(model::PALETTE[0])), done, false, hoverIdx == cIdx);
            std::wstring lbl = (sr.get("repeat").as_str().empty() ? L"" : L"↻ ") + u8_to_w(sr.get("title").as_str());
            draw_text(lbl, fBody, { x0 + px(24), y, x1 - px(22), y + px(24) }, done ? col.dim : col.fg, col.shadow, done);
            draw_text(L"×", fBtn, del, hoverIdx == dIdx ? col.sun : col.dim, false);
            y += px(25);
        }
        if (nItems == 0) {
            draw_text(lp.no_events, fSmall, { x0, y, x1, y + px(22) }, col.dim, col.shadow);
            y += px(24);
        }

        // Swatches + Repeat button
        y += px(8);
        float sx = x0;
        for (int i = 0; i < 7; ++i) {
            D2D1_RECT_F sw = { sx, y, sx + px(16), y + px(16) };
            add_hit(sw, HitKind::Swatch, i, 0, model::PALETTE[i]);
            fill_round(sw, px(4), hex_color(model::PALETTE[i]));
            if (activeColor == model::PALETTE[i]) stroke_round({sw.left - 2, sw.top - 2, sw.right + 2, sw.bottom + 2}, px(5), col.fg, 1.5f);
            sx += px(22);
        }
        if (!hasSpan) {
            std::wstring rlbl = L"↻ " + (repeatIdx == 0 ? lp.rep_none : repeatIdx == 1 ? lp.rep_weekly : repeatIdx == 2 ? lp.rep_biweekly : lp.rep_monthly);
            D2D1_RECT_F rrc = { sx + px(4), y - px(2), x1, y + px(18) };
            int rIdx = add_hit(rrc, HitKind::RepeatBtn);
            if (hoverIdx == rIdx) fill_rect(rrc, col.sunk);
            draw_text(rlbl, fSmall, rrc, repeatIdx > 0 ? col.acc : col.dim, col.shadow);
        }
        y += px(24);

        // New event input + Add button (macOS rounded field + clean accent button)
        float addW = px(50);
        D2D1_RECT_F inpRc = { x0, y, x1 - addW - px(6), y + px(28) };
        add_hit(inpRc, HitKind::InputField, (int)EditTarget::NewEvent);
        fill_round(inpRc, px(7), col.sunk);
        stroke_round(inpRc, px(7), col.hairline, 0.8f);
        if (editTarget != EditTarget::NewEvent) {
            draw_text(inputDraft.empty() ? lp.event_hint : inputDraft, fSmall,
                      { inpRc.left + px(9), inpRc.top, inpRc.right - px(6), inpRc.bottom },
                      inputDraft.empty() ? col.dim : col.fg, false);
        }
        D2D1_RECT_F addRc = { x1 - addW, y, x1, y + px(28) };
        int addIdx = add_hit(addRc, HitKind::AddBtn);
        fill_round(addRc, px(7), hoverIdx == addIdx ? col.priHov : col.priBg);
        draw_text(lp.add, fBtn, addRc, col.priInk, false);
        y += px(38);

        // Upcoming preview (click header for full grouped list!)
        draw_line(x0, y, x1, y, col.grid, 1.0f);
        y += px(10);
        auto up = store.upcoming_rows(today);
        D2D1_RECT_F uhRc = { x0, y, x1, y + px(22) };
        int uhIdx = add_hit(uhRc, HitKind::UpcomingHeader);
        if (hoverIdx == uhIdx) fill_rect(uhRc, col.sunk);
        std::wstring upHdr = lp.upcoming + (up.empty() ? L"" : L"  (" + std::to_wstring(up.size()) + L")  ›");
        draw_text(upHdr, fBodyBold, uhRc, col.mut, col.shadow);
        y += px(26);

        for (size_t i = 0; i < std::min<size_t>(up.size(), 6); ++i) {
            y = draw_upcoming_item(x0, x1, y, up[i], col, lp);
        }
        panelContentH = (y - startY) + pp * 2;
    }

    float draw_upcoming_item(float x0, float x1, float y, const model::UpcomingItem& u,
                             const Colors& col, const i18n::LangPack& lp) {
        int dd = model::days_between(today, u.date);
        std::wstring dtxt = (dd == 0) ? lp.dday_today : L"D-" + std::to_wstring(dd);
        D2D1_COLOR_F pbg = (dd <= 1) ? hex_color("#e8949b", dark() ? 0.18f : 0.16f)
                         : (dd <= 7) ? hex_color("#eba77a", dark() ? 0.16f : 0.15f) : col.sunk;
        D2D1_COLOR_F pfg = (dd <= 1) ? col.sun : (dd <= 7) ? hex_color("#eba77a") : col.mut;

        D2D1_RECT_F rrc = { x0, y, x1, y + px(35) };
        int rIdx = add_hit(rrc, HitKind::UpcomingRow, 0, 0, "", "", u.date);
        if (hoverIdx == rIdx) fill_round(rrc, px(6), col.sunk);

        D2D1_RECT_F prc = { x0 + px(2), y + px(6), x0 + px(44), y + px(28) };
        fill_round(prc, px(5), pbg);
        draw_text(dtxt, fSmallBold, prc, pfg, false);

        ID2D1SolidColorBrush* db = nullptr;
        rt->CreateSolidColorBrush(hex_color(u.color), &db);
        float dcx = x0 + px(53), dcy = y + px(12), dr = px(2.6f);
        if (u.is_exam) rt->FillRectangle({dcx - dr, dcy - dr, dcx + dr, dcy + dr}, db);
        else rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dcx, dcy), dr, dr), db);
        db->Release();

        // Clean eye-friendly left-aligned title + subtitle (zero harsh drop-shadow inside panel!)
        draw_text(u8_to_w(u.title), fSmall, { x0 + px(61), y + px(2), x1 - px(3), y + px(20) }, col.fg, false);
        std::wstring when = i18n::short_date(store.lang(), u.date.m, u.date.d, model::dow_mon0(u.date));
        std::wstring tm = i18n::note_out(store.lang(), u8_to_w(u.time));
        if (!tm.empty()) when += L" · " + tm;
        draw_text(when, fTinyLeft, { x0 + px(61), y + px(19), x1 - px(3), y + px(33) }, col.dim, false);
        return y + px(37);
    }

    // ---------- Right Panel: Full Grouped Upcoming View ----------
    void draw_upcoming_panel(D2D1_RECT_F cardRc, const Colors& col, const i18n::LangPack& lp) {
        float pp = px(16), x0 = cardRc.left + pp, x1 = cardRc.right - pp;
        float y = cardRc.top + pp - panelScroll, startY = y;

        D2D1_RECT_F backRc = { x0, y, x1, y + px(26) };
        add_hit(backRc, HitKind::UpcomingHeader);
        draw_text(L"‹  " + lp.upcoming, fPanelTitle, backRc, col.fg, col.shadow);
        y += px(34);

        auto up = store.upcoming_rows(today);
        if (up.empty()) {
            draw_text(lp.no_events, fSmall, { x0, y, x1, y + px(22) }, col.dim, col.shadow);
            panelContentH = px(80);
            return;
        }
        int curGrp = -1;
        for (const auto& u : up) {
            int dd = model::days_between(today, u.date);
            int grp = (dd <= 6 - model::dow_mon0(today)) ? 0 : (dd <= 13 - model::dow_mon0(today)) ? 1 : 2;
            if (grp != curGrp) {
                curGrp = grp;
                draw_text(grp == 0 ? lp.up_this_week : grp == 1 ? lp.up_next_week : lp.up_later,
                          fSmallBold, { x0, y + px(4), x1, y + px(22) }, col.mut, col.shadow);
                y += px(24);
            }
            y = draw_upcoming_item(x0, x1, y, u, col, lp);
        }
        panelContentH = (y - startY) + pp * 2;
    }

    // ---------- Right Panel: Interactive Timetable Editor + Exams & Custom DDL ----------
    void draw_tt_panel(D2D1_RECT_F cardRc, const Colors& col, const i18n::LangPack& lp) {
        float pp = px(16), x0 = cardRc.left + pp, x1 = cardRc.right - pp;
        float y = cardRc.top + pp - panelScroll, startY = y;
        const std::string lang = store.lang();
        bool hasExisting = !ttAddingAlt && ttMulti.empty() && !model::cell_items(store.tt, std::to_string(ttDay) + "-" + std::to_string(ttPeriod)).empty();

        std::wstring hdr = !ttMulti.empty()
            ? (std::to_wstring(ttMulti.size()) + (lang == "ko" ? L"칸 선택됨" : lang == "zh" ? L"节已选" : L" periods selected"))
            : (lp.wd[ttDay % 7] + L" · " + std::to_wstring(ttPeriod) + L"  " + u8_to_w(model::PERIOD_TIMES[ttPeriod - 1]));
        draw_text(hdr, fPanelTitle, { x0, y, x1, y + px(24) }, col.fg, col.shadow);
        y += px(30);

        auto draw_field = [&](const std::wstring& lbl, EditTarget tgt, const std::string& val, const std::wstring& hint) {
            float lw = px(52);
            draw_text(lbl, fSmall, { x0, y, x0 + lw, y + px(26) }, col.mut, col.shadow);
            D2D1_RECT_F frc = { x0 + lw, y, x1, y + px(26) };
            add_hit(frc, HitKind::InputField, (int)tgt, 0, val);
            fill_round(frc, px(6), col.sunk);
            stroke_round(frc, px(6), col.hairline, 0.8f);
            if (editTarget != tgt) {
                std::wstring wv = u8_to_w(val);
                draw_text(wv.empty() ? hint : wv, fSmall, { frc.left + px(8), frc.top, frc.right - px(6), frc.bottom },
                          wv.empty() ? col.dim : col.fg, false);
            }
            y += px(31);
        };

        draw_field(lp.course, EditTarget::TtTitle, ttDraftTitle, lang == "ko" ? L"예: 고급수학" : lang == "zh" ? L"如 高等数学" : L"e.g. Calculus");
        draw_field(lp.room,   EditTarget::TtRoom,  ttDraftRoom,  lang == "ko" ? L"예: 一教101" : lang == "zh" ? L"如 一教101" : L"e.g. Room 101");
        if (weekRanges) {
            draw_field(lp.weeks, EditTarget::TtWeeks, ttDraftWeeks, lang == "ko" ? L"예: 1-8 또는 1,3,5" : lang == "zh" ? L"如 1-8 或 1,3,5" : L"e.g. 1-8");
        }

        // Week parity chips (Every / Odd / Even)
        float bx = x0 + px(52);
        draw_text(lp.weeks, fSmall, { x0, y, bx, y + px(24) }, col.mut, col.shadow);
        const std::pair<std::string, std::wstring> wchips[3] = {{"all", lp.chip_all}, {"odd", lp.chip_odd}, {"even", lp.chip_even}};
        for (const auto& ch : wchips) {
            float cw = px(48);
            D2D1_RECT_F crc = { bx, y, bx + cw, y + px(24) };
            int cIdx = add_hit(crc, HitKind::TtWeekChip, 0, 0, ch.first);
            bool on = (ttDraftWeek == ch.first);
            fill_round(crc, px(6), on ? col.priBg : (hoverIdx == cIdx ? col.bd : col.track));
            draw_text(ch.second, fSmallBold, crc, on ? col.priInk : col.mut, false);
            bx += cw + px(6);
        }
        y += px(30);

        // Color swatches
        float sx = x0 + px(52);
        draw_text(lp.color, fSmall, { x0, y, sx, y + px(20) }, col.mut, col.shadow);
        for (int i = 0; i < 7; ++i) {
            D2D1_RECT_F sw = { sx, y + px(2), sx + px(16), y + px(18) };
            add_hit(sw, HitKind::TtColorSwatch, i, 0, model::PALETTE[i]);
            fill_round(sw, px(4), hex_color(model::PALETTE[i]));
            if (ttDraftColor == model::PALETTE[i]) stroke_round({sw.left - 2, sw.top - 2, sw.right + 2, sw.bottom + 2}, px(5), col.fg, 1.5f);
            sx += px(22);
        }
        y += px(28);

        // Action row (Add / Remove / + Another class here)
        float rx = x1;
        if (hasExisting) {
            float dw = std::max(px(78), measure_text_w(lp.del_class, fSmallBold) + px(18));
            D2D1_RECT_F drc = { rx - dw, y, rx, y + px(26) };
            int dIdx = add_hit(drc, HitKind::TtDelBtn);
            fill_round(drc, px(6), hoverIdx == dIdx ? col.bd : col.track);
            draw_text(lp.del_class, fSmallBold, drc, col.sun, col.shadow);
            rx -= dw + px(6);

            float aw = px(106);
            D2D1_RECT_F arc = { rx - aw, y, rx, y + px(26) };
            int aIdx = add_hit(arc, HitKind::TtAddAltBtn);
            fill_round(arc, px(6), hoverIdx == aIdx ? col.bd : col.track);
            draw_text(lang == "ko" ? L"+ 다른 수업" : lang == "zh" ? L"+ 另一门课" : L"+ Another", fSmallBold, arc, col.fg, col.shadow);
        } else {
            float aw = px(62);
            D2D1_RECT_F arc = { rx - aw, y, rx, y + px(26) };
            int aIdx = add_hit(arc, HitKind::TtAddBtn);
            fill_round(arc, px(6), hoverIdx == aIdx ? col.priHov : col.priBg);
            draw_text(lp.add, fSmallBold, arc, col.priInk, false);
        }
        y += px(36);

        // Exams & Custom DDLs section
        draw_line(x0, y, x1, y, col.grid, 1.0f);
        y += px(10);
        draw_text(lp.exams, fBodyBold, { x0, y, x1 - px(80), y + px(22) }, col.fg, col.shadow);
        if (GetTickCount() - savedFlashTick < 2500) {
            draw_text(L"✓ " + lp.saved, fTiny, { x0 + px(95), y, x1 - px(75), y + px(22) }, col.ok, col.shadow);
        }
        if (!ttDraftTitle.empty()) {
            D2D1_RECT_F addDdlRc = { x1 - px(76), y, x1, y + px(22) };
            int ddlIdx = add_hit(addDdlRc, HitKind::CustomDdlAdd, 0, 0, ttDraftTitle);
            if (hoverIdx == ddlIdx) fill_rect(addDdlRc, col.sunk);
            draw_text(lp.ddl_add, fSmallBold, addDdlRc, col.acc, col.shadow);
        }
        y += px(28);

        if (!ttDraftTitle.empty()) {
            const auto info = store.courses.has(ttDraftTitle) ? store.courses.get(ttDraftTitle) : json::Value::object();
            for (const char* k : model::EXAM_KEYS) {
                std::string ks(k);
                std::wstring lbl = (ks == "mid") ? lp.exam_mid : (ks == "fin") ? lp.exam_fin : lp.exam_asg;
                std::string dv = info.get(ks + "_date").as_str();
                std::string tv = info.get(ks + "_time").as_str();
                float lw = px(52), tw = px(68);
                draw_text(lbl, fSmall, { x0, y, x0 + lw, y + px(26) }, col.fg, col.shadow);
                D2D1_RECT_F drc = { x0 + lw, y, x1 - tw - px(5), y + px(26) };
                add_hit(drc, HitKind::ExamDateBtn, 0, 0, ttDraftTitle, ks);
                fill_round(drc, px(6), col.sunk);
                stroke_round(drc, px(6), col.hairline, 0.8f);
                Date dd = model::parse_iso(dv);
                draw_text(dd.valid() ? i18n::short_date(lang, dd.m, dd.d, model::dow_mon0(dd)) : lp.pick_date,
                          fSmall, { drc.left + px(7), drc.top, drc.right - px(4), drc.bottom },
                          dd.valid() ? col.fg : col.dim, false);
                D2D1_RECT_F trc = { x1 - tw, y, x1, y + px(26) };
                add_hit(trc, HitKind::InputField, (int)EditTarget::ExamTime, 0, ttDraftTitle, ks);
                fill_round(trc, px(6), col.sunk);
                stroke_round(trc, px(6), col.hairline, 0.8f);
                if (!(editTarget == EditTarget::ExamTime && editS2 == ks)) {
                    std::wstring wt = i18n::note_out(lang, u8_to_w(tv));
                    draw_text(wt.empty() ? lp.time_hint : wt, fSmall, { trc.left + px(6), trc.top, trc.right - px(4), trc.bottom },
                              wt.empty() ? col.dim : col.fg, false);
                }
                y += px(31);
            }

            // Custom DDLs (2-row clean card matching v1.3.3!)
            const auto& cust = info.get("custom");
            if (cust.is_array()) {
                for (const auto& c : cust.arr) {
                    if (!c.is_object()) continue;
                    std::string cid = c.get("id").as_str();
                    std::string nm = c.get("name").as_str();
                    std::string dv = c.get("date").as_str();
                    std::string tv = c.get("time").as_str();

                    y += px(4);
                    D2D1_RECT_F nrc = { x0, y, x1 - px(24), y + px(26) };
                    D2D1_RECT_F xrc = { x1 - px(22), y, x1, y + px(26) };
                    add_hit(nrc, HitKind::InputField, (int)EditTarget::CustomDdlName, 0, ttDraftTitle, cid);
                    int delIdx = add_hit(xrc, HitKind::CustomDdlDel, 0, 0, ttDraftTitle, cid);
                    fill_round(nrc, px(6), col.sunk);
                    stroke_round(nrc, px(6), col.hairline, 0.8f);
                    if (!(editTarget == EditTarget::CustomDdlName && editS2 == cid)) {
                        std::wstring wn = u8_to_w(nm);
                        draw_text(wn.empty() ? lp.ddl_hint : wn, fSmall, { nrc.left + px(7), nrc.top, nrc.right - px(4), nrc.bottom },
                                  wn.empty() ? col.dim : col.fg, false);
                    }
                    draw_text(L"×", fBtn, xrc, hoverIdx == delIdx ? col.sun : col.dim, false);
                    y += px(29);

                    float tw = px(74);
                    D2D1_RECT_F drc = { x0, y, x1 - tw - px(5), y + px(26) };
                    D2D1_RECT_F trc = { x1 - tw, y, x1, y + px(26) };
                    add_hit(drc, HitKind::ExamDateBtn, 0, 0, ttDraftTitle, "c:" + cid);
                    add_hit(trc, HitKind::InputField, (int)EditTarget::CustomDdlTime, 0, ttDraftTitle, cid);
                    fill_round(drc, px(6), col.sunk);
                    stroke_round(drc, px(6), col.hairline, 0.8f);
                    Date dd = model::parse_iso(dv);
                    draw_text(dd.valid() ? i18n::short_date(lang, dd.m, dd.d, model::dow_mon0(dd)) : lp.pick_date,
                              fSmall, { drc.left + px(7), drc.top, drc.right - px(4), drc.bottom },
                              dd.valid() ? col.fg : col.dim, false);
                    fill_round(trc, px(6), col.sunk);
                    stroke_round(trc, px(6), col.hairline, 0.8f);
                    if (!(editTarget == EditTarget::CustomDdlTime && editS2 == cid)) {
                        std::wstring wt = i18n::note_out(lang, u8_to_w(tv));
                        draw_text(wt.empty() ? lp.time_hint : wt, fSmall, { trc.left + px(6), trc.top, trc.right - px(4), trc.bottom },
                                  wt.empty() ? col.dim : col.fg, false);
                    }
                    y += px(31);
                }
            }
        }
        panelContentH = (y - startY) + pp * 2;
    }

    // ---------- Date Picker Popup Overlay ----------
    void draw_date_picker(const Colors& col, const i18n::LangPack& lp) {
        float pw = px(230), ph = px(244);
        float px0 = std::max(px(12), panelCardRc.left - pw - px(8));
        if (compact) px0 = (winW - pw) * 0.5f;
        float py0 = (winH - ph) * 0.5f;
        pickerRc = { px0, py0, px0 + pw, py0 + ph };

        D2D1_COLOR_F pbg = dark() ? D2D1::ColorF(0.11f, 0.12f, 0.16f, 0.97f) : D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.98f);
        fill_round(pickerRc, px(12), pbg);
        stroke_round(pickerRc, px(12), col.grid, 1.0f);

        float pad = px(10);
        D2D1_RECT_F prevRc = { px0 + pad, py0 + pad, px0 + pad + px(24), py0 + pad + px(24) };
        D2D1_RECT_F nextRc = { px0 + pw - pad - px(24), py0 + pad, px0 + pw - pad, py0 + pad + px(24) };
        int pIdx = add_hit(prevRc, HitKind::PickerPrev);
        int nIdx = add_hit(nextRc, HitKind::PickerNext);
        fill_round(prevRc, px(6), hoverIdx == pIdx ? col.bd : col.track); draw_text(L"‹", fBtn, prevRc, col.fg);
        fill_round(nextRc, px(6), hoverIdx == nIdx ? col.bd : col.track); draw_text(L"›", fBtn, nextRc, col.fg);
        draw_text(i18n::month_title(store.lang(), pickerY, pickerM), fBodyBold,
                  { prevRc.right, py0 + pad, nextRc.left, py0 + pad + px(24) }, col.fg);

        float gy = py0 + pad + px(30);
        float cw = (pw - pad * 2) / 7.0f;
        for (int i = 0; i < 7; ++i) {
            draw_text(lp.wd_cal[i], fTiny, { px0 + pad + i * cw, gy, px0 + pad + (i + 1) * cw, gy + px(18) },
                      i == 0 ? col.sun : i == 6 ? col.sat : col.mut);
        }
        gy += px(20);
        int fd = model::dow_sun0({pickerY, pickerM, 1});
        Date s0 = model::add_days({pickerY, pickerM, 1}, -fd);
        float ch = px(24);
        for (int r = 0; r < 6; ++r) {
            for (int c = 0; c < 7; ++c) {
                Date d = model::add_days(s0, r * 7 + c);
                D2D1_RECT_F drc = { px0 + pad + c * cw + 1, gy + r * ch + 1, px0 + pad + (c + 1) * cw - 1, gy + (r + 1) * ch - 1 };
                int idx = add_hit(drc, HitKind::PickerDay, 0, 0, "", "", d);
                if (hoverIdx == idx) fill_round(drc, px(5), col.priBg);
                draw_text(std::to_wstring(d.d), fSmall, drc,
                          hoverIdx == idx ? col.priInk : (d.m != pickerM ? col.dim : col.fg));
            }
        }
        float fy = py0 + ph - pad - px(24);
        D2D1_RECT_F clrRc = { px0 + pad, fy, px0 + pw * 0.5f - px(3), fy + px(24) };
        D2D1_RECT_F clsRc = { px0 + pw * 0.5f + px(3), fy, px0 + pw - pad, fy + px(24) };
        int clrIdx = add_hit(clrRc, HitKind::PickerClear);
        int clsIdx = add_hit(clsRc, HitKind::PickerClose);
        fill_round(clrRc, px(6), hoverIdx == clrIdx ? col.bd : col.track); draw_text(store.lang() == "ko" ? L"지우기" : store.lang() == "zh" ? L"清除" : L"Clear", fSmallBold, clrRc, col.sun);
        fill_round(clsRc, px(6), hoverIdx == clsIdx ? col.bd : col.track); draw_text(lp.close, fSmallBold, clsRc, col.fg);
    }

    // ---------- Right Panel: Complete Scrollable Settings ----------
    void draw_settings_panel(D2D1_RECT_F cardRc, const Colors& col, const i18n::LangPack& lp) {
        float pp = px(16), x0 = cardRc.left + pp, x1 = cardRc.right - pp;
        float y = cardRc.top + pp - panelScroll, startY = y;

        draw_text(lp.settings, fPanelTitle, { x0, y, x1, y + px(24) }, col.fg, col.shadow);
        y += px(30);

        if (!updateVer.empty()) {
            D2D1_RECT_F urc = { x0, y, x1, y + px(28) };
            int uIdx = add_hit(urc, HitKind::OpenRelease);
            fill_round(urc, px(7), hoverIdx == uIdx ? col.priHov : col.priBg);
            draw_text(L"DeskCal v" + u8_to_w(updateVer) + L"  ↗", fSmallBold, urc, col.priInk);
            y += px(36);
        }

        auto seg = [&](const std::wstring& label, const std::string& group,
                       const std::vector<std::pair<std::string, std::wstring>>& opts, const std::string& cur) {
            draw_text(label, fSmall, { x0, y, x1, y + px(16) }, col.mut, col.shadow);
            y += px(19);
            float bh = px(25);
            // Single-row Apple macOS Segmented Control when options fit cleanly
            if (opts.size() <= 3) {
                D2D1_RECT_F trc = { x0, y, x1, y + bh };
                fill_round(trc, px(7), col.track);
                stroke_round(trc, px(7), col.hairline, 0.8f);
                float sp = px(2.5f);
                float sw = (x1 - x0 - sp * 2) / (float)opts.size();
                for (size_t i = 0; i < opts.size(); ++i) {
                    D2D1_RECT_F brc = { x0 + sp + i * sw, y + sp, x0 + sp + (i + 1) * sw, y + bh - sp };
                    int idx = add_hit(brc, HitKind::SettingBtn, 0, 0, group, opts[i].first);
                    bool on = (opts[i].first == cur);
                    if (on) { fill_round(brc, px(5), col.segActive); stroke_round(brc, px(5), col.rim, 0.8f); }
                    else if (hoverIdx == idx) fill_round(brc, px(5), col.sunk);
                    draw_text(opts[i].second, fSmallBold, brc, on ? col.fg : col.mut, col.shadow);
                }
                y += bh + px(11);
                return;
            }
            float bx = x0;
            for (const auto& kv : opts) {
                float bw = std::max(px(40), measure_text_w(kv.second, fSmallBold) + px(18.0f));
                if (bx + bw > x1 && bx > x0) { bx = x0; y += bh + px(5); }
                D2D1_RECT_F brc = { bx, y, std::min(x1, bx + bw), y + bh };
                int idx = add_hit(brc, HitKind::SettingBtn, 0, 0, group, kv.first);
                bool on = (kv.first == cur);
                fill_round(brc, px(6), on ? col.priBg : (hoverIdx == idx ? col.bd : col.track));
                draw_text(kv.second, fSmallBold, brc, on ? col.priInk : col.mut, false);
                bx += (brc.right - brc.left) + px(5);
            }
            y += bh + px(11);
        };

        seg(lp.lang, "lang", {{"ko", L"한국어"}, {"en", L"English"}, {"zh", L"中文"}}, store.lang());
        seg(lp.theme, "theme", {{"dark", lp.dark}, {"light", lp.light}}, theme);
        seg(lp.glass, "glass", {
            {"bare", lp.glass_bare}, {"tint", lp.glass_tint}, {"clear", lp.glass_clear},
            {"soft", lp.glass_soft}, {"off", lp.glass_off}
        }, glass);
        std::wstring sz3Rec = lp.sizes[3] + (store.lang() == "ko" ? L" (추천)" : store.lang() == "zh" ? L" (推荐)" : L" (Rec.)");
        seg(lp.size_lbl, "size", {
            {"-1", lp.compact}, {"0", lp.sizes[0]}, {"1", lp.sizes[1]},
            {"2", lp.sizes[2]}, {"3", sz3Rec}, {"4", lp.sizes[4]}
        }, compact ? "-1" : std::to_string(sizeIdx));

        draw_text(lp.week_now, fSmall, { x0, y, x1, y + px(16) }, col.mut, col.shadow);
        y += px(20);
        D2D1_RECT_F mrc = { x0, y, x0 + px(30), y + px(24) };
        D2D1_RECT_F lrc = { x0 + px(36), y, x0 + px(136), y + px(24) };
        D2D1_RECT_F prc = { x0 + px(142), y, x0 + px(172), y + px(24) };
        int mIdx = add_hit(mrc, HitKind::WeekStep, -1);
        int pIdx = add_hit(prc, HitKind::WeekStep, +1);
        fill_round(mrc, px(6), hoverIdx == mIdx ? col.bd : col.track); draw_text(L"−", fBtn, mrc, col.fg, col.shadow);
        fill_round(lrc, px(6), col.priBg); draw_text(week_label_w(today), fSmallBold, lrc, col.priInk);
        fill_round(prc, px(6), hoverIdx == pIdx ? col.bd : col.track); draw_text(L"+", fBtn, prc, col.fg, col.shadow);
        y += px(34);

        auto toggle_row = [&](const std::wstring& lbl, const std::string& key, bool on) {
            D2D1_RECT_F trc = { x0, y, x1, y + px(24) };
            int tidx = add_hit(trc, HitKind::SettingToggle, 0, 0, key);
            if (hoverIdx == tidx) fill_round(trc, px(6), col.sunk);
            draw_checkbox(x0 + px(10), y + px(12), px(5.5f), on ? col.acc : col.mut, on, true, hoverIdx == tidx);
            draw_text(lbl, fSmall, { x0 + px(24), y, x1, y + px(24) }, col.fg, col.shadow);
            y += px(26);
        };
        toggle_row(lp.weekend_tt, "weekend_tt", weekendTt);
        toggle_row(lp.week_ranges, "week_ranges", weekRanges);
        toggle_row(lp.autostart, "autostart", features::autostart_enabled());
        toggle_row(lp.upd_check, "upd_check", updateCheck);
        y += px(8);

        auto act_btn = [&](const std::wstring& lbl, HitKind k, bool danger = false) {
            D2D1_RECT_F arc = { x0, y, x1, y + px(26) };
            int idx = add_hit(arc, k);
            fill_round(arc, px(7), hoverIdx == idx ? col.bd : col.track);
            draw_text(lbl, fSmallBold, arc, danger ? col.sun : col.fg, col.shadow);
            y += px(30);
        };
        act_btn(store.lang() == "ko" ? L".ics 내보내기" : store.lang() == "zh" ? L"导出 .ics" : L"Export .ics", HitKind::ExportIcs);
        act_btn(store.lang() == "ko" ? L"백업 내보내기" : store.lang() == "zh" ? L"导出备份" : L"Export backup", HitKind::BackupOut);
        act_btn(store.lang() == "ko" ? L"백업 가져오기" : store.lang() == "zh" ? L"导入备份" : L"Import backup", HitKind::BackupIn);
        act_btn(lp.open_data, HitKind::OpenData);
        act_btn(lp.quit, HitKind::QuitApp, true);
        panelContentH = (y - startY) + pp * 2;
    }

    // ---------- PKU ISOP Modal Overlay (Apple macOS Glass Sheet, Auto-Sized, Zero Clipping) ----------
    void draw_pku_modal(const Colors& col, const i18n::LangPack&) {
        const std::string lang = store.lang();
        // Smooth dimmed backdrop
        fill_round({ 0.5f, 0.5f, (float)winW - 0.5f, (float)winH - 0.5f }, px(16),
                   D2D1::ColorF(0, 0, 0, dark() ? 0.54f : 0.30f));

        bool isReview = (modalKind == ModalKind::Review);
        bool isPrompt = (modalKind == ModalKind::PromptUser || modalKind == ModalKind::PromptCode);
        float pad = px(22);
        float mw = std::min((float)winW - px(44), px(isReview ? 510.0f : 400.0f));
        float contentW = mw - pad * 2;
        float bodyH = measure_wrapped_h(modalBody, fWrapBody, contentW);

        float hdrH = px(30);
        float footBarH = (modalKind == ModalKind::Busy) ? px(6) : px(46);
        float mh = 0.0f;
        if (modalKind == ModalKind::Busy) {
            mh = pad * 2 + hdrH + px(12) + bodyH + px(16);
        } else if (modalKind == ModalKind::Notice) {
            mh = pad * 2 + hdrH + px(12) + bodyH + px(16) + footBarH;
        } else if (isPrompt) {
            mh = pad * 2 + hdrH + px(10) + bodyH + px(14) + px(34) + px(16) + footBarH;
        } else {
            // Review modal: size cleanly to content up to 76% of window height
            float rowSum = px(12);
            for (const auto& ch : pkuChanges) {
                rowSum += std::max(px(30), measure_wrapped_h(ch.text, fWrapSmall, contentW - px(44)) + px(12));
            }
            float listH = std::min(std::max(px(120), rowSum), (float)winH * 0.50f);
            mh = pad * 2 + hdrH + px(24) + listH + px(14) + footBarH;
        }
        mh = std::min(mh, (float)winH - px(40));

        float mx0 = ((float)winW - mw) * 0.5f;
        float my0 = ((float)winH - mh) * 0.5f;
        D2D1_RECT_F mrc = { mx0, my0, mx0 + mw, my0 + mh };
        float mrad = px(14);

        // Multi-layer macOS soft drop shadow
        for (int s = 3; s >= 1; --s) {
            float off = px(s * 3.0f);
            fill_round({ mrc.left - off * 0.5f, mrc.top + off * 0.4f, mrc.right + off * 0.5f, mrc.bottom + off * 1.1f },
                       mrad + off * 0.4f, D2D1::ColorF(0, 0, 0, dark() ? 0.16f : 0.09f));
        }

        D2D1_COLOR_F mbg = dark() ? D2D1::ColorF(0.115f, 0.123f, 0.158f, 0.98f)
                                  : D2D1::ColorF(0.988f, 0.990f, 0.996f, 0.99f);
        fill_round(mrc, mrad, mbg);
        stroke_round(mrc, mrad, col.rim, 1.1f);

        // Clear underlying hit zones so clicks only target modal
        hits.clear();

        float x0 = mx0 + pad, x1 = mx0 + mw - pad;
        float y = my0 + pad;

        // Status icon badge + Title
        D2D1_COLOR_F badgeCol = (modalTone == 1) ? col.ok : (modalTone == 2) ? col.sun : col.acc;
        D2D1_COLOR_F badgeBg = badgeCol; badgeBg.a = dark() ? 0.20f : 0.15f;
        float br = px(11.0f), bcx = x0 + br, bcy = y + hdrH * 0.5f;
        {
            ID2D1SolidColorBrush* bgb = nullptr;
            rt->CreateSolidColorBrush(badgeBg, &bgb);
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bcx, bcy), br, br), bgb);
            bgb->Release();
        }
        std::wstring bGlyph = (modalTone == 1) ? L"✓" : (modalTone == 2) ? L"!" : (modalKind == ModalKind::Busy ? L"…" : L"✦");
        draw_text(bGlyph, fBtn, { bcx - br, bcy - br, bcx + br, bcy + br }, badgeCol, false);
        draw_text(modalTitle, fPanelTitle, { x0 + br * 2 + px(10), y, x1, y + hdrH }, col.fg, false);
        y += hdrH + px(12);

        float footTop = my0 + mh - pad - px(32);

        if (modalKind == ModalKind::Busy) {
            draw_text(modalBody, fWrapBody, { x0, y, x1, y + bodyH + px(4) }, col.mut, false);
            // Subtle progress track bar
            float py = y + bodyH + px(10);
            fill_round({ x0, py, x1, py + px(4) }, px(2), col.track);
            fill_round({ x0, py, x0 + contentW * 0.42f, py + px(4) }, px(2), col.acc);
        } else if (modalKind == ModalKind::Notice) {
            draw_text(modalBody, fWrapBody, { x0, y, x1, footTop - px(14) }, col.mut, false);
            draw_line(x0, footTop - px(12), x1, footTop - px(12), col.hairline, 1.0f);
            float bw = px(82), bh = px(30);
            D2D1_RECT_F okRc = { x1 - bw, footTop, x1, footTop + bh };
            int oIdx = add_hit(okRc, HitKind::ModalOk);
            fill_round(okRc, px(7), hoverIdx == oIdx ? col.priHov : col.priBg);
            draw_text(lang == "ko" ? L"확인" : lang == "zh" ? L"确定" : L"OK", fBtn, okRc, col.priInk, false);
        } else if (isPrompt) {
            draw_text(modalBody, fWrapBody, { x0, y, x1, y + bodyH + px(2) }, col.mut, false);
            y += bodyH + px(12);

            D2D1_RECT_F inpRc = { x0, y, x1, y + px(34) };
            add_hit(inpRc, HitKind::InputField, (int)EditTarget::ModalInput);
            fill_round(inpRc, px(8), col.sunk);
            stroke_round(inpRc, px(8), col.acc, 1.2f);
            if (editTarget != EditTarget::ModalInput) {
                std::wstring hint = (modalKind == ModalKind::PromptUser)
                    ? (lang == "ko" ? L"예: 2300012345 (클릭하여 입력)" : lang == "zh" ? L"如 2300012345（点击输入）" : L"e.g. 2300012345 (click to type)")
                    : (lang == "ko" ? L"메일로 받은 인증번호 입력" : lang == "zh" ? L"请输入邮件收到的验证码" : L"Enter verification code from email");
                draw_text(modalDraft.empty() ? hint : modalDraft, fBody,
                          { inpRc.left + px(11), inpRc.top, inpRc.right - px(8), inpRc.bottom },
                          modalDraft.empty() ? col.dim : col.fg, false);
            }

            draw_line(x0, footTop - px(12), x1, footTop - px(12), col.hairline, 1.0f);
            float bw = px(78), bh = px(30);
            D2D1_RECT_F clsRc = { x1 - bw, footTop, x1, footTop + bh };
            D2D1_RECT_F okRc  = { clsRc.left - bw - px(8), footTop, clsRc.left - px(8), footTop + bh };
            int cIdx = add_hit(clsRc, HitKind::ModalCancel);
            int oIdx = add_hit(okRc, HitKind::ModalOk);
            fill_round(clsRc, px(7), hoverIdx == cIdx ? col.bd : col.track);
            draw_text(lang == "ko" ? L"취소" : lang == "zh" ? L"取消" : L"Cancel", fBtn, clsRc, col.mut, false);
            fill_round(okRc, px(7), hoverIdx == oIdx ? col.priHov : col.priBg);
            draw_text(lang == "ko" ? L"확인" : lang == "zh" ? L"确定" : L"OK", fBtn, okRc, col.priInk, false);
        } else if (isReview) {
            std::wstring sub = (lang == "ko") ? (L"학교에서 받은 과목 " + std::to_wstring(pkuReceived) + L"개 · 체크한 항목만 적용 (Ctrl+Z로 되돌리기 가능)")
                             : (lang == "zh") ? (L"从学校获取到 " + std::to_wstring(pkuReceived) + L" 门课 · 仅应用勾选项目（支持 Ctrl+Z 撤销）")
                             : (L"Received " + std::to_wstring(pkuReceived) + L" courses · Checked items apply (Ctrl+Z undoes)");
            draw_text(sub, fSmall, { x0, y - px(4), x1, y + px(16) }, col.mut, false);
            y += px(20);

            float listTop = y, listBot = footTop - px(14);
            D2D1_RECT_F listRc = { x0, listTop, x1, listBot };
            fill_round(listRc, px(9), col.sunk);
            stroke_round(listRc, px(9), col.hairline, 0.8f);

            // Compute exact wrapped row heights
            std::vector<float> rowHs(pkuChanges.size());
            float totalH = px(8);
            float txtW = (x1 - x0) - px(46);
            for (size_t i = 0; i < pkuChanges.size(); ++i) {
                rowHs[i] = std::max(px(30), measure_wrapped_h(pkuChanges[i].text, fWrapSmall, txtW) + px(12));
                totalH += rowHs[i];
            }
            float viewH = listBot - listTop;
            float maxScr = std::max(0.0f, totalH - viewH);
            reviewScroll = std::max(0.0f, std::min(reviewScroll, maxScr));

            D2D1_RECT_F lclip = { listRc.left + 2, listRc.top + 2, listRc.right - 2, listRc.bottom - 2 };
            rt->PushAxisAlignedClip(lclip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            activeClip = lclip; hasClip = true;
            float ry = listTop + px(4) - reviewScroll;
            for (size_t i = 0; i < pkuChanges.size(); ++i) {
                float rh = rowHs[i];
                if (ry + rh >= listTop && ry <= listBot) {
                    D2D1_RECT_F rrc = { x0 + px(5), ry, x1 - px(9), ry + rh };
                    int rIdx = add_hit(rrc, HitKind::ReviewToggle, (int)i);
                    if (hoverIdx == rIdx) fill_round(rrc, px(6), col.track);
                    D2D1_COLOR_F chkCol = (pkuChanges[i].kind == "gone") ? col.sun : (pkuChanges[i].kind == "exam" ? col.ok : col.acc);
                    draw_checkbox(rrc.left + px(13), ry + px(15), px(5.5f),
                                  pkuChanges[i].on ? chkCol : col.mut, pkuChanges[i].on, true, hoverIdx == rIdx);
                    draw_text(pkuChanges[i].text, fWrapSmall, { rrc.left + px(28), ry + px(6), rrc.right - px(6), ry + rh - px(4) },
                              pkuChanges[i].on ? col.fg : col.mut, false);
                    if (i + 1 < pkuChanges.size()) {
                        draw_line(rrc.left + px(28), ry + rh, rrc.right - px(6), ry + rh, col.hairline, 0.7f);
                    }
                }
                ry += rh;
            }
            hasClip = false;
            rt->PopAxisAlignedClip();

            if (maxScr > 2.0f) {
                float th = std::max(px(24), viewH * (viewH / totalH));
                float ty = listTop + px(4) + (viewH - px(8) - th) * (reviewScroll / maxScr);
                fill_round({ listRc.right - px(5), ty, listRc.right - px(2), ty + th }, px(1.5f), col.bd);
            }

            float bh = px(30);
            float sw = px(68), bwC = px(74), bwA = px(92);
            D2D1_RECT_F allRc = { x0, footTop, x0 + sw, footTop + bh };
            D2D1_RECT_F nonRc = { allRc.right + px(6), footTop, allRc.right + px(6) + sw, footTop + bh };
            D2D1_RECT_F clsRc = { x1 - bwC, footTop, x1, footTop + bh };
            D2D1_RECT_F appRc = { clsRc.left - bwA - px(8), footTop, clsRc.left - px(8), footTop + bh };
            int aIdx = add_hit(allRc, HitKind::ReviewAll);
            int nIdx = add_hit(nonRc, HitKind::ReviewNone);
            int cIdx = add_hit(clsRc, HitKind::ModalCancel);
            int apIdx = add_hit(appRc, HitKind::ReviewApply);
            fill_round(allRc, px(7), hoverIdx == aIdx ? col.bd : col.track);
            draw_text(lang == "ko" ? L"전체 선택" : lang == "zh" ? L"全选" : L"Select all", fSmallBold, allRc, col.mut, false);
            fill_round(nonRc, px(7), hoverIdx == nIdx ? col.bd : col.track);
            draw_text(lang == "ko" ? L"전체 해제" : lang == "zh" ? L"全不选" : L"None", fSmallBold, nonRc, col.mut, false);
            fill_round(clsRc, px(7), hoverIdx == cIdx ? col.bd : col.track);
            draw_text(lang == "ko" ? L"취소" : lang == "zh" ? L"取消" : L"Cancel", fBtn, clsRc, col.mut, false);
            fill_round(appRc, px(7), hoverIdx == apIdx ? col.priHov : col.priBg);
            draw_text(lang == "ko" ? L"선택 적용" : lang == "zh" ? L"应用所选" : L"Apply", fBtn, appRc, col.priInk, false);
        }
    }

    // ---------- Interaction ----------
    int find_hit(float x, float y) const {
        for (int i = (int)hits.size() - 1; i >= 0; --i) {
            const auto& r = hits[i].rc;
            if (x >= r.left && x <= r.right && y >= r.top && y <= r.bottom) return i;
        }
        return -1;
    }

    void shift_month(int delta) {
        shownM += delta;
        while (shownM > 12) { shownM -= 12; ++shownY; }
        while (shownM < 1)  { shownM += 12; --shownY; }
        render();
    }

    void resize_window() {
        compute_window_size();
        init_fonts();
        RECT wr; GetWindowRect(hwnd, &wr);
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        int nx = std::max(0, std::min((int)wr.left, std::max(0, sw - winW)));
        int ny = std::max(0, std::min((int)wr.top,  std::max(0, sh - winH)));
        SetWindowPos(hwnd, nullptr, nx, ny, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);
        render();
    }

    void handle_click(int idx, bool rightClick = false) {
        if (idx < 0 || idx >= (int)hits.size()) return;
        HitZone hz = hits[idx];
        close_edit(true);

        if (pickerOpen) {
            if (hz.kind == HitKind::PickerPrev) { if (--pickerM < 1) { pickerM = 12; --pickerY; } render(); return; }
            if (hz.kind == HitKind::PickerNext) { if (++pickerM > 12) { pickerM = 1; ++pickerY; } render(); return; }
            if (hz.kind == HitKind::PickerDay)  { store.set_exam_date(pickerCourse, pickerKind, hz.dt); pickerOpen = false; savedFlashTick = GetTickCount(); render(); return; }
            if (hz.kind == HitKind::PickerClear){ store.set_exam_date(pickerCourse, pickerKind, {}); pickerOpen = false; savedFlashTick = GetTickCount(); render(); return; }
            if (hz.kind == HitKind::PickerClose){ pickerOpen = false; render(); return; }
            pickerOpen = false;
        }

        switch (hz.kind) {
        case HitKind::HeaderBtn:
            if (hz.i1 == 1) shift_month(-1);
            else if (hz.i1 == 2) { shownY = today.y; shownM = today.m; selected = today; rangeTo = {}; render(); }
            else if (hz.i1 == 3) shift_month(1);
            else if (hz.i1 == 4) { view = "cal"; panelMode = "day"; panelScroll = 0; save_conf(); render(); }
            else if (hz.i1 == 5) { view = "tt";  panelMode = "day"; panelScroll = 0; load_tt_draft(); save_conf(); render(); }
            else if (hz.i1 == 10) { panelMode = (panelMode == "settings") ? "day" : "settings"; panelScroll = 0; render(); }
            break;
        case HitKind::CalDay:
            if (GetKeyState(VK_SHIFT) & 0x8000) { rangeTo = hz.dt; }
            else { selected = hz.dt; shownY = hz.dt.y; shownM = hz.dt.m; rangeTo = {}; }
            if (panelMode == "settings") panelMode = "day";
            panelScroll = 0;
            render();
            break;
        case HitKind::EventCheck:
            if (rightClick) store.cycle_event_color(hz.dt, (size_t)hz.i1);
            else store.toggle_event_done(hz.dt, (size_t)hz.i1);
            render();
            break;
        case HitKind::EventEdit:
            begin_edit(EditTarget::InlineEvent, hz.rc, u8_to_w(hz.s1), hz.i1, "", "", hz.dt);
            break;
        case HitKind::EventDel:
            store.delete_event(hz.dt, (size_t)hz.i1);
            render();
            break;
        case HitKind::SeriesCheck:
            store.toggle_series_done((size_t)hz.i1, hz.dt);
            render();
            break;
        case HitKind::SeriesDel:
            store.delete_series((size_t)hz.i1, hz.dt, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
            render();
            break;
        case HitKind::ExamCheck:
            store.toggle_exam(hz.s1, hz.s2);
            render();
            break;
        case HitKind::ExamGoto:
            for (const auto& kv : store.tt.obj) {
                auto items = model::cell_items(store.tt, kv.first);
                if (!items.empty() && items[0].get("title").as_str() == hz.s1) {
                    int d=0, p=1; std::sscanf(kv.first.c_str(), "%d-%d", &d, &p);
                    ttDay = d; ttPeriod = p; view = "tt"; panelMode = "day"; load_tt_draft(); render(); break;
                }
            }
            break;
        case HitKind::Swatch:
            activeColor = hz.s1; save_conf(); render();
            break;
        case HitKind::RepeatBtn:
            repeatIdx = (repeatIdx + 1) % 4; render();
            break;
        case HitKind::InputField: {
            EditTarget tgt = (EditTarget)hz.i1;
            std::wstring initTxt;
            if (tgt == EditTarget::NewEvent) initTxt = inputDraft;
            else if (tgt == EditTarget::ModalInput) initTxt = modalDraft;
            else if (tgt == EditTarget::TtTitle || tgt == EditTarget::TtRoom || tgt == EditTarget::TtWeeks) initTxt = u8_to_w(hz.s1);
            else if (tgt == EditTarget::ExamTime) {
                std::string tv = store.courses.get(hz.s1).get(hz.s2 + "_time").as_str();
                initTxt = i18n::note_out(store.lang(), u8_to_w(tv));
            } else if (tgt == EditTarget::CustomDdlName || tgt == EditTarget::CustomDdlTime) {
                const auto& cust = store.courses.get(hz.s1).get("custom");
                if (cust.is_array()) for (const auto& c : cust.arr) if (c.get("id").as_str() == hz.s2) {
                    initTxt = (tgt == EditTarget::CustomDdlName) ? u8_to_w(c.get("name").as_str())
                                                                 : i18n::note_out(store.lang(), u8_to_w(c.get("time").as_str()));
                }
            }
            begin_edit(tgt, hz.rc, initTxt, 0, hz.s1, hz.s2);
            break;
        }
        case HitKind::AddBtn: {
            std::string u8 = model::trim(w_to_u8(inputDraft));
            inputDraft.clear();
            add_new_event_or_series(u8);
            render();
            break;
        }
        case HitKind::UpcomingHeader:
            panelMode = (panelMode == "upcoming") ? "day" : "upcoming";
            panelScroll = 0;
            render();
            break;
        case HitKind::UpcomingRow:
            selected = hz.dt; shownY = hz.dt.y; shownM = hz.dt.m;
            panelMode = "day"; panelScroll = 0;
            render();
            break;
        case HitKind::TtWeekChip:
            ttDraftWeek = hz.s1;
            if (!ttDraftTitle.empty() && !ttAddingAlt && ttMulti.empty()) {
                store.save_class(current_tt_keys(), ttDraftTitle, ttDraftRoom, ttDraftWeek, ttDraftWeeks, ttDraftColor, false);
                savedFlashTick = GetTickCount();
            }
            render();
            break;
        case HitKind::TtColorSwatch:
            ttDraftColor = hz.s1;
            if (!ttDraftTitle.empty() && !ttAddingAlt && ttMulti.empty()) {
                store.save_class(current_tt_keys(), ttDraftTitle, ttDraftRoom, ttDraftWeek, ttDraftWeeks, ttDraftColor, false);
                savedFlashTick = GetTickCount();
            }
            render();
            break;
        case HitKind::TtAddBtn:
            commit_tt_new();
            render();
            break;
        case HitKind::TtDelBtn:
            store.delete_class(current_tt_keys());
            load_tt_draft();
            render();
            break;
        case HitKind::TtAddAltBtn:
            ttAddingAlt = true;
            ttDraftTitle.clear(); ttDraftRoom.clear(); ttDraftWeeks.clear();
            render();
            break;
        case HitKind::ExamDateBtn:
            pickerOpen = true; pickerCourse = hz.s1; pickerKind = hz.s2;
            pickerY = today.y; pickerM = today.m;
            render();
            break;
        case HitKind::CustomDdlAdd:
            store.add_custom_ddl(hz.s1);
            panelScroll = std::max(0.0f, panelContentH - (panelCardRc.bottom - panelCardRc.top) + px(70));
            render();
            break;
        case HitKind::CustomDdlDel:
            store.del_custom_ddl(hz.s1, hz.s2);
            render();
            break;
        case HitKind::SettingBtn:
            if (hz.s1 == "lang")  { store.conf["lang"] = hz.s2; init_fonts(); save_conf(); render(); }
            else if (hz.s1 == "theme") { theme = hz.s2; save_conf(); render(); }
            else if (hz.s1 == "glass") { glass = hz.s2; save_conf(); render(); }
            else if (hz.s1 == "size") {
                int v = std::atoi(hz.s2.c_str());
                if (v < 0) { compact = true; view = "cal"; }
                else { compact = false; sizeIdx = v; }
                save_conf();
                resize_window();
            }
            break;
        case HitKind::SettingToggle:
            if (hz.s1 == "weekend_tt") { weekendTt = !weekendTt; save_conf(); render(); }
            else if (hz.s1 == "week_ranges") { weekRanges = !weekRanges; save_conf(); render(); }
            else if (hz.s1 == "autostart") { features::set_autostart(!features::autostart_enabled()); render(); }
            else if (hz.s1 == "upd_check") { updateCheck = !updateCheck; save_conf(); render(); }
            break;
        case HitKind::WeekStep: {
            int n = store.week_no(today);
            if (n < 1 || n > 30) n = store.is_odd_week(today, today) ? 1 : 2;
            else n = std::max(1, std::min(30, n + hz.i1));
            Date w1 = model::add_days(model::monday_of(today), -7 * (n - 1));
            store.conf["week1"] = model::to_iso(w1);
            store.conf["week_anchor"] = model::to_iso(w1);
            save_conf();
            render();
            break;
        }
        case HitKind::PkuImport:
            start_pku_import();
            break;
        case HitKind::ModalOk:
            if (modalKind == ModalKind::Notice) { modalKind = ModalKind::None; render(); }
            else if (modalKind == ModalKind::PromptUser || modalKind == ModalKind::PromptCode) { submit_pku_prompt(); }
            break;
        case HitKind::ModalCancel:
            modalKind = ModalKind::None;
            render();
            break;
        case HitKind::ReviewToggle:
            if (hz.i1 >= 0 && hz.i1 < (int)pkuChanges.size()) { pkuChanges[hz.i1].on = !pkuChanges[hz.i1].on; render(); }
            break;
        case HitKind::ReviewAll:
            for (auto& c : pkuChanges) c.on = true;
            render();
            break;
        case HitKind::ReviewNone:
            for (auto& c : pkuChanges) c.on = false;
            render();
            break;
        case HitKind::ReviewApply: {
            bool enWr = false;
            pku::apply_pku_changes(store, pkuChanges, enWr);
            if (enWr) weekRanges = true;
            modalKind = ModalKind::None;
            load_tt_draft();
            render();
            break;
        }
        case HitKind::ExportIcs:   features::export_ics_dialog(hwnd, store, today); break;
        case HitKind::BackupOut:   features::export_backup_dialog(hwnd, store); break;
        case HitKind::BackupIn:    if (features::import_backup_dialog(hwnd, store)) { load_tt_draft(); render(); } break;
        case HitKind::OpenData:    ShellExecuteW(nullptr, L"open", store.data_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
        case HitKind::OpenRelease: ShellExecuteW(nullptr, L"open", L"https://github.com/HANSEIDON/DeskCal/releases/latest", nullptr, nullptr, SW_SHOWNORMAL); break;
        case HitKind::QuitApp:     save_conf(); PostQuitMessage(0); break;
        default: break;
        }
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        DeskCalApp* app = reinterpret_cast<DeskCalApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            app = reinterpret_cast<DeskCalApp*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
            return TRUE;
        }
        if (!app) return DefWindowProcW(hwnd, msg, wp, lp);

        switch (msg) {
        case WM_APP + 1: {
            std::wstring* initTxt = reinterpret_cast<std::wstring*>(lp);
            if (initTxt) { app->open_edit_now(*initTxt); delete initTxt; }
            return 0;
        }
        case WM_APP + 2:
            app->render();
            return 0;
        case WM_APP + 3:
            app->on_pku_async_done();
            return 0;
        case WM_TIMER:
            if (wp == 1) app->pin.sync_z();
            else if (wp == 2) {
                Date now = model::today_local();
                if (now != app->today || app->view == "tt") { app->today = now; app->render(); }
            }
            return 0;
        case WM_LBUTTONDOWN: {
            float x = (float)GET_X_LPARAM(lp), y = (float)GET_Y_LPARAM(lp);
            int idx = app->find_hit(x, y);
            if (idx != -1 && app->hits[idx].kind == HitKind::TtCell && !app->pickerOpen) {
                int di = app->hits[idx].i1, p = app->hits[idx].i2;
                app->close_edit(true);
                app->panelMode = "day"; app->panelScroll = 0;
                bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                if (ctrl) {
                    if (app->ttMulti.empty()) app->ttMulti.insert({app->ttDay, app->ttPeriod});
                    if (app->ttMulti.count({di, p})) app->ttMulti.erase({di, p});
                    else app->ttMulti.insert({di, p});
                    if (app->ttMulti.empty()) app->ttMulti.insert({di, p});
                    app->ttDay = di; app->ttPeriod = p; app->ttBase = app->ttMulti;
                    if (app->ttMulti.size() <= 1) app->ttMulti.clear();
                } else {
                    for (const auto& s : app->ttStacks) {
                        if (s.di == di && p >= s.p && p < s.p + s.span &&
                            (x > s.front.right || y > s.front.bottom) && x <= s.full.right && y <= s.full.bottom) {
                            app->bring_front(std::to_string(di) + "-" + std::to_string(p), true);
                            break;
                        }
                    }
                    app->ttDay = di; app->ttPeriod = p;
                    app->ttMulti.clear(); app->ttBase.clear();
                }
                app->load_tt_draft();
                app->ttAnchor = {di, p}; app->ttHasAnchor = true; app->ttDragging = false;
                app->ttPressPt = { (LONG)x, (LONG)y };
                SetCapture(hwnd);
                app->render();
                return 0;
            }
            if (idx != -1) { app->handle_click(idx, false); return 0; }
            if (app->pickerOpen) { app->pickerOpen = false; app->render(); return 0; }
            app->close_edit(true);
            app->dragging = true; app->pin.dragging = true;
            SetCapture(hwnd);
            GetCursorPos(&app->dragStartScreen);
            RECT wr; GetWindowRect(hwnd, &wr);
            app->dragStartWin = { wr.left, wr.top };
            return 0;
        }
        case WM_RBUTTONUP: {
            if (app->modalKind != DeskCalApp::ModalKind::None) return 0;
            if (app->pickerOpen) { app->pickerOpen = false; app->render(); return 0; }
            float x = (float)GET_X_LPARAM(lp), y = (float)GET_Y_LPARAM(lp);
            int idx = app->find_hit(x, y);
            if (idx != -1 && app->hits[idx].kind == HitKind::EventCheck) {
                app->handle_click(idx, true);
                return 0;
            }
            app->panelMode = (app->panelMode == "settings") ? "day" : "settings";
            app->panelScroll = 0;
            app->render();
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!app->trackingMouse) {
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                app->trackingMouse = true;
            }
            float x = (float)GET_X_LPARAM(lp), y = (float)GET_Y_LPARAM(lp);
            if (app->ttHasAnchor) {
                float need = std::max(app->px(10), std::min(app->ttCw, app->ttCh) * 0.35f);
                if (!app->ttDragging && std::max(std::fabs(x - app->ttPressPt.x), std::fabs(y - app->ttPressPt.y)) < need) return 0;
                app->ttDragging = true;
                int cd = 0, cp = 1;
                if (app->tt_cell_at(x, y, true, cd, cp)) {
                    std::set<std::pair<int,int>> sel = app->ttBase;
                    for (int dd = std::min(app->ttAnchor.first, cd); dd <= std::max(app->ttAnchor.first, cd); ++dd)
                        for (int pp = std::min(app->ttAnchor.second, cp); pp <= std::max(app->ttAnchor.second, cp); ++pp)
                            sel.insert({dd, pp});
                    std::set<std::pair<int,int>> nxt = (sel.size() > 1) ? sel : std::set<std::pair<int,int>>{};
                    if (nxt != app->ttMulti) { app->ttMulti = nxt; app->render(); }
                }
                return 0;
            }
            if (app->dragging) {
                POINT cur; GetCursorPos(&cur);
                SetWindowPos(hwnd, nullptr, app->dragStartWin.x + (cur.x - app->dragStartScreen.x),
                             app->dragStartWin.y + (cur.y - app->dragStartScreen.y), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            int nh = app->find_hit(x, y);
            if (nh != app->hoverIdx) { app->hoverIdx = nh; app->render(); }
            return 0;
        }
        case WM_MOUSELEAVE:
            app->trackingMouse = false;
            if (app->hoverIdx != -1) { app->hoverIdx = -1; app->render(); }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                LPCTSTR cur = IDC_ARROW;
                if (app->hoverIdx >= 0 && app->hoverIdx < (int)app->hits.size()) {
                    auto k = app->hits[app->hoverIdx].kind;
                    cur = (k == HitKind::InputField || k == HitKind::EventEdit) ? IDC_IBEAM : IDC_HAND;
                }
                SetCursor(LoadCursor(nullptr, cur));
                return TRUE;
            }
            break;
        case WM_LBUTTONUP:
            if (app->ttHasAnchor) { app->ttHasAnchor = false; app->ttDragging = false; ReleaseCapture(); return 0; }
            if (app->dragging) { app->dragging = false; app->pin.dragging = false; ReleaseCapture(); app->save_conf(); }
            return 0;
        case WM_MOUSEWHEEL: {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd, &pt);
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (app->modalKind == DeskCalApp::ModalKind::Review) {
                app->reviewScroll = std::max(0.0f, app->reviewScroll + (delta > 0 ? -app->px(28) : app->px(28)));
                app->render();
                return 0;
            }
            if (app->modalKind != DeskCalApp::ModalKind::None) return 0;
            if (pt.x >= app->panelCardRc.left && pt.x <= app->panelCardRc.right &&
                pt.y >= app->panelCardRc.top && pt.y <= app->panelCardRc.bottom) {
                bool ttFooter = (app->panelMode == "day" && app->view == "tt" && !app->compact);
                float footH = ttFooter ? app->px(48) : 0.0f;
                float viewH = (app->panelCardRc.bottom - app->panelCardRc.top) - footH;
                float maxScr = std::max(0.0f, app->panelContentH - viewH);
                if (maxScr > 0) {
                    app->panelScroll = std::max(0.0f, std::min(maxScr, app->panelScroll + (delta > 0 ? -app->px(36) : app->px(36))));
                    app->render();
                }
                return 0;
            }
            if (app->view == "cal" && !app->compact) {
                LARGE_INTEGER freq, t0, t1;
                QueryPerformanceFrequency(&freq);
                QueryPerformanceCounter(&t0);
                double nowSec = (double)t0.QuadPart / (double)freq.QuadPart;
                int way = app->wheelGesture.feed(nowSec, delta);
                if (way != 0) {
                    app->shift_month(-way);
                    QueryPerformanceCounter(&t1);
                    double elapsed = (double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
                    app->wheelGesture.stall = std::max(0.02, elapsed);
                }
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                if (app->pickerOpen) { app->pickerOpen = false; app->render(); return 0; }
                if (app->modalKind != DeskCalApp::ModalKind::None && app->modalKind != DeskCalApp::ModalKind::Busy) {
                    app->modalKind = DeskCalApp::ModalKind::None;
                    app->render();
                    return 0;
                }
            }
            if (wp == VK_RETURN && app->modalKind == DeskCalApp::ModalKind::Notice) {
                app->modalKind = DeskCalApp::ModalKind::None;
                app->render();
                return 0;
            }
            if ((GetKeyState(VK_CONTROL) & 0x8000) && (wp == 'Z' || wp == 'z')) {
                if (app->modalKind == DeskCalApp::ModalKind::None && app->store.undo()) {
                    app->load_tt_draft();
                    app->render();
                }
                return 0;
            }
            return 0;
        case WM_CTLCOLOREDIT: {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, app->dark() ? RGB(240, 243, 249) : RGB(28, 32, 41));
            COLORREF bg = app->dark() ? RGB(42, 46, 58) : RGB(236, 238, 243);
            SetBkColor(hdc, bg);
            if (app->editBrush) DeleteObject(app->editBrush);
            app->editBrush = CreateSolidBrush(bg);
            return reinterpret_cast<LRESULT>(app->editBrush);
        }
        case WM_DESTROY:
            if (app->editFont) { DeleteObject(app->editFont); app->editFont = nullptr; }
            if (app->editBrush) { DeleteObject(app->editBrush); app->editBrush = nullptr; }
            app->release_fonts();
            if (app->dashedStroke) { app->dashedStroke->Release(); app->dashedStroke = nullptr; }
            if (app->rt) { app->rt->Release(); app->rt = nullptr; }
            if (app->notoCol) { app->notoCol->Release(); app->notoCol = nullptr; }
            if (app->dw) { app->dw->Release(); app->dw = nullptr; }
            if (app->d2d) { app->d2d->Release(); app->d2d = nullptr; }
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int) {
    using FnDpi = BOOL(WINAPI*)(HANDLE);
    if (auto fn = reinterpret_cast<FnDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"))) {
        fn(reinterpret_cast<HANDLE>(-4)); // PER_MONITOR_AWARE_V2
    } else {
        SetProcessDPIAware();
    }
    HANDLE hMutex = CreateMutexW(nullptr, FALSE, L"DeskCalNative_SingleInstance_V2");
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"DeskCalNativeV2", L"DeskCal");
        if (existing) {
            ShowWindow(existing, SW_SHOW);
            SetForegroundWindow(existing);
        }
        CloseHandle(hMutex);
        return 0;
    }
    DeskCalApp app;
    if (!app.init(hInst)) { if (hMutex) CloseHandle(hMutex); return 1; }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
