#include "character/CharacterVisualController.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace
{
constexpr double FullTurn = 6.28318530717958647692;
constexpr auto WakeDuration = std::chrono::milliseconds(1500);
constexpr auto ExpressionEffectDuration = std::chrono::milliseconds(1800);

constexpr std::array PoseActions{
    std::pair{"pose.none", CharacterPose::None},
    std::pair{"pose.welcome", CharacterPose::Welcome},
    std::pair{"pose.listening", CharacterPose::Listening},
    std::pair{"pose.speaking", CharacterPose::Speaking},
    std::pair{"pose.waiting", CharacterPose::Waiting},
    std::pair{"pose.sleep", CharacterPose::Sleep},
    std::pair{"pose.sleepy", CharacterPose::Sleepy},
    std::pair{"pose.wake", CharacterPose::Wake},
    std::pair{"pose.present", CharacterPose::Present},
    std::pair{"pose.point", CharacterPose::Point},
    std::pair{"pose.remind", CharacterPose::Remind},
    std::pair{"pose.heart", CharacterPose::Heart},
    std::pair{"pose.ok", CharacterPose::Ok},
    std::pair{"pose.cheer", CharacterPose::Cheer},
    std::pair{"pose.success", CharacterPose::Success},
    std::pair{"pose.read", CharacterPose::Read},
    std::pair{"pose.drink", CharacterPose::Drink},
    std::pair{"pose.teddy", CharacterPose::Teddy},
    std::pair{"pose.hug", CharacterPose::Hug},
    std::pair{"pose.reach", CharacterPose::Reach},
    std::pair{"pose.note", CharacterPose::Note},
    std::pair{"pose.question", CharacterPose::Question},
    std::pair{"pose.privacy", CharacterPose::Privacy},
    std::pair{"pose.offline", CharacterPose::Offline},
    std::pair{"pose.update", CharacterPose::Update},
    std::pair{"pose.search", CharacterPose::Search},
    std::pair{"pose.gift", CharacterPose::Gift},
    std::pair{"pose.eyesClosed", CharacterPose::EyesClosed},
    std::pair{"pose.eyesHalf", CharacterPose::EyesHalf},
    std::pair{"pose.wink", CharacterPose::Wink},
    std::pair{"pose.starry", CharacterPose::Starry},
    std::pair{"pose.sad", CharacterPose::Sad}
};

constexpr std::array EffectActions{
    std::pair{"effect.none", CharacterEffect::None},
    std::pair{"effect.blush", CharacterEffect::Blush},
    std::pair{"effect.sweat", CharacterEffect::Sweat},
    std::pair{"effect.hearts", CharacterEffect::Hearts},
    std::pair{"effect.anger", CharacterEffect::Anger},
    std::pair{"effect.sleep", CharacterEffect::Sleep},
    std::pair{"effect.sparkle", CharacterEffect::Sparkle},
    std::pair{"effect.thought", CharacterEffect::Thought},
    std::pair{"effect.tears", CharacterEffect::Tears}
};

constexpr std::array InteractionRequests{
    std::pair{L"抱抱", CharacterPose::Hug},
    std::pair{L"抱抱我", CharacterPose::Hug},
    std::pair{L"给我一个拥抱", CharacterPose::Hug},
    std::pair{L"拥抱我", CharacterPose::Hug},
    std::pair{L"比心", CharacterPose::Heart},
    std::pair{L"给我比个心", CharacterPose::Heart},
    std::pair{L"挥挥手", CharacterPose::Welcome},
    std::pair{L"打个招呼", CharacterPose::Welcome},
    std::pair{L"给我加油", CharacterPose::Cheer},
    std::pair{L"加油", CharacterPose::Cheer},
    std::pair{L"读书", CharacterPose::Read},
    std::pair{L"陪我读书", CharacterPose::Read},
    std::pair{L"喝杯热茶", CharacterPose::Drink},
    std::pair{L"喝杯热饮", CharacterPose::Drink},
    std::pair{L"晚安", CharacterPose::Sleep},
    std::pair{L"睡觉吧", CharacterPose::Sleep},
    std::pair{L"醒醒", CharacterPose::Wake},
    std::pair{L"起床啦", CharacterPose::Wake},
    std::pair{L"送我礼物", CharacterPose::Gift},
    std::pair{L"眨个眼", CharacterPose::Wink},
    std::pair{L"眨眨眼", CharacterPose::Wink},
    std::pair{L"俏皮一点", CharacterPose::Wink},
    std::pair{L"星星眼", CharacterPose::Starry},
    std::pair{L"露出星星眼", CharacterPose::Starry},
    std::pair{L"困一点的表情", CharacterPose::Sleepy},
    std::pair{L"疑惑的表情", CharacterPose::Question},
    std::pair{L"难过的表情", CharacterPose::Sad}
};

constexpr std::array ExpressionRequestAliases{
    std::pair{L"平静", CharacterExpression::Idle},
    std::pair{L"眨眼", CharacterExpression::Wink},
    std::pair{L"星星眼", CharacterExpression::Starry},
    std::pair{L"好奇", CharacterExpression::Curious},
    std::pair{L"激动", CharacterExpression::Excited},
    std::pair{L"骄傲", CharacterExpression::Proud},
    std::pair{L"释然", CharacterExpression::Relieved},
    std::pair{L"担忧", CharacterExpression::Worried},
    std::pair{L"嘟嘴", CharacterExpression::Pouting},
    std::pair{L"愤怒", CharacterExpression::Angry},
    std::pair{L"严肃", CharacterExpression::Serious},
    std::pair{L"疲倦", CharacterExpression::Tired},
    std::pair{L"哭泣", CharacterExpression::Crying},
    std::pair{L"大哭", CharacterExpression::Crying},
    std::pair{L"调皮", CharacterExpression::Mischievous}
};

bool IsInteractionDelimiter(wchar_t value) noexcept
{
    constexpr std::wstring_view delimiters = L" \t\r\n\v\f\u3000.,!?;:，。！？；：、~～…\"'“”‘’「」『』()（）[]【】";
    return delimiters.find(value) != std::wstring_view::npos;
}

std::wstring_view TrimInteractionRequest(std::wstring_view message) noexcept
{
    while (!message.empty() && IsInteractionDelimiter(message.front())) message.remove_prefix(1);
    while (!message.empty() && IsInteractionDelimiter(message.back())) message.remove_suffix(1);
    return message;
}

long double ElapsedSeconds(
    CharacterVisualController::Clock::time_point now,
    CharacterVisualController::Clock::time_point startedAt) noexcept
{
    // Subtract floating-point tick counts so extreme time points cannot overflow
    // the clock's signed integral duration representation.
    using Clock = CharacterVisualController::Clock;
    using FloatingTicks = std::chrono::duration<long double, Clock::period>;
    const long double ticks = static_cast<long double>(now.time_since_epoch().count())
        - static_cast<long double>(startedAt.time_since_epoch().count());
    return std::chrono::duration<long double>(FloatingTicks(ticks)).count();
}

bool HasExpired(CharacterVisualController::Clock::time_point now,
    CharacterVisualController::Clock::time_point startedAt,
    std::chrono::milliseconds duration) noexcept
{
    return now >= startedAt
        && ElapsedSeconds(now, startedAt) >= std::chrono::duration<long double>(duration).count();
}

void AnimateTransientEffect(CharacterVisualState& state, long double elapsed,
    std::chrono::milliseconds duration) noexcept
{
    const long double total = std::chrono::duration<long double>(duration).count();
    const double progress = total > 0.0L
        ? std::clamp(static_cast<double>(elapsed / total), 0.0, 1.0) : 1.0;
    const double fade = std::min({1.0, progress / 0.15, (1.0 - progress) / 0.30});
    state.effectOpacity = static_cast<float>(std::clamp(fade, 0.0, 1.0));
    state.effectOffsetY = static_cast<float>(-18.0 * progress);
    state.effectScale = static_cast<float>(1.0 + (0.06 * std::sin(FullTurn * progress)));
}

void AnimateSleepEffect(CharacterVisualState& state, long double elapsed) noexcept
{
    const double phase = std::fmod(static_cast<double>(std::max(0.0L, elapsed)), 4.0)
        * (FullTurn / 4.0);
    const double wave = std::sin(phase);
    state.effectOpacity = static_cast<float>(0.72 + (0.18 * wave));
    state.effectOffsetY = static_cast<float>(-4.0 + (4.0 * wave));
    state.effectScale = static_cast<float>(1.0 + (0.035 * wave));
}
}

