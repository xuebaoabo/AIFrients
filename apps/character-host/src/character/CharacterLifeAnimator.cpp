#include "character/CharacterLifeAnimator.h"

#include "tuning/RuntimeTuningConfig.h"

#include <cmath>

namespace
{
constexpr double Pi = 3.14159265358979323846;
constexpr double Tau = Pi * 2.0;
constexpr float MinimumScaleAmplitude = 0.0010f;
constexpr float MaximumScaleAmplitude = 0.0018f;
constexpr float MinimumVerticalAmplitudeRatio = 0.00008f;
constexpr float MaximumVerticalAmplitudeRatio = 0.00016f;
constexpr float IdleContribution = 1.0f;
constexpr float ThinkingContribution = 0.45f;
constexpr float ReactingPulseContribution = 0.10f;
constexpr float ReactingHoldContribution = 0.60f;
constexpr float MinimumReactionRecoverySeconds = 3.0f;
constexpr float MaximumReactionRecoverySeconds = 6.0f;
constexpr float MinimumSoftSwayDurationSeconds = 2.0f;
constexpr float MaximumSoftSwayDurationSeconds = 4.0f;
constexpr float MinimumSoftSwayHorizontalAmplitudeRatio = 0.005f;
constexpr float MaximumSoftSwayHorizontalAmplitudeRatio = 0.008f;
constexpr float SoftSwayEnterEndProgress = 0.4f;
constexpr float SoftSwayHoldEndProgress = 0.6f;
constexpr float MinimumSoftSettleDurationSeconds = 1.0f;
constexpr float MaximumSoftSettleDurationSeconds = 2.0f;
constexpr float MinimumSoftSettleVerticalAmplitudeRatio = 0.006f;
constexpr float MaximumSoftSettleVerticalAmplitudeRatio = 0.010f;
constexpr float MinimumSoftSettleScaleAmplitude = 0.0020f;
constexpr float MaximumSoftSettleScaleAmplitude = 0.0040f;

double GetElapsedSeconds(CharacterLifeAnimator::Duration elapsed) noexcept
{
    if (elapsed <= CharacterLifeAnimator::Duration::zero())
    {
        return 0.0;
    }

    const double seconds = std::chrono::duration<double>(elapsed).count();
    return std::isfinite(seconds) ? seconds : 0.0;
}

CharacterLifeAnimator::Duration SecondsToDuration(float seconds) noexcept
{
    return std::chrono::duration_cast<CharacterLifeAnimator::Duration>(
        std::chrono::duration<double>(seconds));
}

float SmoothStep(float progress) noexcept
{
    return progress * progress * (3.0f - (2.0f * progress));
}
}

CharacterLifeAnimator::CharacterLifeAnimator()
    : randomEngine_(std::random_device{}()),
      idleMicroRandomEngine_(std::random_device{}())
{
}

void CharacterLifeAnimator::Reset() noexcept
{
    cycleStarted_ = false;
    CancelIdleMicroEvent();
    nextIdleMicroEventScheduled_ = false;
    previousActivityStateKnown_ = false;
}

CharacterMotionTransform CharacterLifeAnimator::Sample(
    Clock::time_point now,
    CharacterActivityState activityState,
    Duration activityElapsed,
    float reactingPulseDurationSeconds,
    const CharacterLifeRuntimeConfig& tuning) noexcept
{
    if (!tuning.enabled)
    {
        Reset();
        return {};
    }

    if (!cycleStarted_)
    {
        cycleStartedAt_ = now;
        GenerateBreathingCycleParameters(tuning);
        cycleStarted_ = true;
    }

    double cycleElapsedSeconds = GetElapsedSeconds(now - cycleStartedAt_);
    while (cycleElapsedSeconds >= periodSeconds_)
    {
        cycleStartedAt_ += std::chrono::duration_cast<Duration>(
            std::chrono::duration<double>(periodSeconds_));
        GenerateBreathingCycleParameters(tuning);
        cycleElapsedSeconds = GetElapsedSeconds(now - cycleStartedAt_);
    }

    const double progress = cycleElapsedSeconds / periodSeconds_;
    const float breathingAmount = static_cast<float>(
        (1.0 - std::cos(Tau * progress)) * 0.5);
    const float contribution = GetBreathingContribution(
        activityState,
        activityElapsed,
        reactingPulseDurationSeconds);
    const float weightedBreathing =
        breathingAmount * contribution * tuning.breathStrength;
    const float verticalOffsetRatio = weightedBreathing > 0.0f
        ? -verticalAmplitudeRatio_ * weightedBreathing
        : 0.0f;
    const CharacterMotionTransform breathingTransform{
        0.0f,
        verticalOffsetRatio,
        1.0f + (scaleAmplitude_ * weightedBreathing)};
    const CharacterMotionTransform idleMicroTransform = SampleIdleMicroMotion(
        now,
        activityState,
        tuning);

    return CharacterMotionTransform{
        breathingTransform.horizontalOffsetRatio
            + idleMicroTransform.horizontalOffsetRatio,
        breathingTransform.verticalOffsetRatio
            + idleMicroTransform.verticalOffsetRatio,
        breathingTransform.scaleMultiplier
            * idleMicroTransform.scaleMultiplier};
}

