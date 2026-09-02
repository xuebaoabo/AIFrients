#include "character/CharacterRoamController.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr double MinimumSpeedPixelsPerSecond = 1.0;
constexpr double MinimumMovementDurationSeconds = 1.0 / 60.0;
constexpr double MaximumMovementDurationSeconds = 300.0;
constexpr double InitialRoamMinimumDelaySeconds = 8.0;
constexpr double InitialRoamMaximumDelaySeconds = 15.0;
constexpr double NextRoamMinimumDelaySeconds = 12.0;
constexpr double NextRoamMaximumDelaySeconds = 28.0;
constexpr double ManualMoveMinimumDelaySeconds = 10.0;
constexpr double ManualMoveMaximumDelaySeconds = 20.0;
constexpr double HorizontalMarginDip = 24.0;
constexpr double MinimumRoamDistanceDip = 180.0;
constexpr double MinimumUsefulRoamDistanceDip = 64.0;
constexpr double PreferredRoamDistanceMinimumDip = 220.0;
constexpr double PreferredRoamDistanceMaximumDip = 520.0;
constexpr double DefaultDpi = 96.0;

bool IsFinitePosition(CharacterRootPosition position) noexcept
{
    return std::isfinite(position.xPx) && std::isfinite(position.yPx);
}

bool IsValidSize(CharacterRootSize size) noexcept
{
    return std::isfinite(size.widthPx)
        && std::isfinite(size.heightPx)
        && size.widthPx > 0.0
        && size.heightPx > 0.0;
}

bool IsValidWorkArea(CharacterRootWorkArea workArea) noexcept
{
    return std::isfinite(workArea.leftPx)
        && std::isfinite(workArea.topPx)
        && std::isfinite(workArea.rightPx)
        && std::isfinite(workArea.bottomPx)
        && workArea.rightPx > workArea.leftPx
        && workArea.bottomPx > workArea.topPx;
}

CharacterRootPosition ClampTargetToWorkArea(
    CharacterRootPosition target,
    CharacterRootSize windowSize,
    CharacterRootWorkArea workArea) noexcept
{
    const double workWidth = workArea.rightPx - workArea.leftPx;
    const double workHeight = workArea.bottomPx - workArea.topPx;
    const double maximumX = windowSize.widthPx >= workWidth
        ? workArea.leftPx
        : workArea.rightPx - windowSize.widthPx;
    const double maximumY = windowSize.heightPx >= workHeight
        ? workArea.topPx
        : workArea.bottomPx - windowSize.heightPx;
    return CharacterRootPosition{
        std::clamp(target.xPx, workArea.leftPx, maximumX),
        std::clamp(target.yPx, workArea.topPx, maximumY)};
}
}

CharacterRoamController::CharacterRoamController()
    : randomEngine_(std::random_device{}())
{
}

bool CharacterRoamController::BeginMove(
    CharacterRootPosition startPosition,
    CharacterRootPosition targetPosition,
    CharacterRootSize windowSize,
    CharacterRootWorkArea workArea,
    double pixelsPerSecond,
    Clock::time_point startedAt) noexcept
{
    Cancel();
    if (!IsFinitePosition(startPosition)
        || !IsFinitePosition(targetPosition)
        || !IsValidSize(windowSize)
        || !IsValidWorkArea(workArea)
        || !std::isfinite(pixelsPerSecond)
        || pixelsPerSecond < MinimumSpeedPixelsPerSecond)
    {
        return false;
    }

    const CharacterRootPosition clampedTarget = ClampTargetToWorkArea(
        targetPosition,
        windowSize,
        workArea);
    const double deltaX = clampedTarget.xPx - startPosition.xPx;
    const double deltaY = clampedTarget.yPx - startPosition.yPx;
    const double distance = std::hypot(deltaX, deltaY);
    if (!std::isfinite(distance))
    {
        return false;
    }

    rootPosition_ = startPosition;
    hasRootPosition_ = true;
    if (distance <= 0.0)
    {
        rootPosition_ = clampedTarget;
        return false;
    }

    const double durationSeconds = std::clamp(
        distance / pixelsPerSecond,
        MinimumMovementDurationSeconds,
        MaximumMovementDurationSeconds);
    movementDuration_ = std::chrono::duration_cast<Duration>(
        std::chrono::duration<double>(durationSeconds));
    if (movementDuration_ <= Duration::zero())
    {
        return false;
    }

    startPosition_ = startPosition;
    targetPosition_ = clampedTarget;
    startedAt_ = startedAt;
    moving_ = true;
    autoRoamScheduled_ = false;
    return true;
}

