#include "character/CharacterAnimationClip.h"

#include <stdexcept>
#include <utility>

CharacterAnimationClip::CharacterAnimationClip(
    CharacterAnimationKind kind,
    CharacterExpression baseExpression,
    std::vector<CharacterAnimationFrame> frames)
    : kind_(kind),
      baseExpression_(baseExpression),
      frames_(std::move(frames))
{
    if (frames_.empty())
    {
        throw std::invalid_argument("Character animation clip requires at least one frame.");
    }

    for (const CharacterAnimationFrame& frame : frames_)
    {
        if (frame.duration <= std::chrono::milliseconds::zero())
        {
            throw std::invalid_argument(
                "Character animation frame duration must be positive.");
        }
        totalDuration_ += std::chrono::duration_cast<Duration>(frame.duration);
    }
}

CharacterAnimationKind CharacterAnimationClip::GetKind() const noexcept
{
    return kind_;
}

CharacterExpression CharacterAnimationClip::GetBaseExpression() const noexcept
{
    return baseExpression_;
}

const std::vector<CharacterAnimationFrame>& CharacterAnimationClip::GetFrames() const noexcept
{
    return frames_;
}

CharacterAnimationClip::Duration CharacterAnimationClip::GetTotalDuration() const noexcept
{
    return totalDuration_;
}

std::optional<std::size_t> CharacterAnimationClip::GetFrameIndex(
    Duration elapsed,
    CharacterAnimationPlayback playback) const noexcept
{
    if (elapsed < Duration::zero() || totalDuration_ <= Duration::zero())
    {
        return std::nullopt;
    }

    if (playback == CharacterAnimationPlayback::Loop)
    {
        elapsed %= totalDuration_;
    }
    else if (elapsed >= totalDuration_)
    {
        return std::nullopt;
    }

    Duration frameEnd{};
    for (std::size_t index = 0; index < frames_.size(); ++index)
    {
        frameEnd += std::chrono::duration_cast<Duration>(frames_[index].duration);
        if (elapsed < frameEnd)
        {
            return index;
        }
    }

    return std::nullopt;
}
