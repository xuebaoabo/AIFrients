#include "presentation/DesktopPresentation.h"

#include "platform/windows/CharacterWindow.h"
#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <exception>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace
{
void DebugMessage(const wchar_t* message)
{
    DesktopPresentationDebugLog::Write(message);
}

void DebugCurrentException(const wchar_t* stage) noexcept
{
    try
    {
        throw;
    }
    catch (const std::exception& exception)
    {
        std::wstring message(stage);
        message += L" failed: ";

        wchar_t converted[2048]{};
        if (MultiByteToWideChar(
                CP_ACP,
                0,
                exception.what(),
                -1,
                converted,
                static_cast<int>(_countof(converted))) != 0)
        {
            message += converted;
        }
        else
        {
            message += L"unknown standard exception";
        }
        DebugMessage(message.c_str());
    }
    catch (...)
    {
        std::wstring message(stage);
        message += L" failed with an unknown error.";
        DebugMessage(message.c_str());
    }
}

void DebugRectangle(const wchar_t* label, const RECT& rectangle)
{
    std::wostringstream message;
    message << label << L"=[" << rectangle.left << L", " << rectangle.top
            << L", " << rectangle.right << L", " << rectangle.bottom
            << L"] (" << rectangle.right - rectangle.left << L" x "
            << rectangle.bottom - rectangle.top << L")";
    DesktopPresentationDebugLog::Write(message.str());
}

template <typename Action>
bool TryRestoreStep(const wchar_t* stage, Action&& action) noexcept
{
    try
    {
        action();
        return true;
    }
    catch (...)
    {
        DebugCurrentException(stage);
        return false;
    }
}

RECT ConvertScreenRectangleToParentClient(
    HWND parent,
    const RECT& screenRectangle)
{
    POINT topLeft{screenRectangle.left, screenRectangle.top};
    if (!ScreenToClient(parent, &topLeft))
    {
        const DWORD error = GetLastError();
        DesktopPresentationDebugLog::WriteWin32Failure(
            L"ScreenToClient for DesktopPresentation",
            error);
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "ScreenToClient for DesktopPresentation failed");
    }

    const int width = screenRectangle.right - screenRectangle.left;
    const int height = screenRectangle.bottom - screenRectangle.top;
    return RECT{
        topLeft.x,
        topLeft.y,
        topLeft.x + width,
        topLeft.y + height};
}

RECT GetMonitorRectangle(const RECT& referenceRectangle)
{
    const HMONITOR monitor = MonitorFromRect(
        &referenceRectangle,
        MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo))
    {
        const DWORD error = GetLastError();
        DesktopPresentationDebugLog::WriteWin32Failure(
            L"GetMonitorInfoW for DesktopPresentation",
            error);
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "GetMonitorInfoW for DesktopPresentation failed");
    }

    return monitorInfo.rcMonitor;
}
}

