#pragma once

#include "character/CharacterActivityState.h"
#include "character/CharacterExpression.h"
#include "character/CharacterVisualState.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

// Resolves presentation-only poses and decorations without changing chat state.
class CharacterVisualController final
{
public:
    using Clock = std::chrono::steady_clock;

    struct Inputs final
    {
        CharacterActivityState activity = CharacterActivityState::Idle;
        bool composerVisible = false;
        bool modelLoading = false;
        bool resting = false;
        bool posesEnabled = true;
        bool effectsEnabled = true;
        bool expressionFirst = false;
        bool composedEmotions = false;
        bool focusRunning = false;
        bool focusPaused = false;
    };

    enum class ContinuityMood { None, Warm, Shy, Concerned, LowEnergy, Curious };

    struct ContinuitySnapshot final
    {
        ContinuityMood mood = ContinuityMood::None;
        std::optional<CharacterExpression> expression;
        unsigned remainingSeconds = 0;
        bool settling = false;
        bool operator==(const ContinuitySnapshot&) const = default;
    };

    struct ContinuityInputs final
    {
        CharacterActivityState activity = CharacterActivityState::Idle;
        CharacterExpression runtimeExpression = CharacterExpression::Idle;
        bool composedAppearance = false;
        bool posesEnabled = true;
        bool desktop = false;
        bool manualOverride = false;
        bool speaking = false;
        bool composerVisible = false;
        bool modelLoading = false;
        bool focusActive = false;
        bool resting = false;
        bool routineActive = false;
        bool actionActive = false;
        bool roaming = false;
        bool assetPreviewActive = false;
        bool interactionActive = false;
        bool visualOverride = false;
    };

    [[nodiscard]] CharacterVisualState Sample(Clock::time_point now, const Inputs& inputs) noexcept;
    void TriggerPose(CharacterPose pose, std::chrono::milliseconds duration,
        Clock::time_point now, bool preview = false,
        std::optional<CharacterExpression> composedExpression = std::nullopt) noexcept;
    void TriggerEffect(CharacterEffect effect, std::chrono::milliseconds duration,
        Clock::time_point now) noexcept;
    void BeginSpeech(std::uint64_t id) noexcept;
    void EndSpeech(std::uint64_t id) noexcept;
    [[nodiscard]] bool IsSpeaking() const noexcept;
    [[nodiscard]] bool IsPosePreviewActive(Clock::time_point now) const noexcept
    {
        return poseIsPreview_ && transientPose_ != CharacterPose::None
            && now >= poseStartedAt_ && now - poseStartedAt_ < poseDuration_;
    }
    void NotifyInteraction(Clock::time_point now) noexcept;
    void ClearTransient() noexcept;
    void Reset() noexcept;
    void OnExpression(CharacterExpression expression, Clock::time_point now,
        bool composedEmotions = false) noexcept;

    // Session-only background feedback. Manual previews and transient resets
    // do not pause its absolute lifetime or erase it.
    [[nodiscard]] bool ObserveCompanionFeedback(CharacterExpression expression, Clock::time_point now) noexcept;
    [[nodiscard]] ContinuitySnapshot GetContinuitySnapshot(Clock::time_point now) const noexcept;
    [[nodiscard]] std::optional<CharacterExpression> ResolveCompanionContinuity(
        Clock::time_point now, const ContinuityInputs& inputs) const noexcept;
    void ClearCompanionContinuity() noexcept;

    [[nodiscard]] static std::optional<CharacterPose> ParsePoseAction(
        std::string_view fullAction) noexcept;
    [[nodiscard]] static std::optional<CharacterEffect> ParseEffectAction(
        std::string_view fullAction) noexcept;
    [[nodiscard]] static std::optional<CharacterPose> ParseInteractionRequest(
        std::wstring_view message) noexcept;
    // Explicit full-message requests bypass the older pose-to-expression map.
    [[nodiscard]] static std::optional<CharacterExpression> ParseExpressionRequest(
        std::wstring_view message) noexcept;
    [[nodiscard]] static std::optional<CharacterExpression> ExpressionForPose(CharacterPose pose) noexcept;

private:
    CharacterPose transientPose_ = CharacterPose::None;
    std::optional<CharacterExpression> transientComposedExpression_;
    std::chrono::milliseconds poseDuration_{};
    Clock::time_point poseStartedAt_{};
    bool poseIsPreview_ = false;
    CharacterEffect transientEffect_ = CharacterEffect::None;
    bool effectIsExpression_ = false;
    std::chrono::milliseconds effectDuration_{};
    Clock::time_point effectStartedAt_{};
    std::uint64_t speechRequestId_ = 0;
    std::uint64_t latestSpeechRequestId_ = 0;
    std::optional<CharacterExpression> lastExpression_;
    bool wasResting_ = false;
    bool sleepEffectActive_ = false;
    Clock::time_point sleepEffectStartedAt_{};
    ContinuityMood continuityMood_ = ContinuityMood::None;
    Clock::time_point continuityStartedAt_{};
};
