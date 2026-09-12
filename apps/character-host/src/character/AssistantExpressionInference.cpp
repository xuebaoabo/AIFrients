#include "character/AssistantExpressionInference.h"

namespace
{
bool IsNegated(std::wstring_view text, std::size_t start, std::size_t length) noexcept
{
    // Only check immediate wording, so an earlier clause cannot suppress a
    // later affirmative cue ("不难过，今天很开心").
    static constexpr std::wstring_view NegatingPrefixes[]{
        L"不", L"没", L"没有", L"不是", L"并非", L"别", L"不要", L"不用",
        L"不必", L"不会", L"不能", L"无需", L"毫不", L"未曾", L"不太",
        L"不怎么", L"谈不上", L"没什么", L"没有什么", L"没有那么", L"没那么",
        L"不觉得", L"没觉得", L"没有觉得", L"不感到", L"没有感到",
        L"不再", L"不算", L"不是真的", L"不一定", L"不必感到", L"不要觉得"};
    const std::wstring_view prefix = text.substr(0, start);
    for (const std::wstring_view negation : NegatingPrefixes)
    {
        if (prefix.ends_with(negation))
        {
            return true;
        }
    }

    const std::wstring_view suffix = text.substr(start + length);
    return suffix.starts_with(L"不起来") || suffix.starts_with(L"不了");
}

template <std::size_t KeywordCount>
bool ContainsAffirmativeCue(
    std::wstring_view text,
    const std::wstring_view (&keywords)[KeywordCount]) noexcept
{
    for (const std::wstring_view keyword : keywords)
    {
        std::size_t start = text.find(keyword);
        while (start != std::wstring_view::npos)
        {
            if (!IsNegated(text, start, keyword.size()))
            {
                return true;
            }
            start = text.find(keyword, start + keyword.size());
        }
    }
    return false;
}

bool EndsWithQuestion(std::wstring_view text) noexcept
{
    const std::size_t end = text.find_last_not_of(L" \t\r\n\"'”’」』");
    return end != std::wstring_view::npos && (text[end] == L'？' || text[end] == L'?');
}
}

CharacterExpression InferAssistantExpression(std::wstring_view assistantText) noexcept
{
    // Bound work for unusually long replies and avoid unrelated late examples
    // overwhelming the opening conversational tone.
    assistantText = assistantText.substr(0, 2048);

    static constexpr std::wstring_view SadKeywords[]{
        L"难过", L"伤心", L"失落", L"委屈", L"孤单", L"孤独", L"心疼",
        L"沮丧", L"难受", L"想哭", L"不开心", L"开心不起来", L"开心不了",
        L"不太开心", L"不怎么开心", L"心情不好", L"低落", L"😢", L"😭", L"😔"};
    static constexpr std::wstring_view SleepyKeywords[]{
        L"晚安", L"好困", L"困了", L"想睡", L"早点睡", L"睡个好觉",
        L"该睡觉了", L"打哈欠", L"😴", L"🥱"};
    static constexpr std::wstring_view SurprisedKeywords[]{
        L"没想到", L"居然", L"竟然", L"天啊", L"真的假的", L"惊讶",
        L"意外", L"太突然了", L"😮", L"😲", L"🤯"};
    static constexpr std::wstring_view ShyKeywords[]{
        L"喜欢你", L"爱你", L"好想你", L"很想你", L"想你了", L"亲亲",
        L"害羞", L"脸红", L"心动", L"被你夸", L"🥰", L"😘", L"💗", L"💕"};
    static constexpr std::wstring_view WinkKeywords[]{
        L"开个玩笑", L"逗你", L"眨眨眼", L"眨眼", L"嘻嘻", L"嘿嘿", L"😉"};
    static constexpr std::wstring_view StarryKeywords[]{
        L"好期待", L"很期待", L"期待着", L"期待一下", L"迫不及待",
        L"眼睛都亮了", L"星星眼", L"🤩", L"✨"};
    static constexpr std::wstring_view HappyKeywords[]{
        L"太好了", L"真棒", L"好棒", L"开心", L"恭喜", L"好耶", L"哈哈",
        L"做到了", L"成功了", L"😄", L"😁", L"🥳", L"🎉"};
    static constexpr std::wstring_view CuriousKeywords[]{
        L"好奇", L"想听听", L"想知道", L"愿意说说", L"能告诉我", L"你觉得呢"};
    static constexpr std::wstring_view SmileKeywords[]{
        L"没关系", L"别担心", L"放心", L"陪你", L"慢慢来", L"辛苦了",
        L"抱抱", L"别难过", L"不要难过", L"当然可以", L"可以呀", L"嗯嗯",
        L"没问题", L"😊", L"🙂", L"☺️", L"🌸"};

    // A reply acknowledging distress should not grin because it also says
    // "会开心起来" or "你已经很棒了". Comforting hugs alone remain a warm smile.
    if (ContainsAffirmativeCue(assistantText, SadKeywords))
    {
        return CharacterExpression::Sad;
    }
    if (ContainsAffirmativeCue(assistantText, SleepyKeywords))
    {
        return CharacterExpression::Sleepy;
    }
    if (ContainsAffirmativeCue(assistantText, SurprisedKeywords))
    {
        return CharacterExpression::Surprised;
    }
    if (ContainsAffirmativeCue(assistantText, ShyKeywords))
    {
        return CharacterExpression::Shy;
    }
    if (ContainsAffirmativeCue(assistantText, WinkKeywords))
    {
        return CharacterExpression::Wink;
    }
    if (ContainsAffirmativeCue(assistantText, StarryKeywords))
    {
        return CharacterExpression::Starry;
    }
    if (ContainsAffirmativeCue(assistantText, HappyKeywords))
    {
        return CharacterExpression::Happy;
    }
    if (ContainsAffirmativeCue(assistantText, CuriousKeywords) || EndsWithQuestion(assistantText))
    {
        return CharacterExpression::Curious;
    }
    if (ContainsAffirmativeCue(assistantText, SmileKeywords))
    {
        return CharacterExpression::Smile;
    }
    return CharacterExpression::Idle;
}
