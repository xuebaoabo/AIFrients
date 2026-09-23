#include "character/CharacterRuntime.h"
#include "character/CharacterSpeechExpression.h"
#include "character/CharacterVisualController.h"

#include <array>
#include <chrono>
#include <exception>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace
{
using Controller = CharacterVisualController;
using Expression = CharacterExpression;
using Pose = CharacterPose;
using namespace std::chrono_literals;
const Controller::Clock::time_point Start{10s};

struct Results final
{
    int checks = 0;
    int failures = 0;

    void Expect(bool condition, std::string_view description)
    {
        ++checks;
        if (!condition)
        {
            ++failures;
            std::cerr << "FAILED: " << description << '\n';
        }
    }
};

void VerifySpeechOutlivesReaction(Results& results)
{
    CharacterRuntime runtime(Expression::Idle);
    CharacterSpeechExpression speech;
    Controller visuals;
    Controller::Inputs inputs;
    inputs.expressionFirst = true;

    runtime.OnUserMessageStarted();
    runtime.OnAssistantReplyCompleted(Expression::Sad);
    speech.Prepare(10, Expression::Sad);
    const auto afterReply = CharacterRuntime::Clock::now();
    runtime.Tick(afterReply + 7s);
    inputs.activity = runtime.GetActivityState();
    results.Expect(runtime.GetExpression() == Expression::Idle
        && inputs.activity == CharacterActivityState::Idle,
        "the real six-second reaction timer has returned to ordinary idle");
    results.Expect(speech.Resolve(runtime.GetExpression()) == Expression::Idle
        && !visuals.IsSpeaking(),
        "a prepared utterance does not claim speaking during a long TTS prebuffer");
    results.Expect(visuals.Sample(afterReply + 7s, inputs).pose == Pose::None,
        "waiting for audio does not display a speaking illustration");

    visuals.BeginSpeech(10);
    speech.Begin(10);
    results.Expect(speech.Resolve(runtime.GetExpression()) == Expression::Sad,
        "actual playback restores the saved reply emotion after the reaction timer expired");
    runtime.Tick(afterReply + 60s);
    const auto longSpeech = visuals.Sample(afterReply + 60s, inputs);
    results.Expect(visuals.IsSpeaking() && longSpeech.pose == Pose::None
        && !longSpeech.expressionOverride
        && speech.Resolve(runtime.GetExpression()) == Expression::Sad,
        "a long utterance retains its emotion without a full-body speaking pose");
    visuals.EndSpeech(10);
    speech.End(10);
    results.Expect(!visuals.IsSpeaking()
        && speech.Resolve(runtime.GetExpression()) == Expression::Idle,
        "the matching playback completion releases the saved emotion");
}

void VerifyExpandedExpressionRuntime(Results& results)
{
    results.Expect(CharacterExpressions.size() == 28, "the expression catalog exposes 28 emotions");
    std::set<Expression> values;
    std::set<std::string_view> ids;
    CharacterRuntime runtime(Expression::Idle);
    CharacterSpeechExpression speech;
    std::uint64_t speechId = 100;
    for (const auto& info : CharacterExpressions)
    {
        results.Expect(values.insert(info.expression).second && ids.insert(info.id).second
            && !info.label.empty() && FindCharacterExpression(info.fallback),
            "catalog expressions and preview ids are unique with valid labels and fallbacks");
        results.Expect(ParseCharacterExpressionId(info.id) == info.expression,
            "each tuning preview id resolves to the same runtime expression");
        runtime.SetExpressionForDebug(info.expression);
        results.Expect(runtime.GetExpression() == info.expression,
            "every expanded expression can be manually previewed");
        if (info.expression == Expression::Thinking) continue;
        runtime.OnUserMessageStarted();
        runtime.OnAssistantReplyCompleted(info.expression);
        results.Expect(runtime.GetExpression() == info.expression
            && runtime.GetActivityState() == CharacterActivityState::Reacting,
            "every non-thinking expression can complete a real assistant reply");
        speech.Prepare(++speechId, info.expression);
        speech.Begin(speechId);
        runtime.Tick(CharacterRuntime::Clock::now() + 7s);
        results.Expect(runtime.GetExpression() == Expression::Idle
            && speech.Resolve(runtime.GetExpression()) == info.expression,
            "each expanded emotion survives the reaction timer during speech");
        speech.End(speechId);
        results.Expect(speech.Resolve(runtime.GetExpression()) == Expression::Idle,
            "speech completion releases each expanded emotion");
    }
    for (const auto id : {"", "Laughing", "laughing.extra", "pose.laughing", " angry", "unknown"})
        results.Expect(!ParseCharacterExpressionId(id), "preview action ids must match exactly");
    for (const auto expression : {Expression::Thinking, static_cast<Expression>(999)})
    {
        bool rejected = false;
        try { runtime.OnAssistantReplyCompleted(expression); }
        catch (const std::invalid_argument&) { rejected = true; }
        results.Expect(rejected, "expansion preserves the pending-thinking and invalid-reaction guards");
    }
    results.Expect(!FindCharacterExpression(static_cast<Expression>(999)),
        "an unknown enum value cannot enter the expression catalog");
}

void VerifySpeechRequestIsolation(Results& results)
{
    CharacterSpeechExpression speech;
    Controller visuals;
    speech.Prepare(20, Expression::Happy);
    speech.Begin(20);
    visuals.BeginSpeech(20);
    results.Expect(speech.Resolve(Expression::Idle) == Expression::Happy,
        "the first utterance starts with its own emotion");

    speech.Prepare(21, Expression::Curious);
    speech.End(20);
    visuals.EndSpeech(20);
    results.Expect(speech.Resolve(Expression::Thinking) == Expression::Thinking
        && !visuals.IsSpeaking(),
        "replacing a request releases the old emotion while the replacement is buffering");
    speech.Begin(21);
    visuals.BeginSpeech(21);
    speech.Begin(20);
    visuals.BeginSpeech(20);
    speech.End(20);
    visuals.EndSpeech(20);
    results.Expect(speech.Resolve(Expression::Idle) == Expression::Curious
        && visuals.IsSpeaking(),
        "stale start and completion events cannot replace the current utterance");
    speech.End(0);
    visuals.EndSpeech(0);
    speech.Begin(0);
    visuals.BeginSpeech(0);
    results.Expect(speech.Resolve(Expression::Idle) == Expression::Curious
        && visuals.IsSpeaking(),
        "zero-id callbacks cannot disturb active speech");

    speech.End(21);
    visuals.EndSpeech(21);
    speech.Begin(21);
    visuals.BeginSpeech(21);
    results.Expect(speech.Resolve(Expression::Smile) == Expression::Smile
        && !visuals.IsSpeaking(),
        "an ended utterance cannot restart from a late duplicate playback event");

    speech.Prepare(22, Expression::Starry);
    speech.End(22);
    visuals.EndSpeech(22);
    speech.Begin(22);
    visuals.BeginSpeech(22);
    results.Expect(speech.Resolve(Expression::Idle) == Expression::Idle
        && !visuals.IsSpeaking(),
        "cancelling a replacement before playback prevents a later start from restoring it");
    speech.Prepare(23, Expression::Wink);
    speech.Begin(23);
    visuals.BeginSpeech(23);
    speech.End(22);
    visuals.EndSpeech(22);
    results.Expect(speech.Resolve(Expression::Idle) == Expression::Wink
        && visuals.IsSpeaking(),
        "a fresh utterance after cancellation remains independent of older terminal events");

    speech.Prepare(0, Expression::Shy);
    speech.Begin(0);
    results.Expect(speech.Resolve(Expression::Idle) == Expression::Idle,
        "a zero-id Speak result clears the prior emotion and cannot begin a phantom utterance");
}

void VerifyExpressionFirstStates(Results& results)
{
    Controller visuals;
    Controller::Inputs inputs;
    inputs.expressionFirst = true;
    visuals.TriggerPose(Pose::Welcome, 1s, Start);
    const auto welcome = visuals.Sample(Start + 100ms, inputs);
    results.Expect(welcome.pose == Pose::None && welcome.expressionOverride == Expression::Smile,
        "cream welcome shows a smile instead of replacing the entire pose");
    results.Expect(!visuals.Sample(Start + 1s, inputs).expressionOverride,
        "the welcome expression ends with the short event");
    inputs.resting = true;
    const auto rest = visuals.Sample(Start + 2s, inputs);
    results.Expect(rest.pose == Pose::None && rest.expressionOverride == Expression::Sleepy,
        "cream rest shows the existing sleepy expression");
    visuals.NotifyInteraction(Start + 2100ms);
    const auto wake = visuals.Sample(Start + 2200ms, inputs);
    results.Expect(wake.pose == Pose::None && wake.expressionOverride == Expression::Smile,
        "interaction after resting wakes with a smile");

    visuals.ClearTransient();
    inputs.resting = false;
    for (const auto activity : {CharacterActivityState::Thinking, CharacterActivityState::Reacting})
    {
        inputs.activity = activity;
        inputs.composerVisible = true;
        inputs.modelLoading = true;
        const auto state = visuals.Sample(Start + 4s, inputs);
        results.Expect(state.pose == Pose::None && !state.expressionOverride,
            "thinking and reply emotion retain priority over composer and model loading");
    }
    inputs.activity = CharacterActivityState::Idle;
    const auto listening = visuals.Sample(Start + 4s, inputs);
    results.Expect(listening.pose == Pose::None && !listening.expressionOverride,
        "cream listening retains the current expression");
    inputs.composerVisible = false;
    const auto loading = visuals.Sample(Start + 4s, inputs);
    results.Expect(loading.pose == Pose::None && !loading.expressionOverride,
        "cream model loading retains the current expression");

    inputs.expressionFirst = false;
    results.Expect(visuals.Sample(Start + 4s, inputs).pose == Pose::Waiting,
        "non-expression-first appearances retain the model-loading pose");
    inputs.composerVisible = true;
    results.Expect(visuals.Sample(Start + 4s, inputs).pose == Pose::Listening,
        "non-expression-first appearances retain the listening pose");
    inputs.composerVisible = false;
    inputs.modelLoading = false;
    inputs.resting = true;
    results.Expect(visuals.Sample(Start + 4s, inputs).pose == Pose::Sleep,
        "non-expression-first appearances retain the resting pose");
    visuals.BeginSpeech(30);
    results.Expect(visuals.Sample(Start + 4s, inputs).pose == Pose::Speaking,
        "non-expression-first appearances retain the speaking pose");
}

void VerifyPreviewAndSwitchesDuringSpeech(Results& results)
{
    CharacterSpeechExpression speech;
    Controller visuals;
    Controller::Inputs inputs;
    inputs.expressionFirst = true;
    speech.Prepare(40, Expression::Shy);
    speech.Begin(40);
    visuals.BeginSpeech(40);
    visuals.TriggerPose(Pose::Welcome, 5s, Start);
    const auto speaking = visuals.Sample(Start + 100ms, inputs);
    results.Expect(speaking.pose == Pose::None && !speaking.expressionOverride,
        "actual speech suppresses a queued automatic welcome expression");
    visuals.TriggerPose(Pose::Read, 1s, Start, true);
    const auto preview = visuals.Sample(Start + 200ms, inputs);
    results.Expect(preview.pose == Pose::Read && !preview.expressionOverride
        && visuals.IsPosePreviewActive(Start + 200ms)
        && speech.Resolve(Expression::Idle) == Expression::Shy,
        "an explicit old pose preview wins while the underlying speech emotion stays intact");
    const auto resumed = visuals.Sample(Start + 1s, inputs);
    results.Expect(resumed.pose == Pose::None && !resumed.expressionOverride
        && !visuals.IsPosePreviewActive(Start + 1s)
        && speech.Resolve(Expression::Idle) == Expression::Shy,
        "preview expiration returns to the ongoing utterance without restarting it");

    inputs.posesEnabled = false;
    inputs.effectsEnabled = false;
    const auto disabled = visuals.Sample(Start + 2s, inputs);
    results.Expect(disabled.pose == Pose::None && !disabled.expressionOverride
        && visuals.IsSpeaking() && speech.Resolve(Expression::Idle) == Expression::Shy,
        "disabling visual poses and effects leaves real speech and its emotion running");
    visuals.EndSpeech(40);
    speech.End(40);
    inputs.posesEnabled = true;
    results.Expect(!visuals.IsSpeaking() && speech.Resolve(Expression::Idle) == Expression::Idle
        && !visuals.Sample(Start + 3s, inputs).expressionOverride,
        "speech completion while visuals are disabled remains complete after re-enabling them");
}

void VerifyInteractionMeaning(Results& results)
{
    struct Request final { std::wstring_view text; Pose pose; Expression expression; };
    constexpr std::array requests{
        Request{L"抱抱", Pose::Hug, Expression::Smile},
        Request{L"比心", Pose::Heart, Expression::Shy},
        Request{L"给我加油", Pose::Cheer, Expression::Happy},
        Request{L"晚安", Pose::Sleep, Expression::Sleepy},
        Request{L"陪我读书", Pose::Read, Expression::Thinking},
        Request{L"眨个眼", Pose::Wink, Expression::Wink},
        Request{L"眨眨眼", Pose::Wink, Expression::Wink},
        Request{L"俏皮一点", Pose::Wink, Expression::Wink},
        Request{L"星星眼", Pose::Starry, Expression::Starry},
        Request{L"露出星星眼", Pose::Starry, Expression::Starry},
        Request{L"困一点的表情", Pose::Sleepy, Expression::Sleepy},
        Request{L"疑惑的表情", Pose::Question, Expression::Curious},
        Request{L"难过的表情", Pose::Sad, Expression::Sad}};
    for (const auto& request : requests)
    {
        const auto pose = Controller::ParseInteractionRequest(request.text);
        results.Expect(pose == request.pose && pose
            && Controller::ExpressionForPose(*pose) == request.expression,
            "an explicit interaction resolves to its intended expression");
    }
    results.Expect(Controller::ParseInteractionRequest(L" \t“眨个眼！”\r\n") == Pose::Wink
        && Controller::ParseInteractionRequest(L"\u3000疑惑的表情～\u3000") == Pose::Question,
        "surrounding punctuation and whitespace preserve an explicit expression request");
    for (const std::wstring_view text : {L"不要眨个眼", L"别露出星星眼", L"你会眨眨眼吗",
        L"她露出星星眼", L"我今天有点难过", L"难过的表情是什么意思", L"眨个眼然后比心",
        L"星星，眼", L"", L" ！？ "})
    {
        results.Expect(!Controller::ParseInteractionRequest(text),
            "negations, questions and incidental emotion words do not trigger an expression request");
    }
    for (const auto pose : {Pose::None, Pose::Listening, Pose::Waiting, Pose::Speaking,
        static_cast<Pose>(999)})
        results.Expect(!Controller::ExpressionForPose(pose),
            "passive and unknown poses cannot overwrite the chosen emotion");
}

void VerifyThoughtfulFeedbackIsPresentation(Results& results)
{
    CharacterRuntime runtime(Expression::Idle);
    CharacterSpeechExpression speech;
    Controller visuals;
    Controller::Inputs inputs;
    inputs.expressionFirst = true;
    runtime.OnUserMessageStarted();
    runtime.OnAssistantReplyCompleted(Expression::Smile);
    inputs.activity = runtime.GetActivityState();
    visuals.TriggerPose(Pose::Read, 6s, Start);
    const auto reading = visuals.Sample(Start + 100ms, inputs);
    results.Expect(reading.pose == Pose::None && reading.expressionOverride == Expression::Thinking
        && runtime.GetActivityState() == CharacterActivityState::Reacting,
        "reading feedback can look thoughtful without inventing a pending model request");
    speech.Prepare(50, Expression::Thinking);
    speech.Begin(50);
    visuals.BeginSpeech(50);
    const auto spokenReading = visuals.Sample(Start + 7s, inputs);
    results.Expect(spokenReading.pose == Pose::None && !spokenReading.expressionOverride
        && speech.Resolve(runtime.GetExpression()) == Expression::Thinking,
        "a thoughtful utterance can outlive the reading feedback without a runtime Thinking reaction");
    speech.End(50);
    visuals.EndSpeech(50);
    results.Expect(speech.Resolve(runtime.GetExpression()) == Expression::Smile
        && !visuals.Sample(Start + 8s, inputs).expressionOverride,
        "ending thoughtful speech returns to the existing runtime emotion");
}
}

int main()
{
    Results results;
    try
    {
        VerifyExpandedExpressionRuntime(results);
        VerifySpeechOutlivesReaction(results);
        VerifySpeechRequestIsolation(results);
        VerifyExpressionFirstStates(results);
        VerifyPreviewAndSwitchesDuringSpeech(results);
        VerifyInteractionMeaning(results);
        VerifyThoughtfulFeedbackIsPresentation(results);
    }
    catch (const std::exception& error)
    {
        ++results.failures;
        std::cerr << "Test stopped: " << error.what() << '\n';
    }
    std::cout << "Character expression presentation: " << results.checks
        << " checks, " << results.failures << " failures.\n";
    return results.failures == 0 ? 0 : 1;
}