CharacterVisualState CharacterVisualController::Sample(
    Clock::time_point now, const Inputs& inputs) noexcept
{
    if (transientPose_ != CharacterPose::None && HasExpired(now, poseStartedAt_, poseDuration_))
    {
        transientPose_ = CharacterPose::None;
        transientComposedExpression_.reset();
        poseIsPreview_ = false;
    }
    if (transientEffect_ != CharacterEffect::None
        && HasExpired(now, effectStartedAt_, effectDuration_))
    {
        transientEffect_ = CharacterEffect::None;
    }

    const bool hasPose = transientPose_ != CharacterPose::None && now >= poseStartedAt_;
    CharacterVisualState state;
    std::optional<CharacterExpression> composedExpression;
    wasResting_ = false;
    if (hasPose && poseIsPreview_)
    {
        state.pose = transientPose_;
    }
    else if (IsSpeaking())
    {
        state.pose = CharacterPose::Speaking;
    }
    else if (inputs.activity == CharacterActivityState::Thinking)
    {
        // Keep the runtime's thinking expression rather than replacing it with
        // an idle UI pose or a background model-loading illustration.
    }
    else if (hasPose)
    {
        state.pose = transientPose_;
        composedExpression = transientComposedExpression_;
    }
    else if (inputs.activity == CharacterActivityState::Reacting)
    {
        // The reply's expression keeps precedence over passive UI state.
    }
    else if (inputs.composerVisible)
    {
        state.pose = CharacterPose::Listening;
    }
    else if (inputs.modelLoading)
    {
        state.pose = CharacterPose::Waiting;
    }
    else if (inputs.posesEnabled && inputs.expressionFirst && inputs.composedEmotions
        && inputs.activity == CharacterActivityState::Idle
        && transientPose_ == CharacterPose::None && transientEffect_ == CharacterEffect::None
        && (inputs.focusRunning || inputs.focusPaused))
    {
        composedExpression = inputs.focusRunning
            ? CharacterExpression::Serious : CharacterExpression::Relieved;
    }
    else if (inputs.resting)
    {
        state.pose = CharacterPose::Sleep;
        wasResting_ = true;
    }

    if (state.pose == CharacterPose::Sleep)
    {
        if (!sleepEffectActive_)
        {
            sleepEffectStartedAt_ = now;
            sleepEffectActive_ = true;
        }
    }
    else
    {
        sleepEffectActive_ = false;
    }

    if (inputs.effectsEnabled)
    {
        if (transientEffect_ != CharacterEffect::None && now >= effectStartedAt_
            && !(inputs.composedEmotions && effectIsExpression_))
        {
            state.effect = transientEffect_;
            AnimateTransientEffect(state, ElapsedSeconds(now, effectStartedAt_), effectDuration_);
        }
        else if (sleepEffectActive_)
        {
            state.effect = CharacterEffect::Sleep;
            AnimateSleepEffect(state, ElapsedSeconds(now, sleepEffectStartedAt_));
        }
    }
    if (!inputs.effectsEnabled)
    {
        // Automatic expression decorations use the same existing feature switch.
        state.effectOpacity = 0.0f;
    }
    if (!inputs.posesEnabled)
    {
        state.pose = CharacterPose::None;
    }
    else if (inputs.expressionFirst && !(hasPose && poseIsPreview_))
    {
        state.expressionOverride = inputs.composedEmotions && composedExpression
            ? composedExpression : ExpressionForPose(state.pose);
        state.pose = CharacterPose::None;
    }
    return state;
}

