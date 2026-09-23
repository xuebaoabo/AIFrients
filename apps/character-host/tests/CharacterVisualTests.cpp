#include "character/CharacterVisualController.h"

#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <set>
#include <string_view>

namespace
{
using Controller = CharacterVisualController;
using Clock = Controller::Clock;
using namespace std::chrono_literals;
const Clock::time_point Start{10s};

void Expect(bool condition, std::string_view name, int& failures)
{
    if (!condition)
    {
        std::cerr << "FAILED: " << name << '\n';
        ++failures;
    }
}

void ExpectFinite(const CharacterVisualState& state, std::string_view name, int& failures)
{
    Expect(std::isfinite(state.effectOpacity) && state.effectOpacity >= 0.0f
        && state.effectOpacity <= 1.0f && std::isfinite(state.effectOffsetY)
        && std::isfinite(state.effectScale) && state.effectScale > 0.0f,
        name, failures);
}

void VerifyPriority(int& failures)
{
    Controller controller;
    Controller::Inputs inputs;
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::None, "idle keeps runtime expression", failures);
    inputs.resting = true;
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::Sleep, "resting chooses sleep", failures);
    inputs.modelLoading = true;
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::Waiting, "model loading precedes resting", failures);
    inputs.composerVisible = true;
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::Listening, "composer precedes model loading", failures);
    inputs.activity = CharacterActivityState::Reacting;
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::None, "background loading cannot replace reply reaction", failures);
    controller.TriggerPose(CharacterPose::Heart, 2s, Start);
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::Heart, "short action precedes reacting", failures);
    inputs.activity = CharacterActivityState::Thinking;
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::None, "thinking precedes a normal short action", failures);
    controller.BeginSpeech(1);
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::Speaking, "real speech precedes thinking and normal action", failures);
    controller.TriggerPose(CharacterPose::Gift, 1s, Start, true);
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::Gift, "explicit preview precedes actual speech", failures);
    Expect(controller.Sample(Start + 1s, inputs).pose == CharacterPose::Speaking, "expired preview restores active speech", failures);
    controller.EndSpeech(1);
    Expect(controller.Sample(Start + 1s, inputs).pose == CharacterPose::None, "speech completion restores thinking", failures);
    inputs.activity = CharacterActivityState::Idle;
    Expect(controller.Sample(Start + 1s, inputs).pose == CharacterPose::Listening, "passive state resumes after higher priority work", failures);
}

void VerifyTimedPoses(int& failures)
{
    Controller controller;
    Controller::Inputs inputs;
    inputs.composerVisible = true;
    controller.TriggerPose(CharacterPose::Welcome, 1500ms, Start);
    Expect(controller.Sample(Start + 1499ms, inputs).pose == CharacterPose::Welcome, "short pose lives until its deadline", failures);
    Expect(controller.Sample(Start + 1500ms, inputs).pose == CharacterPose::Listening, "short pose expires at its exact deadline", failures);
    controller.TriggerPose(CharacterPose::Cheer, 0ms, Start + 2s);
    Expect(controller.Sample(Start + 2s, inputs).pose == CharacterPose::Listening, "zero duration does not stick", failures);
    controller.TriggerPose(CharacterPose::Cheer, -1ms, Start + 2s);
    Expect(controller.Sample(Start + 2s, inputs).pose == CharacterPose::Listening, "negative duration does not stick", failures);
    controller.TriggerPose(CharacterPose::Present, 1s, Start + 4s);
    Expect(controller.Sample(Start + 3s, inputs).pose == CharacterPose::Listening, "a future trigger is not visible early", failures);
    Expect(controller.Sample(Start + 4s, inputs).pose == CharacterPose::Present, "a future trigger starts when its time arrives", failures);
    controller.TriggerPose(CharacterPose::Speaking, 1s, Start + 5s, true);
    controller.BeginSpeech(5);
    controller.EndSpeech(5);
    Expect(!controller.IsSpeaking() && controller.Sample(Start + 5500ms, inputs).pose == CharacterPose::Speaking,
        "manual speaking preview has an independent lifetime", failures);
    Expect(controller.Sample(Start + 6s, inputs).pose == CharacterPose::Listening, "manual speaking preview still expires", failures);
    controller.TriggerPose(static_cast<CharacterPose>(999), 1s, Start + 7s);
    Expect(controller.Sample(Start + 7s, inputs).pose == CharacterPose::Listening, "unknown pose cannot replace the character", failures);
}

