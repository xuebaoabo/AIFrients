#pragma once

#include "character/CharacterActivityState.h"

#include <chrono>

struct MotionRuntimeConfig;

struct CharacterMotionTransform final
{
    // Offsets are fractions of the unanimated character canvas.
    float horizontalOffsetRatio = 0.0f;
    float verticalOffsetRatio = 0.0f;
    float scaleMultiplier = 1.0f;
};

class CharacterMotion final
{
public:
    using Duration = std::chrono::steady_clock::duration;

    [[nodiscard]] static CharacterMotionTransform Sample(
        CharacterActivityState activityState,
        Duration elapsed,
        const MotionRuntimeConfig& tuning) noexcept;
    [[nodiscard]] static CharacterMotionTransform Sanitize(
        const CharacterMotionTransform& transform) noexcept;
};
