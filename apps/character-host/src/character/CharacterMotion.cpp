#include "character/CharacterMotion.h"

#include "tuning/RuntimeTuningConfig.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr double Pi = 3.14159265358979323846;
constexpr double Tau = Pi * 2.0;
constexpr float MaximumOffsetRatio = 0.05f;
constexpr float MinimumScaleMultiplier = 0.8f;
constexpr float MaximumScaleMultiplier = 1.2f;

double GetElapsedSeconds(CharacterMotion::Duration elapsed) noexcept
{
    if (elapsed <= CharacterMotion::Duration::zero())
    {
        return 0.0;
    }

    const double seconds = std::chrono::duration<double>(elapsed).count();
    return std::isfinite(seconds) ? seconds : 0.0;
}

double GetLoopPhase(double elapsedSeconds, double periodSeconds) noexcept
{
    return Tau * (std::fmod(elapsedSeconds, periodSeconds) / periodSeconds);
}

float FiniteOr(float value, float fallback) noexcept
{
    return std::isfinite(value) ? value : fallback;
}
}

CharacterMotionTransform CharacterMotion::Sample(
    CharacterActivityState activityState,
    Duration elapsed,
    const MotionRuntimeConfig& tuning) noexcept
{
    MotionRuntimeConfig validatedTuning = tuning;
    validatedTuning.Validate();
    const double elapsedSeconds = GetElapsedSeconds(elapsed);
    CharacterMotionTransform transform;

    switch (activityState)
    {
    case CharacterActivityState::Idle:
    {
        const LoopMotionRuntimeConfig& idle = validatedTuning.idle;
        const double phase = GetLoopPhase(elapsedSeconds, idle.periodSeconds);
        transform.horizontalOffsetRatio =
            static_cast<float>(std::sin(phase) * idle.horizontalAmplitudeRatio);
        transform.verticalOffsetRatio =
            static_cast<float>((1.0 - std::cos(phase)) * -idle.verticalAmplitudeRatio);
        transform.scaleMultiplier =
            static_cast<float>(1.0 + ((1.0 - std::cos(phase)) * idle.scaleAmplitude));
        break;
    }
    case CharacterActivityState::Thinking:
    {
        const LoopMotionRuntimeConfig& thinking = validatedTuning.thinking;
        const double phase = GetLoopPhase(elapsedSeconds, thinking.periodSeconds);
        transform.horizontalOffsetRatio =
            static_cast<float>(std::sin(phase) * thinking.horizontalAmplitudeRatio);
        transform.verticalOffsetRatio =
            static_cast<float>((1.0 - std::cos(phase)) * -thinking.verticalAmplitudeRatio);
        transform.scaleMultiplier =
            static_cast<float>(1.0 + ((1.0 - std::cos(phase)) * thinking.scaleAmplitude));
        break;
    }
    case CharacterActivityState::Reacting:
    {
        const ReactingMotionRuntimeConfig& reacting = validatedTuning.reacting;
        const double progress = std::clamp(
            elapsedSeconds / reacting.durationSeconds,
            0.0,
            1.0);
        const double easedProgress = progress * progress * (3.0 - (2.0 * progress));
        const double pulse = std::sin(Pi * easedProgress);
        transform.verticalOffsetRatio =
            static_cast<float>(pulse * -reacting.liftRatio);
        transform.scaleMultiplier =
            static_cast<float>(1.0 + (pulse * reacting.scaleAmplitude));
        break;
    }
    }

    return Sanitize(transform);
}

CharacterMotionTransform CharacterMotion::Sanitize(
    const CharacterMotionTransform& transform) noexcept
{
    return CharacterMotionTransform{
        std::clamp(
            FiniteOr(transform.horizontalOffsetRatio, 0.0f),
            -MaximumOffsetRatio,
            MaximumOffsetRatio),
        std::clamp(
            FiniteOr(transform.verticalOffsetRatio, 0.0f),
            -MaximumOffsetRatio,
            MaximumOffsetRatio),
        std::clamp(
            FiniteOr(transform.scaleMultiplier, 1.0f),
            MinimumScaleMultiplier,
            MaximumScaleMultiplier)};
}
