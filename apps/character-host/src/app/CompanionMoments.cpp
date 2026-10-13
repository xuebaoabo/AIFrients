#include "app/CharacterApplication.h"
#include <stdexcept>

void CharacterApplication::CancelCompanionMoment(bool dismissOwnedBubble) noexcept
{
    companionMomentController_.Cancel();
    if (dismissOwnedBubble && companionMomentBubbleOwned_) replyBubbleWindow_.Hide();
    companionMomentBubbleOwned_ = false;
    floatingMenuWindow_.SetMomentActive(false);
}

void CharacterApplication::StartCompanionMoment(std::string_view action)
{
    const auto* spec = CompanionMomentController::Find(action);
    if (!spec) throw std::invalid_argument("Unknown companion moment.");
    if (presentationController_.IsDesktopActive() || desktopLifeSessionLocked_ || desktopLifeSystemSuspended_
        || characterRuntime_.GetActivityState() != CharacterActivityState::Idle
        || characterVisualController_.IsSpeaking() || chatWindow_.IsVisible()
        || characterResourcesWindow_.IsBusy() || localPlanWindow_.IsBusy() || localPlanService_.IsBusy()
        || characterAssetAnimator_.IsPreviewActive() || characterActionController_.HasActiveAction()
        || (IsReplyPresentationVisible() && !companionMomentBubbleOwned_))
        throw std::runtime_error("请等当前聊天或动作结束，再和悬浮小棉互动。");
    CancelRestCompanion();
    CancelCompanionMoment();
    const auto now = CharacterRuntime::Clock::now();
    CancelFloatingRoam(true);
    characterAutoSceneController_.Stop();
    characterInteractionController_.Cancel();
    // A moment overlays the selected face; it does not replace that selection.
    characterVisualController_.ClearTransient();
    chibiEmotionWindow_.Hide();
    ShowReplyText(spec->text, false);
    // ShowReplyText hands ownership away from any older moment before showing text.
    if (replyBubbleWindow_.IsVisible() && companionMomentController_.Start(action, now))
    {
        companionMomentBubbleOwned_ = true;
        floatingMenuWindow_.SetMomentActive(true);
        characterRoamController_.CancelAutoRoamSchedule();
    }
}

void CharacterApplication::UpdateCompanionMoment(CharacterRuntime::Clock::time_point now) noexcept
{
    const bool permitted = !presentationController_.IsDesktopActive() && !presentationTransitionInProgress_
        && !firstRunActive_ && !desktopLifeSessionLocked_ && !desktopLifeSystemSuspended_
        && characterRuntime_.GetActivityState() == CharacterActivityState::Idle
        && !characterVisualController_.IsSpeaking() && !chatWindow_.IsVisible()
        && !characterAssetAnimator_.IsPreviewActive() && !characterActionController_.HasActiveAction()
        && !characterInteractionController_.IsActive(now)
        && !characterResourcesWindow_.IsBusy() && replyBubbleWindow_.IsVisible();
    if (companionMomentController_.Tick(now, permitted))
    {
        CancelCompanionMoment();
        if (!presentationController_.IsDesktopActive() && !chatWindow_.IsVisible()
            && characterRuntime_.GetActivityState() == CharacterActivityState::Idle)
            characterRoamController_.ScheduleNextAutoRoam(now);
    }
}