void VerifySpeechEvents(int& failures)
{
    Controller controller;
    Controller::Inputs inputs;
    controller.BeginSpeech(0);
    Expect(!controller.IsSpeaking(), "zero speech id is ignored", failures);
    controller.BeginSpeech(10);
    controller.BeginSpeech(11);
    controller.EndSpeech(10);
    Expect(controller.IsSpeaking(), "old completion cannot end newer speech", failures);
    controller.BeginSpeech(10);
    controller.EndSpeech(11);
    Expect(!controller.IsSpeaking(), "late old start cannot replace the current request", failures);
    controller.BeginSpeech(11);
    Expect(!controller.IsSpeaking(), "a completed request cannot restart on a duplicate event", failures);
    controller.EndSpeech(12);
    controller.BeginSpeech(12);
    Expect(!controller.IsSpeaking(), "terminal event before start suppresses late playback start", failures);
    controller.BeginSpeech(13);
    controller.BeginSpeech(13);
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::Speaking, "duplicate active start remains harmless", failures);
    controller.EndSpeech(0);
    controller.EndSpeech(9);
    Expect(controller.IsSpeaking(), "unrelated terminal events preserve active speech", failures);
    controller.EndSpeech(13);
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::None, "matching terminal event closes speaking pose", failures);
}

void VerifyFeatureSwitches(int& failures)
{
    Controller controller;
    Controller::Inputs inputs;
    controller.BeginSpeech(1);
    controller.TriggerEffect(CharacterEffect::Hearts, 2s, Start);
    inputs.posesEnabled = false;
    inputs.effectsEnabled = false;
    const auto disabled = controller.Sample(Start + 200ms, inputs);
    Expect(disabled.pose == CharacterPose::None && disabled.effect == CharacterEffect::None
        && controller.IsSpeaking(), "visual toggles preserve actual speech lifecycle", failures);
    inputs.posesEnabled = true;
    inputs.effectsEnabled = true;
    const auto enabled = controller.Sample(Start + 400ms, inputs);
    Expect(enabled.pose == CharacterPose::Speaking && enabled.effect == CharacterEffect::Hearts,
        "reenabling features restores still-active visuals", failures);
    inputs.posesEnabled = false;
    controller.EndSpeech(1);
    inputs.posesEnabled = true;
    Expect(controller.Sample(Start + 600ms, inputs).pose == CharacterPose::None,
        "speech ending while poses are disabled stays ended", failures);
    inputs.effectsEnabled = false;
    (void)controller.Sample(Start + 2s, inputs);
    inputs.effectsEnabled = true;
    Expect(controller.Sample(Start + 2100ms, inputs).effect == CharacterEffect::None,
        "effects continue expiring while disabled", failures);
    controller.TriggerPose(CharacterPose::Welcome, 1s, Start + 3s);
    inputs.posesEnabled = false;
    Expect(controller.Sample(Start + 3200ms, inputs).pose == CharacterPose::None,
        "pose switch hides an active short action", failures);
    inputs.posesEnabled = true;
    Expect(controller.Sample(Start + 3400ms, inputs).pose == CharacterPose::Welcome,
        "reenabling poses restores an unexpired short action", failures);
    inputs.posesEnabled = false;
    (void)controller.Sample(Start + 4s, inputs);
    inputs.posesEnabled = true;
    Expect(controller.Sample(Start + 4200ms, inputs).pose == CharacterPose::None,
        "short actions expire while poses are disabled", failures);
}

