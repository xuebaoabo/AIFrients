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
    };

    [[nodiscard]] CharacterVisualState Sample(Clock::time_point now, const Inputs& inputs) noexcept;
    void TriggerPose(CharacterPose pose, std::chrono::milliseconds duration,
        Clock::time_point now, bool preview = false) noexcept;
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
    void OnExpression(CharacterExpression expression, Clock::time_point now) noexcept;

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
    std::chrono::milliseconds poseDuration_{};
    Clock::time_point poseStartedAt_{};
    bool poseIsPreview_ = false;
    CharacterEffect transientEffect_ = CharacterEffect::None;
    std::chrono::milliseconds effectDuration_{};
    Clock::time_point effectStartedAt_{};
    std::uint64_t speechRequestId_ = 0;
    std::uint64_t latestSpeechRequestId_ = 0;
    std::optional<CharacterExpression> lastExpression_;
    bool wasResting_ = false;
    bool sleepEffectActive_ = false;
    Clock::time_point sleepEffectStartedAt_{};
};