void DesktopPresentation::Enter(CharacterWindow& window)
{
    if (active_ || savedWindowState_)
    {
        throw std::logic_error("DesktopPresentation is already active or transitioning.");
    }

    DebugMessage(L"Desktop Enter");
    const NativeWindowState savedState = CaptureWindowState(window);
    savedWindowState_ = savedState;
    DesktopPresentationDebugLog::LogWindowState(L"Enter BEFORE", window.GetHwnd());
    DebugRectangle(L"Floating screen rect", savedState.screenRectangle);

    try
    {
        DesktopShellContext context = shellAdapter_.Resolve();
        if (!context.IsValid())
        {
            throw std::runtime_error("Resolved Desktop Shell context is no longer valid.");
        }
        shellContext_ = context;

        if (context.mode == DesktopShellMode::RaisedDesktop)
        {
            DesktopPresentationDebugLog::LogRaisedSiblingZOrder(
                L"Enter BEFORE",
                context.desktopParent,
                context.defView,
                window.GetHwnd(),
                context.workerW);
        }

        window.SetPointerPressedCallback({});

        const DWORD desktopStyle =
            (savedState.style & ~static_cast<DWORD>(WS_POPUP)) | WS_CHILD;
        const DWORD desktopExtendedStyle =
            (savedState.extendedStyle & ~static_cast<DWORD>(WS_EX_LAYERED))
            | WS_EX_NOACTIVATE
            | WS_EX_TOOLWINDOW;
        window.SetWindowStyles(desktopStyle, desktopExtendedStyle);
        DesktopPresentationDebugLog::LogWindowState(L"Enter STYLE", window.GetHwnd());

        window.SetParentWindow(context.desktopParent);
        DesktopPresentationDebugLog::LogWindowState(L"Enter PARENT", window.GetHwnd());

        if (!context.IsValid())
        {
            throw std::runtime_error(
                "Desktop Shell context became invalid during Desktop Enter.");
        }

        const RECT desktopScreenBounds = GetMonitorRectangle(
            savedState.screenRectangle);
        DebugRectangle(L"Desktop monitor screen rect", desktopScreenBounds);
        const RECT desktopBounds = ConvertScreenRectangleToParentClient(
            context.desktopParent,
            desktopScreenBounds);
        DebugRectangle(L"Desktop parent-client bounds", desktopBounds);

        POINT parentClientOrigin{};
        if (ClientToScreen(context.desktopParent, &parentClientOrigin))
        {
            std::wostringstream coordinates;
            coordinates << L"Desktop parent client origin on screen=["
                        << parentClientOrigin.x << L", " << parentClientOrigin.y
                        << L"]; converted client x/y=[" << desktopBounds.left
                        << L", " << desktopBounds.top << L"]";
            DesktopPresentationDebugLog::Write(coordinates.str());
        }
        else
        {
            DesktopPresentationDebugLog::WriteWin32Failure(
                L"ClientToScreen for Desktop parent origin",
                GetLastError());
        }

        const HWND insertAfter = context.mode == DesktopShellMode::RaisedDesktop
            ? context.defView
            : HWND_TOP;
        // hWndInsertAfter precedes the positioned window in sibling Z-order.
        // Therefore DefView remains above Character in RaisedDesktop mode.
        window.SetWindowPosition(
            insertAfter,
            desktopBounds,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);
        DesktopPresentationDebugLog::LogWindowState(L"Enter POSITION", window.GetHwnd());

        const RECT positionedScreenRectangle = window.GetWindowRectangle();
        std::wostringstream positionDelta;
        positionDelta << L"Enter POSITION screen delta=["
                      << positionedScreenRectangle.left - desktopScreenBounds.left
                      << L", "
                      << positionedScreenRectangle.top - desktopScreenBounds.top
                      << L"]; expected size="
                      << desktopScreenBounds.right - desktopScreenBounds.left
                      << L" x "
                      << desktopScreenBounds.bottom - desktopScreenBounds.top;
        DesktopPresentationDebugLog::Write(positionDelta.str());

        if (context.mode == DesktopShellMode::RaisedDesktop)
        {
            const HWND actualPreviousSibling = GetWindow(window.GetHwnd(), GW_HWNDPREV);
            std::wostringstream zOrderResult;
            zOrderResult << L"Enter ZORDER hWndInsertAfter=DefView; previous sibling=0x"
                         << std::hex << std::uppercase
                         << reinterpret_cast<std::uintptr_t>(actualPreviousSibling)
                         << L" expected DefView=0x"
                         << reinterpret_cast<std::uintptr_t>(context.defView)
                         << std::dec
                         << L" match=" << (actualPreviousSibling == context.defView);
            DesktopPresentationDebugLog::Write(zOrderResult.str());
            DesktopPresentationDebugLog::LogRaisedSiblingZOrder(
                L"Enter ZORDER",
                context.desktopParent,
                context.defView,
                window.GetHwnd(),
                context.workerW);
        }
        DesktopPresentationDebugLog::LogWindowState(L"Enter ZORDER", window.GetHwnd());

        active_ = true;
        DesktopPresentationDebugLog::LogWindowState(L"Enter FINAL", window.GetHwnd());
    }
    catch (...)
    {
        DebugMessage(L"Desktop Enter failed; Rollback");
        static_cast<void>(RestoreWindowState(window, savedState, true));
        shellContext_.reset();
        active_ = false;
        throw;
    }
}

void DesktopPresentation::Exit(CharacterWindow& window) noexcept
{
    static_cast<void>(ExitToFloating(window));
}

bool DesktopPresentation::ExitToFloating(CharacterWindow& window) noexcept
{
    DesktopPresentationDebugLog::LogWindowState(
        L"Desktop Exit BEGIN",
        window.GetHwnd());
    if (!savedWindowState_)
    {
        active_ = false;
        shellContext_.reset();
        DebugMessage(L"Desktop Exit: no saved NativeWindowState.");
        return true;
    }

    DebugMessage(L"Desktop Exit");
    if (!RestoreWindowState(window, *savedWindowState_, false))
    {
        DebugMessage(L"Desktop Exit rollback completed with one or more failures.");
        return false;
    }

    active_ = false;
    shellContext_.reset();
    savedWindowState_.reset();
    DesktopPresentationDebugLog::LogWindowState(
        L"Desktop Exit FINAL",
        window.GetHwnd());
    return true;
}

