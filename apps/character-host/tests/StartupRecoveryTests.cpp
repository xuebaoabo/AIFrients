#include "platform/windows/LocalAppDataPaths.h"
#include "recovery/StartupRecoveryManager.h"
#include "settings/FirstRunFlow.h"
#include "tuning/RuntimeTuningStore.h"

#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{
class TemporaryDirectory final
{
public:
    TemporaryDirectory()
    {
        static unsigned int sequence = 0;
        path_ = std::filesystem::temp_directory_path()
            / (L"AIFriendsStartupRecoveryTests-"
               + std::to_wstring(GetCurrentProcessId()) + L"-"
               + std::to_wstring(GetTickCount64()) + L"-"
               + std::to_wstring(++sequence));
        std::filesystem::create_directories(path_);
    }

    ~TemporaryDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& GetPath() const noexcept
    {
        return path_;
    }

private:
    std::filesystem::path path_;
};

void Expect(bool condition, std::string_view name, int& failures)
{
    if (!condition)
    {
        std::cerr << "FAILED: " << name << '\n';
        ++failures;
    }
}

void WriteTextFile(
    const std::filesystem::path& path,
    std::string_view content)
{
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!output)
    {
        throw std::runtime_error("test file write failed");
    }
}

[[nodiscard]] std::string ReadTextFile(
    const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return std::string(
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>());
}

[[nodiscard]] AIFriendsAppDataLayout MakeLayout(
    const TemporaryDirectory& directory)
{
    return CreateAIFriendsAppDataLayout(
        directory.GetPath() / L"LocalAppData");
}

[[nodiscard]] RuntimeTuningLoadResult LoadPrimary(
    const AIFriendsAppDataLayout& layout)
{
    return RuntimeTuningStore::LoadWithStatus(
        layout.runtimeConfigPath,
        {},
        AIFriendsRuntimeConfig::StartupDefaults());
}

[[nodiscard]] std::vector<std::filesystem::path> FindFilesWithPrefix(
    const std::filesystem::path& directory,
    std::wstring_view prefix)
{
    std::vector<std::filesystem::path> result;
    std::error_code error;
    for (std::filesystem::directory_iterator iterator(directory, error), end;
         !error && iterator != end;
         iterator.increment(error))
    {
        if (iterator->is_regular_file(error)
            && iterator->path().filename().wstring().starts_with(prefix))
        {
            result.push_back(iterator->path());
        }
        error.clear();
    }
    return result;
}

void VerifyCleanDoesNotIncreaseFailures(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    StartupRecoveryManager first(layout);
    static_cast<void>(first.BeginStartup());
    Expect(first.MarkHealthy(), "healthy state persists before clean", failures);
    Expect(first.MarkClean(), "clean state persists", failures);

    StartupRecoveryManager next(layout);
    const StartupBeginResult result = next.BeginStartup();
    Expect(
        result.previousPhase == StartupPhase::Clean
            && result.consecutiveStartupFailures == 0
            && !result.recoveryRequired,
        "Clean does not increase startup failures",
        failures);
}

void VerifyHealthyIsRuntimeExitNotStartupFailure(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    StartupRecoveryManager first(layout);
    static_cast<void>(first.BeginStartup());
    Expect(first.MarkHealthy(), "healthy state persists", failures);

    StartupRecoveryManager next(layout);
    const StartupBeginResult result = next.BeginStartup();
    Expect(
        result.previousPhase == StartupPhase::Healthy
            && result.previousRuntimeExitWasUnclean
            && result.consecutiveStartupFailures == 0
            && !result.recoveryRequired,
        "Healthy exit is unclean runtime exit only",
        failures);
}