void VerifyRestWake(int& failures)
{
    Controller controller;
    Controller::Inputs inputs;
    controller.NotifyInteraction(Start);
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::None, "ordinary interaction does not create a wake pose", failures);
    inputs.resting = true;
    Expect(controller.Sample(Start, inputs).pose == CharacterPose::Sleep, "rest begins sleeping", failures);
    controller.NotifyInteraction(Start + 100ms);
    Expect(controller.Sample(Start + 100ms, inputs).pose == CharacterPose::Wake, "interaction after actual resting wakes", failures);
    controller.NotifyInteraction(Start + 1s);
    Expect(controller.Sample(Start + 1599ms, inputs).pose == CharacterPose::Wake, "wake lasts 1.5 seconds", failures);
    Expect(controller.Sample(Start + 1600ms, inputs).pose == CharacterPose::Sleep, "repeated interaction does not extend wake indefinitely", failures);
    inputs.activity = CharacterActivityState::Thinking;
    (void)controller.Sample(Start + 2s, inputs);
    controller.NotifyInteraction(Start + 2s);
    inputs.resting = false;
    inputs.activity = CharacterActivityState::Idle;
    Expect(controller.Sample(Start + 2s, inputs).pose == CharacterPose::None,
        "resting input hidden by thinking does not count as actual resting", failures);
    controller.TriggerPose(CharacterPose::Sleep, 1s, Start + 3s, true);
    (void)controller.Sample(Start + 3s, inputs);
    controller.NotifyInteraction(Start + 3100ms);
    Expect(controller.Sample(Start + 3100ms, inputs).pose == CharacterPose::Sleep,
        "sleep preview is not a real resting transition", failures);
}

void VerifyEffects(int& failures)
{
    Controller controller;
    Controller::Inputs inputs;
    controller.OnExpression(CharacterExpression::Happy, Start);
    const auto beginning = controller.Sample(Start, inputs);
    const auto middle = controller.Sample(Start + 500ms, inputs);
    const auto ending = controller.Sample(Start + 1700ms, inputs);
    Expect(beginning.effect == CharacterEffect::Sparkle && middle.effect == CharacterEffect::Sparkle,
        "happy starts sparkle", failures);
    Expect(beginning.effectOpacity < middle.effectOpacity && ending.effectOpacity < middle.effectOpacity,
        "transient effect fades in and fades out", failures);
    Expect(middle.effectOffsetY < beginning.effectOffsetY && middle.effectScale != beginning.effectScale,
        "transient effect moves and pulses", failures);
    controller.OnExpression(CharacterExpression::Happy, Start + 1750ms);
    Expect(controller.Sample(Start + 1800ms, inputs).effect == CharacterEffect::None,
        "unchanged expression does not restart the effect every frame", failures);
    controller.OnExpression(CharacterExpression::Shy, Start + 2s);
    Expect(controller.Sample(Start + 2100ms, inputs).effect == CharacterEffect::Blush, "shy starts blush", failures);
    controller.OnExpression(CharacterExpression::Surprised, Start + 3s);
    Expect(controller.Sample(Start + 3100ms, inputs).effect == CharacterEffect::Sweat, "surprised starts sweat", failures);
    controller.OnExpression(CharacterExpression::Idle, Start + 4s);
    controller.OnExpression(CharacterExpression::Happy, Start + 4s);
    Expect(controller.Sample(Start + 4100ms, inputs).effect == CharacterEffect::Sparkle,
        "returning to an expression can start a fresh effect", failures);

    controller.ClearTransient();
    inputs.resting = true;
    const auto sleep = controller.Sample(Start + 5s, inputs);
    Expect(sleep.effect == CharacterEffect::Sleep, "sleep supplies a low priority looping effect", failures);
    controller.TriggerEffect(CharacterEffect::Hearts, 1s, Start + 5s);
    Expect(controller.Sample(Start + 5200ms, inputs).effect == CharacterEffect::Hearts,
        "explicit effect overrides sleep decoration", failures);
    Expect(controller.Sample(Start + 6s, inputs).effect == CharacterEffect::Sleep,
        "sleep decoration resumes after explicit effect expires", failures);
    Expect(controller.Sample(Start + 60s, inputs).effect == CharacterEffect::Sleep,
        "sleep decoration can continue beyond a transient duration", failures);
    controller.TriggerEffect(CharacterEffect::Anger, 0ms, Start + 61s);
    Expect(controller.Sample(Start + 61s, inputs).effect == CharacterEffect::Sleep,
        "zero duration effect leaves ambient sleep available", failures);
}

