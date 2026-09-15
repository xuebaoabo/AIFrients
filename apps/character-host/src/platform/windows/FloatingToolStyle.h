#pragma once

#include "platform/windows/RuntimeUiTheme.h"
#include "platform/windows/FloatingToolVisuals.h"

#include <dwmapi.h>
#include <imm.h>

// Shared by the native floating tools.
namespace FloatingToolStyle
{
constexpr COLORREF Paper = FloatingToolVisuals::PaperColor;
constexpr COLORREF Surface = FloatingToolVisuals::InputColor;
constexpr COLORREF Ink = FloatingToolVisuals::InkColor;

inline HFONT Font(UINT dpi, int size, int weight = FW_NORMAL) noexcept
{
    return CreateFontW(-RuntimeUiTheme::Scale(size, dpi), 0, 0, 0, weight,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
}

inline void Decorate(HWND window) noexcept
{
    const DWM_WINDOW_CORNER_PREFERENCE preference = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE,
        &preference, sizeof(preference));
    // The visual renderer owns the outline and a per-pixel soft shadow. Avoid
    // adding Windows' grey rectangular frame around the notebook silhouette.
    const DWMNCRENDERINGPOLICY policy = DWMNCRP_DISABLED;
    DwmSetWindowAttribute(window, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    const COLORREF border = DWMWA_COLOR_NONE;
    DwmSetWindowAttribute(window, DWMWA_BORDER_COLOR, &border, sizeof(border));
}

inline RECT WorkArea(HWND window) noexcept
{
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &monitor.rcWork, 0);
    return monitor.rcWork;
}

inline void Place(HWND window, const RECT& anchor, const RECT& work,
    UINT dpi, int widthDip, int heightDip, bool topmost) noexcept
{
    const int width = std::min(RuntimeUiTheme::Scale(widthDip, dpi),
        static_cast<int>(work.right - work.left));
    const int height = std::min(RuntimeUiTheme::Scale(heightDip, dpi),
        static_cast<int>(work.bottom - work.top));
    const int gap = RuntimeUiTheme::Scale(12, dpi);
    int x = static_cast<int>(anchor.right) + gap;
    if (x + width > work.right) x = static_cast<int>(anchor.left) - width - gap;
    x = std::clamp(x, static_cast<int>(work.left), static_cast<int>(work.right) - width);
    const int y = std::clamp(static_cast<int>(anchor.bottom) - height,
        static_cast<int>(work.top), static_cast<int>(work.bottom) - height);
    SetWindowPos(window, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        x, y, width, height, SWP_NOACTIVATE);
}

inline void Clamp(HWND window) noexcept
{
    if (!window) return;
    RECT bounds{};
    GetWindowRect(window, &bounds);
    const auto work = WorkArea(window);
    if (work.right <= work.left || work.bottom <= work.top) return;
    const LONG width = std::min(bounds.right - bounds.left, work.right - work.left);
    const LONG height = std::min(bounds.bottom - bounds.top, work.bottom - work.top);
    SetWindowPos(window, nullptr,
        std::clamp(bounds.left, work.left, work.right - width),
        std::clamp(bounds.top, work.top, work.bottom - height), width, height,
        SWP_NOACTIVATE | SWP_NOZORDER);
}

inline bool ImeActive(HWND input) noexcept
{
    const HIMC context = ImmGetContext(input);
    if (!context) return false;
    const bool active = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0) > 0
        || ImmGetCandidateListW(context, 0, nullptr, 0) > 0;
    ImmReleaseContext(input, context);
    return active;
}

// Borderless list boxes do not provide stock wheel scrolling without
// WS_VSCROLL. Keep that chrome hidden and drive their native top index instead.
inline void ScrollListWheel(HWND list, WPARAM wheel, int& remainder) noexcept
{
    remainder += GET_WHEEL_DELTA_WPARAM(wheel);
    const int steps = remainder / WHEEL_DELTA;
    remainder %= WHEEL_DELTA;
    if (!steps) return;
    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    RECT r{}; GetClientRect(list, &r);
    const int row = static_cast<int>(SendMessageW(list, LB_GETITEMHEIGHT, 0, 0));
    const int page = std::max(1, static_cast<int>(r.bottom) / std::max(1, row));
    const int count = static_cast<int>(SendMessageW(list, LB_GETCOUNT, 0, 0));
    const int top = static_cast<int>(SendMessageW(list, LB_GETTOPINDEX, 0, 0));
    const int distance = lines == WHEEL_PAGESCROLL ? page : static_cast<int>(std::min(lines, 100U));
    SendMessageW(list, LB_SETTOPINDEX, std::clamp(top - steps * distance, 0, std::max(0, count - page)), 0);
    InvalidateRect(list, nullptr, FALSE);
}

}
