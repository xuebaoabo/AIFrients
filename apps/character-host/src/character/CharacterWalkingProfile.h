#pragma once

#include "character/CharacterAnimationClip.h"
#include "character/CharacterWalkDirection.h"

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
    // Zero entries retain the uniform calibration used by existing themes.
    std::array<double, 8> directionalSourceStridePixels{};

    [[nodiscard]] double GetSourceStridePixels(
        std::optional<CharacterWalkDirection> direction = std::nullopt) const noexcept
    {
        const auto index = direction ? static_cast<std::size_t>(*direction) : directionalSourceStridePixels.size();
        return index < directionalSourceStridePixels.size() && directionalSourceStridePixels[index] != 0.0
            ? directionalSourceStridePixels[index] : sourceStridePixels;
    }

    [[nodiscard]] std::optional<double> CalculatePixelsPerSecond(
        double imageScale,
        CharacterAnimationClip::Duration cycleDuration,
        std::optional<CharacterWalkDirection> direction = std::nullopt) const noexcept
    {
        const double stride = GetSourceStridePixels(direction);
        const double cycleSeconds = std::chrono::duration<double>(cycleDuration).count();
        if (!std::isfinite(stride) || stride <= 0.0
            || !std::isfinite(imageScale) || imageScale <= 0.0
            || !std::isfinite(cycleSeconds) || cycleSeconds <= 0.0)
        {
            return std::nullopt;
        }
        const double speed = stride * imageScale / cycleSeconds;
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