std::optional<CharacterExpression> CharacterVisualController::ExpressionForPose(CharacterPose pose) noexcept
{
    using E = CharacterExpression;
    switch (pose)
    {
    case CharacterPose::Welcome: case CharacterPose::Wake: case CharacterPose::Present:
    case CharacterPose::Drink: case CharacterPose::Teddy: case CharacterPose::Hug:
    case CharacterPose::Reach: case CharacterPose::Ok: return E::Smile;
    case CharacterPose::Heart: return E::Shy;
    case CharacterPose::Cheer: case CharacterPose::EyesClosed: return E::Happy;
    case CharacterPose::Success: case CharacterPose::Gift: case CharacterPose::Starry: return E::Starry;
    case CharacterPose::Sleep: case CharacterPose::Sleepy: case CharacterPose::EyesHalf: return E::Sleepy;
    case CharacterPose::Question: case CharacterPose::Remind: case CharacterPose::Point:
    case CharacterPose::Privacy: return E::Curious;
    case CharacterPose::Read: case CharacterPose::Note: case CharacterPose::Search:
    case CharacterPose::Update: return E::Thinking;
    case CharacterPose::Wink: return E::Wink;
    case CharacterPose::Sad: case CharacterPose::Offline: return E::Sad;
    default: return std::nullopt; // Listening/waiting/speech keep the current emotion.
    }
}

