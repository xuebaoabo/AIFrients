#pragma once

#include <string>
#include <string_view>

struct CharacterPlacementTuning final
{
    static constexpr float DefaultX = 1280.0f;
    static constexpr float DefaultY = 1500.0f;
    static constexpr float DefaultScale = 0.55f;

    static constexpr float MinimumX = 0.0f;
    static constexpr float MaximumX = 2560.0f;
    static constexpr float MinimumY = 0.0f;
    static constexpr float MaximumY = 1600.0f;
    static constexpr float MinimumScale = 0.10f;
    static constexpr float MaximumScale = 1.50f;

    float x = DefaultX;
    float y = DefaultY;
    float scale = DefaultScale;
};

struct CharacterTuningConfig final
{
    static constexpr float DefaultFloatingScale = 1.0f;
    static constexpr float MinimumFloatingScale = 0.5f;
    static constexpr float MaximumFloatingScale = 2.0f;

    CharacterPlacementTuning placement;
    float floatingScale = DefaultFloatingScale;
    std::wstring appearanceId = L"chibi_v1";
    bool posesEnabled = true;
    bool effectsEnabled = true;
    bool ambientMotionEnabled = true;
    std::wstring presentationStyle = L"configured";

    [[nodiscard]] static bool IsPresentationStyleValid(std::wstring_view value) noexcept;
    [[nodiscard]] static CharacterTuningConfig Defaults() noexcept;
    void Validate() noexcept;
};
