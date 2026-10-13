#pragma once

#include <filesystem>

struct AIFriendsAppDataLayout final
{
    std::filesystem::path rootDirectory;
    std::filesystem::path configDirectory;
    std::filesystem::path dataDirectory;
    std::filesystem::path logsDirectory;
    std::filesystem::path recoveryDirectory;
    std::filesystem::path runtimeConfigPath;
    std::filesystem::path startupStatePath;
    std::filesystem::path runtimeTuningLastGoodPath;
    std::filesystem::path compatibilityCharacterConfigPath;
    std::filesystem::path conversationHistoryPath;
    std::filesystem::path longTermMemoryPath;
    std::filesystem::path remindersPath;
    std::filesystem::path proactiveStatePath;
    std::filesystem::path onlineApiUsagePath;
    std::filesystem::path memosPath;
    std::filesystem::path memosTemporaryPath;
    std::filesystem::path todosPath;
    std::filesystem::path todosTemporaryPath;
    std::filesystem::path desktopCardsPath;
    std::filesystem::path legacyMigrationMarkerPath;
};

struct AIFriendsLegacyDataLayout final
{
    std::filesystem::path runtimeConfigPath;
    std::filesystem::path characterConfigPath;
    std::filesystem::path conversationHistoryPath;
    std::filesystem::path longTermMemoryPath;
    std::filesystem::path remindersPath;
    std::filesystem::path proactiveStatePath;
};

[[nodiscard]] AIFriendsAppDataLayout CreateAIFriendsAppDataLayout(
    const std::filesystem::path& localAppDataDirectory);
[[nodiscard]] AIFriendsAppDataLayout CreateAIFriendsAppDataLayoutAtRoot(
    const std::filesystem::path& rootDirectory);
[[nodiscard]] AIFriendsLegacyDataLayout CreateAIFriendsLegacyDataLayout(
    const std::filesystem::path& executableDirectory);
[[nodiscard]] AIFriendsAppDataLayout GetAIFriendsAppDataLayout();
[[nodiscard]] std::filesystem::path GetAIFriendsLocalDataDirectory();
