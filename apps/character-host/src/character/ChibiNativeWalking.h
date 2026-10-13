#pragma once

#include "character/CharacterAnimationClip.h"
#include "character/CharacterWalkDirection.h"

#include <array>
#include <chrono>
#include <cmath>
#include <vector>
#include <utility>

// Queue a stop by cycle time, rather than waiting to sample one 40 ms frame.
// A busy UI can skip frame zero; the first later tick must still start the exit.
[[nodiscard]] inline std::optional<CharacterAnimationClip::Duration> GetChibiWalkStopDelay(
    const CharacterAnimationClip& loop, CharacterAnimationClip::Duration elapsed) noexcept
{
    using Duration = CharacterAnimationClip::Duration;
    const auto cycle = loop.GetTotalDuration();
    if (elapsed < Duration::zero() || cycle <= Duration::zero() || loop.GetFrames().empty())
        return std::nullopt;
    const auto phase = elapsed % cycle;
    const auto firstFrame = std::chrono::duration_cast<Duration>(loop.GetFrames().front().duration);
    return phase < firstFrame ? Duration::zero() : cycle - phase;
}

// The old side atlas has overlapping shoes and inconsistent sleeve joins.
// Keep those files recoverable, but travel with the complete approved idle
// image until replacement walking artwork passes visual acceptance.
inline std::vector<CharacterAnimationClip> CreateChibiNativeWalkingClips()
{
    using namespace std::chrono_literals;
    std::vector<CharacterAnimationClip> clips;
    for (const auto direction : CharacterWalkDirections)
    {
        const auto idle=[](float lift, std::chrono::milliseconds duration)
        {
            return CharacterAnimationFrame{std::nullopt,duration,std::nullopt,
                CharacterFrameDestination{0.0f,-lift,1122.0f,1402.0f}};
        };
        std::vector<CharacterAnimationFrame> loop;
        for (unsigned int f=0;f<32;++f)
        {
            const double wave=f==0 || f==31 ? 0.0 : std::sin(3.14159265358979323846*f/31.0);
            loop.push_back(idle(static_cast<float>(8.0*wave*wave),40ms));
        }
        clips.emplace_back(GetCharacterWalkStartKind(direction),CharacterExpression::Idle,
            std::vector<CharacterAnimationFrame>{idle(0.0f,80ms)});
        clips.emplace_back(GetCharacterWalkAnimationKind(direction),CharacterExpression::Idle,std::move(loop));
        clips.emplace_back(GetCharacterWalkStopKind(direction),CharacterExpression::Idle,
            std::vector<CharacterAnimationFrame>{idle(0.0f,80ms)});
    }
    return clips;
}