void CharacterVisualController::TriggerPose(CharacterPose pose,
    std::chrono::milliseconds duration, Clock::time_point now, bool preview,
    std::optional<CharacterExpression> composedExpression) noexcept
{
    transientComposedExpression_.reset();
    const bool knownPose = std::any_of(PoseActions.begin(), PoseActions.end(),
        [pose](const auto& action) { return action.second == pose; });
    transientPose_ = knownPose && duration > std::chrono::milliseconds::zero()
        ? pose : CharacterPose::None;
    poseDuration_ = duration;
    poseStartedAt_ = now;
    poseIsPreview_ = preview && transientPose_ != CharacterPose::None;
    if (transientPose_ != CharacterPose::None && !poseIsPreview_ && composedExpression
        && FindCharacterExpression(*composedExpression))
        transientComposedExpression_ = composedExpression;
}

void CharacterVisualController::TriggerEffect(CharacterEffect effect,
    std::chrono::milliseconds duration, Clock::time_point now) noexcept
{
    const bool knownEffect = std::any_of(EffectActions.begin(), EffectActions.end(),
        [effect](const auto& action) { return action.second == effect; });
    transientEffect_ = knownEffect && duration > std::chrono::milliseconds::zero()
        ? effect : CharacterEffect::None;
    effectIsExpression_ = false;
    effectDuration_ = duration;
    effectStartedAt_ = now;
}

void CharacterVisualController::BeginSpeech(std::uint64_t id) noexcept
{
    if (id == 0 || id <= latestSpeechRequestId_)
    {
        return;
    }
    latestSpeechRequestId_ = id;
    speechRequestId_ = id;
}

void CharacterVisualController::EndSpeech(std::uint64_t id) noexcept
{
    if (id == 0)
    {
        return;
    }
    latestSpeechRequestId_ = std::max(latestSpeechRequestId_, id);
    if (speechRequestId_ == id)
    {
        speechRequestId_ = 0;
    }
}

bool CharacterVisualController::IsSpeaking() const noexcept
{
    return speechRequestId_ != 0;
}

void CharacterVisualController::NotifyInteraction(Clock::time_point now) noexcept
{
    if (!wasResting_)
    {
        return;
    }
    wasResting_ = false;
    TriggerPose(CharacterPose::Wake, WakeDuration, now);
}

void CharacterVisualController::ClearTransient() noexcept
{
    transientPose_ = CharacterPose::None;
    transientComposedExpression_.reset();
    poseDuration_ = {};
    poseStartedAt_ = {};
    poseIsPreview_ = false;
    transientEffect_ = CharacterEffect::None;
    effectIsExpression_ = false;
    effectDuration_ = {};
    effectStartedAt_ = {};
    sleepEffectActive_ = false;
    sleepEffectStartedAt_ = {};
}

void CharacterVisualController::Reset() noexcept
{
    ClearTransient();
    speechRequestId_ = 0;
    latestSpeechRequestId_ = 0;
    lastExpression_.reset();
    wasResting_ = false;
    ClearCompanionContinuity();
}

bool CharacterVisualController::ObserveCompanionFeedback(
    CharacterExpression expression, Clock::time_point now) noexcept
{
    ContinuityMood mood = ContinuityMood::None;
    switch (expression)
    {
    case CharacterExpression::Smile: case CharacterExpression::Happy:
    case CharacterExpression::Wink: case CharacterExpression::Starry:
    case CharacterExpression::Laughing: case CharacterExpression::Excited:
    case CharacterExpression::Proud: case CharacterExpression::Relieved:
    case CharacterExpression::Touched: case CharacterExpression::Mischievous:
        mood = ContinuityMood::Warm; break;
    case CharacterExpression::Shy: case CharacterExpression::Embarrassed:
        mood = ContinuityMood::Shy; break;
    case CharacterExpression::Worried: case CharacterExpression::Sad:
    case CharacterExpression::Crying: case CharacterExpression::Pouting:
    case CharacterExpression::Angry:
        mood = ContinuityMood::Concerned; break;
    case CharacterExpression::Sleepy: case CharacterExpression::Tired: case CharacterExpression::Bored:
        mood = ContinuityMood::LowEnergy; break;
    case CharacterExpression::Surprised: case CharacterExpression::Curious:
    case CharacterExpression::Skeptical: case CharacterExpression::Speechless:
        mood = ContinuityMood::Curious; break;
    default: return false;
    }
    if (continuityMood_ != ContinuityMood::None)
    {
        if (now < continuityStartedAt_) return false;
        if (mood == continuityMood_ && ElapsedSeconds(now, continuityStartedAt_) < 6.0L) return false;
    }
    continuityMood_ = mood;
    continuityStartedAt_ = now;
    return true;
}

