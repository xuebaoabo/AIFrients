#include "character/AssistantExpressionInference.h"

#include <array>

namespace
{
template <std::size_t KeywordCount>
bool ContainsAny(
    std::wstring_view text,
    const std::array<std::wstring_view, KeywordCount>& keywords) noexcept
{
    for (const std::wstring_view keyword : keywords)
    {
        if (text.find(keyword) != std::wstring_view::npos)
        {
            return true;
        }
    }
    return false;
}
}

CharacterExpression InferAssistantExpression(
    std::wstring_view assistantText) noexcept
{
    static constexpr std::array SurprisedKeywords{
        std::wstring_view(L"没想到"),
        std::wstring_view(L"居然"),
        std::wstring_view(L"竟然"),
        std::wstring_view(L"天啊"),
        std::wstring_view(L"真的假的"),
        std::wstring_view(L"惊讶"),
        std::wstring_view(L"意外"),
        std::wstring_view(L"太突然了"),
        std::wstring_view(L"😮"),
        std::wstring_view(L"😲"),
        std::wstring_view(L"🤯")};
    static constexpr std::array ShyKeywords{
        std::wstring_view(L"喜欢你"),
        std::wstring_view(L"爱你"),
        std::wstring_view(L"想你"),
        std::wstring_view(L"抱抱"),
        std::wstring_view(L"亲亲"),
        std::wstring_view(L"害羞"),
        std::wstring_view(L"脸红"),
        std::wstring_view(L"心动"),
        std::wstring_view(L"宝贝"),
        std::wstring_view(L"被你夸"),
        std::wstring_view(L"🥰"),
        std::wstring_view(L"😘"),
        std::wstring_view(L"💗"),
        std::wstring_view(L"💕")};
    static constexpr std::array HappyKeywords{
        std::wstring_view(L"太好了"),
        std::wstring_view(L"真棒"),
        std::wstring_view(L"好棒"),
        std::wstring_view(L"开心"),
        std::wstring_view(L"恭喜"),
        std::wstring_view(L"好耶"),
        std::wstring_view(L"哈哈"),
        std::wstring_view(L"嘿嘿"),
        std::wstring_view(L"做到了"),
        std::wstring_view(L"成功了"),
        std::wstring_view(L"😄"),
        std::wstring_view(L"😁"),
        std::wstring_view(L"🥳"),
        std::wstring_view(L"🎉")};
    static constexpr std::array SmileKeywords{
        std::wstring_view(L"没关系"),
        std::wstring_view(L"别担心"),
        std::wstring_view(L"放心"),
        std::wstring_view(L"陪你"),
        std::wstring_view(L"慢慢来"),
        std::wstring_view(L"辛苦了"),
        std::wstring_view(L"当然可以"),
        std::wstring_view(L"可以呀"),
        std::wstring_view(L"嗯嗯"),
        std::wstring_view(L"没问题"),
        std::wstring_view(L"😊"),
        std::wstring_view(L"🙂"),
        std::wstring_view(L"☺️"),
        std::wstring_view(L"🌸")};

    if (ContainsAny(assistantText, SurprisedKeywords))
    {
        return CharacterExpression::Surprised;
    }
    if (ContainsAny(assistantText, ShyKeywords))
    {
        return CharacterExpression::Shy;
    }
    if (ContainsAny(assistantText, HappyKeywords))
    {
        return CharacterExpression::Happy;
    }
    if (ContainsAny(assistantText, SmileKeywords))
    {
        return CharacterExpression::Smile;
    }

    return CharacterExpression::Idle;
}
