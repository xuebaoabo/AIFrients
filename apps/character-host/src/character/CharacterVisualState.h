#pragma once

#include <filesystem>
#include <optional>

#include "character/CharacterExpression.h"

// Static, event-driven poses. These are deliberately separate from animation clips.
enum class CharacterPose
{
    None, Welcome, Listening, Speaking, Waiting, Sleep, Sleepy, Wake,
    Present, Point, Remind, Heart, Ok, Cheer, Success, Read, Drink, Teddy,
    Hug, Reach, Note, Question, Privacy, Offline, Update, Search, Gift,
    EyesClosed, EyesHalf, Wink, Starry, Sad
};

enum class CharacterEffect
{
    None, Blush, Sweat, Hearts, Anger, Sleep, Sparkle, Thought, Tears
};

struct CharacterPoseAsset final
{
    CharacterPose pose = CharacterPose::None;
    std::filesystem::path relativePath;
};

struct CharacterEffectAsset final
{
    CharacterEffect effect = CharacterEffect::None;
    std::filesystem::path relativePath;
    // Destination rectangle in the character's source canvas coordinates.
    float left = 0.0f;
    float top = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct CharacterVisualState final
{
    CharacterPose pose = CharacterPose::None;
    CharacterEffect effect = CharacterEffect::None;
    float effectOpacity = 1.0f;
    float effectOffsetY = 0.0f;
    float effectScale = 1.0f;
    std::optional<CharacterExpression> expressionOverride;
    // Q composition only: nullopt follows the expression, None hides its symbol.
    std::optional<CharacterEffect> compositionEffectOverride;
};
