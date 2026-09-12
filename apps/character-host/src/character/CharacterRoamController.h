#pragma once

#include "character/CharacterWalkDirection.h"

#include <chrono>
#include <optional>
#include <random>
#include <span>

struct CharacterRootPosition final
{
    double xPx = 0.0;
    double yPx = 0.0;
};

struct CharacterRootSize final
{
    double widthPx = 0.0;
    double heightPx = 0.0;
};

struct CharacterRootWorkArea final
{
    double leftPx = 0.0;
    double topPx = 0.0;
    double rightPx = 0.0;
    double bottomPx = 0.0;
};

struct CharacterRootMovementSample final
{
    CharacterRootPosition position;
    bool completed = false;
};

struct CharacterAutoRoamPlan final
{
    CharacterRootPosition targetPosition;
    double pixelsPerSecond = 0.0;
    CharacterWalkDirection direction = CharacterWalkDirection::Right;
};

class CharacterRoamController final
{
public:
    using Clock = std::chrono::steady_clock;
    using Duration = Clock::duration;

    CharacterRoamController();

    [[nodiscard]] bool BeginMove(
        CharacterRootPosition startPosition,
        CharacterRootPosition targetPosition,
        CharacterRootSize windowSize,
        CharacterRootWorkArea workArea,
        double pixelsPerSecond,
        Clock::time_point startedAt) noexcept;
    [[nodiscard]] std::optional<CharacterRootMovementSample> Sample(
        Clock::time_point now) noexcept;
    void SyncRootPosition(CharacterRootPosition position) noexcept;
    void Cancel() noexcept;
    void Reset() noexcept;

    void ScheduleInitialAutoRoam(Clock::time_point scheduledFrom) noexcept;
    void ScheduleNextAutoRoam(Clock::time_point scheduledFrom) noexcept;
    void ScheduleAfterManualMove(Clock::time_point scheduledFrom) noexcept;
    void CancelAutoRoamSchedule() noexcept;
    [[nodiscard]] bool HasScheduledAutoRoam() const noexcept;
    [[nodiscard]] bool IsAutoRoamDue(Clock::time_point now) const noexcept;
    [[nodiscard]] std::optional<CharacterAutoRoamPlan>
        TryCreateAutoRoamPlan(
            CharacterRootPosition currentPosition,
            CharacterRootSize windowSize,
            CharacterRootWorkArea workArea,
            unsigned int windowDpi,
            double speedMinDipPerSecond,
            double speedMaxDipPerSecond,
            std::span<const CharacterWalkDirection> availableDirections) noexcept;
    [[nodiscard]] std::optional<CharacterAutoRoamPlan>
        TryCreateHorizontalAutoRoamPlan(
            CharacterRootPosition currentPosition,
            CharacterRootSize windowSize,
            CharacterRootWorkArea workArea,
            unsigned int windowDpi,
            double speedMinDipPerSecond,
            double speedMaxDipPerSecond) noexcept;

    [[nodiscard]] bool IsMoving() const noexcept;
    [[nodiscard]] bool HasRootPosition() const noexcept;
    [[nodiscard]] std::optional<CharacterRootPosition> GetRootPosition() const noexcept;

private:
    void ScheduleAutoRoam(
        Clock::time_point scheduledFrom,
        double minimumDelaySeconds,
        double maximumDelaySeconds) noexcept;

    std::mt19937 randomEngine_;
    CharacterRootPosition rootPosition_;
    CharacterRootPosition startPosition_;
    CharacterRootPosition targetPosition_;
    Clock::time_point startedAt_{};
    Duration movementDuration_{};
    Clock::time_point nextAutoRoamAt_{};
    bool hasRootPosition_ = false;
    bool moving_ = false;
    bool autoRoamScheduled_ = false;
};