CharacterVisualController::ContinuitySnapshot CharacterVisualController::GetContinuitySnapshot(
    Clock::time_point now) const noexcept
{
    if (continuityMood_ == ContinuityMood::None || now < continuityStartedAt_) return {};
    CharacterExpression first = CharacterExpression::Idle, settled = CharacterExpression::Idle;
    unsigned firstSeconds = 0, totalSeconds = 0;
    switch (continuityMood_)
    {
    case ContinuityMood::Warm:
        first = CharacterExpression::Happy; settled = CharacterExpression::Smile;
        firstSeconds = 60; totalSeconds = 180; break;
    case ContinuityMood::Shy:
        first = CharacterExpression::Shy; settled = CharacterExpression::Smile;
        firstSeconds = 45; totalSeconds = 120; break;
    case ContinuityMood::Concerned:
        first = CharacterExpression::Worried; settled = CharacterExpression::Curious;
        firstSeconds = 30; totalSeconds = 90; break;
    case ContinuityMood::LowEnergy:
        first = CharacterExpression::Sleepy;
        firstSeconds = 60; totalSeconds = 90; break;
    case ContinuityMood::Curious:
        first = CharacterExpression::Curious;
        firstSeconds = 30; totalSeconds = 60; break;
    default: return {};
    }
    // No time_point addition or integral-duration subtraction: even extreme
    // synthetic clock values follow the existing overflow-safe elapsed helper.
    const auto elapsed = ElapsedSeconds(now, continuityStartedAt_);
    if (elapsed >= static_cast<long double>(totalSeconds)) return {};
    const bool settling = elapsed >= static_cast<long double>(firstSeconds);
    const auto remaining = static_cast<unsigned>(std::ceil(static_cast<long double>(totalSeconds) - elapsed));
    return {continuityMood_, settling ? settled : first, remaining, settling};
}

std::optional<CharacterExpression> CharacterVisualController::ResolveCompanionContinuity(
    Clock::time_point now, const ContinuityInputs& inputs) const noexcept
{
    if (!inputs.composedAppearance || !inputs.posesEnabled || inputs.activity != CharacterActivityState::Idle
        || inputs.runtimeExpression != CharacterExpression::Idle || inputs.desktop || inputs.manualOverride
        || inputs.speaking || inputs.composerVisible || inputs.modelLoading || inputs.focusActive || inputs.resting
        || inputs.routineActive || inputs.actionActive || inputs.roaming || inputs.assetPreviewActive
        || inputs.interactionActive || inputs.visualOverride) return std::nullopt;
    return GetContinuitySnapshot(now).expression;
}

void CharacterVisualController::ClearCompanionContinuity() noexcept
{
    continuityMood_ = ContinuityMood::None;
    continuityStartedAt_ = {};
}

void CharacterVisualController::OnExpression(
    CharacterExpression expression, Clock::time_point now, bool composedEmotions) noexcept
{
    if (composedEmotions)
    {
        lastExpression_ = expression;
        if (effectIsExpression_)
        {
            transientEffect_ = CharacterEffect::None;
            effectIsExpression_ = false;
        }
        return; // The renderer composes Q emotions; keep explicit manual effects.
    }
    if (lastExpression_ == expression)
    {
        return;
    }
    lastExpression_ = expression;
    switch (expression)
    {
    case CharacterExpression::Happy:
    case CharacterExpression::Laughing:
    case CharacterExpression::Excited:
    case CharacterExpression::Proud:
        TriggerEffect(CharacterEffect::Sparkle, ExpressionEffectDuration, now);
        break;
    case CharacterExpression::Shy:
    case CharacterExpression::Embarrassed:
        TriggerEffect(CharacterEffect::Blush, ExpressionEffectDuration, now);
        break;
    case CharacterExpression::Surprised:
    case CharacterExpression::Worried:
        TriggerEffect(CharacterEffect::Sweat, ExpressionEffectDuration, now);
        break;
    case CharacterExpression::Touched:
        TriggerEffect(CharacterEffect::Hearts, ExpressionEffectDuration, now);
        break;
    case CharacterExpression::Angry:
        TriggerEffect(CharacterEffect::Anger, ExpressionEffectDuration, now);
        break;
    case CharacterExpression::Crying:
        TriggerEffect(CharacterEffect::Tears, ExpressionEffectDuration, now);
        break;
    default:
        return;
    }
    // Q compositions already contain their semantic symbol. Generic timed
    // expression effects must not replace it or leave a stale symbol behind.
    effectIsExpression_ = true;
}