void VerifyStartingIncreasesFailuresAndTriggersGuard(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    StartupRecoveryManager first(layout);
    const StartupBeginResult initial = first.BeginStartup();
    Expect(
        initial.previousStateStatus == StartupStateLoadStatus::Missing
            && initial.consecutiveStartupFailures == 0,
        "missing startup state begins with zero failures",
        failures);

    StartupRecoveryManager second(layout);
    const StartupBeginResult once = second.BeginStartup();
    Expect(
        once.previousPhase == StartupPhase::Starting
            && once.consecutiveStartupFailures == 1
            && !once.recoveryRequired,
        "one Starting session increments startup failures",
        failures);

    StartupRecoveryManager third(layout);
    const StartupBeginResult twice = third.BeginStartup();
    Expect(
        twice.previousPhase == StartupPhase::Starting
            && twice.consecutiveStartupFailures == 2
            && twice.recoveryRequired,
        "two Starting sessions require recovery on third launch",
        failures);
}

void VerifyHealthyResetsConsecutiveFailures(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    StartupRecoveryManager failed(layout);
    static_cast<void>(failed.BeginStartup());

    StartupRecoveryManager recovered(layout);
    const StartupBeginResult recoveredBegin = recovered.BeginStartup();
    Expect(
        recoveredBegin.consecutiveStartupFailures == 1,
        "precondition has one startup failure",
        failures);
    Expect(recovered.MarkHealthy(), "recovered launch reaches Healthy", failures);

    StartupRecoveryManager next(layout);
    const StartupBeginResult result = next.BeginStartup();
    Expect(
        result.previousPhase == StartupPhase::Healthy
            && result.consecutiveStartupFailures == 0,
        "Healthy resets consecutive startup failures",
        failures);
}

void VerifyCorruptAndOversizedStateAreFailSafe(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    WriteTextFile(layout.startupStatePath, "not-json");

    StartupRecoveryManager manager(layout);
    const StartupBeginResult begin = manager.BeginStartup();
    const StartupStateLoadResult replaced =
        StartupRecoveryManager::LoadStartupState(layout.startupStatePath);
    Expect(
        begin.previousStateStatus == StartupStateLoadStatus::Corrupt
            && begin.statePersisted
            && replaced.status == StartupStateLoadStatus::Loaded
            && replaced.state.phase == StartupPhase::Starting,
        "corrupt startup state is reset without blocking startup",
        failures);

    WriteTextFile(
        layout.startupStatePath,
        std::string(
            StartupRecoveryManager::MaximumStateSizeBytes + 1,
            'x'));
    const StartupStateLoadResult oversized =
        StartupRecoveryManager::LoadStartupState(layout.startupStatePath);
    Expect(
        oversized.status == StartupStateLoadStatus::Corrupt,
        "oversized startup state is corrupt",
        failures);
}

void VerifyStateIoFailureDisablesCrashLoopDecision(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    std::filesystem::create_directories(layout.startupStatePath);

    StartupRecoveryManager manager(layout);
    const StartupBeginResult begin = manager.BeginStartup();
    Expect(
        begin.previousStateStatus == StartupStateLoadStatus::IoFailure
            && !begin.statePersisted
            && !begin.recoveryRequired
            && !manager.MarkHealthy(),
        "startup state I/O failure disables crash-loop decisions",
        failures);

    TemporaryDirectory readOnlyDirectory;
    const AIFriendsAppDataLayout readOnlyLayout = MakeLayout(readOnlyDirectory);
    StartupRecoveryManager first(readOnlyLayout);
    static_cast<void>(first.BeginStartup());
    StartupRecoveryManager second(readOnlyLayout);
    static_cast<void>(second.BeginStartup());
    const BOOL madeReadOnly = SetFileAttributesW(
        readOnlyLayout.startupStatePath.c_str(),
        FILE_ATTRIBUTE_READONLY);
    StartupRecoveryManager third(readOnlyLayout);
    const StartupBeginResult protectedBegin = third.BeginStartup();
    Expect(
        madeReadOnly
            && protectedBegin.consecutiveStartupFailures == 2
            && !protectedBegin.statePersisted
            && !protectedBegin.recoveryRequired,
        "unwritable recovery metadata cannot manufacture a recovery prompt",
        failures);
    static_cast<void>(SetFileAttributesW(
        readOnlyLayout.startupStatePath.c_str(),
        FILE_ATTRIBUTE_NORMAL));
}