void VerifyClearingAndFiniteValues(int& failures)
{
    Controller controller;
    Controller::Inputs inputs;
    controller.BeginSpeech(50);
    controller.TriggerPose(CharacterPose::Gift, 2s, Start, true);
    controller.TriggerEffect(CharacterEffect::Hearts, 2s, Start);
    controller.ClearTransient();
    const auto cleared = controller.Sample(Start + 500ms, inputs);
    Expect(cleared.pose == CharacterPose::Speaking && cleared.effect == CharacterEffect::None,
        "clearing transient visuals preserves real speech", failures);
    controller.EndSpeech(50);
    controller.BeginSpeech(49);
    Expect(!controller.IsSpeaking(), "clearing transient visuals preserves stale-event protection", failures);
    controller.Reset();
    controller.BeginSpeech(1);
    Expect(controller.IsSpeaking(), "reset permits a fresh speech sequence", failures);
    controller.Reset();
    Expect(!controller.IsSpeaking() && controller.Sample(Start, inputs).pose == CharacterPose::None,
        "reset clears speech and transient visuals", failures);

    controller.TriggerEffect(CharacterEffect::Tears, 1800ms, Start);
    for (int milliseconds = 0; milliseconds <= 2200; milliseconds += 10)
    {
        ExpectFinite(controller.Sample(Start + std::chrono::milliseconds(milliseconds), inputs),
            "finite bounded transient animation parameters", failures);
    }
    controller.TriggerEffect(CharacterEffect::Blush, std::chrono::milliseconds::max(), Clock::time_point::min());
    ExpectFinite(controller.Sample(Clock::time_point::max(), inputs), "extreme duration stays finite", failures);
    controller.Reset();
    inputs.resting = true;
    ExpectFinite(controller.Sample(Clock::time_point::min(), inputs), "sleep starts with finite parameters", failures);
    ExpectFinite(controller.Sample(Clock::time_point::max(), inputs), "extreme sleep time stays finite", failures);
}

void VerifyActionParsing(int& failures)
{
    constexpr std::array poseNames{
        "pose.none", "pose.welcome", "pose.listening", "pose.speaking", "pose.waiting",
        "pose.sleep", "pose.sleepy", "pose.wake", "pose.present", "pose.point", "pose.remind",
        "pose.heart", "pose.ok", "pose.cheer", "pose.success", "pose.read", "pose.drink",
        "pose.teddy", "pose.hug", "pose.reach", "pose.note", "pose.question", "pose.privacy",
        "pose.offline", "pose.update", "pose.search", "pose.gift", "pose.eyesClosed",
        "pose.eyesHalf", "pose.wink", "pose.starry", "pose.sad"
    };
    std::set<CharacterPose> poses;
    for (const auto name : poseNames)
    {
        const auto pose = Controller::ParsePoseAction(name);
        Expect(pose.has_value(), name, failures);
        if (pose) poses.insert(*pose);
    }
    Expect(poses.size() == 32, "every supported pose action has a distinct mapping", failures);
    Expect(Controller::ParsePoseAction("pose.eyesClosed") == CharacterPose::EyesClosed
        && Controller::ParsePoseAction("pose.eyesHalf") == CharacterPose::EyesHalf
        && Controller::ParsePoseAction("pose.ok") == CharacterPose::Ok
        && Controller::ParsePoseAction("pose.none") == CharacterPose::None,
        "camel case and clear pose actions use their documented names", failures);
    Expect(Controller::ParseEffectAction("effect.blush") == CharacterEffect::Blush
        && Controller::ParseEffectAction("effect.sweat") == CharacterEffect::Sweat
        && Controller::ParseEffectAction("effect.hearts") == CharacterEffect::Hearts
        && Controller::ParseEffectAction("effect.anger") == CharacterEffect::Anger
        && Controller::ParseEffectAction("effect.sleep") == CharacterEffect::Sleep
        && Controller::ParseEffectAction("effect.sparkle") == CharacterEffect::Sparkle
        && Controller::ParseEffectAction("effect.thought") == CharacterEffect::Thought
        && Controller::ParseEffectAction("effect.tears") == CharacterEffect::Tears
        && Controller::ParseEffectAction("effect.none") == CharacterEffect::None,
        "all effect action names resolve", failures);
    for (const std::string_view invalid : {"", "welcome", "pose.", "pose.unknown", "effect.hearts", "pose.welcome.extra"})
    {
        Expect(!Controller::ParsePoseAction(invalid), "pose parser requires an exact supported full action", failures);
    }
    for (const std::string_view invalid : {"", "blush", "effect.", "effect.unknown", "pose.heart", "effect.blush.extra"})
    {
        Expect(!Controller::ParseEffectAction(invalid), "effect parser requires an exact supported full action", failures);
    }
}

