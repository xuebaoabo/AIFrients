#pragma once

#include "character/ChibiPixelScenePresentation.h"

#include <algorithm>
#include <chrono>
#include <cstddef>

struct ChibiCompanionSample final
{
    std::size_t frame = 0;
    float opacity = 0.0f;
    bool eyesOnly = false;
};

// A selected scene is a persistent state. Gestures are occasional events within
// that state, rather than a short movie replaying continuously for fifteen minutes.
[[nodiscard]] inline ChibiCompanionSample SampleChibiCompanion(
    const CharacterAnimationClip& clip, CharacterAnimationClip::Duration elapsed) noexcept
{
    const auto* profile = GetChibiScenePresentation(clip.GetKind());
    if (!profile || elapsed < CharacterAnimationClip::Duration::zero()) return {};
    using namespace std::chrono;
    const auto gestureMs = duration_cast<milliseconds>(clip.GetTotalDuration()).count();
    if (gestureMs <= 0) return {};
    long long period = gestureMs * 4;
    for (const auto quiet : profile->quietMs) period += quiet;
    auto local = duration_cast<milliseconds>(elapsed).count() % period;
    for (const auto quiet : profile->quietMs)
    {
        if (local < quiet)
        {
            if (!profile->blinks) return {};
            const auto blinkClock = local % 27000;
            for (const auto onset : {5200LL, 12900LL, 21900LL})
            {
                const auto t = blinkClock - onset;
                if (t < 0 || t >= 220) continue;
                if (t < 55) return {profile->blinkFrames[0], static_cast<float>(t) / 55.0f, true};
                if (t < 155) return {profile->blinkFrames[1], 1.0f, true};
                return {profile->blinkFrames[2], static_cast<float>(220 - t) / 65.0f, true};
            }
            return {};
        }
        local -= quiet;
        if (local < gestureMs)
        {
            const auto frame = clip.GetFrameIndex(milliseconds(local), CharacterAnimationPlayback::Once);
            const auto fade = std::min({1.0f, static_cast<float>(local) / 180.0f,
                static_cast<float>(gestureMs - local) / 180.0f});
            return {frame.value_or(0), fade, false};
        }
        local -= gestureMs;
    }
    return {};
}
