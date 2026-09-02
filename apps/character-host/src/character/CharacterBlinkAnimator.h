#pragma once

#include "character/CharacterActivityState.h"

#include <chrono>
#include <optional>
#include <random>

class CharacterBlinkAnimator final
{
public:
    using Clock = std::chrono::steady_clock;
    using Duration = Clock::duration;

    CharacterBlinkAnimator();

    [[nodiscard]] std::optional<Clock::time_point> Sample(
        Clock::time_point now,
        CharacterActivityState activityState,
        Duration activityElapsed,
        float reactingPulseDurationSeconds,
        bool blinkAllowed,
        Duration blinkClipDuration) noexcept;

private:
    enum class Phase
    {
        Waiting,
        PlayingClip,
        InterBlinkGap
    };

    [[nodiscard]] static bool IsReactingPulse(
        CharacterActivityState activityState,
        Duration activityElapsed,
        float reactingPulseDurationSeconds) noexcept;
    void ScheduleNextBlink(Clock::time_point scheduledFrom) noexcept;
    void StartBlinkEvent(Clock::time_point startedAt) noexcept;
    void StartBlinkClip(Clock::time_point startedAt) noexcept;
    void FinishBlinkClip(Clock::time_point finishedAt) noexcept;
    void CancelBlink() noexcept;

    std::mt19937 randomEngine_;
    Phase phase_ = Phase::Waiting;
    Clock::time_point nextBlinkAt_{};
    Clock::time_point phaseStartedAt_{};
    Duration interBlinkGapDuration_{};
    bool nextBlinkScheduled_ = false;
    bool secondBlinkPending_ = false;
    bool blinkSuppressed_ = false;
};
