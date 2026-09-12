#include "character/CharacterRuntime.h"

#include <stdexcept>
#include <utility>

CharacterRuntime::CharacterRuntime(CharacterExpression defaultExpression)
    : expression_(defaultExpression),
      activityStartedAt_(Clock::now())
{
    if (!IsKnownExpression(defaultExpression))
    {
        throw std::invalid_argument("CharacterRuntime requires a known default expression.");
    }
}

CharacterRuntime::~CharacterRuntime()
{
    Shutdown();
}

void CharacterRuntime::SetExpressionChangedCallback(ExpressionChangedCallback callback)
{
    EnsureRunning();
    expressionChangedCallback_ = std::move(callback);
}

void CharacterRuntime::OnUserMessageStarted()
{
    EnsureRunning();
    const Clock::time_point now = Clock::now();
    CancelPendingTransition();
    TransitionTo(
        CharacterActivityState::Thinking,
        CharacterExpression::Thinking,
        now);
}

void CharacterRuntime::OnAssistantReplyCompleted(CharacterExpression expression)
{
    EnsureRunning();

    if (!IsAssistantReactionExpression(expression))
    {
        throw std::invalid_argument(
            "Assistant reactions require a known expression other than Thinking.");
    }

    const Clock::time_point now = Clock::now();
    CancelPendingTransition();
    TransitionTo(CharacterActivityState::Reacting, expression, now);
    pendingIdleDeadline_ = now + ReactionDuration;
}

void CharacterRuntime::OnAssistantReplyFailed()
{
    EnsureRunning();
    const Clock::time_point now = Clock::now();
    CancelPendingTransition();
    TransitionTo(CharacterActivityState::Idle, CharacterExpression::Idle, now);
}

void CharacterRuntime::SetExpressionForDebug(CharacterExpression expression)
{
    EnsureRunning();

    if (!IsKnownExpression(expression))
    {
        throw std::invalid_argument("Debug expression must be a known CharacterExpression value.");
    }

    const Clock::time_point now = Clock::now();
    CancelPendingTransition();
    TransitionTo(CharacterActivityState::Idle, expression, now);
}

void CharacterRuntime::Tick(Clock::time_point now)
{
    EnsureRunning();

    if (!pendingIdleDeadline_ || now < *pendingIdleDeadline_)
    {
        return;
    }

    CancelPendingTransition();
    TransitionTo(CharacterActivityState::Idle, CharacterExpression::Idle, now);
}

void CharacterRuntime::Shutdown() noexcept
{
    if (shutdown_)
    {
        return;
    }

    shutdown_ = true;
    CancelPendingTransition();
    expressionChangedCallback_ = {};
}

CharacterActivityState CharacterRuntime::GetActivityState() const noexcept
{
    return activityState_;
}

CharacterExpression CharacterRuntime::GetExpression() const noexcept
{
    return expression_;
}

CharacterRuntime::Clock::duration CharacterRuntime::GetActivityElapsed(
    Clock::time_point now) const noexcept
{
    return now >= activityStartedAt_
        ? now - activityStartedAt_
        : Clock::duration::zero();
}

bool CharacterRuntime::IsKnownExpression(CharacterExpression expression) noexcept
{
    switch (expression)
    {
    case CharacterExpression::Idle:
    case CharacterExpression::Smile:
    case CharacterExpression::Happy:
    case CharacterExpression::Shy:
    case CharacterExpression::Thinking:
    case CharacterExpression::Surprised:
    case CharacterExpression::Sad:
    case CharacterExpression::Sleepy:
    case CharacterExpression::Wink:
    case CharacterExpression::Starry:
    case CharacterExpression::Curious:
        return true;
    }

    return false;
}

bool CharacterRuntime::IsAssistantReactionExpression(CharacterExpression expression) noexcept
{
    switch (expression)
    {
    case CharacterExpression::Idle:
    case CharacterExpression::Smile:
    case CharacterExpression::Happy:
    case CharacterExpression::Shy:
    case CharacterExpression::Surprised:
    case CharacterExpression::Sad:
    case CharacterExpression::Sleepy:
    case CharacterExpression::Wink:
    case CharacterExpression::Starry:
    case CharacterExpression::Curious:
        return true;
    case CharacterExpression::Thinking:
        return false;
    }

    return false;
}

void CharacterRuntime::EnsureRunning() const
{
    if (shutdown_)
    {
        throw std::logic_error("CharacterRuntime has already been shut down.");
    }
}

void CharacterRuntime::CancelPendingTransition() noexcept
{
    pendingIdleDeadline_.reset();
}

void CharacterRuntime::TransitionTo(
    CharacterActivityState activityState,
    CharacterExpression expression,
    Clock::time_point now)
{
    const bool expressionChanged = expression_ != expression;
    activityState_ = activityState;
    expression_ = expression;
    activityStartedAt_ = now;

    if (expressionChanged && expressionChangedCallback_)
    {
        expressionChangedCallback_(expression_);
    }
}
