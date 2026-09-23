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
        {L"没问题，我们慢慢来。", E::Smile, "ordinary reassurance stays warm"},
        {L"哈哈哈哈，笑得停不下来了！", E::Laughing, "sustained laughter differs from ordinary happiness"},
        {L"我真的很兴奋，终于可以出发啦！", E::Excited, "self-described excitement has its own reaction"},
        {L"我有点得意，这次做得还不错。", E::Proud, "self-described pride is available"},
        {L"我松了一口气，这件事终于解决了。", E::Relieved, "relief is distinct from a reassuring smile"},
        {L"我很感动，谢谢你记得这些小事。", E::Touched, "gratitude can express being touched"},
        {L"我有点担心，我们先确认一下。", E::Worried, "own concern is distinguishable from user concern"},
        {L"我有点尴尬，刚刚叫错名字了。", E::Embarrassed, "embarrassment does not require romantic shyness"},
        {L"我嘟起嘴了，哼。", E::Pouting, "an explicit personal pout is available"},
        {L"我真的很生气，这个玩笑过头了。", E::Angry, "anger requires a personal affirmative cue"},
        {L"我下定决心了，我们再试一次。", E::Determined, "resolve produces a determined expression"},
        {L"我会认真检查每一个细节。", E::Serious, "an explicit serious stance is available"},
        {L"我有点怀疑这个结论，还需要证据。", E::Skeptical, "self-described doubt is available"},
        {L"我有点无聊，来玩个小游戏吧。", E::Bored, "own boredom is available"},
        {L"我有些疲惫，稍微休息一下。", E::Tired, "fatigue differs from bedtime sleepiness"},
        {L"我忍不住哭了，一时说不出更多。", E::Crying, "explicit crying differs from sympathetic sadness"},
        {L"我忍不住偷笑，刚刚藏了个小惊喜。", E::Mischievous, "mischievous self description has its own reaction"},
        {L"我有点无语，一下不知道怎么回答。", E::Speechless, "own speechlessness is available"},
        {L"你今天很生气，我会陪你慢慢来。", E::Smile, "acknowledging user anger cannot make the character angry"},
        {L"你觉得无聊或者疲惫都可以直接告诉我。", E::Idle, "listing user feelings does not impersonate them"},
        {L"你刚才说“我很生气”，我会陪你。", E::Smile, "quoted personal anger is not the assistant's anger"},
        {L"示例是：`我很无语`。", E::Idle, "a code example is not an emotional assertion"},
        {L"如果我很生气，就应该先暂停。", E::Idle, "hypothetical anger is not a present emotion"},
        {L"用户说我很无聊。", E::Idle, "attributed feelings are not the assistant's own stance"},
        {L"并不是我很生气，也没有觉得尴尬。", E::Idle, "negation of a whole self description stays neutral"},
        {L"我不生气，也不担心。", E::Idle, "negated new emotions stay neutral"},
        {L"别生气，先慢慢来。", E::Smile, "reassurance about anger remains warm"},
        {L"我没有感到很兴奋，也不觉得很得意。", E::Idle, "qualified negation does not leak into a positive reaction"},
        {L"听起来你很难过，我有点担心，但我会认真听你说。", E::Sad,
            "distress empathy retains precedence over new own-tone cues"},
        {L"我不生气，不过我真的很感动。", E::Touched,
            "earlier negation does not suppress a later new expression"},
        {L"她说“我很兴奋”。你想听听后续吗？", E::Curious,
            "quoted excitement does not hide the actual conversational question"}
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
