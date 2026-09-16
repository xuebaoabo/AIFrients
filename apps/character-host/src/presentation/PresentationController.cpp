#include "presentation/PresentationController.h"

#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <exception>
#include <string>
#include <utility>

namespace
{
const wchar_t* GetModeName(CharacterPresentationMode mode) noexcept
{
    return mode == CharacterPresentationMode::Desktop ? L"Desktop" : L"Floating";
}

void DebugTransitionFailure(const wchar_t* transition) noexcept
{
    try
    {
        throw;
    }
    catch (const std::exception& exception)
    {
        wchar_t converted[2048]{};
        std::wstring message(transition);
        message += L" failed: ";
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
        DesktopPresentationDebugLog::Write(message);
    }
    catch (...)
    {
        std::wstring message(transition);
        message += L" failed with an unknown error.";
        DesktopPresentationDebugLog::Write(message);
    }
}
}

PresentationController::PresentationController(
    unsigned int widthDip,
    unsigned int heightDip)
    : floatingPresentation_(widthDip, heightDip)
{
}

void PresentationController::SetDesktopTargetMonitorDevice(
    std::wstring targetMonitorDevice)
{
    floatingPresentation_.SetDefaultMonitorDevice(targetMonitorDevice);
    desktopPresentation_.SetTargetMonitorDevice(std::move(targetMonitorDevice));
}

void PresentationController::SetFloatingAlwaysOnTop(bool enabled) noexcept
{
    floatingPresentation_.SetAlwaysOnTop(enabled);
}

void PresentationController::SetFloatingScale(float scale) noexcept
{
    floatingPresentation_.SetScale(scale);
}

bool PresentationController::ApplyFloatingScale(CharacterWindow& window) noexcept
{
    if (!entered_ || desktopPresentation_.IsActive()) return true;
    try { floatingPresentation_.ApplyScale(window); return true; }
    catch (...) { DebugTransitionFailure(L"ApplyFloatingScale"); return false; }
}

bool PresentationController::ApplyFloatingZOrder(
    CharacterWindow& window) noexcept
{
    if (desktopPresentation_.IsActive())
    {
        return true;
    }

    try
    {
        floatingPresentation_.ApplyConfiguredZOrder(window);
        return true;
    }
    catch (...)
    {
        DebugTransitionFailure(L"ApplyFloatingZOrder");
        return false;
    }
}

CharacterWindowCreateOptions PresentationController::GetInitialWindowOptions() const noexcept
{
    return floatingPresentation_.GetInitialWindowOptions();
}

void PresentationController::EnterInitial(CharacterWindow& window)
{
    if (entered_)
    {
        return;
    }

    floatingPresentation_.Enter(window);
    mode_ = CharacterPresentationMode::Floating;
    entered_ = true;
}

bool PresentationController::EnterDesktop(CharacterWindow& window) noexcept
{
    if (!entered_)
    {
        DesktopPresentationDebugLog::Write(
            L"PresentationController EnterDesktop ignored because no presentation is entered.");
        return false;
    }

    if (desktopPresentation_.IsActive())
    {
        mode_ = CharacterPresentationMode::Desktop;
        return true;
    }

    return SwitchToDesktop(window);
}

void PresentationController::Exit(CharacterWindow& window) noexcept
{
    if (!entered_)
    {
        return;
    }

    if (desktopPresentation_.IsActive())
    {
        if (!desktopPresentation_.ExitToFloating(window))
        {
            static_cast<void>(ForceRestoreFloating(window));
        }
    }
    else
    {
        floatingPresentation_.Exit(window);
    }

    mode_ = CharacterPresentationMode::Floating;
    entered_ = false;
}

bool PresentationController::Toggle(CharacterWindow& window) noexcept
{
    if (!entered_)
    {
        DesktopPresentationDebugLog::Write(
            L"PresentationController Toggle ignored because no presentation is entered.");
        return false;
    }

    const bool desktopActive = desktopPresentation_.IsActive();
    std::wstring beforeMessage = L"PresentationController Toggle BEFORE mode=";
    beforeMessage += GetModeName(mode_);
    beforeMessage += L" desktopActive=";
    beforeMessage += desktopActive ? L"true" : L"false";
    DesktopPresentationDebugLog::Write(beforeMessage);

    const CharacterPresentationMode effectiveMode = desktopActive
        ? CharacterPresentationMode::Desktop
        : CharacterPresentationMode::Floating;
    if (mode_ != effectiveMode)
    {
        DesktopPresentationDebugLog::Write(
            L"PresentationController mode was out of sync; synchronizing to DesktopPresentation active state.");
        mode_ = effectiveMode;
    }

    const bool switched = desktopActive
        ? SwitchToFloating(window)
        : SwitchToDesktop(window);

    std::wstring afterMessage = L"PresentationController Toggle AFTER mode=";
    afterMessage += GetModeName(mode_);
    afterMessage += L" desktopActive=";
    afterMessage += desktopPresentation_.IsActive() ? L"true" : L"false";
    afterMessage += L" switched=";
    afterMessage += switched ? L"true" : L"false";
    DesktopPresentationDebugLog::Write(afterMessage);
    return switched;
}

