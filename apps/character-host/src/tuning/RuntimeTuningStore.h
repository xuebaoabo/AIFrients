#pragma once

#include "tuning/RuntimeTuningConfig.h"

#include <filesystem>

enum class RuntimeTuningLoadStatus
{
    Missing,
    Loaded,
    // Either an older supported runtime schema was loaded, or the canonical
    // runtime file was missing and legacy character placement was imported.
    Migrated,
    UnsupportedFutureSchema,
    Corrupt,
    IoFailure,
};

struct RuntimeTuningLoadResult final
{
    AIFriendsRuntimeConfig config;
    RuntimeTuningLoadStatus status = RuntimeTuningLoadStatus::Missing;
    // Refers only to configPath, not legacyCharacterConfigPath.
    bool sourceFileExists = false;
};

class RuntimeTuningStore final
{
public:
    [[nodiscard]] static RuntimeTuningLoadResult LoadWithStatus(
        const std::filesystem::path& configPath,
        const std::filesystem::path& legacyCharacterConfigPath,
        const AIFriendsRuntimeConfig& fallbackConfig) noexcept;
    [[nodiscard]] static AIFriendsRuntimeConfig Load(
        const std::filesystem::path& configPath,
        const std::filesystem::path& legacyCharacterConfigPath,
        const AIFriendsRuntimeConfig& fallbackConfig) noexcept;
    [[nodiscard]] static bool Save(
        const std::filesystem::path& configPath,
        const AIFriendsRuntimeConfig& config) noexcept;
};