void VerifyRuntimeLoadStatusClassification(int& failures)
{
    TemporaryDirectory corruptDirectory;
    const AIFriendsAppDataLayout corruptLayout = MakeLayout(corruptDirectory);
    WriteTextFile(corruptLayout.runtimeConfigPath, "{invalid-json");
    const RuntimeTuningLoadResult corrupt = LoadPrimary(corruptLayout);
    Expect(
        corrupt.status == RuntimeTuningLoadStatus::Corrupt
            && corrupt.sourceFileExists,
        "invalid runtime JSON is Corrupt",
        failures);

    TemporaryDirectory ioDirectory;
    const AIFriendsAppDataLayout ioLayout = MakeLayout(ioDirectory);
    std::filesystem::create_directories(ioLayout.runtimeConfigPath);
    const RuntimeTuningLoadResult io = LoadPrimary(ioLayout);
    Expect(
        io.status == RuntimeTuningLoadStatus::IoFailure
            && io.sourceFileExists,
        "runtime config directory is IoFailure not Corrupt",
        failures);

    TemporaryDirectory futureDirectory;
    const AIFriendsAppDataLayout futureLayout = MakeLayout(futureDirectory);
    WriteTextFile(futureLayout.runtimeConfigPath, "{\"schemaVersion\":999}");
    const RuntimeTuningLoadResult future = LoadPrimary(futureLayout);
    Expect(
        future.status == RuntimeTuningLoadStatus::UnsupportedFutureSchema
            && future.sourceFileExists,
        "future schema is distinct from Corrupt",
        failures);
}