bool PresentationController::ForceRestoreFloating(CharacterWindow& window) noexcept
{
    DesktopPresentationDebugLog::Write(L"PresentationController ForceRestoreFloating");
    if (!IsWindow(window.GetHwnd()))
    {
        DesktopPresentationDebugLog::Write(
            L"ForceRestoreFloating aborted: Character HWND is invalid.");
        mode_ = CharacterPresentationMode::Floating;
        return false;
    }

    const NativeWindowRestoreResult savedStateResult =
        desktopPresentation_.ForceRestoreFloating(window);

    bool restored = false;
    try
    {
        if (savedStateResult != NativeWindowRestoreResult::Restored)
        {
            DesktopPresentationDebugLog::Write(
                savedStateResult == NativeWindowRestoreResult::NoSavedState
                    ? L"ForceRestoreFloating: no saved state; applying standard Floating fallback."
                    : L"ForceRestoreFloating: saved-state restore was incomplete; applying standard Floating fallback.");
        }
        floatingPresentation_.ForceRestore(window);
        restored = true;
    }
    catch (...)
    {
        DebugTransitionFailure(L"ForceRestoreFloating fallback");
        restored = false;
    }

    mode_ = CharacterPresentationMode::Floating;
    entered_ = true;
    DesktopPresentationDebugLog::LogWindowState(
        L"ForceRestoreFloating FINAL",
        window.GetHwnd());
    return restored;
}

bool PresentationController::RefreshDesktopTargetMonitor(
    CharacterWindow& window) noexcept
{
    if (!desktopPresentation_.IsActive())
    {
        return true;
    }

    if (desktopPresentation_.RefreshTargetMonitor(window))
    {
        mode_ = CharacterPresentationMode::Desktop;
        return true;
    }

    DesktopPresentationDebugLog::Write(
        L"Desktop target monitor refresh failed; rebuilding Desktop presentation from a valid Floating state.");
    if (!ForceRestoreFloating(window))
    {
        return false;
    }
    return SwitchToDesktop(window);
}

bool PresentationController::RefreshFloatingPlacement(
    CharacterWindow& window) noexcept
{
    if (desktopPresentation_.IsActive())
    {
        return true;
    }

    try
    {
        floatingPresentation_.Restore(window);
        mode_ = CharacterPresentationMode::Floating;
        return true;
    }
    catch (...)
    {
        DebugTransitionFailure(L"RefreshFloatingPlacement");
        return false;
    }
}

void PresentationController::CaptureFloatingPlacement(
    CharacterWindow& window) noexcept
{
    if (!desktopPresentation_.IsActive())
    {
        floatingPresentation_.CaptureCurrentBounds(window);
    }
}

CharacterPresentationMode PresentationController::GetMode() const noexcept
{
    return mode_;
}

bool PresentationController::IsDesktopActive() const noexcept
{
    return desktopPresentation_.IsActive();
}

bool PresentationController::SwitchToDesktop(CharacterWindow& window) noexcept
{
    floatingPresentation_.Exit(window);

    try
    {
        desktopPresentation_.Enter(window);
        mode_ = CharacterPresentationMode::Desktop;
        return true;
    }
    catch (...)
    {
        DebugTransitionFailure(L"SwitchToDesktop");
        static_cast<void>(ForceRestoreFloating(window));
        return false;
    }
}

bool PresentationController::SwitchToFloating(CharacterWindow& window) noexcept
{
    if (!desktopPresentation_.ExitToFloating(window))
    {
        DesktopPresentationDebugLog::Write(
            L"SwitchToFloating restore was incomplete; applying forced Floating fallback.");
        return ForceRestoreFloating(window);
    }

    try
    {
        floatingPresentation_.Restore(window);
        mode_ = CharacterPresentationMode::Floating;
        return true;
    }
    catch (...)
    {
        DebugTransitionFailure(L"SwitchToFloating Floating invariant");
        return ForceRestoreFloating(window);
    }
}
