#pragma once

#include "platform/windows/LocalAppDataPaths.h"
#include "tuning/RuntimeTuningStore.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>

enum class StartupPhase
{
    Starting,
    Healthy,
    Clean,
};

enum class StartupStateLoadStatus
{
    Missing,
    Loaded,
    Corrupt,
    IoFailure,
};

struct StartupState final
{
    int formatVersion = 1;
    StartupPhase phase = StartupPhase::Clean;
    std::uint32_t consecutiveStartupFailures = 0;
    std::int64_t sequence = 0;
    std::uint32_t processId = 0;
    std::int64_t updatedUnixMilliseconds = 0;
};

struct StartupStateLoadResult final
{
    StartupState state;
    StartupStateLoadStatus status = StartupStateLoadStatus::Missing;
    bool sourceFileExists = false;
};

struct StartupBeginResult final
{
    StartupPhase previousPhase = StartupPhase::Clean;
    StartupStateLoadStatus previousStateStatus =
        StartupStateLoadStatus::Missing;
    std::uint32_t consecutiveStartupFailures = 0;
    bool previousRuntimeExitWasUnclean = false;
    bool recoveryRequired = false;
    bool recoveryPathsControlled = false;
    bool statePersisted = false;
};

enum class RuntimeConfigRecoveryAction
{
    UsePrimary,
    UseFreshDefaults,
    RestoredLastKnownGood,
    PersistedSafeFallback,
    PersistedUserSafeSettings,
    InMemorySafeFallback,
};

struct RuntimeConfigRecoveryResult final
{
    AIFriendsRuntimeConfig config;
    RuntimeTuningLoadStatus originalStatus =
        RuntimeTuningLoadStatus::Missing;
    RuntimeConfigRecoveryAction action =
        RuntimeConfigRecoveryAction::UseFreshDefaults;
    bool sourceFileExisted = false;
    bool corruptBackupCreated = false;
    bool originalSettingsBackupCreated = false;
    bool usedLastKnownGood = false;
    bool primaryConfigPersisted = false;
    bool primaryConfigTrusted = false;
    bool persistentConfigWritesAllowed = true;
    bool autoStartupReconciliationAllowed = false;
    bool eligibleForLastKnownGood = false;
};

enum class StartupStageRequirement
{
    Required,
    Optional,
};

[[nodiscard]] constexpr bool IsStartupStageFailureFatal(
    StartupStageRequirement requirement) noexcept
{
    return requirement == StartupStageRequirement::Required;
}

class StartupRecoveryManager final
{
public:
    static constexpr int CurrentStateFormatVersion = 1;
    static constexpr std::size_t MaximumStateSizeBytes = 16U * 1024U;
    static constexpr std::uint32_t CrashLoopFailureThreshold = 2;

    explicit StartupRecoveryManager(
        const AIFriendsAppDataLayout& layout) noexcept;

    [[nodiscard]] StartupBeginResult BeginStartup() noexcept;
    [[nodiscard]] bool MarkHealthy() noexcept;
    [[nodiscard]] bool MarkClean() noexcept;
    void DisableTracking() noexcept;

    [[nodiscard]] RuntimeConfigRecoveryResult ResolveRuntimeConfig(
        const RuntimeTuningLoadResult& primaryLoad,
        bool userRequestedSafeSettings) noexcept;
    [[nodiscard]] bool UpdateLastKnownGood(
        const RuntimeConfigRecoveryResult& recoveryResult) noexcept;

    [[nodiscard]] bool IsManagedRecoveryPath(
        const std::filesystem::path& path) const noexcept;
    [[nodiscard]] bool AreRecoveryPathsControlled() const noexcept;
    [[nodiscard]] const StartupBeginResult& GetBeginResult() const noexcept
    {
        return beginResult_;
    }
    [[nodiscard]] const StartupState& GetCurrentState() const noexcept
    {
        return currentState_;
    }
    [[nodiscard]] bool IsTrackingEnabled() const noexcept
    {
        return trackingEnabled_;
    }

    [[nodiscard]] static AIFriendsRuntimeConfig
        MakeSafeRecoveryConfig() noexcept;
    [[nodiscard]] static StartupStateLoadResult LoadStartupState(
        const std::filesystem::path& path) noexcept;

private:
    [[nodiscard]] bool PersistCurrentState() noexcept;
    [[nodiscard]] bool EnsureRecoveryDirectory() const noexcept;
    [[nodiscard]] bool CopyPrimaryToUniqueBackup(
        const wchar_t* purpose,
        std::filesystem::path& backupPath) const noexcept;
    [[nodiscard]] bool TryLoadLastKnownGood(
        AIFriendsRuntimeConfig& config) const noexcept;

    AIFriendsAppDataLayout layout_;
    StartupState currentState_;
    StartupBeginResult beginResult_;
    bool pathsControlled_ = false;
    bool trackingEnabled_ = false;
    bool beginCalled_ = false;
};
