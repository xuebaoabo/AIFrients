#pragma once

#include "character/CharacterAnimationClip.h"

#include <chrono>
#include <cstddef>
#include <optional>

enum class CharacterActionKind
{
    None,
    AnimationClip
};

struct CharacterActionVisualFrame final
{
    const CharacterAnimationClip* clip = nullptr;
    std::size_t frameIndex = 0;
};

class CharacterActionController final
{
public:
    using Clock = std::chrono::steady_clock;

    [[nodiscard]] bool StartAnimationAction(
        const CharacterAnimationClip& clip,
        Clock::time_point startedAt) noexcept;
    [[nodiscard]] bool StartAnimationAction(
        const CharacterAnimationClip& clip,
        CharacterAnimationPlayback playback,
        Clock::time_point startedAt) noexcept;
    void Cancel() noexcept;
    void Reset() noexcept;

    [[nodiscard]] bool HasActiveAction() const noexcept;
    [[nodiscard]] CharacterActionKind GetActiveActionKind() const noexcept;
    [[nodiscard]] bool IsPlaying(
        const CharacterAnimationClip& clip) const noexcept;
    [[nodiscard]] std::optional<CharacterActionVisualFrame> ResolveCurrentFrame(
        Clock::time_point now) noexcept;

private:
    CharacterActionKind activeActionKind_ = CharacterActionKind::None;
    const CharacterAnimationClip* activeClip_ = nullptr;
    CharacterAnimationPlayback playback_ = CharacterAnimationPlayback::Once;
    Clock::time_point actionStartedAt_{};
};
