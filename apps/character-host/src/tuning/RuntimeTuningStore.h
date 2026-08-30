#pragma once

#include "tuning/RuntimeTuningConfig.h"

#include <filesystem>

class RuntimeTuningStore final
{
public:
    [[nodiscard]] static std::filesystem::path GetConfigPath(
        const std::filesystem::path& executableDirectory);
    [[nodiscard]] static AIFriendsRuntimeConfig Load(
        const std::filesystem::path& configPath,
        const std::filesystem::path& legacyCharacterConfigPath,
        const AIFriendsRuntimeConfig& fallbackConfig) noexcept;
    [[nodiscard]] static bool Save(
        const std::filesystem::path& configPath,
        const AIFriendsRuntimeConfig& config) noexcept;
};