void VerifyInteractionRequests(int& failures)
{
    Expect(Controller::ParseInteractionRequest(L"抱抱") == CharacterPose::Hug
        && Controller::ParseInteractionRequest(L"抱抱我") == CharacterPose::Hug
        && Controller::ParseInteractionRequest(L"给我一个拥抱") == CharacterPose::Hug
        && Controller::ParseInteractionRequest(L"拥抱我") == CharacterPose::Hug,
        "explicit hug requests are recognized", failures);
    Expect(Controller::ParseInteractionRequest(L"比心") == CharacterPose::Heart
        && Controller::ParseInteractionRequest(L"给我比个心") == CharacterPose::Heart,
        "explicit heart requests are recognized", failures);
    Expect(Controller::ParseInteractionRequest(L"挥挥手") == CharacterPose::Welcome
        && Controller::ParseInteractionRequest(L"打个招呼") == CharacterPose::Welcome,
        "explicit greeting requests are recognized", failures);
    Expect(Controller::ParseInteractionRequest(L"给我加油") == CharacterPose::Cheer
        && Controller::ParseInteractionRequest(L"加油") == CharacterPose::Cheer,
        "explicit cheer requests are recognized", failures);
    Expect(Controller::ParseInteractionRequest(L"读书") == CharacterPose::Read
        && Controller::ParseInteractionRequest(L"陪我读书") == CharacterPose::Read
        && Controller::ParseInteractionRequest(L"喝杯热茶") == CharacterPose::Drink
        && Controller::ParseInteractionRequest(L"喝杯热饮") == CharacterPose::Drink,
        "explicit reading and drink requests are recognized", failures);
    Expect(Controller::ParseInteractionRequest(L"晚安") == CharacterPose::Sleep
        && Controller::ParseInteractionRequest(L"睡觉吧") == CharacterPose::Sleep
        && Controller::ParseInteractionRequest(L"醒醒") == CharacterPose::Wake
        && Controller::ParseInteractionRequest(L"起床啦") == CharacterPose::Wake
        && Controller::ParseInteractionRequest(L"送我礼物") == CharacterPose::Gift,
        "explicit rest wake and gift requests are recognized", failures);
    Expect(Controller::ParseInteractionRequest(L" \t“抱抱我！”\r\n") == CharacterPose::Hug
        && Controller::ParseInteractionRequest(L"\u3000比心～\u3000") == CharacterPose::Heart,
        "only surrounding whitespace and punctuation are trimmed", failures);
    for (const std::wstring_view message : {L"", L" ！？ ", L"不要抱抱", L"别抱抱我", L"不想比心",
        L"你为什么想抱抱", L"你会比心吗", L"今天我读书了", L"抱抱。不要", L"抱，抱", L"给我一个拥抱然后送礼物"})
    {
        Expect(!Controller::ParseInteractionRequest(message),
            "negations questions narrative and compound requests do not trigger by keyword", failures);
    }
}

