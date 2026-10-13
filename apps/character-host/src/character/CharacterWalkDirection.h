#pragma once

#include "character/CharacterAnimationClip.h"

#include <array>
#include <string_view>

enum class CharacterWalkDirection
{
    Front,
    FrontLeft,
    Left,
    BackLeft,
    Back,
    BackRight,
    Right,
    FrontRight
};

inline constexpr std::array CharacterWalkDirections{
    CharacterWalkDirection::Front,
    CharacterWalkDirection::FrontLeft,
    CharacterWalkDirection::Left,
    CharacterWalkDirection::BackLeft,
    CharacterWalkDirection::Back,
    CharacterWalkDirection::BackRight,
    CharacterWalkDirection::Right,
    CharacterWalkDirection::FrontRight};

[[nodiscard]] inline constexpr CharacterAnimationKind GetCharacterWalkStartKind(CharacterWalkDirection direction) noexcept
{
    constexpr std::array kinds{CharacterAnimationKind::WalkStartFront, CharacterAnimationKind::WalkStartFrontLeft,
        CharacterAnimationKind::WalkStartLeft, CharacterAnimationKind::WalkStartBackLeft,
        CharacterAnimationKind::WalkStartBack, CharacterAnimationKind::WalkStartBackRight,
        CharacterAnimationKind::WalkStartRight, CharacterAnimationKind::WalkStartFrontRight};
    const auto index = static_cast<std::size_t>(direction);
    return kinds[index < kinds.size() ? index : 0];
}

[[nodiscard]] inline constexpr CharacterAnimationKind GetCharacterWalkStopKind(CharacterWalkDirection direction) noexcept
{
    constexpr std::array kinds{CharacterAnimationKind::WalkStopFront, CharacterAnimationKind::WalkStopFrontLeft,
        CharacterAnimationKind::WalkStopLeft, CharacterAnimationKind::WalkStopBackLeft,
        CharacterAnimationKind::WalkStopBack, CharacterAnimationKind::WalkStopBackRight,
        CharacterAnimationKind::WalkStopRight, CharacterAnimationKind::WalkStopFrontRight};
    const auto index = static_cast<std::size_t>(direction);
    return kinds[index < kinds.size() ? index : 0];
}

struct CharacterWalkUnitVector final
{
    double x = 0.0;
    double y = 0.0;
};

// Front faces the viewer and travels down the screen; back travels up.
// Diagonals have unit length so all directions use the same travel speed.
[[nodiscard]] constexpr CharacterWalkUnitVector GetCharacterWalkUnitVector(
    CharacterWalkDirection direction) noexcept
{
    constexpr double diagonal = 0.70710678118654752440;
    switch (direction)
    {
    case CharacterWalkDirection::Front: return {0.0, 1.0};
    case CharacterWalkDirection::FrontLeft: return {-diagonal, diagonal};
    case CharacterWalkDirection::Left: return {-1.0, 0.0};
    case CharacterWalkDirection::BackLeft: return {-diagonal, -diagonal};
    case CharacterWalkDirection::Back: return {0.0, -1.0};
    case CharacterWalkDirection::BackRight: return {diagonal, -diagonal};
    case CharacterWalkDirection::Right: return {1.0, 0.0};
    case CharacterWalkDirection::FrontRight: return {diagonal, diagonal};
    }
    return {};
}

[[nodiscard]] constexpr CharacterAnimationKind GetCharacterWalkAnimationKind(
    CharacterWalkDirection direction) noexcept
{
    switch (direction)
    {
    case CharacterWalkDirection::Front: return CharacterAnimationKind::WalkFront;
    case CharacterWalkDirection::FrontLeft: return CharacterAnimationKind::WalkFrontLeft;
    case CharacterWalkDirection::Left: return CharacterAnimationKind::WalkLeft;
    case CharacterWalkDirection::BackLeft: return CharacterAnimationKind::WalkBackLeft;
    case CharacterWalkDirection::Back: return CharacterAnimationKind::WalkBack;
    case CharacterWalkDirection::BackRight: return CharacterAnimationKind::WalkBackRight;
    case CharacterWalkDirection::Right: return CharacterAnimationKind::WalkRight;
    case CharacterWalkDirection::FrontRight: return CharacterAnimationKind::WalkFrontRight;
    }
    return CharacterAnimationKind::WalkRight;
}

[[nodiscard]] constexpr std::wstring_view GetCharacterWalkFileToken(
    CharacterWalkDirection direction) noexcept
{
    switch (direction)
    {
    case CharacterWalkDirection::Front: return L"front";
    case CharacterWalkDirection::FrontLeft: return L"front_left";
    case CharacterWalkDirection::Left: return L"left";
    case CharacterWalkDirection::BackLeft: return L"back_left";
    case CharacterWalkDirection::Back: return L"back";
    case CharacterWalkDirection::BackRight: return L"back_right";
    case CharacterWalkDirection::Right: return L"right";
    case CharacterWalkDirection::FrontRight: return L"front_right";
    }
    return {};
}
