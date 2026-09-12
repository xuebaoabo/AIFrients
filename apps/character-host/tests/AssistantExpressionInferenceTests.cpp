#include "character/AssistantExpressionInference.h"
#include "character/CharacterRuntime.h"

#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace
{
void Expect(bool condition, std::string_view message, int& failures)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

struct ReplyCase
{
    std::wstring_view text;
    CharacterExpression expected;
    std::string_view scenario;
};
}

int main()
{
    using E = CharacterExpression;
    int failures = 0;
    static constexpr ReplyCase Cases[]{
        {L"", E::Idle, "empty reply stays neutral"},
        {L"文件已经保存到指定目录。", E::Idle, "ordinary answer stays neutral"},
        {L"不开心也没关系，我会陪你慢慢来。", E::Sad, "unhappy does not match happy"},
        {L"开心不起来的时候，不必勉强自己。", E::Sad, "postfixed inability is sadness"},
        {L"你今天不太开心，我听你说。", E::Sad, "qualified unhappy is sadness"},
        {L"听起来你很难过，抱抱你。你已经很棒了，之后会开心起来的。", E::Sad,
            "empathy wins over hugs and cheering keywords"},
        {L"我知道你很委屈，真棒也不代表必须一直笑。", E::Sad,
            "negative emotion wins over praise"},
        {L"抱抱你，辛苦了，我们慢慢来。", E::Smile, "comforting hug is not romantic shyness"},
        {L"别难过，我陪你。", E::Smile, "negated sadness keeps reassurance warm"},
        {L"我不难过，今天很开心！", E::Happy, "earlier negation does not suppress later happiness"},
        {L"我没有不开心。", E::Idle, "double negative is handled conservatively"},
        {L"没什么意外，一切照常。", E::Idle, "negated accident is not surprise"},
        {L"我不惊讶，这很正常。", E::Idle, "negated surprise is neutral"},
        {L"一点也不惊讶，不过最后那个结果真让人惊讶！", E::Surprised,
            "later affirmative occurrence remains detectable"},
        {L"没想到你居然做到了！", E::Surprised, "affirmative surprise is retained"},
        {L"我想你应该先打开设置。", E::Idle, "speculative wording is not affection"},
        {L"被你夸得有点害羞了。", E::Shy, "explicit shyness remains available"},
        {L"我很喜欢你。", E::Shy, "explicit affection remains available"},
        {L"不是喜欢你，也没有脸红。", E::Idle, "negated affection remains neutral"},
        {L"晚安，今晚睡个好觉。", E::Sleepy, "bedtime reply is sleepy"},
        {L"我好困，忍不住打哈欠了。", E::Sleepy, "sleepy cue is available"},
        {L"我不困了。", E::Idle, "negated sleepy cue stays neutral"},
        {L"开个玩笑，逗你一下。😉", E::Wink, "playful reply winks"},
        {L"不要逗你这句话有些奇怪。", E::Idle, "negated playful cue stays neutral"},
        {L"好期待明天的旅行，眼睛都亮了！", E::Starry, "anticipation uses starry eyes"},
        {L"我好奇你是怎么想到的。", E::Curious, "curiosity has a distinct expression"},
        {L"你想先选哪一个？\n", E::Curious, "clarifying question is curious"},
        {L"路径是 example?value=1，请复制。", E::Idle, "embedded URL punctuation is not a question"},
        {L"太好了，恭喜你成功了！", E::Happy, "celebration stays happy"},
        {L"没问题，我们慢慢来。", E::Smile, "ordinary reassurance stays warm"}
    };
    for (const ReplyCase& test : Cases)
    {
        Expect(InferAssistantExpression(test.text) == test.expected, test.scenario, failures);
    }

    static constexpr std::array AddedExpressions{E::Sad, E::Sleepy, E::Wink, E::Starry, E::Curious};
    for (const E expression : AddedExpressions)
    {
        CharacterRuntime runtime(expression);
        Expect(runtime.GetExpression() == expression, "new expression is a valid initial state", failures);
        E delivered = E::Idle;
        runtime.SetExpressionChangedCallback([&delivered](E next) { delivered = next; });
        runtime.OnUserMessageStarted();
        Expect(runtime.GetExpression() == E::Thinking, "new expression can enter thinking", failures);
        runtime.OnAssistantReplyCompleted(expression);
        Expect(runtime.GetActivityState() == CharacterActivityState::Reacting
                && runtime.GetExpression() == expression && delivered == expression,
            "new chat reaction reaches runtime and observers", failures);
        runtime.Tick(CharacterRuntime::Clock::now() + std::chrono::seconds(7));
        Expect(runtime.GetExpression() == E::Idle && delivered == E::Idle,
            "new reaction returns to idle after its normal duration", failures);
        runtime.SetExpressionForDebug(expression);
        Expect(runtime.GetExpression() == expression, "new expression can be previewed", failures);
    }

    CharacterRuntime runtime(E::Idle);
    bool rejectedThinking = false;
    try
    {
        runtime.OnAssistantReplyCompleted(E::Thinking);
    }
    catch (const std::invalid_argument&)
    {
        rejectedThinking = true;
    }
    Expect(rejectedThinking, "thinking remains an activity rather than a completed reaction", failures);

    std::cout << "AssistantExpressionInferenceTests: " << (failures == 0 ? "PASS" : "FAIL")
              << " (" << std::size(Cases) << " reply cases, 5 expression lifecycle checks)\n";
    return failures == 0 ? 0 : 1;
}