std::optional<CharacterPose> CharacterVisualController::ParsePoseAction(
    std::string_view fullAction) noexcept
{
    for (const auto& [action, pose] : PoseActions)
    {
        if (fullAction == action)
        {
            return pose;
        }
    }
    return std::nullopt;
}

std::optional<CharacterEffect> CharacterVisualController::ParseEffectAction(
    std::string_view fullAction) noexcept
{
    for (const auto& [action, effect] : EffectActions)
    {
        if (fullAction == action)
        {
            return effect;
        }
    }
    return std::nullopt;
}

std::optional<CharacterPose> CharacterVisualController::ParseInteractionRequest(
    std::wstring_view message) noexcept
{
    message = TrimInteractionRequest(message);
    for (const auto& [request, pose] : InteractionRequests)
    {
        if (message == request)
        {
            return pose;
        }
    }
    return std::nullopt;
}

std::optional<CharacterExpression> CharacterVisualController::ParseExpressionRequest(
    std::wstring_view message) noexcept
{
    message = TrimInteractionRequest(message);
    // Exact commands only: "我很生气" and "不要做个生气的表情" are chat,
    // not an instruction to replace the assistant's reply expression.
    static constexpr std::wstring_view PolitePrefixes[]{L"请你", L"请", L"能不能", L"可以"};
    for (const auto prefix : PolitePrefixes)
    {
        if (message.starts_with(prefix))
        {
            message = TrimInteractionRequest(message.substr(prefix.size()));
            break;
        }
    }
    static constexpr std::wstring_view PoliteSuffixes[]{L"好不好", L"可以吗", L"好吗", L"吧", L"吗"};
    for (const auto suffix : PoliteSuffixes)
    {
        if (message.ends_with(suffix))
        {
            message = TrimInteractionRequest(message.substr(0, message.size() - suffix.size()));
            break;
        }
    }
    static constexpr std::wstring_view PreviewSuffixes[]{L"给我看看", L"给我看", L"看看", L"一下"};
    for (const auto suffix : PreviewSuffixes)
    {
        if (message.ends_with(suffix))
        {
            message = TrimInteractionRequest(message.substr(0, message.size() - suffix.size()));
            break;
        }
    }

    bool explicitRequest = false;
    static constexpr std::wstring_view RequestPrefixes[]{
        L"给我做一个", L"给我做个", L"做一个", L"做个", L"给我一个", L"换成", L"露出", L"来个"};
    for (const auto prefix : RequestPrefixes)
    {
        if (message.starts_with(prefix))
        {
            message = message.substr(prefix.size());
            explicitRequest = true;
            break;
        }
    }
    static constexpr std::wstring_view RequestSuffixes[]{L"一点的表情", L"的表情", L"表情", L"一点"};
    for (const auto suffix : RequestSuffixes)
    {
        if (message.ends_with(suffix))
        {
            message = message.substr(0, message.size() - suffix.size());
            explicitRequest = true;
            break;
        }
    }
    if (!explicitRequest)
    {
        if (message == L"鼓嘴" || message == L"嘟嘴") return CharacterExpression::Pouting;
        if (message == L"笑一个") return CharacterExpression::Smile;
        if (message == L"大笑一个") return CharacterExpression::Laughing;
        if (message == L"坏笑一个") return CharacterExpression::Mischievous;
        return std::nullopt;
    }
    for (const auto& info : CharacterExpressions)
    {
        if (message == info.label) return info.expression;
    }
    for (const auto& [name, expression] : ExpressionRequestAliases)
    {
        if (message == name) return expression;
    }
    return std::nullopt;
}