void VerifyRuntimeParserSafetyBoundaries(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);

    WriteTextFile(layout.runtimeConfigPath, "[]");
    Expect(
        LoadPrimary(layout).status == RuntimeTuningLoadStatus::Corrupt,
        "non-object runtime JSON is Corrupt",
        failures);

    WriteTextFile(
        layout.runtimeConfigPath,
        "{\"schemaVersion\":2,\"voice\":{\"volume\":\"loud\"}}");
    Expect(
        LoadPrimary(layout).status == RuntimeTuningLoadStatus::Corrupt,
        "known runtime field with wrong type is Corrupt",
        failures);

    WriteTextFile(
        layout.runtimeConfigPath,
        "{\"schemaVersion\":2,\"motion\":[]}");
    Expect(
        LoadPrimary(layout).status == RuntimeTuningLoadStatus::Corrupt,
        "known nested runtime object with wrong type is Corrupt",
        failures);

    WriteTextFile(
        layout.runtimeConfigPath,
        "{\"schemaVersion\":2,\"proactive\":{\"maxPerDay\":1.5}}");
    Expect(
        LoadPrimary(layout).status == RuntimeTuningLoadStatus::Corrupt,
        "fractional runtime integer is Corrupt",
        failures);

    WriteTextFile(
        layout.runtimeConfigPath,
        "{\"schemaVersion\":2,\"display\":{\"mode\":\"Invisible\"}}");
    Expect(
        LoadPrimary(layout).status == RuntimeTuningLoadStatus::Corrupt,
        "invalid runtime enum value is Corrupt",
        failures);

    WriteTextFile(
        layout.runtimeConfigPath,
        "{\"schemaVersion\":2,\"voice\":{\"codecChunkFrames\":-1}}");
    Expect(
        LoadPrimary(layout).status == RuntimeTuningLoadStatus::Corrupt,
        "invalid bounded runtime value is Corrupt",
        failures);

    WriteTextFile(
        layout.runtimeConfigPath,
        "{\"schemaVersion\":2,\"voice\":{\"modelsRoot\":\"\"}}");
    Expect(
        LoadPrimary(layout).status == RuntimeTuningLoadStatus::Corrupt,
        "runtime path requiring default repair is Corrupt",
        failures);

    WriteTextFile(
        layout.runtimeConfigPath,
        "{\"schemaVersion\":2,\"character\":{\"placement\":{\"scale\":99}}}");
    Expect(
        LoadPrimary(layout).status == RuntimeTuningLoadStatus::Corrupt,
        "runtime value requiring validation repair is Corrupt",
        failures);

    std::string deeplyNested;
    for (int depth = 0; depth < 40; ++depth)
    {
        deeplyNested += "{\"nested\":";
    }
    deeplyNested += "0";
    deeplyNested.append(40, '}');
    WriteTextFile(layout.runtimeConfigPath, deeplyNested);
    Expect(
        LoadPrimary(layout).status == RuntimeTuningLoadStatus::Corrupt,
        "deeply nested runtime JSON is bounded and Corrupt",
        failures);

    constexpr std::string_view hugeFutureSchema =
        "{\"schemaVersion\":2147483648}";
    WriteTextFile(layout.runtimeConfigPath, hugeFutureSchema);
    const RuntimeTuningLoadResult future = LoadPrimary(layout);
    Expect(
        future.status == RuntimeTuningLoadStatus::UnsupportedFutureSchema
            && !RuntimeTuningStore::Save(
                layout.runtimeConfigPath,
                future.config)
            && ReadTextFile(layout.runtimeConfigPath) == hugeFutureSchema,
        "future schema above INT_MAX remains protected",
        failures);

    const std::string enormousFutureSchema =
        std::string("{\"schemaVersion\":") + std::string(400, '9') + "}";
    WriteTextFile(layout.runtimeConfigPath, enormousFutureSchema);
    const RuntimeTuningLoadResult enormousFuture = LoadPrimary(layout);
    Expect(
        enormousFuture.status
                == RuntimeTuningLoadStatus::UnsupportedFutureSchema
            && !RuntimeTuningStore::Save(
                layout.runtimeConfigPath,
                enormousFuture.config)
            && ReadTextFile(layout.runtimeConfigPath)
                == enormousFutureSchema,
        "arbitrarily large future schema remains protected",
        failures);

    std::string oversized = "{\"schemaVersion\":999,\"padding\":\"";
    oversized.append(
        StartupRecoveryManager::MaximumStateSizeBytes * 65,
        'x');
    oversized += "\"}";
    WriteTextFile(layout.runtimeConfigPath, oversized);
    StartupRecoveryManager manager(layout);
    const RuntimeConfigRecoveryResult protectedResult =
        manager.ResolveRuntimeConfig(LoadPrimary(layout), false);
    Expect(
        protectedResult.originalStatus == RuntimeTuningLoadStatus::IoFailure
            && !protectedResult.persistentConfigWritesAllowed
            && !protectedResult.primaryConfigPersisted
            && ReadTextFile(layout.runtimeConfigPath) == oversized,
        "oversized runtime config is preserved because its schema is unknown",
        failures);
}

void VerifyLegacyImportSkipsFirstRun(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    WriteTextFile(layout.compatibilityCharacterConfigPath, "{}");

    StartupRecoveryManager manager(layout);
    static_cast<void>(manager.BeginStartup());
    const RuntimeTuningLoadResult legacyImport =
        RuntimeTuningStore::LoadWithStatus(
            layout.runtimeConfigPath,
            layout.compatibilityCharacterConfigPath,
            AIFriendsRuntimeConfig::StartupDefaults());
    const RuntimeConfigRecoveryResult imported =
        manager.ResolveRuntimeConfig(legacyImport, false);
    Expect(
        imported.originalStatus == RuntimeTuningLoadStatus::Migrated
            && !imported.sourceFileExisted
            && imported.config.onboardingCompleted
            && !FirstRunFlow::ShouldShow(imported.config),
        "legacy placement import is treated as an existing user",
        failures);
}

