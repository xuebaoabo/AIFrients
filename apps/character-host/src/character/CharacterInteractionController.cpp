#include "character/CharacterInteractionController.h"

#include <algorithm>

namespace
{
constexpr auto HeadTouchMotionDuration = std::chrono::milliseconds(400);
constexpr auto SmileExpressionDuration = std::chrono::milliseconds(1200);
constexpr auto ShyExpressionDuration = std::chrono::milliseconds(1500);
constexpr auto HeadTouchStreakWindow = std::chrono::seconds(8);
constexpr unsigned int ShyStreakThreshold = 3;
constexpr unsigned int MaximumHeadTouchStreak = 5;
constexpr double PressEndProgress = 0.30;
constexpr double ReboundEndProgress = 0.65;
constexpr float PressVerticalOffsetRatio = 0.0020f;
constexpr float PressScaleMultiplier = 0.9960f;
constexpr float ReboundVerticalOffsetRatio = -0.0005f;
constexpr float ReboundScaleMultiplier = 1.0015f;

double SmoothStep(double progress) noexcept
{
    const double clamped = std::clamp(progress, 0.0, 1.0);
    return clamped * clamped * (3.0 - (2.0 * clamped));
}

float Interpolate(float start, float end, double progress) noexcept
{
    return static_cast<float>(
        static_cast<double>(start)
        + ((static_cast<double>(end) - static_cast<double>(start))
            * SmoothStep(progress)));
}

CharacterMotionTransform SampleHeadTouchMotion(
    CharacterInteractionController::Clock::duration elapsed) noexcept
{
    if (elapsed <= CharacterInteractionController::Clock::duration::zero()
        || elapsed >= HeadTouchMotionDuration)
    {
        return {};
    }

    const double progress = std::clamp(
        std::chrono::duration<double>(elapsed).count()
            / std::chrono::duration<double>(HeadTouchMotionDuration).count(),
        0.0,
        1.0);
    CharacterMotionTransform transform;
    if (progress < PressEndProgress)
    {
        const double segmentProgress = progress / PressEndProgress;
        transform.verticalOffsetRatio = Interpolate(
            0.0f,
            PressVerticalOffsetRatio,
            segmentProgress);
        transform.scaleMultiplier = Interpolate(
            1.0f,
            PressScaleMultiplier,
            segmentProgress);
    }
    else if (progress < ReboundEndProgress)
    {
        const double segmentProgress =
            (progress - PressEndProgress)
            / (ReboundEndProgress - PressEndProgress);
        transform.verticalOffsetRatio = Interpolate(
            PressVerticalOffsetRatio,
            ReboundVerticalOffsetRatio,
            segmentProgress);
        transform.scaleMultiplier = Interpolate(
            PressScaleMultiplier,
            ReboundScaleMultiplier,
            segmentProgress);
    }
    else
    {
        const double segmentProgress =
            (progress - ReboundEndProgress)
            / (1.0 - ReboundEndProgress);
        transform.verticalOffsetRatio = Interpolate(
            ReboundVerticalOffsetRatio,
            0.0f,
            segmentProgress);
        transform.scaleMultiplier = Interpolate(
            ReboundScaleMultiplier,
            1.0f,
            segmentProgress);
    }

    return CharacterMotion::Sanitize(transform);
}
}

void CharacterInteractionController::BeginHeadTouch(
    Clock::time_point startedAt) noexcept
{
    previousSuccessfulHeadTouchAt_ = lastSuccessfulHeadTouchAt_;
    previousHeadTouchStreak_ = headTouchStreak_;
    const bool continuesStreak = lastSuccessfulHeadTouchAt_.has_value()
        && startedAt >= *lastSuccessfulHeadTouchAt_
        && startedAt - *lastSuccessfulHeadTouchAt_ <= HeadTouchStreakWindow;
    headTouchStreak_ = continuesStreak
        ? std::min(headTouchStreak_ + 1, MaximumHeadTouchStreak)
        : 1;
    lastSuccessfulHeadTouchAt_ = startedAt;

    activeExpressionOverride_ = headTouchStreak_ >= ShyStreakThreshold
        ? CharacterExpression::Shy
        : CharacterExpression::Smile;
    activeExpressionDuration_ = headTouchStreak_ >= ShyStreakThreshold
        ? ShyExpressionDuration
        : SmileExpressionDuration;
    startedAt_ = startedAt;
    active_ = true;
    completionPending_ = false;
    activeTouchCanBeRolledBack_ = true;
}

void CharacterInteractionController::Cancel() noexcept
{
    ClearActiveReaction();
}

void CharacterInteractionController::CancelAndRollbackLastHeadTouch() noexcept
{
    if (activeTouchCanBeRolledBack_)
    {
        lastSuccessfulHeadTouchAt_ = previousSuccessfulHeadTouchAt_;
        headTouchStreak_ = previousHeadTouchStreak_;
    }
    ClearActiveReaction();
}

void CharacterInteractionController::Reset() noexcept
{
    ClearActiveReaction();
    lastSuccessfulHeadTouchAt_.reset();
    headTouchStreak_ = 0;
}

void CharacterInteractionController::ClearActiveReaction() noexcept
{
    startedAt_ = {};
    activeExpressionDuration_ = Clock::duration::zero();
    previousSuccessfulHeadTouchAt_.reset();
    activeExpressionOverride_.reset();
    previousHeadTouchStreak_ = 0;
    active_ = false;
    completionPending_ = false;
    activeTouchCanBeRolledBack_ = false;
}

bool CharacterInteractionController::IsActive(Clock::time_point now) noexcept
{
    CompleteIfExpired(now);
    return active_;
}

bool CharacterInteractionController::ConsumeCompleted() noexcept
{
    const bool completed = completionPending_;
    completionPending_ = false;
    return completed;
}

std::optional<CharacterInteractionSample>
CharacterInteractionController::Sample(Clock::time_point now) noexcept
{
    CompleteIfExpired(now);
    if (!active_)
    {
        return std::nullopt;
    }

    const Clock::duration elapsed = now - startedAt_;
    return CharacterInteractionSample{
        SampleHeadTouchMotion(elapsed),
        activeExpressionOverride_};
}

void CharacterInteractionController::CompleteIfExpired(
    Clock::time_point now) noexcept
{
    if (!active_
        || now < startedAt_
        || now - startedAt_ < activeExpressionDuration_)
    {
        return;
    }

    startedAt_ = {};
    activeExpressionDuration_ = Clock::duration::zero();
    activeExpressionOverride_.reset();
    active_ = false;
    completionPending_ = true;
}
