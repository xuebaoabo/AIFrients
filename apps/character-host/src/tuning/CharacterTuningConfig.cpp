#include "tuning/CharacterTuningConfig.h"
#include "character/CharacterAppearanceCatalog.h"

#include <cmath>

namespace
{
float ValidatedValue(
    float value,
    float minimum,
    float maximum,
    float defaultValue) noexcept
{
    return std::isfinite(value) && value >= minimum && value <= maximum
        ? value
        : defaultValue;
}
}

CharacterTuningConfig CharacterTuningConfig::Defaults() noexcept
{
    return {};
}

bool CharacterTuningConfig::IsPresentationStyleValid(std::wstring_view value) noexcept
{
    return value == L"configured" || value == L"quiet" || value == L"daily" || value == L"lively";
}

void CharacterTuningConfig::Validate() noexcept
{
    if (!IsPresentationStyleValid(presentationStyle)) presentationStyle = L"configured";
    floatingScale = ValidatedValue(floatingScale, MinimumFloatingScale,
        MaximumFloatingScale, DefaultFloatingScale);
    if (!IsKnownCharacterAppearance(appearanceId))
    {
        appearanceId = L"chibi_v1";
    }
    placement.x = ValidatedValue(
        placement.x,
        CharacterPlacementTuning::MinimumX,
        CharacterPlacementTuning::MaximumX,
        CharacterPlacementTuning::DefaultX);
    placement.y = ValidatedValue(
        placement.y,
        CharacterPlacementTuning::MinimumY,
        CharacterPlacementTuning::MaximumY,
        CharacterPlacementTuning::DefaultY);
    placement.scale = ValidatedValue(
        placement.scale,
        CharacterPlacementTuning::MinimumScale,
        CharacterPlacementTuning::MaximumScale,
        CharacterPlacementTuning::DefaultScale);
}
