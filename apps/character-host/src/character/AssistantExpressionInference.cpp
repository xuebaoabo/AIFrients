#include "character/AssistantExpressionInference.h"

namespace
{
bool IsQuoted(std::wstring_view text, std::size_t position) noexcept
{
    wchar_t closingQuote = 0;
    for (const wchar_t value : text.substr(0, position))
    {
        if (closingQuote != 0)
        {
            if (value == closingQuote) closingQuote = 0;
            continue;
        }
        switch (value)
        {
        case L'“': closingQuote = L'”'; break;
        case L'‘': closingQuote = L'’'; break;
        case L'「': closingQuote = L'」'; break;
        case L'『': closingQuote = L'』'; break;
        case L'"': case L'\'': case L'`': closingQuote = value; break;
        default: break;
        }
    }
    return closingQuote != 0;
}

bool IsNegated(std::wstring_view text, std::size_t start, std::size_t length) noexcept
{
    // Only check immediate wording, so an earlier clause cannot suppress a
    // later affirmative cue ("不难过，今天很开心").
    static constexpr std::wstring_view NegatingPrefixes[]{
        L"不", L"没", L"没有", L"不是", L"并非", L"别", L"不要", L"不用",
        L"不必", L"不会", L"不能", L"无需", L"毫不", L"未曾", L"不太",
        L"不怎么", L"谈不上", L"没什么", L"没有什么", L"没有那么", L"没那么",
        L"不觉得", L"没觉得", L"没有觉得", L"不感到", L"没有感到",
        L"不再", L"不算", L"不是真的", L"不一定", L"不必感到", L"不要觉得",
        L"没有感到很", L"不觉得很", L"并不是很", L"不是很", L"不怎么感到"};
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

bool IsOwnTone(std::wstring_view text, std::size_t start) noexcept
{
    const std::wstring_view prefix = text.substr(0, start);
    const std::size_t boundary = prefix.find_last_of(L"，。！？；,!?;\n\r");
    const std::wstring_view clause = boundary == std::wstring_view::npos
        ? prefix : prefix.substr(boundary + 1);
    // A quoted example, hypothetical statement or account of the user's mood
    // must not become the character's anger, boredom or suspicion.
    static constexpr std::wstring_view AttributionCues[]{
        L"你说", L"他说", L"她说", L"说我", L"你觉得", L"你以为", L"你认为", L"以为我",
        L"觉得我", L"认为我", L"如果", L"假如", L"假设", L"比如", L"例如", L"当我"};
    for (const auto cue : AttributionCues)
    {
        if (clause.find(cue) != std::wstring_view::npos) return false;
    }
    static constexpr std::wstring_view OwnPrefixes[]{
        L"我", L"我很", L"我好", L"我真", L"我真是", L"我真的", L"我真的很",
        L"我有点", L"我有些", L"我有一点", L"我也", L"我也很", L"我也有点",
        L"我觉得", L"我觉得很", L"我感到", L"我感到很", L"我现在", L"我现在很",
        L"我突然", L"我突然很", L"我忍不住", L"让我", L"让我很", L"让我有点",
        L"我会", L"我要", L"我已经", L"我已经很", L"我都", L"我都快", L"我快"};
    for (const auto ownPrefix : OwnPrefixes)
    {
        if (clause.ends_with(ownPrefix)
            && !IsNegated(text, start - ownPrefix.size(), ownPrefix.size())) return true;
    }
    return false;
}

template <std::size_t KeywordCount>
bool ContainsAffirmativeCue(
    std::wstring_view text,
    const std::wstring_view (&keywords)[KeywordCount],
    bool requireOwnTone = false) noexcept
{
    for (const std::wstring_view keyword : keywords)
    {
        std::size_t start = text.find(keyword);
        while (start != std::wstring_view::npos)
        {
            if (!IsQuoted(text, start) && !IsNegated(text, start, keyword.size())
                && (!requireOwnTone || IsOwnTone(text, start)))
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
        L"抱抱", L"别难过", L"不要难过", L"别生气", L"不要生气", L"别着急",
        L"当然可以", L"可以呀", L"嗯嗯",
        L"没问题", L"😊", L"🙂", L"☺️", L"🌸"};
    static constexpr std::wstring_view LaughingKeywords[]{
        L"哈哈哈哈", L"😂", L"🤣"};
    static constexpr std::wstring_view OwnLaughterKeywords[]{L"笑出声", L"笑得停不下来", L"笑到肚子疼"};
    static constexpr std::wstring_view ExcitedKeywords[]{L"兴奋", L"激动"};
    static constexpr std::wstring_view ProudKeywords[]{L"得意", L"骄傲", L"自豪"};
    static constexpr std::wstring_view RelievedKeywords[]{
        L"松了一口气", L"松了口气", L"安心了", L"如释重负"};
    static constexpr std::wstring_view TouchedKeywords[]{L"感动", L"被你暖到了"};
    static constexpr std::wstring_view WorriedKeywords[]{L"担心", L"担忧", L"不安", L"忐忑"};
    static constexpr std::wstring_view EmbarrassedKeywords[]{L"尴尬", L"窘迫"};
    static constexpr std::wstring_view PoutingKeywords[]{L"鼓起嘴", L"嘟起嘴", L"鼓起脸颊", L"闹别扭"};
    static constexpr std::wstring_view AngryKeywords[]{L"生气", L"愤怒", L"气呼呼"};
    static constexpr std::wstring_view DeterminedKeywords[]{L"下定决心", L"坚定", L"决心"};
    static constexpr std::wstring_view SeriousKeywords[]{L"认真", L"严肃"};
    static constexpr std::wstring_view SkepticalKeywords[]{L"怀疑", L"存疑", L"不太相信"};
    static constexpr std::wstring_view BoredKeywords[]{L"无聊", L"百无聊赖"};
    static constexpr std::wstring_view TiredKeywords[]{L"疲惫", L"疲倦", L"累了", L"好累"};
    static constexpr std::wstring_view CryingKeywords[]{L"哭了", L"哭起来", L"泪流满面", L"掉眼泪"};
    static constexpr std::wstring_view MischievousKeywords[]{L"坏笑", L"偷笑", L"恶作剧"};
    static constexpr std::wstring_view SpeechlessKeywords[]{L"无语", L"说不出话", L"语塞"};

    // A reply acknowledging distress should not grin because it also says
    // "会开心起来" or "你已经很棒了". Comforting hugs alone remain a warm smile.
    if (ContainsAffirmativeCue(assistantText, SadKeywords))
    {
        return CharacterExpression::Sad;
    }
    // Stronger or potentially unfriendly emotions require an explicit self
    // description. Mentioning "你很生气" never makes the companion angry.
    if (ContainsAffirmativeCue(assistantText, CryingKeywords, true)) return CharacterExpression::Crying;
    if (ContainsAffirmativeCue(assistantText, WorriedKeywords, true)) return CharacterExpression::Worried;
    if (ContainsAffirmativeCue(assistantText, AngryKeywords, true)) return CharacterExpression::Angry;
    if (ContainsAffirmativeCue(assistantText, EmbarrassedKeywords, true)) return CharacterExpression::Embarrassed;
    if (ContainsAffirmativeCue(assistantText, TouchedKeywords, true)) return CharacterExpression::Touched;
    if (ContainsAffirmativeCue(assistantText, RelievedKeywords, true)) return CharacterExpression::Relieved;
    if (ContainsAffirmativeCue(assistantText, TiredKeywords, true)) return CharacterExpression::Tired;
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
    if (ContainsAffirmativeCue(assistantText, PoutingKeywords, true)) return CharacterExpression::Pouting;
    if (ContainsAffirmativeCue(assistantText, MischievousKeywords, true)) return CharacterExpression::Mischievous;
    if (ContainsAffirmativeCue(assistantText, SpeechlessKeywords, true)) return CharacterExpression::Speechless;
    if (ContainsAffirmativeCue(assistantText, SkepticalKeywords, true)) return CharacterExpression::Skeptical;
    if (ContainsAffirmativeCue(assistantText, BoredKeywords, true)) return CharacterExpression::Bored;
    if (ContainsAffirmativeCue(assistantText, DeterminedKeywords, true)) return CharacterExpression::Determined;
    if (ContainsAffirmativeCue(assistantText, SeriousKeywords, true)) return CharacterExpression::Serious;
    if (ContainsAffirmativeCue(assistantText, ExcitedKeywords, true)) return CharacterExpression::Excited;
    if (ContainsAffirmativeCue(assistantText, ProudKeywords, true)) return CharacterExpression::Proud;
    if (ContainsAffirmativeCue(assistantText, LaughingKeywords)
        || ContainsAffirmativeCue(assistantText, OwnLaughterKeywords, true)) return CharacterExpression::Laughing;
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