void CharacterLifeAnimator::GenerateBreathingCycleParameters(
    const CharacterLifeRuntimeConfig& tuning) noexcept
{
    periodSeconds_ = std::uniform_real_distribution<float>(
        tuning.breathMinPeriodSeconds,
        tuning.breathMaxPeriodSeconds)(randomEngine_);
    scaleAmplitude_ = std::uniform_real_distribution<float>(
        MinimumScaleAmplitude,
        MaximumScaleAmplitude)(randomEngine_);
    verticalAmplitudeRatio_ = std::uniform_real_distribution<float>(
        MinimumVerticalAmplitudeRatio,
        MaximumVerticalAmplitudeRatio)(randomEngine_);
}

float CharacterLifeAnimator::GetBreathingContribution(
    CharacterActivityState activityState,
    Duration activityElapsed,
    float reactingPulseDurationSeconds) noexcept
{
    switch (activityState)
    {
    case CharacterActivityState::Idle:
        return IdleContribution;
    case CharacterActivityState::Thinking:
        return ThinkingContribution;
    case CharacterActivityState::Reacting:
        if (!std::isfinite(reactingPulseDurationSeconds)
            || reactingPulseDurationSeconds <= 0.0f)
        {
            return ReactingHoldContribution;
        }
        return GetElapsedSeconds(activityElapsed) < reactingPulseDurationSeconds
            ? ReactingPulseContribution
            : ReactingHoldContribution;
    }

    return 0.0f;
}

CharacterMotionTransform CharacterLifeAnimator::SampleIdleMicroMotion(
    Clock::time_point now,
    CharacterActivityState activityState,
    const CharacterLifeRuntimeConfig& tuning) noexcept
{
    const bool enteredIdle = !previousActivityStateKnown_
        || (previousActivityState_ != CharacterActivityState::Idle
            && activityState == CharacterActivityState::Idle);
    const bool enteredIdleFromReacting = previousActivityStateKnown_
        && previousActivityState_ == CharacterActivityState::Reacting
        && activityState == CharacterActivityState::Idle;
    previousActivityState_ = activityState;
    previousActivityStateKnown_ = true;

    if (activityState != CharacterActivityState::Idle)
    {
        CancelIdleMicroEvent();
        nextIdleMicroEventScheduled_ = false;
        return {};
    }

    if (enteredIdle)
    {
        CancelIdleMicroEvent();
        ScheduleNextIdleMicroEvent(now, enteredIdleFromReacting, tuning);
    }

    if (idleMicroEvent_ != IdleMicroEvent::None)
    {
        const double eventElapsedSeconds = GetElapsedSeconds(
            now - idleMicroEventStartedAt_);
        if (eventElapsedSeconds >= idleMicroEventDurationSeconds_)
        {
            const Clock::time_point eventFinishedAt = idleMicroEventStartedAt_
                + SecondsToDuration(idleMicroEventDurationSeconds_);
            CancelIdleMicroEvent();
            ScheduleNextIdleMicroEvent(eventFinishedAt, false, tuning);
            return {};
        }

        return SampleCurrentIdleMicroEvent(
            eventElapsedSeconds,
            tuning.idleMicroStrength);
    }

    if (!nextIdleMicroEventScheduled_)
    {
        ScheduleNextIdleMicroEvent(now, false, tuning);
    }

    if (now < nextIdleMicroEventAt_)
    {
        return {};
    }

    StartIdleMicroEvent(now);
    return {};
}

