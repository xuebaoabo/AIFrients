#pragma once

#include "character/CharacterDefinition.h"
#include "character/ChibiPixelSceneCatalog.h"
#include "character/ChibiPixelScenePlayback.h"

#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <utility>

// Full-frame artwork: a preview owns the whole character image. Speech samples
// are amplitude-based opening levels; no phoneme timing is inferred from audio.
class CharacterAssetAnimator final
{
public:
    using Clock = std::chrono::steady_clock;
    struct Frame final
    {
        const CharacterAnimationClip* clip = nullptr;
        std::size_t index = 0;
        float sceneOpacity = 1.0f;
        bool sceneEyesOnly = false;
    };

    static std::optional<CharacterAnimationKind> ParseAnimation(std::string_view action) noexcept
    {
        for (const auto& scene : ChibiPixelScenes)
            if (action == scene.action) return scene.kind;
        using Kind = CharacterAnimationKind;
        constexpr std::array actions{
            std::pair{"animation:blink", Kind::Blink},
            std::pair{"animation:walk_left", Kind::WalkLeft},
            std::pair{"animation:walk_right", Kind::WalkRight},
            std::pair{"animation:walk_front", Kind::WalkFront},
            std::pair{"animation:walk_front_right", Kind::WalkFrontRight},
            std::pair{"animation:walk_back_right", Kind::WalkBackRight},
            std::pair{"animation:walk_back", Kind::WalkBack},
            std::pair{"animation:walk_back_left", Kind::WalkBackLeft},
            std::pair{"animation:walk_front_left", Kind::WalkFrontLeft},
            std::pair{"animation:turn_clockwise", Kind::TurnClockwise},
            std::pair{"animation:turn_counterclockwise", Kind::TurnCounterclockwise},
            std::pair{"animation:speaking", Kind::Speaking}};
        for (const auto& [name, kind] : actions)
            if (action == name) return kind;
        return std::nullopt;
    }

    static std::optional<std::size_t> ParseMouth(std::string_view action) noexcept
    {
        constexpr std::array<std::string_view, 10> names{
            "mouth:mbp", "mouth:aa", "mouth:e", "mouth:i", "mouth:o",
            "mouth:u", "mouth:fv", "mouth:sz", "mouth:sh", "mouth:l"};
        for (std::size_t index = 0; index < names.size(); ++index)
            if (action == names[index]) return index;
        return std::nullopt;
    }

    void StartPreview(CharacterAnimationKind kind, Clock::time_point now,
        std::optional<std::size_t> heldFrame = std::nullopt) noexcept
    {
        previewKind_ = kind;
        heldFrame_ = heldFrame;
        previewStartedAt_ = now;
    }

    void StopPreview() noexcept { previewKind_.reset(); heldFrame_.reset(); }
    void StopTransientPreview() noexcept
    {
        if (!previewKind_ || !IsChibiPixelSceneAnimation(*previewKind_) || heldFrame_)
            StopPreview();
    }
    [[nodiscard]] bool IsPreviewActive() const noexcept { return previewKind_.has_value(); }

    [[nodiscard]] std::optional<Frame> SamplePreview(
        const CharacterDefinition& definition, Clock::time_point now) const noexcept
    {
        if (!previewKind_ || now < previewStartedAt_) return std::nullopt;
        const auto* clip = definition.FindAnimationClip(*previewKind_, CharacterExpression::Idle);
        if (!clip) return std::nullopt;
        auto index = heldFrame_;
        if (!index)
        {
            auto elapsed = now - previewStartedAt_;
            if (IsChibiPixelSceneAnimation(*previewKind_))
            {
                const auto sample = SampleChibiCompanion(*clip, elapsed);
                return Frame{clip, sample.frame, sample.opacity, sample.eyesOnly};
            }
            // Leave an open-eye interval when repeatedly previewing a blink.
            if (*previewKind_ == CharacterAnimationKind::Blink)
            {
                elapsed %= clip->GetTotalDuration() + std::chrono::milliseconds(900);
                if (elapsed >= clip->GetTotalDuration()) return Frame{clip, 0};
            }
            index = clip->GetFrameIndex(elapsed, CharacterAnimationPlayback::Loop);
        }
        if (!index || *index >= clip->GetFrames().size()) return std::nullopt;
        return Frame{clip, *index};
    }

    [[nodiscard]] std::optional<Frame> SampleSpeech(const CharacterDefinition& definition,
        Clock::time_point now, bool speaking, float rms) noexcept
    {
        const auto* clip = definition.FindAnimationClip(CharacterAnimationKind::Speaking,
            CharacterExpression::Idle);
        if (!speaking || !clip || clip->GetFrames().size() != 10)
        {
            speechFrame_ = 0;
            speechSampled_ = false;
            return std::nullopt;
        }
        // MBP closes during pauses, I/O/AA give increasing opening levels.
        // Every supplied phoneme picture remains selectable in the preview UI.
        const std::size_t next = !std::isfinite(rms) || rms < 0.006f ? 0
            : rms < 0.025f ? 3 : rms < 0.065f ? 4 : 1;
        if (!speechSampled_ || next == 0 || now < speechChangedAt_
            || now - speechChangedAt_ >= std::chrono::milliseconds(70))
        {
            if (!speechSampled_ || next != speechFrame_) speechChangedAt_ = now;
            speechFrame_ = next;
            speechSampled_ = true;
        }
        return Frame{clip, speechFrame_};
    }

    void Reset() noexcept { *this = CharacterAssetAnimator{}; }

private:
    std::optional<CharacterAnimationKind> previewKind_;
    std::optional<std::size_t> heldFrame_;
    Clock::time_point previewStartedAt_{};
    Clock::time_point speechChangedAt_{};
    std::size_t speechFrame_ = 0;
    bool speechSampled_ = false;
};
