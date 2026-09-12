#pragma once

#include "character/CharacterExpression.h"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <vector>

enum class CharacterAnimationKind
{
    Blink,
    WalkLeft,
    WalkRight,
    TurnClockwise,
    TurnCounterclockwise,
    TurnToLeft,
    TurnToRight,
    TurnFromLeft,
    TurnFromRight,
    Speaking,
    WalkFront,
    WalkBack,
    WalkFrontLeft,
    WalkFrontRight,
    WalkBackLeft,
    WalkBackRight
};

enum class CharacterAnimationPlayback
{
    Once,
    Loop
};

struct CharacterAnimationFrame final
{
    std::optional<std::filesystem::path> relativePath;
    std::chrono::milliseconds duration{};
};

class CharacterAnimationClip final
{
public:
    using Duration = std::chrono::steady_clock::duration;

    CharacterAnimationClip(
        CharacterAnimationKind kind,
        CharacterExpression baseExpression,
        std::vector<CharacterAnimationFrame> frames);

    [[nodiscard]] CharacterAnimationKind GetKind() const noexcept;
    [[nodiscard]] CharacterExpression GetBaseExpression() const noexcept;
    [[nodiscard]] const std::vector<CharacterAnimationFrame>& GetFrames() const noexcept;
    [[nodiscard]] Duration GetTotalDuration() const noexcept;
    [[nodiscard]] std::optional<std::size_t> GetFrameIndex(
        Duration elapsed,
        CharacterAnimationPlayback playback =
            CharacterAnimationPlayback::Once) const noexcept;

private:
    CharacterAnimationKind kind_ = CharacterAnimationKind::Blink;
    CharacterExpression baseExpression_ = CharacterExpression::Idle;
    std::vector<CharacterAnimationFrame> frames_;
    Duration totalDuration_{};
};
