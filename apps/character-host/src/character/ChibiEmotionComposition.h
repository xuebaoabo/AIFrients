#pragma once

#include "character/CharacterVisualState.h"
#include <string>

struct ChibiEmotionComposition final
{
    CharacterExpression base = CharacterExpression::Idle;
    CharacterEffect effect = CharacterEffect::None;
};

// Show reused-face combinations explicitly; authored expression labels remain unchanged.
[[nodiscard]] inline std::wstring ChibiEmotionChoiceLabel(const CharacterExpressionInfo& info)
{
    return std::wstring(info.label) + (info.expression > CharacterExpression::Curious ? L"（组合）" : L"");
}

// Compose only approved Q-version faces and independent transparent stickers.
// These are visual combinations, not newly generated full-character artwork.
[[nodiscard]] constexpr ChibiEmotionComposition GetChibiEmotionComposition(
    CharacterExpression expression) noexcept
{
    using E = CharacterExpression;
    using F = CharacterEffect;
    switch (expression)
    {
    case E::Happy: return {E::Happy, F::Hearts};
    case E::Shy: return {E::Shy, F::Blush};
    case E::Thinking: return {E::Thinking, F::Thought};
    case E::Surprised: return {E::Surprised, F::Sweat};
    case E::Sleepy: return {E::Sleepy, F::Sleep};
    case E::Starry: return {E::Starry, F::Sparkle};
    case E::Curious: return {E::Curious, F::Thought};
    case E::Laughing: return {E::Happy, F::Sparkle};
    case E::Excited: return {E::Starry, F::Hearts};
    case E::Proud: return {E::Wink, F::Sparkle};
    case E::Relieved: return {E::Smile, F::Sweat};
    case E::Touched: return {E::Shy, F::Hearts};
    case E::Worried: return {E::Thinking, F::Sweat};
    case E::Embarrassed: return {E::Shy, F::Sweat};
    case E::Pouting: return {E::Curious, F::Anger};
    case E::Angry: return {E::Thinking, F::Anger};
    case E::Determined: return {E::Smile, F::Anger};
    case E::Serious: return {E::Thinking, F::None};
    case E::Skeptical: return {E::Curious, F::Sweat};
    case E::Bored: return {E::Sleepy, F::Thought};
    case E::Tired: return {E::Sleepy, F::Sweat};
    case E::Crying: return {E::Sad, F::Tears};
    case E::Mischievous: return {E::Wink, F::Hearts};
    case E::Speechless: return {E::Surprised, F::Thought};
    default: return {expression, F::None};
    }
}
