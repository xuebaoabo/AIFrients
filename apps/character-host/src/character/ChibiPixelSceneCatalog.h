#pragma once

#include "character/CharacterAnimationClip.h"

#include <array>
#include <string_view>

struct ChibiPixelSceneInfo final
{
    std::wstring_view id;
    std::string_view action;
    std::wstring_view label;
    CharacterAnimationKind kind;
};

inline constexpr std::array ChibiPixelScenes{
    ChibiPixelSceneInfo{L"reading", "animation:scene_reading", L"读书", CharacterAnimationKind::SceneReading},
    ChibiPixelSceneInfo{L"tea", "animation:scene_tea", L"喝茶", CharacterAnimationKind::SceneTea},
    ChibiPixelSceneInfo{L"rest", "animation:scene_rest", L"静坐陪伴", CharacterAnimationKind::SceneRest},
    ChibiPixelSceneInfo{L"dance", "animation:scene_dance", L"轻舞", CharacterAnimationKind::SceneDance},
    ChibiPixelSceneInfo{L"fan", "animation:scene_fan", L"摇扇", CharacterAnimationKind::SceneFan},
    ChibiPixelSceneInfo{L"noodles", "animation:scene_noodles", L"吃拉面", CharacterAnimationKind::SceneNoodles}
};

[[nodiscard]] inline constexpr bool IsChibiPixelSceneAppearance(std::wstring_view appearanceId) noexcept
{
    return appearanceId == L"cream_knit_chibi_pixel_v1";
}

[[nodiscard]] inline constexpr bool IsChibiPixelSceneAnimation(CharacterAnimationKind kind) noexcept
{
    for (const auto& scene : ChibiPixelScenes)
        if (scene.kind == kind) return true;
    return false;
}