std::optional<CharacterRootMovementSample> CharacterRoamController::Sample(
    Clock::time_point now) noexcept
{
    if (!moving_ || movementDuration_ <= Duration::zero())
    {
        return std::nullopt;
    }

    const Duration elapsed = now > startedAt_
        ? now - startedAt_
        : Duration::zero();
    const double progress = std::clamp(
        std::chrono::duration<double>(elapsed).count()
            / std::chrono::duration<double>(movementDuration_).count(),
        0.0,
        1.0);
    rootPosition_ = CharacterRootPosition{
        startPosition_.xPx
            + ((targetPosition_.xPx - startPosition_.xPx) * progress),
        startPosition_.yPx
            + ((targetPosition_.yPx - startPosition_.yPx) * progress)};

    const bool completed = progress >= 1.0;
    if (completed)
    {
        rootPosition_ = targetPosition_;
        moving_ = false;
        movementDuration_ = Duration::zero();
    }
    return CharacterRootMovementSample{rootPosition_, completed};
}

void CharacterRoamController::SyncRootPosition(
    CharacterRootPosition position) noexcept
{
    Cancel();
    if (!IsFinitePosition(position))
    {
        hasRootPosition_ = false;
        rootPosition_ = {};
        return;
    }

    rootPosition_ = position;
    hasRootPosition_ = true;
}

void CharacterRoamController::Cancel() noexcept
{
    moving_ = false;
    movementDuration_ = Duration::zero();
    startPosition_ = {};
    targetPosition_ = {};
    startedAt_ = {};
}

void CharacterRoamController::Reset() noexcept
{
    Cancel();
    CancelAutoRoamSchedule();
    rootPosition_ = {};
    hasRootPosition_ = false;
}

void CharacterRoamController::ScheduleInitialAutoRoam(
    Clock::time_point scheduledFrom) noexcept
{
    ScheduleAutoRoam(
        scheduledFrom,
        InitialRoamMinimumDelaySeconds,
        InitialRoamMaximumDelaySeconds);
}

void CharacterRoamController::ScheduleNextAutoRoam(
    Clock::time_point scheduledFrom) noexcept
{
    ScheduleAutoRoam(
        scheduledFrom,
        NextRoamMinimumDelaySeconds,
        NextRoamMaximumDelaySeconds);
}

void CharacterRoamController::ScheduleAfterManualMove(
    Clock::time_point scheduledFrom) noexcept
{
    ScheduleAutoRoam(
        scheduledFrom,
        ManualMoveMinimumDelaySeconds,
        ManualMoveMaximumDelaySeconds);
}

void CharacterRoamController::CancelAutoRoamSchedule() noexcept
{
    nextAutoRoamAt_ = {};
    autoRoamScheduled_ = false;
}

bool CharacterRoamController::HasScheduledAutoRoam() const noexcept
{
    return autoRoamScheduled_;
}

bool CharacterRoamController::IsAutoRoamDue(
    Clock::time_point now) const noexcept
{
    return autoRoamScheduled_ && now >= nextAutoRoamAt_;
}

