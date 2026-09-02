#include "character/CharacterBlinkAnimator.h"

#include <cmath>

namespace
{
constexpr float MinimumBlinkIntervalSeconds = 3.2f;
constexpr float MaximumBlinkIntervalSeconds = 7.0f;
constexpr float DoubleBlinkProbability = 0.15f;
constexpr float MinimumInterBlinkGapSeconds = 0.100f;
constexpr float MaximumInterBlinkGapSeconds = 0.180f;
constexpr int MaximumPhaseTransitionsPerSample = 16;

double GetElapsedSeconds(CharacterBlinkAnimator::Duration elapsed) noexcept
{
    if (elapsed <= CharacterBlinkAnimator::Duration::zero())
    {
        return 0.0;
    }

    const double seconds = std::chrono::duration<double>(elapsed).count();
    return std::isfinite(seconds) ? seconds : 0.0;
}

CharacterBlinkAnimator::Duration SecondsToDuration(float seconds) noexcept
{
    return std::chrono::duration_cast<CharacterBlinkAnimator::Duration>(
        std::chrono::duration<double>(seconds));
}

}

CharacterBlinkAnimator::CharacterBlinkAnimator()
    : randomEngine_(std::random_device{}())
{
}

std::optional<CharacterBlinkAnimator::Clock::time_point>
CharacterBlinkAnimator::Sample(
    Clock::time_point now,
    CharacterActivityState activityState,
    Duration activityElapsed,
    float reactingPulseDurationSeconds,
    bool blinkAllowed,
    Duration blinkClipDuration) noexcept
{
    const bool suppressBlink = !blinkAllowed
        || blinkClipDuration <= Duration::zero()
        || IsReactingPulse(
            activityState,
            activityElapsed,
            reactingPulseDurationSeconds);
    if (suppressBlink)
    {
        CancelBlink();
        blinkSuppressed_ = true;
        return std::nullopt;
    }

    if (blinkSuppressed_)
    {
        CancelBlink();
        blinkSuppressed_ = false;
        ScheduleNextBlink(now);
        return std::nullopt;
    }

    if (!nextBlinkScheduled_ && phase_ == Phase::Waiting)
    {
        ScheduleNextBlink(now);
        return std::nullopt;
    }

    for (int transition = 0;
         transition < MaximumPhaseTransitionsPerSample;
         ++transition)
    {
        switch (phase_)
        {
        case Phase::Waiting:
            if (now < nextBlinkAt_)
            {
                return std::nullopt;
            }
            StartBlinkEvent(nextBlinkAt_);
            break;
        case Phase::PlayingClip:
        {
            const Clock::time_point finishedAt = phaseStartedAt_ + blinkClipDuration;
            if (now < finishedAt)
            {
                return phaseStartedAt_;
            }
            FinishBlinkClip(finishedAt);
            break;
        }
        case Phase::InterBlinkGap:
        {
            const Clock::time_point gapFinishedAt =
                phaseStartedAt_ + interBlinkGapDuration_;
            if (now < gapFinishedAt)
            {
                return std::nullopt;
            }
            StartBlinkClip(gapFinishedAt);
            break;
        }
        }
    }

    CancelBlink();
    ScheduleNextBlink(now);
    return std::nullopt;
}

bool CharacterBlinkAnimator::IsReactingPulse(
    CharacterActivityState activityState,
    Duration activityElapsed,
    float reactingPulseDurationSeconds) noexcept
{
    return activityState == CharacterActivityState::Reacting
        && std::isfinite(reactingPulseDurationSeconds)
        && reactingPulseDurationSeconds > 0.0f
        && GetElapsedSeconds(activityElapsed) < reactingPulseDurationSeconds;
}

void CharacterBlinkAnimator::ScheduleNextBlink(
    Clock::time_point scheduledFrom) noexcept
{
    const float intervalSeconds = std::uniform_real_distribution<float>(
        MinimumBlinkIntervalSeconds,
        MaximumBlinkIntervalSeconds)(randomEngine_);
    phase_ = Phase::Waiting;
    nextBlinkAt_ = scheduledFrom + SecondsToDuration(intervalSeconds);
    nextBlinkScheduled_ = true;
    secondBlinkPending_ = false;
    interBlinkGapDuration_ = Duration::zero();
}

void CharacterBlinkAnimator::StartBlinkEvent(
    Clock::time_point startedAt) noexcept
{
    nextBlinkScheduled_ = false;
    secondBlinkPending_ = std::bernoulli_distribution(
        DoubleBlinkProbability)(randomEngine_);
    StartBlinkClip(startedAt);
}

void CharacterBlinkAnimator::StartBlinkClip(
    Clock::time_point startedAt) noexcept
{
    phase_ = Phase::PlayingClip;
    phaseStartedAt_ = startedAt;
}

void CharacterBlinkAnimator::FinishBlinkClip(
    Clock::time_point finishedAt) noexcept
{
    if (secondBlinkPending_)
    {
        secondBlinkPending_ = false;
        phase_ = Phase::InterBlinkGap;
        phaseStartedAt_ = finishedAt;
        interBlinkGapDuration_ = SecondsToDuration(
            std::uniform_real_distribution<float>(
                MinimumInterBlinkGapSeconds,
                MaximumInterBlinkGapSeconds)(randomEngine_));
        return;
    }

    ScheduleNextBlink(finishedAt);
}

void CharacterBlinkAnimator::CancelBlink() noexcept
{
    phase_ = Phase::Waiting;
    nextBlinkScheduled_ = false;
    secondBlinkPending_ = false;
    interBlinkGapDuration_ = Duration::zero();
}
