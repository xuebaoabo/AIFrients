#pragma once

#include <array>
#include <optional>
#include <string_view>

enum class CharacterExpression
{
    Idle,
    Smile,
    Happy,
    Shy,
    Thinking,
    Surprised,
    Sad,
    Sleepy,
    Wink,
    Starry,
    Curious,
    Laughing,
    Excited,
    Proud,
    Relieved,
    Touched,
    Worried,
    Embarrassed,
    Pouting,
    Angry,
    Determined,
    Serious,
    Skeptical,
    Bored,
    Tired,
    Crying,
    Mischievous,
    Speechless
};

struct CharacterExpressionInfo final
{
    CharacterExpression expression;
    std::string_view id;
    std::wstring_view label;
    // Used by appearances without dedicated artwork, always within that appearance.
    CharacterExpression fallback;
};

inline constexpr std::array CharacterExpressions{
    CharacterExpressionInfo{CharacterExpression::Idle, "idle", L"自然", CharacterExpression::Idle},
    CharacterExpressionInfo{CharacterExpression::Smile, "smile", L"微笑", CharacterExpression::Idle},
    CharacterExpressionInfo{CharacterExpression::Happy, "happy", L"开心", CharacterExpression::Smile},
    CharacterExpressionInfo{CharacterExpression::Shy, "shy", L"害羞", CharacterExpression::Smile},
    CharacterExpressionInfo{CharacterExpression::Thinking, "thinking", L"思考", CharacterExpression::Idle},
    CharacterExpressionInfo{CharacterExpression::Surprised, "surprised", L"惊讶", CharacterExpression::Idle},
    CharacterExpressionInfo{CharacterExpression::Sad, "sad", L"难过", CharacterExpression::Thinking},
    CharacterExpressionInfo{CharacterExpression::Sleepy, "sleepy", L"困倦", CharacterExpression::Idle},
    CharacterExpressionInfo{CharacterExpression::Wink, "wink", L"俏皮眨眼", CharacterExpression::Smile},
    CharacterExpressionInfo{CharacterExpression::Starry, "starry", L"期待星星眼", CharacterExpression::Happy},
    CharacterExpressionInfo{CharacterExpression::Curious, "curious", L"疑惑", CharacterExpression::Thinking},
    CharacterExpressionInfo{CharacterExpression::Laughing, "laughing", L"大笑", CharacterExpression::Happy},
    CharacterExpressionInfo{CharacterExpression::Excited, "excited", L"兴奋", CharacterExpression::Happy},
    CharacterExpressionInfo{CharacterExpression::Proud, "proud", L"得意", CharacterExpression::Smile},
    CharacterExpressionInfo{CharacterExpression::Relieved, "relieved", L"松口气", CharacterExpression::Smile},
    CharacterExpressionInfo{CharacterExpression::Touched, "touched", L"感动", CharacterExpression::Shy},
    CharacterExpressionInfo{CharacterExpression::Worried, "worried", L"担心", CharacterExpression::Sad},
    CharacterExpressionInfo{CharacterExpression::Embarrassed, "embarrassed", L"尴尬", CharacterExpression::Shy},
    CharacterExpressionInfo{CharacterExpression::Pouting, "pouting", L"鼓嘴", CharacterExpression::Sad},
    CharacterExpressionInfo{CharacterExpression::Angry, "angry", L"生气", CharacterExpression::Sad},
    CharacterExpressionInfo{CharacterExpression::Determined, "determined", L"坚定", CharacterExpression::Thinking},
    CharacterExpressionInfo{CharacterExpression::Serious, "serious", L"认真", CharacterExpression::Thinking},
    CharacterExpressionInfo{CharacterExpression::Skeptical, "skeptical", L"怀疑", CharacterExpression::Curious},
    CharacterExpressionInfo{CharacterExpression::Bored, "bored", L"无聊", CharacterExpression::Sleepy},
    CharacterExpressionInfo{CharacterExpression::Tired, "tired", L"疲惫", CharacterExpression::Sleepy},
    CharacterExpressionInfo{CharacterExpression::Crying, "crying", L"泪眼", CharacterExpression::Sad},
    CharacterExpressionInfo{CharacterExpression::Mischievous, "mischievous", L"坏笑", CharacterExpression::Wink},
    CharacterExpressionInfo{CharacterExpression::Speechless, "speechless", L"无语", CharacterExpression::Surprised}
};

[[nodiscard]] constexpr const CharacterExpressionInfo* FindCharacterExpression(
    CharacterExpression expression) noexcept
{
    for (const auto& info : CharacterExpressions)
        if (info.expression == expression) return &info;
    return nullptr;
}

[[nodiscard]] constexpr std::optional<CharacterExpression> ParseCharacterExpressionId(
    std::string_view id) noexcept
{
    for (const auto& info : CharacterExpressions)
        if (info.id == id) return info.expression;
    return std::nullopt;
}
