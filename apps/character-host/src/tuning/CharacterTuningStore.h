#pragma once

#include "tuning/CharacterTuningConfig.h"

#include <filesystem>

class CharacterTuningStore final
{
public:
    [[nodiscard]] static CharacterTuningConfig Load(
        const std::filesystem::path& configPath) noexcept;
    [[nodiscard]] static bool Save(
        const std::filesystem::path& configPath,
        const CharacterTuningConfig& config) noexcept;
};
