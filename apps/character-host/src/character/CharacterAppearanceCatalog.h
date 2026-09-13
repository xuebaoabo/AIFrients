#pragma once

#include <array>
#include <string_view>

struct CharacterAppearanceInfo final
{
    std::wstring_view id;
    std::wstring_view label;
};

inline constexpr std::array<CharacterAppearanceInfo, 8> kCharacterAppearances{{
    {L"chibi_v1", L"经典小棉"},
    {L"cream_knit_v1", L"奶油针织"},
    {L"winter_v1", L"温暖冬装"},
    {L"pajamas_v1", L"软萌睡衣"},
    {L"academy_v1", L"学院时光"},
    {L"christmas_v1", L"圣诞心意"},
    {L"future_v1", L"未来偶像"},
    {L"walk_3d_trial_v1", L"三维步行试验"}
}};

[[nodiscard]] inline constexpr const std::array<CharacterAppearanceInfo, 8>&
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

[[nodiscard]] inline constexpr bool HasExpandedCharacterExpressions(std::wstring_view id) noexcept
{
    return id == L"cream_knit_v1" || id == L"winter_v1" || id == L"christmas_v1";
}

[[nodiscard]] inline constexpr bool HasDirectionalPngWalking(std::wstring_view id) noexcept
{
    return id == L"cream_knit_v1" || id == L"winter_v1" || id == L"christmas_v1";
}