void VerifyExpressionRequests(int& failures)
{
    using E = CharacterExpression;
    Expect(Controller::ParseExpressionRequest(L"做个生气的表情") == E::Angry
        && Controller::ParseExpressionRequest(L"请你做一个生气的表情给我看看吧！") == E::Angry,
        "explicit expression commands accept polite preview wording", failures);
    Expect(Controller::ParseExpressionRequest(L"鼓嘴") == E::Pouting
        && Controller::ParseExpressionRequest(L"嘟嘴一下") == E::Pouting
        && Controller::ParseExpressionRequest(L"认真一点") == E::Serious,
        "short intentional requests reach expressions without an old pose equivalent", failures);
    Expect(Controller::ParseExpressionRequest(L"能不能换成感动的表情好吗？") == E::Touched
        && Controller::ParseExpressionRequest(L"无语的表情") == E::Speechless,
        "expression preview requests are available for newly added emotions", failures);
    Expect(Controller::ParseExpressionRequest(L"做个开心的表情") == E::Happy
        && Controller::ParseExpressionRequest(L"笑一个") == E::Smile
        && Controller::ParseExpressionRequest(L"做个思考的表情") == E::Thinking,
        "direct expression requests also preserve existing expressions", failures);
    Expect(Controller::ParseExpressionRequest(L"做个泪眼的表情") == E::Crying
        && Controller::ParseExpressionRequest(L"做个自然的表情") == E::Idle
        && Controller::ParseExpressionRequest(L"做个疑惑的表情") == E::Curious
        && Controller::ParseExpressionRequest(L"做个俏皮眨眼的表情") == E::Wink,
        "expression requests understand the same names shown in the preview catalog", failures);
    for (const std::wstring_view message : {
        L"", L"生气", L"我很生气", L"我今天很无聊", L"不要鼓嘴", L"别做个生气的表情",
        L"请不要做个生气的表情", L"我想知道你为什么生气", L"你认真一点了吗",
        L"他说做个生气的表情", L"如果我让你做个生气的表情呢", L"做个生气的表情，然后笑一个",
        L"做个不存在的表情", L"做个生气的表情会怎样"})
    {
        Expect(!Controller::ParseExpressionRequest(message),
            "feelings, negation, narrative and compound messages do not trigger expression previews", failures);
    }

    Controller controller;
    Controller::Inputs inputs;
    inputs.expressionFirst = true;
    controller.OnExpression(E::Angry, Start);
    Expect(controller.Sample(Start + 100ms, inputs).effect == CharacterEffect::Anger,
        "new anger expression can carry its matching timed effect", failures);
    controller.OnExpression(E::Crying, Start + 1s);
    Expect(controller.Sample(Start + 1100ms, inputs).effect == CharacterEffect::Tears,
        "new crying expression replaces the prior emotion's decoration", failures);
    controller.OnExpression(E::Crying, Start + 2700ms);
    Expect(controller.Sample(Start + 2800ms, inputs).effect == CharacterEffect::None,
        "repeated new expression does not hold its decoration indefinitely", failures);
    inputs.effectsEnabled = false;
    controller.OnExpression(E::Touched, Start + 3s);
    Expect(controller.Sample(Start + 3100ms, inputs).effect == CharacterEffect::None,
        "new expression effects respect the existing setting", failures);
}
}

int main()
{
    int failures = 0;
    VerifyPriority(failures);
    VerifyTimedPoses(failures);
    VerifySpeechEvents(failures);
    VerifyFeatureSwitches(failures);
    VerifyRestWake(failures);
    VerifyEffects(failures);
    VerifyClearingAndFiniteValues(failures);
    VerifyActionParsing(failures);
    VerifyInteractionRequests(failures);
    VerifyExpressionRequests(failures);
    if (failures != 0)
    {
        std::cerr << failures << " character visual test(s) failed.\n";
        return 1;
    }
    std::cout << "Character visual tests passed.\n";
    return 0;
}
