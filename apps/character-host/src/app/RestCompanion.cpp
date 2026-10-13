#include "app/CharacterApplication.h"
#include "platform/windows/DesktopPresentationDebugLog.h"
#include <stdexcept>

bool CharacterApplication::CanStartRestCompanion() const noexcept
{
    return rendererInitialized_ && !firstRunActive_ && !presentationTransitionInProgress_
        && !presentationController_.IsDesktopActive() && !desktopLifeSessionLocked_ && !desktopLifeSystemSuspended_
        && focusSession_.State() != FocusSessionState::Running
        && characterRuntime_.GetActivityState() == CharacterActivityState::Idle
        && !characterVisualController_.IsSpeaking() && !chatWindow_.IsVisible()
        && !reminderToastWindow_.IsVisible()
        && !characterAssetAnimator_.IsPreviewActive() && !characterActionController_.HasActiveAction()
        && !characterResourcesWindow_.IsBusy() && !memoWindow_.IsBusy() && !todoWindow_.IsBusy()
        && !reminderWindow_.IsBusy() && !productivity_.IsBusy() && !projectSpaceWindow_.IsBusy()
        && !localPlanWindow_.IsBusy() && !localPlanService_.IsBusy()
        && (!IsReplyPresentationVisible() || companionMomentBubbleOwned_);
}

bool CharacterApplication::OpenRestCompanionWindow() noexcept
{
    if (!rendererInitialized_ || firstRunActive_ || presentationTransitionInProgress_
        || presentationController_.IsDesktopActive() || characterResourcesWindow_.IsBusy()) return false;
    try
    {
        RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
        if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return false;
        // Reopening the same active card preserves its stage and countdown.
        floatingMenuWindow_.Hide();
        if (restCompanionWindow_.IsFlowMode() && focusRestFlowController_.IsActive()) focusWindow_.Hide();
        CancelFloatingRoam(true);
        restCompanionWindow_.onAction = [this](RestCompanionWindow::Action action) { HandleRestCompanionAction(action); };
        restCompanionWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi, runtimeConfig_.display.floatingAlwaysOnTop);
        RefreshRestCompanionCard(CharacterRuntime::Clock::now());
        return true;
    }
    catch (...) { DesktopPresentationDebugLog::Write(L"Rest companion card could not open."); return false; }
}

void CharacterApplication::HandleRestCompanionAction(RestCompanionWindow::Action action) noexcept
{
    if (restCompanionWindow_.IsFlowMode() && action != RestCompanionWindow::Action::Mode)
    { HandleFocusRestFlowAction(action); return; }
    try
    {
        const auto now = CharacterRuntime::Clock::now();
        using State = RestCompanionController::State;
        switch (action)
        {
        case RestCompanionWindow::Action::Primary:
            if (restCompanionController_.Sample(now).state == State::Running) restCompanionController_.Pause(now);
            else if (CanStartRestCompanion())
            {
                if (restCompanionController_.Sample(now).state == State::Paused) restCompanionController_.Resume(now);
                else
                {
                    CancelCompanionMoment(); CancelFloatingRoam(true);
                    characterAutoSceneController_.Stop(); characterInteractionController_.Cancel();
                    characterVisualController_.ClearTransient();
                    restCompanionController_.SetCharacterFollowing(restCompanionWindow_.CharacterFollowing());
                    restCompanionController_.Start(restCompanionWindow_.SelectedSeconds(), now);
                }
            }
            break;
        case RestCompanionWindow::Action::Next: restCompanionController_.Next(now); break;
        case RestCompanionWindow::Action::End: CancelRestCompanion(!restCompanionController_.IsActive()); break;
        case RestCompanionWindow::Action::Following:
            restCompanionController_.SetCharacterFollowing(restCompanionWindow_.CharacterFollowing()); break;
        case RestCompanionWindow::Action::ReturnFocus:
            CancelRestCompanion(); OpenFloatingTool(FloatingMenuAction::Focus); break;
        case RestCompanionWindow::Action::Mode: break;
        }
        NotifyMeaningfulInteraction();
        RefreshRestCompanionCard(now);
        RenderCurrentPresentation(now);
    }
    catch (...) { CancelRestCompanion(); DesktopPresentationDebugLog::Write(L"Rest companion interaction failed safely."); }
}

void CharacterApplication::CancelRestCompanion(bool hideCard) noexcept
{
    const bool wasActive = restCompanionController_.Cancel();
    if (hideCard) restCompanionWindow_.Hide();
    else RefreshRestCompanionCard(CharacterRuntime::Clock::now());
    if (wasActive) characterRoamController_.ScheduleNextAutoRoam(CharacterRuntime::Clock::now());
}