void VerifyValidLastKnownGoodRestoresCorruptPrimary(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    AIFriendsRuntimeConfig lastGood =
        StartupRecoveryManager::MakeSafeRecoveryConfig();
    lastGood.dialogue.ollama.model = L"recovery-test-model";
    Expect(
        RuntimeTuningStore::Save(layout.runtimeTuningLastGoodPath, lastGood),
        "last-good test setup saves",
        failures);
    constexpr std::string_view corruptText = "{broken-primary";
    WriteTextFile(layout.runtimeConfigPath, corruptText);

    StartupRecoveryManager manager(layout);
    const RuntimeConfigRecoveryResult recovered =
        manager.ResolveRuntimeConfig(LoadPrimary(layout), false);
    const RuntimeTuningLoadResult restored = LoadPrimary(layout);
    const std::vector<std::filesystem::path> backups = FindFilesWithPrefix(
        layout.recoveryDirectory,
        L"runtime_tuning.corrupt-");
    Expect(
        recovered.action
                == RuntimeConfigRecoveryAction::RestoredLastKnownGood
            && recovered.corruptBackupCreated
            && recovered.usedLastKnownGood
            && recovered.primaryConfigPersisted
            && recovered.primaryConfigTrusted
            && restored.status == RuntimeTuningLoadStatus::Loaded
            && restored.config.dialogue.ollama.model
                == L"recovery-test-model"
            && restored.config.onboardingCompleted
            && backups.size() == 1
            && ReadTextFile(backups.front()) == corruptText,
        "valid last-good restores only after preserving corrupt primary",
        failures);
}

void VerifyInvalidLastGoodFallsBackSafely(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    WriteTextFile(layout.runtimeTuningLastGoodPath, "invalid-last-good");
    WriteTextFile(layout.runtimeConfigPath, "invalid-primary");

    StartupRecoveryManager manager(layout);
    const RuntimeConfigRecoveryResult recovered =
        manager.ResolveRuntimeConfig(LoadPrimary(layout), false);
    const RuntimeTuningLoadResult saved = LoadPrimary(layout);
    Expect(
        recovered.action
                == RuntimeConfigRecoveryAction::PersistedSafeFallback
            && !recovered.usedLastKnownGood
            && recovered.corruptBackupCreated
            && saved.status == RuntimeTuningLoadStatus::Loaded
            && saved.config.onboardingCompleted
            && saved.config.display.mode == DisplayMode::Floating
            && !saved.config.voice.enabled,
        "invalid last-good is ignored and safe fallback is persisted",
        failures);
}

void VerifyBackupFailureNeverOverwritesPrimary(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    constexpr std::string_view corruptText = "corrupt-must-survive";
    WriteTextFile(layout.runtimeConfigPath, corruptText);
    WriteTextFile(layout.recoveryDirectory, "recovery-path-is-a-file");

    StartupRecoveryManager manager(layout);
    const RuntimeConfigRecoveryResult recovered =
        manager.ResolveRuntimeConfig(LoadPrimary(layout), false);
    Expect(
        recovered.action
                == RuntimeConfigRecoveryAction::InMemorySafeFallback
            && !recovered.corruptBackupCreated
            && !recovered.primaryConfigPersisted
            && !recovered.persistentConfigWritesAllowed
            && recovered.config.onboardingCompleted
            && ReadTextFile(layout.runtimeConfigPath) == corruptText,
        "backup failure preserves corrupt primary and uses memory fallback",
        failures);
}