NativeWindowRestoreResult DesktopPresentation::ForceRestoreFloating(
    CharacterWindow& window) noexcept
{
    DebugMessage(L"ForceRestoreFloating BEGIN");
    NativeWindowRestoreResult result = NativeWindowRestoreResult::NoSavedState;
    if (savedWindowState_)
    {
        result = RestoreWindowState(window, *savedWindowState_, true)
            ? NativeWindowRestoreResult::Restored
            : NativeWindowRestoreResult::PartialFailure;
    }

    active_ = false;
    shellContext_.reset();
    savedWindowState_.reset();
    DesktopPresentationDebugLog::LogWindowState(
        L"ForceRestoreFloating SAVED-STATE RESULT",
        window.GetHwnd());
    return result;
}

bool DesktopPresentation::IsActive() const noexcept
{
    return active_;
}

NativeWindowState DesktopPresentation::CaptureWindowState(
    const CharacterWindow& window)
{
    if (!IsWindow(window.GetHwnd()))
    {
        throw std::runtime_error("Cannot capture state for an invalid Character HWND.");
    }

    return NativeWindowState{
        window.GetParentWindow(),
        window.GetOwnerWindow(),
        window.GetPreviousZOrderWindow(),
        window.GetNativeWindowStyle(),
        window.GetNativeWindowExStyle(),
        window.GetWindowRectangle(),
        window.IsVisible()};
}

bool DesktopPresentation::RestoreWindowState(
    CharacterWindow& window,
    const NativeWindowState& state,
    bool forceVisible) noexcept
{
    DebugMessage(L"Rollback");
    bool restored = true;

    window.SetVisible(false);
    DesktopPresentationDebugLog::LogWindowState(
        L"Restore HIDDEN",
        window.GetHwnd());

    const HWND restoredParent = (state.style & WS_CHILD) != 0
        ? state.parent
        : nullptr;
    restored &= TryRestoreStep(
        L"Rollback SetParent",
        [&window, restoredParent]
        {
            window.SetParentWindow(restoredParent);
        });
    DesktopPresentationDebugLog::LogWindowState(
        L"Restore PARENT",
        window.GetHwnd());
    restored &= TryRestoreStep(
        L"Rollback Set style",
        [&window, &state]
        {
            window.SetWindowStyles(state.style, state.extendedStyle);
        });
    DesktopPresentationDebugLog::LogWindowState(
        L"Restore STYLE",
        window.GetHwnd());

    if ((state.style & WS_CHILD) == 0)
    {
        restored &= TryRestoreStep(
            L"Rollback Set owner",
            [&window, &state]
            {
                window.SetOwnerWindow(state.owner);
            });
        DesktopPresentationDebugLog::LogWindowState(
            L"Restore OWNER",
            window.GetHwnd());
    }

    RECT restoredBounds = state.screenRectangle;
    if ((state.style & WS_CHILD) != 0 && IsWindow(state.parent))
    {
        try
        {
            restoredBounds = ConvertScreenRectangleToParentClient(
                state.parent,
                state.screenRectangle);
        }
        catch (...)
        {
            DebugCurrentException(L"Rollback coordinate conversion");
            restored = false;
        }
    }

    const HWND insertAfter = IsWindow(state.previousZOrderWindow)
        ? state.previousZOrderWindow
        : HWND_TOP;
    restored &= TryRestoreStep(
        L"Rollback SetWindowPos",
        [&window, &restoredBounds, insertAfter, &state, forceVisible]
        {
            const UINT visibilityFlag = (forceVisible || state.visible)
                ? SWP_SHOWWINDOW
                : SWP_HIDEWINDOW;
            window.SetWindowPosition(
                insertAfter,
                restoredBounds,
                SWP_FRAMECHANGED | SWP_NOACTIVATE | visibilityFlag);
        });
    window.SetVisible(forceVisible || state.visible);
    DesktopPresentationDebugLog::LogWindowState(
        L"Restore POSITION AND VISIBILITY",
        window.GetHwnd());
    DesktopPresentationDebugLog::LogWindowState(
        forceVisible ? L"ForceRestoreFloating AFTER" : L"Rollback AFTER",
        window.GetHwnd());
    return restored;
}