std::optional<CharacterAutoRoamPlan>
CharacterRoamController::TryCreateHorizontalAutoRoamPlan(
    CharacterRootPosition currentPosition,
    CharacterRootSize windowSize,
    CharacterRootWorkArea workArea,
    unsigned int windowDpi,
    double speedMinDipPerSecond,
    double speedMaxDipPerSecond) noexcept
{
    if (!IsFinitePosition(currentPosition)
        || !IsValidSize(windowSize)
        || !IsValidWorkArea(workArea)
        || windowDpi == 0
        || !std::isfinite(speedMinDipPerSecond)
        || !std::isfinite(speedMaxDipPerSecond)
        || speedMinDipPerSecond <= 0.0
        || speedMinDipPerSecond > speedMaxDipPerSecond)
    {
        return std::nullopt;
    }

    const double pixelsPerDip = static_cast<double>(windowDpi) / DefaultDpi;
    const double workHeight = workArea.bottomPx - workArea.topPx;
    const double maximumY = workArea.bottomPx - windowSize.heightPx;
    if (windowSize.heightPx > workHeight
        || currentPosition.yPx < workArea.topPx
        || currentPosition.yPx > maximumY)
    {
        return std::nullopt;
    }

    const double horizontalMarginPx = HorizontalMarginDip * pixelsPerDip;
    const double minimumX = workArea.leftPx + horizontalMarginPx;
    const double maximumX =
        workArea.rightPx - windowSize.widthPx - horizontalMarginPx;
    if (maximumX < minimumX)
    {
        return std::nullopt;
    }

    const double availableLeft = std::max(
        0.0,
        currentPosition.xPx - minimumX);
    const double availableRight = std::max(
        0.0,
        maximumX - currentPosition.xPx);
    const double maximumAvailableDistance = std::max(
        availableLeft,
        availableRight);
    const double minimumUsefulDistance =
        MinimumUsefulRoamDistanceDip * pixelsPerDip;
    if (maximumAvailableDistance < minimumUsefulDistance)
    {
        return std::nullopt;
    }

    const double requiredDistance = std::min(
        MinimumRoamDistanceDip * pixelsPerDip,
        maximumAvailableDistance);
    const bool leftEligible = availableLeft >= requiredDistance;
    const bool rightEligible = availableRight >= requiredDistance;
    if (!leftEligible && !rightEligible)
    {
        return std::nullopt;
    }

    const int direction = leftEligible && rightEligible
        ? (std::bernoulli_distribution(0.5)(randomEngine_) ? -1 : 1)
        : (leftEligible ? -1 : 1);
    const double availableDistance = direction < 0
        ? availableLeft
        : availableRight;
    const double maximumDistance = std::min(
        PreferredRoamDistanceMaximumDip * pixelsPerDip,
        availableDistance);
    const double minimumDistance = std::max(
        requiredDistance,
        std::min(
            PreferredRoamDistanceMinimumDip * pixelsPerDip,
            maximumDistance));
    const double distance = std::uniform_real_distribution<double>(
        minimumDistance,
        maximumDistance)(randomEngine_);
    const double speed = std::uniform_real_distribution<double>(
        speedMinDipPerSecond * pixelsPerDip,
        speedMaxDipPerSecond * pixelsPerDip)(randomEngine_);
    return CharacterAutoRoamPlan{
        CharacterRootPosition{
            std::clamp(
                currentPosition.xPx + (static_cast<double>(direction) * distance),
                minimumX,
                maximumX),
            currentPosition.yPx},
        speed};
}

void CharacterRoamController::ScheduleAutoRoam(
    Clock::time_point scheduledFrom,
    double minimumDelaySeconds,
    double maximumDelaySeconds) noexcept
{
    const double delaySeconds = std::uniform_real_distribution<double>(
        minimumDelaySeconds,
        maximumDelaySeconds)(randomEngine_);
    nextAutoRoamAt_ = scheduledFrom + std::chrono::duration_cast<Duration>(
        std::chrono::duration<double>(delaySeconds));
    autoRoamScheduled_ = true;
}

bool CharacterRoamController::IsMoving() const noexcept
{
    return moving_;
}

bool CharacterRoamController::HasRootPosition() const noexcept
{
    return hasRootPosition_;
}

std::optional<CharacterRootPosition>
CharacterRoamController::GetRootPosition() const noexcept
{
    return hasRootPosition_
        ? std::optional<CharacterRootPosition>(rootPosition_)
        : std::nullopt;
}
