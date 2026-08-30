#include "tuning/CharacterTuningConfig.h"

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

void CharacterTuningConfig::Validate() noexcept
{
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
