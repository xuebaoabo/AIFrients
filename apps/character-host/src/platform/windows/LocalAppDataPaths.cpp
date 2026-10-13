#include "platform/windows/LocalAppDataPaths.h"
#include "platform/windows/ProcessIsolationPolicy.h"

#include <Windows.h>
#include <ShlObj.h>

#include <stdexcept>
#include <system_error>

namespace
{
std::filesystem::path GetLocalAppDataDirectory()
{
    PWSTR localAppData = nullptr;
    const HRESULT result = SHGetKnownFolderPath(
        FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &localAppData);
    if (FAILED(result) || localAppData == nullptr)
    {
        if (localAppData != nullptr)
        {
            CoTaskMemFree(localAppData);
        }
        throw std::system_error(
            static_cast<int>(result), std::system_category(),
            "SHGetKnownFolderPath for LocalAppData failed");
    }
    std::filesystem::path path(localAppData);
    CoTaskMemFree(localAppData);
    return path;
}
}

AIFriendsAppDataLayout CreateAIFriendsAppDataLayout(
    const std::filesystem::path& localAppDataDirectory)
{
    return CreateAIFriendsAppDataLayoutAtRoot(localAppDataDirectory / L"AIFriendsNext");
}

AIFriendsAppDataLayout CreateAIFriendsAppDataLayoutAtRoot(
    const std::filesystem::path& rootDirectory)
{
    AIFriendsAppDataLayout layout;
    layout.rootDirectory = rootDirectory;
    layout.configDirectory = layout.rootDirectory / L"config";
    layout.dataDirectory = layout.rootDirectory / L"data";
    layout.logsDirectory = layout.rootDirectory / L"logs";
    layout.recoveryDirectory = layout.rootDirectory / L"recovery";
    layout.runtimeConfigPath =
        layout.configDirectory / L"runtime_tuning.json";
    layout.startupStatePath =
        layout.recoveryDirectory / L"startup_state.json";
    layout.runtimeTuningLastGoodPath =
        layout.recoveryDirectory / L"runtime_tuning.last_good.json";
    layout.compatibilityCharacterConfigPath =
        layout.configDirectory / L"character_tuning.json";
    layout.conversationHistoryPath =
        layout.dataDirectory / L"conversation_history.jsonl";
    layout.longTermMemoryPath =
        layout.dataDirectory / L"long_term_memory.jsonl";
    layout.remindersPath = layout.dataDirectory / L"reminders.jsonl";
    layout.proactiveStatePath =
        layout.dataDirectory / L"proactive_state.json";
    layout.onlineApiUsagePath =
        layout.dataDirectory / L"online_api_usage.jsonl";
    layout.memosPath = layout.dataDirectory / L"memos.json";
    layout.memosTemporaryPath = layout.dataDirectory / L"memos.json.tmp";
    layout.todosPath = layout.dataDirectory / L"todos.json";
    layout.todosTemporaryPath = layout.dataDirectory / L"todos.json.tmp";
    layout.desktopCardsPath = layout.dataDirectory / L"desktop_cards.json";
    layout.legacyMigrationMarkerPath =
        layout.rootDirectory / L"legacy_data_migration_v1.completed";
    return layout;
}

AIFriendsLegacyDataLayout CreateAIFriendsLegacyDataLayout(
    const std::filesystem::path& executableDirectory)
{
    return AIFriendsLegacyDataLayout{
        executableDirectory / L"config" / L"runtime_tuning.json",
        executableDirectory / L"config" / L"character_tuning.json",
        executableDirectory / L"data" / L"conversation_history.jsonl",
        executableDirectory / L"data" / L"long_term_memory.jsonl",
        executableDirectory / L"data" / L"reminders.jsonl",
        executableDirectory / L"data" / L"proactive_state.json"};
}

AIFriendsAppDataLayout GetAIFriendsAppDataLayout()
{
    if (aifriends::platform::IsProcessIsolated())
        throw std::runtime_error("An isolated process requires an explicit data layout.");
    return CreateAIFriendsAppDataLayout(GetLocalAppDataDirectory());
}

std::filesystem::path GetAIFriendsLocalDataDirectory()
{
    return GetAIFriendsAppDataLayout().dataDirectory;
}
