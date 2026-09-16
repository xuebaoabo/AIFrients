#include "presentation/FloatingPresentation.h"

#include "platform/windows/CharacterWindow.h"
#include "platform/windows/DesktopPresentationDebugLog.h"
#include "platform/windows/DisplayMonitorInfo.h"
#include "platform/windows/FloatingScaleGeometry.h"
#include "presentation/FloatingZOrderPolicy.h"
#include "tuning/CharacterTuningConfig.h"

#include <Windows.h>

#include <cwchar>
#include <algorithm>
#include <cmath>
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
    const std::wstring& targetMonitorDevice,
    float scale)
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
    const int widthPx = static_cast<int>(std::lround(static_cast<float>(ScaleDip(widthDip, dpi)) * scale));
    const int heightPx = static_cast<int>(std::lround(static_cast<float>(ScaleDip(heightDip, dpi)) * scale));
    const int marginPx = ScaleDip(FloatingMarginDip, dpi);
    const RECT bounds{
        monitorInfo.rcWork.right - widthPx - marginPx,
        monitorInfo.rcWork.bottom - heightPx - marginPx,
        monitorInfo.rcWork.right - marginPx,
        monitorInfo.rcWork.bottom - marginPx};
    if (scale != CharacterTuningConfig::DefaultFloatingScale)
        return FloatingScaleGeometry::FitToWorkArea(bounds, monitorInfo.rcWork, widthPx, heightPx);
    return bounds;
}

RECT ScaledFloatingBounds(const RECT& anchor, unsigned int widthDip, unsigned int heightDip,
    unsigned int dpi, float scale)
{
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor))
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(),
            "Floating scale monitor unavailable");
    const double desiredWidth = static_cast<double>(ScaleDip(widthDip, dpi)) * scale;
    const double desiredHeight = static_cast<double>(ScaleDip(heightDip, dpi)) * scale;
    return FloatingScaleGeometry::FitToWorkArea(anchor, monitor.rcWork, desiredWidth, desiredHeight);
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

void FloatingPresentation::SetScale(float scale) noexcept
{
    const float validated = std::isfinite(scale)
        ? std::clamp(scale, CharacterTuningConfig::MinimumFloatingScale, CharacterTuningConfig::MaximumFloatingScale)
        : CharacterTuningConfig::DefaultFloatingScale;
    if (scale_ == validated) return;
    scale_ = validated;
    scaleChangePending_ = true;
}

void FloatingPresentation::ApplyScale(CharacterWindow& window)
{
    if (!scaleChangePending_) return;
    SetPreferredViewport(window);
    const auto bounds = ScaledFloatingBounds(window.GetWindowRectangle(), widthDip_, heightDip_, window.GetDpi(), scale_);
    // Resize the real viewport: rendering, alpha hit tests and walk stride all
    // retain their existing viewport-based scaling. Do not reparent/rebind.
    window.SetWindowPosition(nullptr, bounds, SWP_NOZORDER | SWP_NOACTIVATE);
    SaveCurrentBounds(window);
    scaleChangePending_ = false;
}

void FloatingPresentation::SetPreferredViewport(CharacterWindow& window) const noexcept
{
    const bool custom = scale_ != CharacterTuningConfig::DefaultFloatingScale;
    window.SetFloatingViewportSizeDip(
        custom ? static_cast<unsigned int>(std::lround(static_cast<double>(widthDip_) * scale_)) : 0,
        custom ? static_cast<unsigned int>(std::lround(static_cast<double>(heightDip_) * scale_)) : 0);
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
        if (scaleChangePending_ || scale_ != CharacterTuningConfig::DefaultFloatingScale)
        {
            // A restored HWND may already have adopted a new DPI while Desktop
            // was active; otherwise retain the saved Floating monitor's DPI.
            const auto monitor = MonitorFromRect(&*savedFloatingRectangle_, MONITOR_DEFAULTTONEAREST);
            const auto dpi = MonitorFromWindow(window.GetHwnd(), MONITOR_DEFAULTTONEAREST) == monitor
                ? window.GetDpi() : savedFloatingDpi_;
            return ScaledFloatingBounds(*savedFloatingRectangle_, widthDip_, heightDip_, dpi, scale_);
        }
        return *savedFloatingRectangle_;
    }

    return GetDefaultFloatingBounds(
        window,
        widthDip_,
        heightDip_,
        defaultMonitorDevice_, scale_);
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
    SetPreferredViewport(window);
    window.SetWindowPosition(
        FloatingZOrderPolicy::Resolve(alwaysOnTop_),
        bounds,
        SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SaveCurrentBounds(window);
    scaleChangePending_ = false;
    RestorePointerDrag(window);
}

void FloatingPresentation::SaveCurrentBounds(CharacterWindow& window) noexcept
{
    try
    {
        const RECT bounds = window.GetWindowRectangle();
        if (IsVisibleOnCurrentMonitor(bounds))
        {
            const auto dpi = window.GetDpi();
            savedFloatingRectangle_ = bounds;
            savedFloatingDpi_ = dpi;
        }
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Floating rectangle could not be saved; the previous valid rectangle remains active.");
    }
}
