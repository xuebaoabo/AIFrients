#pragma once

#include "character/CharacterActivityState.h"
#include "character/CharacterExpression.h"

#include <chrono>
#include <functional>
#include <optional>

class CharacterRuntime final
{
public:
    using Clock = std::chrono::steady_clock;
    using ExpressionChangedCallback = std::function<void(CharacterExpression expression)>;

    explicit CharacterRuntime(CharacterExpression defaultExpression);
    ~CharacterRuntime();

    CharacterRuntime(const CharacterRuntime&) = delete;
    CharacterRuntime& operator=(const CharacterRuntime&) = delete;

    void SetExpressionChangedCallback(ExpressionChangedCallback callback);
    void OnUserMessageStarted();
    void OnAssistantReplyCompleted(CharacterExpression expression);
    void OnAssistantReplyFailed();
    void SetExpressionForDebug(CharacterExpression expression);
    void Tick(Clock::time_point now);
    void Shutdown() noexcept;

    [[nodiscard]] CharacterActivityState GetActivityState() const noexcept;
    [[nodiscard]] CharacterExpression GetExpression() const noexcept;
    [[nodiscard]] Clock::duration GetActivityElapsed(Clock::time_point now) const noexcept;

private:
    static constexpr std::chrono::seconds ReactionDuration{6};

    static bool IsKnownExpression(CharacterExpression expression) noexcept;
    static bool IsAssistantReactionExpression(CharacterExpression expression) noexcept;

    void EnsureRunning() const;
    void CancelPendingTransition() noexcept;
    void TransitionTo(
        CharacterActivityState activityState,
        CharacterExpression expression,
        Clock::time_point now);

    CharacterActivityState activityState_ = CharacterActivityState::Idle;
    CharacterExpression expression_ = CharacterExpression::Idle;
    Clock::time_point activityStartedAt_;
    std::optional<Clock::time_point> pendingIdleDeadline_;
    ExpressionChangedCallback expressionChangedCallback_;
    bool shutdown_ = false;
};
