#include "presentation/FloatingPresentation.h"

#include "platform/windows/CharacterWindow.h"
#include "platform/windows/DesktopPresentationDebugLog.h"
#include "platform/windows/DisplayMonitorInfo.h"
#include "presentation/FloatingZOrderPolicy.h"

#include <Windows.h>

#include <cwchar>
#include <string>
#include <system_error>
#include <utility>

namespace
{
constexpr unsigned int FloatingMarginDip = 32;

int ScaleDip(unsigned int valueDip, unsigned int dpi)
{
    return MulDiv(static_cast<int>(valueDip), static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

HMONITOR ResolveDefaultMonitor(const std::wstring& targetMonitorDevice)
{
    const std::vector<DisplayMonitorInfo> monitors = EnumerateDisplayMonitorInfo();
    HMONITOR primaryMonitor = nullptr;
    for (const DisplayMonitorInfo& monitor : monitors)
    {
        if (monitor.isPrimary)
        {
            primaryMonitor = monitor.handle;
        }
        if (!IsPrimaryMonitorDevice(targetMonitorDevice)
            && _wcsicmp(
                targetMonitorDevice.c_str(),
                monitor.deviceName.c_str()) == 0)
        {
            return monitor.handle;
        }
    }

    if (!IsPrimaryMonitorDevice(targetMonitorDevice))
    {
        DesktopPresentationDebugLog::Write(
            std::wstring(L"Configured Floating default monitor is unavailable: ")
            + targetMonitorDevice + L"; using Primary Monitor.");
    }
    if (primaryMonitor != nullptr)
    {
        return primaryMonitor;
    }
    return MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
}

bool IsVisibleOnCurrentMonitor(const RECT& rectangle) noexcept
{
    return rectangle.right > rectangle.left
        && rectangle.bottom > rectangle.top
        && MonitorFromRect(&rectangle, MONITOR_DEFAULTTONULL) != nullptr;
}

RECT GetDefaultFloatingBounds(
    CharacterWindow& window,
    unsigned int widthDip,
    unsigned int heightDip,
    const std::wstring& targetMonitorDevice)
{
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    const HMONITOR targetMonitor = ResolveDefaultMonitor(targetMonitorDevice);
    if (!GetMonitorInfoW(targetMonitor, &monitorInfo))
    {
        const DWORD error = GetLastError();
        DesktopPresentationDebugLog::WriteWin32Failure(
            L"GetMonitorInfoW for FloatingPresentation",
            error);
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

void FloatingPresentation::SetDefaultMonitorDevice(
    std::wstring targetMonitorDevice)
{
    defaultMonitorDevice_ = std::move(targetMonitorDevice);
}

void FloatingPresentation::SetAlwaysOnTop(bool enabled) noexcept
{
    alwaysOnTop_ = enabled;
}

void FloatingPresentation::ApplyConfiguredZOrder(CharacterWindow& window)
{
    window.SetWindowZOrder(FloatingZOrderPolicy::Resolve(alwaysOnTop_));
}

void FloatingPresentation::Enter(CharacterWindow& window)
{
    const RECT bounds = ResolveFloatingBounds(window);
    ApplyFloatingWindowState(window, bounds);
}

void FloatingPresentation::Exit(CharacterWindow& window) noexcept
{
    SaveCurrentBounds(window);
    window.SetPointerPressedCallback({});
    try
    {
        window.SetWindowZOrder(HWND_NOTOPMOST);
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Floating exit could not clear TOPMOST; Desktop entry will retry.");
    }
}

void FloatingPresentation::Restore(CharacterWindow& window)
{
    const RECT bounds = ResolveFloatingBounds(window);
    ApplyFloatingWindowState(window, bounds);
}

void FloatingPresentation::ForceRestore(CharacterWindow& window)
{
    const RECT bounds = ResolveFloatingBounds(window);
    ApplyFloatingWindowState(window, bounds);
}

void FloatingPresentation::RestorePointerDrag(CharacterWindow& window) noexcept
{
    window.SetPointerPressedCallback(
        [this](CharacterWindow& characterWindow, POINT)
        {
            characterWindow.BeginMoveDrag();
            SaveCurrentBounds(characterWindow);
        });
}

void FloatingPresentation::CaptureCurrentBounds(CharacterWindow& window) noexcept
{
    SaveCurrentBounds(window);
}

RECT FloatingPresentation::ResolveFloatingBounds(CharacterWindow& window) const
{
    if (savedFloatingRectangle_
        && IsVisibleOnCurrentMonitor(*savedFloatingRectangle_))
    {
        return *savedFloatingRectangle_;
    }

    return GetDefaultFloatingBounds(
        window,
        widthDip_,
        heightDip_,
        defaultMonitorDevice_);
}

void FloatingPresentation::ApplyFloatingWindowState(
    CharacterWindow& window,
    const RECT& bounds)
{
    window.SetPointerPressedCallback({});
    window.SetVisible(false);
    window.SetParentWindow(nullptr);
    window.SetWindowStyles(
        WS_POPUP,
        WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP);
    window.SetOwnerWindow(nullptr);
    window.SetWindowPosition(
        FloatingZOrderPolicy::Resolve(alwaysOnTop_),
        bounds,
        SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    savedFloatingRectangle_ = bounds;
    RestorePointerDrag(window);
}

void FloatingPresentation::SaveCurrentBounds(CharacterWindow& window) noexcept
{
    try
    {
        const RECT bounds = window.GetWindowRectangle();
        if (IsVisibleOnCurrentMonitor(bounds))
        {
            savedFloatingRectangle_ = bounds;
        }
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Floating rectangle could not be saved; the previous valid rectangle remains active.");
    }
}
