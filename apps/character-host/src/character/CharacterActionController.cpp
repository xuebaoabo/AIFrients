#include "character/CharacterActionController.h"

bool CharacterActionController::StartAnimationAction(
    const CharacterAnimationClip& clip,
    Clock::time_point startedAt) noexcept
{
    return StartAnimationAction(
        clip,
        CharacterAnimationPlayback::Once,
        startedAt);
}

bool CharacterActionController::StartAnimationAction(
    const CharacterAnimationClip& clip,
    CharacterAnimationPlayback playback,
    Clock::time_point startedAt) noexcept
{
    Reset();
    if (clip.GetTotalDuration() <= CharacterAnimationClip::Duration::zero())
    {
        return false;
    }

    activeActionKind_ = CharacterActionKind::AnimationClip;
    activeClip_ = &clip;
    playback_ = playback;
    actionStartedAt_ = startedAt;
    return true;
}

void CharacterActionController::Cancel() noexcept
{
    Reset();
}

void CharacterActionController::Reset() noexcept
{
    activeActionKind_ = CharacterActionKind::None;
    activeClip_ = nullptr;
    playback_ = CharacterAnimationPlayback::Once;
    actionStartedAt_ = {};
}

bool CharacterActionController::HasActiveAction() const noexcept
{
    return activeActionKind_ != CharacterActionKind::None
        && activeClip_ != nullptr;
}

CharacterActionKind CharacterActionController::GetActiveActionKind() const noexcept
{
    return HasActiveAction()
        ? activeActionKind_
        : CharacterActionKind::None;
}

bool CharacterActionController::IsPlaying(
    const CharacterAnimationClip& clip) const noexcept
{
    return HasActiveAction() && activeClip_ == &clip;
}

std::optional<CharacterActionVisualFrame>
CharacterActionController::ResolveCurrentFrame(Clock::time_point now) noexcept
{
    if (!HasActiveAction())
    {
        return std::nullopt;
    }

    const std::optional<std::size_t> frameIndex = activeClip_->GetFrameIndex(
        now - actionStartedAt_,
        playback_);
    if (!frameIndex.has_value())
    {
        Reset();
        return std::nullopt;
    }

    return CharacterActionVisualFrame{activeClip_, *frameIndex};
}