CharacterMotionTransform CharacterLifeAnimator::SampleCurrentIdleMicroEvent(
    double eventElapsedSeconds,
    float strength) const noexcept
{
    if (strength <= 0.0f)
    {
        return {};
    }

    const float progress = static_cast<float>(
        eventElapsedSeconds / idleMicroEventDurationSeconds_);

    switch (idleMicroEvent_)
    {
    case IdleMicroEvent::SoftSway:
    {
        float amount = 1.0f;
        if (progress < SoftSwayEnterEndProgress)
        {
            amount = SmoothStep(progress / SoftSwayEnterEndProgress);
        }
        else if (progress >= SoftSwayHoldEndProgress)
        {
            const float exitProgress =
                (progress - SoftSwayHoldEndProgress)
                / (1.0f - SoftSwayHoldEndProgress);
            amount = 1.0f - SmoothStep(exitProgress);
        }

        return CharacterMotionTransform{
            idleMicroDirection_
                * idleMicroHorizontalAmplitudeRatio_
                * amount
                * strength,
            0.0f,
            1.0f};
    }
    case IdleMicroEvent::SoftSettle:
    {
        const float amount = static_cast<float>(
            (1.0 - std::cos(Tau * progress)) * 0.5);
        return CharacterMotionTransform{
            0.0f,
            idleMicroVerticalAmplitudeRatio_ * amount * strength,
            1.0f - (idleMicroScaleAmplitude_ * amount * strength)};
    }
    case IdleMicroEvent::None:
        return {};
    }

    return {};
}

void CharacterLifeAnimator::ScheduleNextIdleMicroEvent(
    Clock::time_point scheduledFrom,
    bool useReactionRecoveryWindow,
    const CharacterLifeRuntimeConfig& tuning) noexcept
{
    const float minimumSeconds = useReactionRecoveryWindow
        ? MinimumReactionRecoverySeconds
        : tuning.idleMinIntervalSeconds;
    const float maximumSeconds = useReactionRecoveryWindow
        ? MaximumReactionRecoverySeconds
        : tuning.idleMaxIntervalSeconds;
    const float intervalSeconds = std::uniform_real_distribution<float>(
        minimumSeconds,
        maximumSeconds)(idleMicroRandomEngine_);
    nextIdleMicroEventAt_ = scheduledFrom + SecondsToDuration(intervalSeconds);
    nextIdleMicroEventScheduled_ = true;
}

void CharacterLifeAnimator::StartIdleMicroEvent(Clock::time_point now) noexcept
{
    nextIdleMicroEventScheduled_ = false;
    idleMicroEventStartedAt_ = now;
    idleMicroHorizontalAmplitudeRatio_ = 0.0f;
    idleMicroVerticalAmplitudeRatio_ = 0.0f;
    idleMicroScaleAmplitude_ = 0.0f;
    idleMicroDirection_ = 1.0f;

    const bool useSoftSway = std::bernoulli_distribution(0.5)(
        idleMicroRandomEngine_);
    if (useSoftSway)
    {
        idleMicroEvent_ = IdleMicroEvent::SoftSway;
        idleMicroEventDurationSeconds_ = std::uniform_real_distribution<float>(
            MinimumSoftSwayDurationSeconds,
            MaximumSoftSwayDurationSeconds)(idleMicroRandomEngine_);
        idleMicroHorizontalAmplitudeRatio_ =
            std::uniform_real_distribution<float>(
                MinimumSoftSwayHorizontalAmplitudeRatio,
                MaximumSoftSwayHorizontalAmplitudeRatio)(
                    idleMicroRandomEngine_);
        idleMicroDirection_ = std::bernoulli_distribution(0.5)(
            idleMicroRandomEngine_)
            ? 1.0f
            : -1.0f;
        return;
    }

    idleMicroEvent_ = IdleMicroEvent::SoftSettle;
    idleMicroEventDurationSeconds_ = std::uniform_real_distribution<float>(
        MinimumSoftSettleDurationSeconds,
        MaximumSoftSettleDurationSeconds)(idleMicroRandomEngine_);
    idleMicroVerticalAmplitudeRatio_ = std::uniform_real_distribution<float>(
        MinimumSoftSettleVerticalAmplitudeRatio,
        MaximumSoftSettleVerticalAmplitudeRatio)(idleMicroRandomEngine_);
    idleMicroScaleAmplitude_ = std::uniform_real_distribution<float>(
        MinimumSoftSettleScaleAmplitude,
        MaximumSoftSettleScaleAmplitude)(idleMicroRandomEngine_);
}

void CharacterLifeAnimator::CancelIdleMicroEvent() noexcept
{
    idleMicroEvent_ = IdleMicroEvent::None;
    idleMicroEventDurationSeconds_ = 0.0f;
    idleMicroHorizontalAmplitudeRatio_ = 0.0f;
    idleMicroVerticalAmplitudeRatio_ = 0.0f;
    idleMicroScaleAmplitude_ = 0.0f;
    idleMicroDirection_ = 1.0f;
}
