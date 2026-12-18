#pragma once
// Win32 Desktop Z-order pinning (Win+D safe), single-instance mutex, and autostart registry.
// Exact behavioral parity with DeskCal v1.3.3.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <string>

namespace desktop {

inline std::wstring win_class(HWND h) {
    wchar_t buf[128] = {};
    if (h) GetClassNameW(h, buf, 127);
    return buf;
}

inline bool is_desk_surface(const std::wstring& cls) {
    return cls == L"Progman" || cls == L"WorkerW";
}

inline bool is_shell_class(const std::wstring& cls) {
    return is_desk_surface(cls) || cls == L"Shell_TrayWnd" || cls == L"Shell_SecondaryTrayWnd" ||
           cls == L"NotifyIconOverflowWindow" || cls == L"TopLevelWindowForOverflowXamlIsland" ||
           cls == L"Windows.UI.Core.CoreWindow" || cls == L"#32768";
}

inline bool is_cloaked(HWND h) {
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
        return cloaked != 0;
    }
    return false;
}

struct DesktopPin {
    HWND hwnd = nullptr;
    bool pinned = true;
    bool topmost = false;
    bool dragging = false;
    std::string z_state = "startup"; // startup, active, bottom, showdesk
    HWND fg_start = nullptr;
    DWORD summon_tick = 0;

    static constexpr UINT SWP_KEEP = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;

    bool owns(HWND h) const {
        if (!h) return false;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        return pid == GetCurrentProcessId();
    }

    bool is_below(HWND other) const {
        HWND h = GetWindow(hwnd, GW_HWNDPREV);
        int n = 0;
        while (h && n < 3000) {
            if (h == other) return true;
            h = GetWindow(h, GW_HWNDPREV);
            ++n;
        }
        return false;
    }

    HWND is_covered_by_desktop() const {
        static const wchar_t* names[] = { L"Progman", L"WorkerW" };
        for (auto* name : names) {
            HWND h = FindWindowW(name, nullptr);
            while (h) {
                if (IsWindowVisible(h) && is_below(h)) return h;
                h = FindWindowExW(nullptr, h, name, nullptr);
            }
        }
        return nullptr;
    }

    void raise_above_desktop(HWND desk) {
        SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_KEEP);
        if (!desk || is_below(desk)) {
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_KEEP);
            topmost = true;
        }
        z_state = "showdesk";
    }

    void lower_to_desktop() {
        if (topmost) {
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_KEEP);
            topmost = false;
        }
        SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_KEEP);
        HWND desk = is_covered_by_desktop();
        if (desk) {
            HWND above = GetWindow(desk, GW_HWNDPREV);
            SetWindowPos(hwnd, above ? above : HWND_TOP, 0, 0, 0, 0, SWP_KEEP);
        }
        z_state = "bottom";
    }

    void sync_z() {
        if (!pinned || dragging || !hwnd) return;
        HWND fg = GetForegroundWindow();
        std::wstring cls = win_class(fg);
        bool is_desk_shell = (!fg) || owns(fg) || is_shell_class(cls);

        if (z_state == "showdesk") {
            if (fg && !is_desk_shell && IsWindowVisible(fg) && !is_cloaked(fg)) {
                lower_to_desktop();
            }
            return;
        }
        if (fg && owns(fg)) {
            z_state = "active";
            return;
        }
        if (z_state == "startup") {
            if (!fg_start) fg_start = fg;
            if (fg == fg_start || GetTickCount() - summon_tick < 2000) {
                fg_start = fg;
                return;
            }
        }
        HWND cover = nullptr;
        if (is_desk_surface(cls) && is_below(fg)) cover = fg;
        else if (is_desk_shell) cover = is_covered_by_desktop();

        if (cover) {
            raise_above_desktop(cover);
            return;
        }
        if (z_state != "bottom") {
            lower_to_desktop();
        }
    }
};

} // namespace desktop
