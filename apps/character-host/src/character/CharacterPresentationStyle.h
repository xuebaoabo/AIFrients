#pragma once

#include "character/CharacterMotion.h"
#include "character/CharacterVisualState.h"
#include <algorithm>
#include <cmath>
#include <string_view>
#include <optional>

// Session-only presentation overlay: no stored preferences, activity clocks,
// source expressions, speech, proactive actions or tool permissions change.
enum class CharacterPresentationStyle { Configured, Quiet, Daily, Lively };

struct CharacterPresentationStylePolicy final
{
    float ambientScale = 1.0f;
    float symbolScale = 1.0f;
    bool allowAutomaticRoam = true;

    [[nodiscard]] CharacterMotionTransform ApplyAmbient(CharacterMotionTransform motion) const noexcept
    {
        if (ambientScale == 1.0f) return motion;
        return CharacterMotion::Sanitize({motion.horizontalOffsetRatio * ambientScale,
            motion.verticalOffsetRatio * ambientScale, 1.0f + (motion.scaleMultiplier - 1.0f) * ambientScale});
    }
    void ApplySymbols(CharacterVisualState& state) const noexcept
    {
        if (symbolScale == 1.0f) return;
        state.effectOpacity = std::isfinite(state.effectOpacity)
            ? std::clamp(state.effectOpacity, 0.0f, 1.0f) * symbolScale : 0.0f;
    }
    [[nodiscard]] static CharacterPresentationStylePolicy Resolve(CharacterPresentationStyle style,
        bool focusActive = false, bool followingRest = false) noexcept
    {
        CharacterPresentationStylePolicy result;
        switch (style)
        {
        case CharacterPresentationStyle::Quiet: result = {0.25f, 0.0f, false}; break;
        case CharacterPresentationStyle::Daily: result = {0.65f, 0.65f, true}; break;
        case CharacterPresentationStyle::Lively: result = {1.20f, 1.0f, true}; break;
        default: return result;
        }
        if (focusActive || followingRest)
        {
            result.ambientScale = std::min(result.ambientScale, 0.35f);
            result.symbolScale = std::min(result.symbolScale, 0.55f);
            result.allowAutomaticRoam = false;
        }
        return result;
    }
};

[[nodiscard]] inline std::string_view CharacterPresentationStyleId(CharacterPresentationStyle style) noexcept
{
    switch (style)
    {
    case CharacterPresentationStyle::Quiet: return "quiet";
    case CharacterPresentationStyle::Daily: return "daily";
    case CharacterPresentationStyle::Lively: return "lively";
    default: return "configured";
    }
}
[[nodiscard]] inline std::wstring_view CharacterPresentationStyleLabel(CharacterPresentationStyle style) noexcept
{
    switch (style)
    {
    case CharacterPresentationStyle::Quiet: return L"安静";
    case CharacterPresentationStyle::Daily: return L"日常";
    case CharacterPresentationStyle::Lively: return L"活泼";
    default: return L"原设置";
    }
}

[[nodiscard]] inline std::wstring_view CharacterPresentationStyleStoredId(CharacterPresentationStyle style) noexcept
{
    switch (style)
    {
    case CharacterPresentationStyle::Quiet: return L"quiet";
    case CharacterPresentationStyle::Daily: return L"daily";
    case CharacterPresentationStyle::Lively: return L"lively";
    default: return L"configured";
    }
}
[[nodiscard]] inline std::optional<CharacterPresentationStyle> ParseCharacterPresentationStyle(std::wstring_view value) noexcept
{
    for (const auto style : {CharacterPresentationStyle::Configured, CharacterPresentationStyle::Quiet,
        CharacterPresentationStyle::Daily, CharacterPresentationStyle::Lively})
        if (value == CharacterPresentationStyleStoredId(style)) return style;
    return std::nullopt;
}