void VerifyFreshAndExistingUserOnboardingBoundaries(int& failures)
{
    TemporaryDirectory freshDirectory;
    const AIFriendsAppDataLayout freshLayout = MakeLayout(freshDirectory);
    StartupRecoveryManager freshManager(freshLayout);
    static_cast<void>(freshManager.BeginStartup());
    const RuntimeConfigRecoveryResult fresh =
        freshManager.ResolveRuntimeConfig(LoadPrimary(freshLayout), false);
    Expect(
        fresh.action == RuntimeConfigRecoveryAction::UseFreshDefaults
            && !fresh.sourceFileExisted
            && !fresh.config.onboardingCompleted
            && FirstRunFlow::ShouldShow(fresh.config),
        "truly missing config retains First Run",
        failures);

    TemporaryDirectory corruptDirectory;
    const AIFriendsAppDataLayout corruptLayout = MakeLayout(corruptDirectory);
    WriteTextFile(corruptLayout.runtimeConfigPath, "broken-existing-config");
    StartupRecoveryManager corruptManager(corruptLayout);
    const RuntimeConfigRecoveryResult existing =
        corruptManager.ResolveRuntimeConfig(LoadPrimary(corruptLayout), false);
    Expect(
        existing.sourceFileExisted
            && existing.config.onboardingCompleted
            && !FirstRunFlow::ShouldShow(existing.config),
        "existing user with corrupt config does not re-enter First Run",
        failures);
}

void VerifySafeRecoveryConfig(int& failures)
{
    const AIFriendsRuntimeConfig safe =
        StartupRecoveryManager::MakeSafeRecoveryConfig();
    Expect(
        safe.schemaVersion == AIFriendsRuntimeConfig::CurrentSchemaVersion
            && safe.onboardingCompleted
            && safe.display.mode == DisplayMode::Floating
            && !safe.display.floatingAlwaysOnTop
            && !safe.voice.enabled
            && !safe.proactive.enabled
            && !safe.startup.enabled
            && safe.character.placement.x
                == CharacterPlacementTuning::DefaultX
            && safe.character.placement.y
                == CharacterPlacementTuning::DefaultY
            && safe.character.placement.scale
                == CharacterPlacementTuning::DefaultScale,
        "safe recovery config disables risky features and uses safe placement",
        failures);
}

void VerifyExplicitSafeSettingsPreserveOriginal(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    AIFriendsRuntimeConfig original = AIFriendsRuntimeConfig::BuiltInDefaults();
    original.onboardingCompleted = true;
    original.display.mode = DisplayMode::Desktop;
    original.display.floatingAlwaysOnTop = true;
    original.startup.enabled = true;
    original.voice.enabled = true;
    original.proactive.enabled = true;
    Expect(
        RuntimeTuningStore::Save(layout.runtimeConfigPath, original),
        "explicit-safe test primary saves",
        failures);
    const std::string originalText = ReadTextFile(layout.runtimeConfigPath);

    StartupRecoveryManager manager(layout);
    const RuntimeConfigRecoveryResult safe =
        manager.ResolveRuntimeConfig(LoadPrimary(layout), true);
    const std::vector<std::filesystem::path> backups = FindFilesWithPrefix(
        layout.recoveryDirectory,
        L"runtime_tuning.before_safe-");
    Expect(
        safe.action
                == RuntimeConfigRecoveryAction::PersistedUserSafeSettings
            && safe.originalSettingsBackupCreated
            && safe.primaryConfigPersisted
            && safe.autoStartupReconciliationAllowed
            && backups.size() == 1
            && ReadTextFile(backups.front()) == originalText
            && safe.config.display.mode == DisplayMode::Floating
            && !safe.config.startup.enabled,
        "explicit safe settings back up valid primary before replacement",
        failures);
}

