#pragma once

#include "character/CharacterExpression.h"
#include "character/CharacterMotion.h"

#include <chrono>
#include <optional>

struct CharacterInteractionSample final
{
    CharacterMotionTransform motionTransform;
    std::optional<CharacterExpression> expressionOverride;
};

class CharacterInteractionController final
{
public:
    using Clock = std::chrono::steady_clock;

    void BeginHeadTouch(Clock::time_point startedAt) noexcept;
    void Cancel() noexcept;
    void CancelAndRollbackLastHeadTouch() noexcept;
    void Reset() noexcept;

    [[nodiscard]] bool IsActive(Clock::time_point now) noexcept;
    [[nodiscard]] bool ConsumeCompleted() noexcept;
    [[nodiscard]] std::optional<CharacterInteractionSample> Sample(
        Clock::time_point now) noexcept;

private:
    void ClearActiveReaction() noexcept;
    void CompleteIfExpired(Clock::time_point now) noexcept;

    Clock::time_point startedAt_{};
    Clock::duration activeExpressionDuration_{};
    std::optional<Clock::time_point> lastSuccessfulHeadTouchAt_;
    std::optional<Clock::time_point> previousSuccessfulHeadTouchAt_;
    std::optional<CharacterExpression> activeExpressionOverride_;
    unsigned int headTouchStreak_ = 0;
    unsigned int previousHeadTouchStreak_ = 0;
    bool active_ = false;
    bool completionPending_ = false;
    bool activeTouchCanBeRolledBack_ = false;
};
