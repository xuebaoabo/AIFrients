#pragma once

#include "character/CharacterExpression.h"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <vector>

enum class CharacterAnimationKind
{
    Blink,
    WalkLeft,
    WalkRight,
    TurnClockwise,
    TurnCounterclockwise,
    TurnToLeft,
    TurnToRight,
    TurnFromLeft,
    TurnFromRight,
    Speaking,
    WalkFront,
    WalkBack,
    WalkFrontLeft,
    WalkFrontRight,
    WalkBackLeft,
    WalkBackRight,
    WalkStartFront, WalkStartFrontLeft, WalkStartLeft, WalkStartBackLeft,
    WalkStartBack, WalkStartBackRight, WalkStartRight, WalkStartFrontRight,
    WalkStopFront, WalkStopFrontLeft, WalkStopLeft, WalkStopBackLeft,
    WalkStopBack, WalkStopBackRight, WalkStopRight, WalkStopFrontRight,
    SceneReading,
    SceneTea,
    SceneRest,
    SceneDance,
    SceneFan,
    SceneNoodles
};

enum class CharacterAnimationPlayback
{
    Once,
    Loop
};

struct CharacterSpriteRegion final
{
    unsigned int x = 0;
    unsigned int y = 0;
    unsigned int width = 0;
    unsigned int height = 0;
};

struct CharacterFrameDestination final
{
    float left = 0.0f;
    float top = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct CharacterAnimationFrame final
{
    std::optional<std::filesystem::path> relativePath;
    std::chrono::milliseconds duration{};
    // Source coordinates are bitmap pixels; destination coordinates are in the
    // character's logical canvas. Empty regions preserve full-frame playback.
    std::optional<CharacterSpriteRegion> sourceRegion;
    std::optional<CharacterFrameDestination> destinationRegion;
    // A full-canvas stationary layer, drawn over locally animated body parts.
    std::optional<std::filesystem::path> fixedLayerRelativePath;
};

class CharacterAnimationClip final
{
public:
    using Duration = std::chrono::steady_clock::duration;

    CharacterAnimationClip(
        CharacterAnimationKind kind,
        CharacterExpression baseExpression,
        std::vector<CharacterAnimationFrame> frames);

    [[nodiscard]] CharacterAnimationKind GetKind() const noexcept;
    [[nodiscard]] CharacterExpression GetBaseExpression() const noexcept;
    [[nodiscard]] const std::vector<CharacterAnimationFrame>& GetFrames() const noexcept;
    [[nodiscard]] Duration GetTotalDuration() const noexcept;
    [[nodiscard]] std::optional<std::size_t> GetFrameIndex(
        Duration elapsed,
        CharacterAnimationPlayback playback =
            CharacterAnimationPlayback::Once) const noexcept;

private:
    CharacterAnimationKind kind_ = CharacterAnimationKind::Blink;
    CharacterExpression baseExpression_ = CharacterExpression::Idle;
    std::vector<CharacterAnimationFrame> frames_;
    Duration totalDuration_{};
};