void VerifyFutureAndIoNeverPersistFallback(int& failures)
{
    TemporaryDirectory futureDirectory;
    const AIFriendsAppDataLayout futureLayout = MakeLayout(futureDirectory);
    constexpr std::string_view futureText = "{\"schemaVersion\":999}";
    WriteTextFile(futureLayout.runtimeConfigPath, futureText);
    StartupRecoveryManager futureManager(futureLayout);
    const RuntimeConfigRecoveryResult future =
        futureManager.ResolveRuntimeConfig(LoadPrimary(futureLayout), true);
    Expect(
        future.action
                == RuntimeConfigRecoveryAction::InMemorySafeFallback
            && !future.persistentConfigWritesAllowed
            && !future.autoStartupReconciliationAllowed
            && future.config.onboardingCompleted
            && ReadTextFile(futureLayout.runtimeConfigPath) == futureText,
        "future schema is preserved even when safe settings are requested",
        failures);

    TemporaryDirectory ioDirectory;
    const AIFriendsAppDataLayout ioLayout = MakeLayout(ioDirectory);
    std::filesystem::create_directories(ioLayout.runtimeConfigPath);
    StartupRecoveryManager ioManager(ioLayout);
    const RuntimeConfigRecoveryResult io =
        ioManager.ResolveRuntimeConfig(LoadPrimary(ioLayout), true);
    Expect(
        io.action == RuntimeConfigRecoveryAction::InMemorySafeFallback
            && !io.persistentConfigWritesAllowed
            && !io.autoStartupReconciliationAllowed
            && io.config.onboardingCompleted
            && std::filesystem::is_directory(ioLayout.runtimeConfigPath),
        "I/O failure is memory-only and never replaces source",
        failures);
}

void VerifyLastKnownGoodEligibility(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    AIFriendsRuntimeConfig primary = AIFriendsRuntimeConfig::BuiltInDefaults();
    primary.onboardingCompleted = true;
    primary.dialogue.ollama.model = L"healthy-primary";
    Expect(
        RuntimeTuningStore::Save(layout.runtimeConfigPath, primary),
        "healthy primary test setup saves",
        failures);

    StartupRecoveryManager manager(layout);
    static_cast<void>(manager.BeginStartup());
    const RuntimeConfigRecoveryResult resolved =
        manager.ResolveRuntimeConfig(LoadPrimary(layout), false);
    Expect(
        resolved.eligibleForLastKnownGood
            && !manager.UpdateLastKnownGood(resolved),
        "last-good cannot update before Healthy",
        failures);
    static_cast<void>(manager.MarkHealthy());
    Expect(
        manager.UpdateLastKnownGood(resolved),
        "supported parsed primary updates last-good after Healthy",
        failures);
    const RuntimeTuningLoadResult lastGood = RuntimeTuningStore::LoadWithStatus(
        layout.runtimeTuningLastGoodPath,
        {},
        StartupRecoveryManager::MakeSafeRecoveryConfig());
    Expect(
        lastGood.status == RuntimeTuningLoadStatus::Loaded
            && lastGood.config.dialogue.ollama.model == L"healthy-primary",
        "last-good contains healthy primary config",
        failures);

    const RuntimeConfigRecoveryResult safe =
        manager.ResolveRuntimeConfig(resolved.originalStatus
                == RuntimeTuningLoadStatus::Loaded
            ? LoadPrimary(layout)
            : RuntimeTuningLoadResult{},
            true);
    Expect(
        !safe.eligibleForLastKnownGood
            && !manager.UpdateLastKnownGood(safe),
        "safe fallback is never promoted to last-good",
        failures);
}

