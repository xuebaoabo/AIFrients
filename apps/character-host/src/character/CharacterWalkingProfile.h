#pragma once

#include "character/CharacterAnimationClip.h"

#include <chrono>
#include <cmath>
#include <optional>
#include <utility>

enum class CharacterWalkTimingPolicy
{
    UniformFrameDuration,
    AuthoredFrameDurations
};

// A calibrated walk keeps its authored cycle and derives window travel from
// the distance covered in source-image pixels over that complete cycle.
struct CharacterWalkingProfile final
{
    double sourceStridePixels = 0.0;

    [[nodiscard]] std::optional<double> CalculatePixelsPerSecond(
        double imageScale,
        CharacterAnimationClip::Duration cycleDuration) const noexcept
    {
        const double cycleSeconds = std::chrono::duration<double>(cycleDuration).count();
        if (!std::isfinite(sourceStridePixels) || sourceStridePixels <= 0.0
            || !std::isfinite(imageScale) || imageScale <= 0.0
            || !std::isfinite(cycleSeconds) || cycleSeconds <= 0.0)
        {
            return std::nullopt;
        }
        const double speed = sourceStridePixels * imageScale / cycleSeconds;
        return std::isfinite(speed) && speed > 0.0
            ? std::optional<double>(speed) : std::nullopt;
    }
};

[[nodiscard]] inline CharacterAnimationClip CreateCharacterRoamPlaybackClip(
    const CharacterAnimationClip& source,
    const std::optional<CharacterWalkingProfile>& profile,
    std::chrono::milliseconds legacyFrameDuration,
    CharacterWalkTimingPolicy timingPolicy)
{
    auto frames = source.GetFrames();
    // Authored landing phases can retain their rhythm without claiming a
    // calibrated stride or changing the window's configured roaming speed.
    if (!profile && timingPolicy == CharacterWalkTimingPolicy::UniformFrameDuration)
    {
        for (auto& frame : frames)
            frame.duration = legacyFrameDuration;
    }
    return {source.GetKind(), source.GetBaseExpression(), std::move(frames)};
}