void CharacterApplication::UpdateRestCompanion(CharacterRuntime::Clock::time_point now) noexcept
{
    if (restCompanionController_.IsActive())
    {
        if (!CanStartRestCompanion() || characterInteractionController_.IsActive(now)) CancelRestCompanion();
        else restCompanionController_.Update(now);
    }
    focusRestFlowController_.Observe();
    RefreshRestCompanionCard(now);
}

bool CharacterApplication::CanStartFocusRestFlow() const noexcept
{
    return CanStartRestCompanion() && !focusSession_.IsActive() && !restCompanionController_.IsActive();
}

void CharacterApplication::RefreshRestCompanionCard(CharacterRuntime::Clock::time_point now) noexcept
{
    focusRestFlowController_.Observe();
    if (restCompanionWindow_.IsFlowMode())
        restCompanionWindow_.RefreshFlow(focusRestFlowController_.Sample(now), CanStartFocusRestFlow(), CanStartRestCompanion());
    else restCompanionWindow_.Refresh(restCompanionController_.Sample(now), CanStartRestCompanion());
}

void CharacterApplication::StopFocusRestFlow() noexcept
{
    const auto change = focusRestFlowController_.Stop();
    if (change.focusChanged) HandleFocusSessionChanged(false);
    RefreshRestCompanionCard(CharacterRuntime::Clock::now());
}

void CharacterApplication::HandleFocusRestFlowAction(RestCompanionWindow::Action action) noexcept
{
    try
    {
        const auto now = CharacterRuntime::Clock::now();
        focusRestFlowController_.Observe();
        const auto state = focusRestFlowController_.Sample(now);
        FocusRestFlowController::Change change;
        using Stage = FocusRestFlowController::Stage;
        switch (action)
        {
        case RestCompanionWindow::Action::Primary:
            if (!focusRestFlowController_.IsActive())
            {
                if (!CanStartFocusRestFlow()) break;
                // Create the original timer window so its existing UI-thread tick
                // remains the only periodic focus completion owner.
                OpenFloatingTool(FloatingMenuAction::Focus);
                if (!focusWindow_.IsVisible()) break;
                CancelCompanionMoment(); CancelFloatingRoam(true);
                characterAutoSceneController_.Stop(); characterInteractionController_.Cancel();
                characterVisualController_.ClearTransient();
                if (focusRestFlowController_.Start(restCompanionWindow_.SelectedRounds(), restCompanionWindow_.SelectedSeconds(), now))
                {
                    change.focusChanged = true;
                    focusWindow_.Hide(); // Its existing hidden-window timer continues ticking.
                    static_cast<void>(OpenRestCompanionWindow());
                }
            }
            else if (state.stage == Stage::Focus || (state.stage == Stage::Rest && (!state.paused || CanStartRestCompanion()))
                || (state.stage == Stage::ReadyRest && CanStartRestCompanion())
                || (state.stage == Stage::ReadyFocus && CanStartFocusRestFlow()))
            {
                if (state.stage == Stage::ReadyRest)
                {
                    CancelCompanionMoment(); CancelFloatingRoam(true);
                    characterAutoSceneController_.Stop(); characterInteractionController_.Cancel();
                    characterVisualController_.ClearTransient();
                    restCompanionController_.SetCharacterFollowing(restCompanionWindow_.CharacterFollowing());
                }
                change = focusRestFlowController_.Primary(now);
            }
            break;
        case RestCompanionWindow::Action::Next: change = focusRestFlowController_.Next(now); break;
        case RestCompanionWindow::Action::End:
            change = focusRestFlowController_.Stop();
            if (!state.round || !focusRestFlowController_.IsActive())
                restCompanionWindow_.Hide();
            break;
        case RestCompanionWindow::Action::ReturnFocus: OpenFloatingTool(FloatingMenuAction::Focus); break;
        case RestCompanionWindow::Action::Following:
            restCompanionController_.SetCharacterFollowing(restCompanionWindow_.CharacterFollowing()); break;
        case RestCompanionWindow::Action::Mode: break;
        }
        if (change.focusChanged) HandleFocusSessionChanged(change.focusCompleted);
        NotifyMeaningfulInteraction(); RefreshRestCompanionCard(now); RenderCurrentPresentation(now);
    }
    catch (...) { StopFocusRestFlow(); DesktopPresentationDebugLog::Write(L"Continuous focus/rest flow stopped safely."); }
}
