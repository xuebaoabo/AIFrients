#include "chat/ConversationHistoryStore.h"
#include "data/UserDataManager.h"
#include "memory/LongTermMemoryStore.h"
#include "platform/windows/LocalAppDataPaths.h"

#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

namespace
{
void Expect(bool condition, std::string_view name, int& failures)
{
    if (!condition)
    {
        std::cerr << "FAILED: " << name << '\n';
        ++failures;
    }
}

class TemporaryDirectory final
{
public:
    TemporaryDirectory()
        : path_(
            std::filesystem::temp_directory_path()
            / (L"AIFriendsDataManagementTests-"
                + std::to_wstring(GetCurrentProcessId()) + L"-"
                + std::to_wstring(GetTickCount64())))
    {
        std::filesystem::create_directories(path_);
    }

    ~TemporaryDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    [[nodiscard]] const std::filesystem::path& GetPath() const noexcept
    {
        return path_;
    }

private:
    std::filesystem::path path_;
};

void WriteTextFile(const std::filesystem::path& path, std::string_view text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << text;
}

std::string ReadTextFile(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    std::ostringstream output;
    output << input.rdbuf();
    return output.str();
}

void PopulateLegacyData(const AIFriendsLegacyDataLayout& layout)
{
    WriteTextFile(layout.runtimeConfigPath, "legacy runtime");
    WriteTextFile(layout.characterConfigPath, "legacy character");
    WriteTextFile(layout.conversationHistoryPath, "legacy conversation");
    WriteTextFile(layout.longTermMemoryPath, "legacy memory");
    WriteTextFile(layout.remindersPath, "legacy reminders");
    WriteTextFile(layout.proactiveStatePath, "legacy proactive");
}

void PopulateCanonicalData(const AIFriendsAppDataLayout& layout)
{
    WriteTextFile(layout.runtimeConfigPath, "runtime");
    WriteTextFile(layout.compatibilityCharacterConfigPath, "character");
    WriteTextFile(layout.conversationHistoryPath, "conversation");
    WriteTextFile(layout.longTermMemoryPath, "memory");
    WriteTextFile(layout.remindersPath, "reminders");
    WriteTextFile(layout.proactiveStatePath, "proactive");
    WriteTextFile(layout.onlineApiUsagePath, "usage");
}

void VerifyCanonicalLayout(int& failures)
{
    const std::filesystem::path localAppData = LR"(C:\Users\Test\AppData\Local)";
    const AIFriendsAppDataLayout layout =
        CreateAIFriendsAppDataLayout(localAppData);
    const std::filesystem::path root = localAppData / L"AIFriendsNext";
    Expect(layout.rootDirectory == root, "canonical root path", failures);
    Expect(
        layout.logsDirectory == root / L"logs",
        "canonical logs path",
        failures);
    Expect(
        layout.recoveryDirectory == root / L"recovery",
        "canonical recovery directory",
        failures);
    Expect(
        layout.runtimeConfigPath
            == root / L"config" / L"runtime_tuning.json",
        "canonical runtime config path",
        failures);
    Expect(
        layout.startupStatePath
            == root / L"recovery" / L"startup_state.json",
        "canonical startup state path",
        failures);
    Expect(
        layout.runtimeTuningLastGoodPath
            == root / L"recovery" / L"runtime_tuning.last_good.json",
        "canonical last-good runtime config path",
        failures);
    Expect(
        layout.conversationHistoryPath
            == root / L"data" / L"conversation_history.jsonl",
        "canonical conversation path",
        failures);
    Expect(
        layout.longTermMemoryPath
            == root / L"data" / L"long_term_memory.jsonl",
        "canonical memory path",
        failures);
    Expect(
        layout.remindersPath == root / L"data" / L"reminders.jsonl",
        "canonical reminder path",
        failures);
    Expect(
        layout.proactiveStatePath
            == root / L"data" / L"proactive_state.json",
        "canonical proactive path",
        failures);
    Expect(
        layout.onlineApiUsagePath
            == root / L"data" / L"online_api_usage.jsonl",
        "canonical usage path",
        failures);
}

void VerifyMigration(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsLegacyDataLayout legacy =
        CreateAIFriendsLegacyDataLayout(directory.GetPath() / L"legacy");
    const AIFriendsAppDataLayout destination =
        CreateAIFriendsAppDataLayout(directory.GetPath() / L"local");
    PopulateLegacyData(legacy);
    WriteTextFile(destination.runtimeConfigPath, "destination wins");

    const UserDataOperationReport first =
        UserDataManager::MigrateLegacyData(legacy, destination);
    Expect(first.Succeeded(), "migration succeeds", failures);
    Expect(
        first.completedFileCount == 5 && first.skippedFileCount == 1,
        "migration copies only missing destinations",
        failures);
    Expect(
        ReadTextFile(destination.runtimeConfigPath) == "destination wins",
        "migration never overwrites destination",
        failures);
    Expect(
        ReadTextFile(destination.conversationHistoryPath)
            == "legacy conversation",
        "migration copies conversation history",
        failures);
    Expect(
        std::filesystem::exists(legacy.conversationHistoryPath),
        "migration preserves legacy source",
        failures);
    Expect(
        std::filesystem::exists(destination.legacyMigrationMarkerPath),
        "migration writes completion marker",
        failures);

    const UserDataOperationReport repeated =
        UserDataManager::MigrateLegacyData(legacy, destination);
    Expect(
        repeated.Succeeded() && repeated.migrationAlreadyCompleted
            && repeated.completedFileCount == 0,
        "migration is repeatable and idempotent",
        failures);
}

void VerifyMissingAndPartialMigration(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsLegacyDataLayout missing =
        CreateAIFriendsLegacyDataLayout(directory.GetPath() / L"missing");
    const AIFriendsAppDataLayout emptyDestination =
        CreateAIFriendsAppDataLayout(directory.GetPath() / L"empty-local");
    const UserDataOperationReport empty =
        UserDataManager::MigrateLegacyData(missing, emptyDestination);
    Expect(
        empty.Succeeded() && empty.skippedFileCount == 6,
        "missing legacy data is nonfatal",
        failures);

    const AIFriendsLegacyDataLayout partial =
        CreateAIFriendsLegacyDataLayout(directory.GetPath() / L"partial");
    const AIFriendsAppDataLayout partialDestination =
        CreateAIFriendsAppDataLayout(directory.GetPath() / L"partial-local");
    WriteTextFile(partial.conversationHistoryPath, "conversation");
    std::filesystem::create_directories(partial.longTermMemoryPath);
    const UserDataOperationReport report =
        UserDataManager::MigrateLegacyData(partial, partialDestination);
    Expect(
        report.failedFileCount == 1
            && std::filesystem::exists(partialDestination.conversationHistoryPath),
        "partial migration keeps successful copies",
        failures);
    Expect(
        !std::filesystem::exists(partialDestination.legacyMigrationMarkerPath),
        "partial migration remains retryable",
        failures);
}

void VerifyExportExcludesCredentials(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout =
        CreateAIFriendsAppDataLayout(directory.GetPath() / L"local");
    PopulateCanonicalData(layout);
    WriteTextFile(layout.rootDirectory / L"credential.txt", "secret");
    WriteTextFile(
        layout.rootDirectory / L"authorization_header.txt",
        "Authorization: Bearer secret");
    WriteTextFile(layout.startupStatePath, "startup state");
    WriteTextFile(layout.runtimeTuningLastGoodPath, "last good config");
    WriteTextFile(
        layout.recoveryDirectory / L"runtime_tuning.corrupt-test.json",
        "corrupt config backup");
    const std::filesystem::path exportDirectory =
        directory.GetPath() / L"export";

    const UserDataOperationReport report =
        UserDataManager::ExportToDirectory(layout, exportDirectory);
    Expect(
        report.Succeeded() && report.completedFileCount == 6,
        "export includes all owned data files",
        failures);
    Expect(
        !std::filesystem::exists(exportDirectory / L"credential.txt")
            && !std::filesystem::exists(
                exportDirectory / L"authorization_header.txt")
            && !std::filesystem::exists(
                exportDirectory / L"config" / L"character_tuning.json")
            && !std::filesystem::exists(
                exportDirectory / L"recovery"),
        "export excludes credentials, compatibility, and recovery files",
        failures);
    Expect(
        ReadTextFile(layout.conversationHistoryPath) == "conversation",
        "export does not modify source data",
        failures);

    const std::filesystem::path conflictingExport =
        directory.GetPath() / L"conflicting-export";
    WriteTextFile(
        conflictingExport / L"config" / L"runtime_tuning.json",
        "existing export");
    const UserDataOperationReport conflict =
        UserDataManager::ExportToDirectory(layout, conflictingExport);
    Expect(
        !conflict.Succeeded()
            && ReadTextFile(layout.runtimeConfigPath) == "runtime",
        "partial export is reported without changing source data",
        failures);
}

void VerifyClearBoundaries(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path conversation =
        directory.GetPath() / L"conversation_history.jsonl";
    const std::filesystem::path memory =
        directory.GetPath() / L"long_term_memory.jsonl";
    std::filesystem::path conversationTemporary = conversation;
    conversationTemporary += L".tmp";
    std::filesystem::path memoryTemporary = memory;
    memoryTemporary += L".tmp";
    WriteTextFile(conversation, "conversation");
    WriteTextFile(conversationTemporary, "temporary conversation");
    WriteTextFile(memory, "memory");

    ConversationHistoryStore conversationStore;
    conversationStore.SetPath(conversation);
    Expect(conversationStore.Clear(), "clear M1 succeeds", failures);
    Expect(
        !std::filesystem::exists(conversation)
            && !std::filesystem::exists(conversationTemporary)
            && std::filesystem::exists(memory),
        "clear M1 does not clear M2",
        failures);

    WriteTextFile(conversation, "conversation");
    WriteTextFile(memoryTemporary, "temporary memory");
    LongTermMemoryStore memoryStore;
    memoryStore.SetPath(memory);
    Expect(memoryStore.Clear(), "clear M2 succeeds", failures);
    Expect(
        std::filesystem::exists(conversation)
            && !std::filesystem::exists(memory)
            && !std::filesystem::exists(memoryTemporary),
        "clear M2 does not clear M1",
        failures);
}

void VerifyResetScope(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout =
        CreateAIFriendsAppDataLayout(directory.GetPath() / L"local");
    PopulateCanonicalData(layout);
    WriteTextFile(
        layout.dataDirectory / L"conversation_history.jsonl.tmp",
        "temporary conversation");
    WriteTextFile(
        layout.configDirectory / L"runtime_tuning.100.200.0.tmp",
        "temporary runtime config");
    WriteTextFile(layout.startupStatePath, "startup state");
    WriteTextFile(layout.runtimeTuningLastGoodPath, "last good config");
    WriteTextFile(
        layout.recoveryDirectory / L"runtime_tuning.corrupt-1.json",
        "corrupt config backup");
    WriteTextFile(
        layout.recoveryDirectory / L"future" / L"internal-state.json",
        "future recovery metadata");
    WriteTextFile(layout.legacyMigrationMarkerPath, "1");
    const std::filesystem::path credentialSentinel =
        layout.rootDirectory / L"credential-manager-sentinel.txt";
    WriteTextFile(credentialSentinel, "credential remains external");
    const std::filesystem::path asset =
        directory.GetPath() / L"application" / L"assets" / L"character.png";
    const std::filesystem::path legacy = directory.GetPath()
        / L"application" / L"data" / L"conversation_history.jsonl";
    WriteTextFile(asset, "asset");
    WriteTextFile(legacy, "legacy");

    const UserDataOperationReport report = UserDataManager::Reset(layout);
    Expect(
        report.Succeeded() && report.completedFileCount == 10,
        "reset removes every reset-scoped file",
        failures);
    Expect(
        !std::filesystem::exists(layout.runtimeConfigPath)
            && !std::filesystem::exists(
                layout.compatibilityCharacterConfigPath)
            && !std::filesystem::exists(layout.conversationHistoryPath)
            && !std::filesystem::exists(layout.longTermMemoryPath)
            && !std::filesystem::exists(layout.remindersPath)
            && !std::filesystem::exists(layout.proactiveStatePath)
            && !std::filesystem::exists(layout.onlineApiUsagePath),
        "reset scope includes config, M1, M2, reminders, proactive, and usage",
        failures);
    Expect(
        !std::filesystem::exists(layout.recoveryDirectory),
        "reset removes the exact recovery directory and all metadata",
        failures);
    Expect(
        std::filesystem::exists(layout.legacyMigrationMarkerPath),
        "reset retains migration marker",
        failures);
    Expect(
        std::filesystem::exists(asset)
            && std::filesystem::exists(legacy)
            && std::filesystem::exists(credentialSentinel),
        "reset retains resources, legacy source, and credential semantics",
        failures);
    Expect(
        !std::filesystem::exists(
            layout.dataDirectory / L"conversation_history.jsonl.tmp")
            && !std::filesystem::exists(
                layout.configDirectory / L"runtime_tuning.100.200.0.tmp"),
        "reset removes stale user-data temporary files",
        failures);

    const AIFriendsAppDataLayout guardedLayout =
        CreateAIFriendsAppDataLayout(directory.GetPath() / L"guarded-local");
    WriteTextFile(
        guardedLayout.dataDirectory / L"relationship-data-sentinel.jsonl",
        "must remain");
    AIFriendsAppDataLayout invalidLayout = guardedLayout;
    invalidLayout.recoveryDirectory = guardedLayout.dataDirectory;
    const UserDataOperationReport guardedReport =
        UserDataManager::Reset(invalidLayout);
    Expect(
        !guardedReport.Succeeded()
            && std::filesystem::exists(
                guardedLayout.dataDirectory
                    / L"relationship-data-sentinel.jsonl"),
        "reset rejects a recovery directory outside the exact recovery path",
        failures);
}
}

int main()
{
    int failures = 0;
    VerifyCanonicalLayout(failures);
    VerifyMigration(failures);
    VerifyMissingAndPartialMigration(failures);
    VerifyExportExcludesCredentials(failures);
    VerifyClearBoundaries(failures);
    VerifyResetScope(failures);
    if (failures == 0)
    {
        std::cout << "AIFriendsDataManagementTests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
