#pragma once

#include "character/CharacterActivityState.h"
#include "character/CharacterMotion.h"

#include <chrono>
#include <random>

struct CharacterLifeRuntimeConfig;

class CharacterLifeAnimator final
{
public:
    using Clock = std::chrono::steady_clock;
    using Duration = Clock::duration;

    CharacterLifeAnimator();

    void Reset() noexcept;

    [[nodiscard]] CharacterMotionTransform Sample(
        Clock::time_point now,
        CharacterActivityState activityState,
        Duration activityElapsed,
        float reactingPulseDurationSeconds,
        const CharacterLifeRuntimeConfig& tuning) noexcept;

private:
    enum class IdleMicroEvent
    {
        None,
        SoftSway,
        SoftSettle
    };

    void GenerateBreathingCycleParameters(
        const CharacterLifeRuntimeConfig& tuning) noexcept;
    [[nodiscard]] static float GetBreathingContribution(
        CharacterActivityState activityState,
        Duration activityElapsed,
        float reactingPulseDurationSeconds) noexcept;
    [[nodiscard]] CharacterMotionTransform SampleIdleMicroMotion(
        Clock::time_point now,
        CharacterActivityState activityState,
        const CharacterLifeRuntimeConfig& tuning) noexcept;
    [[nodiscard]] CharacterMotionTransform SampleCurrentIdleMicroEvent(
        double eventElapsedSeconds,
        float strength) const noexcept;
    void ScheduleNextIdleMicroEvent(
        Clock::time_point scheduledFrom,
        bool useReactionRecoveryWindow,
        const CharacterLifeRuntimeConfig& tuning) noexcept;
    void StartIdleMicroEvent(Clock::time_point now) noexcept;
    void CancelIdleMicroEvent() noexcept;

    std::mt19937 randomEngine_;
    std::mt19937 idleMicroRandomEngine_;
    Clock::time_point cycleStartedAt_{};
    float periodSeconds_ = 5.0f;
    float scaleAmplitude_ = 0.0014f;
    float verticalAmplitudeRatio_ = 0.00012f;
    bool cycleStarted_ = false;
    IdleMicroEvent idleMicroEvent_ = IdleMicroEvent::None;
    Clock::time_point idleMicroEventStartedAt_{};
    Clock::time_point nextIdleMicroEventAt_{};
    float idleMicroEventDurationSeconds_ = 0.0f;
    float idleMicroHorizontalAmplitudeRatio_ = 0.0f;
    float idleMicroVerticalAmplitudeRatio_ = 0.0f;
    float idleMicroScaleAmplitude_ = 0.0f;
    float idleMicroDirection_ = 1.0f;
    CharacterActivityState previousActivityState_ = CharacterActivityState::Idle;
    bool nextIdleMicroEventScheduled_ = false;
    bool previousActivityStateKnown_ = false;
};
