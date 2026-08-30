#include "presentation/FloatingPresentation.h"

#include "platform/windows/CharacterWindow.h"
#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <system_error>

namespace
{
constexpr unsigned int FloatingMarginDip = 32;

int ScaleDip(unsigned int valueDip, unsigned int dpi)
{
    return MulDiv(static_cast<int>(valueDip), static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

RECT GetFloatingBounds(
    CharacterWindow& window,
    unsigned int widthDip,
    unsigned int heightDip)
{
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    const HMONITOR primaryMonitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (!GetMonitorInfoW(primaryMonitor, &monitorInfo))
    {
        const DWORD error = GetLastError();
        DesktopPresentationDebugLog::WriteWin32Failure(L"GetMonitorInfoW", error);
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "GetMonitorInfoW for FloatingPresentation failed");
    }

    const unsigned int dpi = window.GetDpi();
    const int widthPx = ScaleDip(widthDip, dpi);
    const int heightPx = ScaleDip(heightDip, dpi);
    const int marginPx = ScaleDip(FloatingMarginDip, dpi);
    return RECT{
        monitorInfo.rcWork.right - widthPx - marginPx,
        monitorInfo.rcWork.bottom - heightPx - marginPx,
        monitorInfo.rcWork.right - marginPx,
        monitorInfo.rcWork.bottom - marginPx};
}
}

FloatingPresentation::FloatingPresentation(
    unsigned int widthDip,
    unsigned int heightDip)
    : widthDip_(widthDip),
      heightDip_(heightDip)
{
}

CharacterWindowCreateOptions FloatingPresentation::GetInitialWindowOptions() const noexcept
{
    return CharacterWindowCreateOptions{
        WS_POPUP,
        WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP};
}

void FloatingPresentation::Enter(CharacterWindow& window)
{
    window.SetWindowStyles(
        WS_POPUP,
        WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP);

    window.SetWindowBounds(GetFloatingBounds(window, widthDip_, heightDip_));
    RestorePointerDrag(window);
}

void FloatingPresentation::Exit(CharacterWindow& window) noexcept
{
    window.SetPointerPressedCallback({});
}

void FloatingPresentation::ForceRestore(CharacterWindow& window)
{
    window.SetPointerPressedCallback({});
    window.SetParentWindow(nullptr);
    window.SetWindowStyles(
        WS_POPUP,
        WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP);
    window.SetOwnerWindow(nullptr);

    const RECT bounds = GetFloatingBounds(window, widthDip_, heightDip_);
    window.SetWindowPosition(
        HWND_TOP,
        bounds,
        SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    window.SetVisible(true);
    RestorePointerDrag(window);
}

void FloatingPresentation::RestorePointerDrag(CharacterWindow& window) const noexcept
{
    window.SetPointerPressedCallback(
        [](CharacterWindow& characterWindow, POINT)
        {
            characterWindow.BeginMoveDrag();
        });
}
