#pragma once

#include <array>
#include <string_view>

struct CharacterAppearanceInfo final
{
    std::wstring_view id;
    std::wstring_view label;
    bool pixelArt = false;
};

inline constexpr std::array<CharacterAppearanceInfo, 25> kCharacterAppearances{{
    {L"chibi_v1", L"经典小棉"},
    {L"cream_knit_chibi_pixel_v1", L"小棉 · Q版精致像素", true},
    {L"cream_knit_v1", L"奶油针织"},
    {L"winter_v1", L"温暖冬装"},
    {L"pajamas_v1", L"软萌睡衣"},
    {L"academy_v1", L"学院时光"},
    {L"christmas_v1", L"圣诞心意"},
    {L"future_v1", L"未来偶像"},
    {L"walk_3d_trial_v1", L"三维步行试验"},
    {L"cafe_pixel_detailed_v1", L"咖啡店员 · 细腻像素", true},
    {L"cafe_pixel_simple_v1", L"咖啡店员 · 简约像素", true},
    {L"moon_pajamas_pixel_detailed_v1", L"月亮睡衣 · 细腻像素", true},
    {L"moon_pajamas_pixel_simple_v1", L"月亮睡衣 · 简约像素", true},
    {L"forest_garden_pixel_detailed_v1", L"森系园艺 · 细腻像素", true},
    {L"forest_garden_pixel_simple_v1", L"森系园艺 · 简约像素", true},
    {L"academy_daily_pixel_detailed_v1", L"学院日常 · 细腻像素", true},
    {L"academy_daily_pixel_simple_v1", L"学院日常 · 简约像素", true},
    {L"little_witch_pixel_detailed_v1", L"小小魔女 · 细腻像素", true},
    {L"little_witch_pixel_simple_v1", L"小小魔女 · 简约像素", true},
    {L"summer_sea_pixel_detailed_v1", L"夏日海盐 · 细腻像素", true},
    {L"summer_sea_pixel_simple_v1", L"夏日海盐 · 简约像素", true},
    {L"winter_scarf_pixel_detailed_v1", L"冬日围巾 · 细腻像素", true},
    {L"winter_scarf_pixel_simple_v1", L"冬日围巾 · 简约像素", true},
    {L"future_starlight_pixel_detailed_v1", L"未来星光 · 细腻像素", true},
    {L"future_starlight_pixel_simple_v1", L"未来星光 · 简约像素", true}
}};

[[nodiscard]] inline constexpr const std::array<CharacterAppearanceInfo, 25>&
GetCharacterAppearances() noexcept
{
    // Kept outside CharacterDefinition so settings validation does not need renderer assets.
    return kCharacterAppearances;
}

[[nodiscard]] inline constexpr const CharacterAppearanceInfo* FindCharacterAppearance(
    std::wstring_view id) noexcept
{
    for (const auto& appearance : GetCharacterAppearances())
    {
        if (appearance.id == id)
        {
            return &appearance;
        }
    }
    return nullptr;
}

[[nodiscard]] inline constexpr bool IsKnownCharacterAppearance(std::wstring_view id) noexcept
{
    return FindCharacterAppearance(id) != nullptr;
}

[[nodiscard]] inline constexpr bool IsCafePixelAppearance(std::wstring_view id) noexcept
{
    return id == L"cafe_pixel_detailed_v1" || id == L"cafe_pixel_simple_v1";
}

[[nodiscard]] inline constexpr bool IsPixelAppearance(std::wstring_view id) noexcept
{
    const auto* appearance = FindCharacterAppearance(id);
    return appearance != nullptr && appearance->pixelArt;
}

[[nodiscard]] inline constexpr bool HasExpandedCharacterExpressions(std::wstring_view id) noexcept
{
    return id == L"cream_knit_v1" || id == L"winter_v1" || id == L"christmas_v1"
        || IsPixelAppearance(id);
}

[[nodiscard]] inline constexpr bool HasDirectionalPngWalking(std::wstring_view id) noexcept
{
    return id == L"cream_knit_v1" || id == L"winter_v1" || id == L"christmas_v1"
        || IsPixelAppearance(id);
}