void VerifyRecoveryPathAndResetBoundaries(int& failures)
{
    TemporaryDirectory directory;
    const AIFriendsAppDataLayout layout = MakeLayout(directory);
    StartupRecoveryManager manager(layout);
    Expect(
        manager.IsManagedRecoveryPath(layout.startupStatePath)
            && manager.IsManagedRecoveryPath(
                layout.runtimeTuningLastGoodPath)
            && manager.IsManagedRecoveryPath(
                layout.recoveryDirectory
                    / L"runtime_tuning.corrupt-20260101-000000-1.json")
            && !manager.IsManagedRecoveryPath(
                layout.conversationHistoryPath)
            && !manager.IsManagedRecoveryPath(layout.longTermMemoryPath)
            && !manager.IsManagedRecoveryPath(layout.remindersPath)
            && !manager.IsManagedRecoveryPath(layout.proactiveStatePath)
            && !manager.IsManagedRecoveryPath(layout.onlineApiUsagePath),
        "relationship data is outside recovery metadata policy",
        failures);

    static_cast<void>(manager.BeginStartup());
    static_cast<void>(manager.MarkHealthy());
    std::error_code error;
    std::filesystem::remove_all(layout.recoveryDirectory, error);
    manager.DisableTracking();
    Expect(
        !manager.MarkClean()
            && !std::filesystem::exists(layout.recoveryDirectory),
        "reset can disable tracking so Clean does not recreate metadata",
        failures);

    AIFriendsAppDataLayout escaped = layout;
    escaped.startupStatePath = layout.rootDirectory / L"outside.json";
    StartupRecoveryManager rejected(escaped);
    const StartupBeginResult rejectedBegin = rejected.BeginStartup();
    Expect(
        !rejected.AreRecoveryPathsControlled()
            && !rejectedBegin.statePersisted
            && !std::filesystem::exists(escaped.startupStatePath),
        "recovery writer rejects paths outside canonical recovery directory",
        failures);

    TemporaryDirectory unsafeDirectory;
    const AIFriendsAppDataLayout unsafeLayout = MakeLayout(unsafeDirectory);
    WriteTextFile(unsafeLayout.configDirectory, "config-is-not-a-directory");
    StartupRecoveryManager unsafeManager(unsafeLayout);
    static_cast<void>(unsafeManager.BeginStartup());
    const RuntimeConfigRecoveryResult unsafeConfig =
        unsafeManager.ResolveRuntimeConfig(LoadPrimary(unsafeLayout), false);
    Expect(
        unsafeConfig.action
                == RuntimeConfigRecoveryAction::InMemorySafeFallback
            && !unsafeConfig.persistentConfigWritesAllowed
            && !unsafeConfig.autoStartupReconciliationAllowed
            && ReadTextFile(unsafeLayout.configDirectory)
                == "config-is-not-a-directory",
        "unsafe config path cannot escape through persistent writes",
        failures);
}

void VerifyStartupStageFailurePolicy(int& failures)
{
    Expect(
        IsStartupStageFailureFatal(StartupStageRequirement::Required)
            && !IsStartupStageFailureFatal(
                StartupStageRequirement::Optional),
        "only required startup stage failures are fatal",
        failures);
}
}

int main()
{
    int failures = 0;
    VerifyCleanDoesNotIncreaseFailures(failures);
    VerifyHealthyIsRuntimeExitNotStartupFailure(failures);
    VerifyStartingIncreasesFailuresAndTriggersGuard(failures);
    VerifyHealthyResetsConsecutiveFailures(failures);
    VerifyCorruptAndOversizedStateAreFailSafe(failures);
    VerifyStateIoFailureDisablesCrashLoopDecision(failures);
    VerifyRuntimeLoadStatusClassification(failures);
    VerifyRuntimeParserSafetyBoundaries(failures);
    VerifyLegacyImportSkipsFirstRun(failures);
    VerifyValidLastKnownGoodRestoresCorruptPrimary(failures);
    VerifyInvalidLastGoodFallsBackSafely(failures);
    VerifyBackupFailureNeverOverwritesPrimary(failures);
    VerifyFreshAndExistingUserOnboardingBoundaries(failures);
    VerifySafeRecoveryConfig(failures);
    VerifyExplicitSafeSettingsPreserveOriginal(failures);
    VerifyFutureAndIoNeverPersistFallback(failures);
    VerifyLastKnownGoodEligibility(failures);
    VerifyRecoveryPathAndResetBoundaries(failures);
    VerifyStartupStageFailurePolicy(failures);
    if (failures == 0)
    {
        std::cout << "AIFriendsStartupRecoveryTests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
