#include "recovery/StartupRecoveryManager.h"

#include "memory/MemoryJson.h"
#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <cwchar>
#include <exception>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>

namespace
{
constexpr wchar_t CorruptBackupPrefix[] = L"runtime_tuning.corrupt-";
constexpr wchar_t SafeSettingsBackupPrefix[] =
    L"runtime_tuning.before_safe-";
constexpr wchar_t JsonSuffix[] = L".json";

enum class SmallFileReadStatus
{
    Success,
    Missing,
    TooLarge,
    IoFailure,
};

struct SmallFileReadResult final
{
    SmallFileReadStatus status = SmallFileReadStatus::IoFailure;
    std::string content;
    bool sourceFileExists = false;
};

class ScopedHandle final
{
public:
    explicit ScopedHandle(HANDLE handle = INVALID_HANDLE_VALUE) noexcept
        : handle_(handle)
    {
    }

    ~ScopedHandle()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
        {
            static_cast<void>(CloseHandle(handle_));
        }
    }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    [[nodiscard]] HANDLE Get() const noexcept
    {
        return handle_;
    }

    [[nodiscard]] HANDLE Release() noexcept
    {
        const HANDLE handle = handle_;
        handle_ = INVALID_HANDLE_VALUE;
        return handle;
    }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

[[nodiscard]] bool IsMissingFileError(DWORD error) noexcept
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

void Log(std::wstring_view message) noexcept
{
    DesktopPresentationDebugLog::Write(message);
}

void LogFailure(std::wstring_view operation, DWORD error) noexcept
{
    try
    {
        Log(
            std::wstring(L"Startup recovery ") + std::wstring(operation)
            + L" failed; Win32 error=" + std::to_wstring(error) + L".");
    }
    catch (...)
    {
        OutputDebugStringW(L"Startup recovery operation failed.\n");
    }
}

[[nodiscard]] std::int64_t CurrentUnixMilliseconds() noexcept
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(
        system_clock::now().time_since_epoch()).count();
}

[[nodiscard]] const wchar_t* PhaseName(StartupPhase phase) noexcept
{
    switch (phase)
    {
    case StartupPhase::Starting:
        return L"Starting";
    case StartupPhase::Healthy:
        return L"Healthy";
    case StartupPhase::Clean:
        return L"Clean";
    }
    return L"Clean";
}

[[nodiscard]] bool TryParsePhase(
    const MemoryJson::Value* value,
    StartupPhase& phase) noexcept
{
    if (value == nullptr || value->type != MemoryJson::ValueType::String)
    {
        return false;
    }
    if (value->stringValue == "Starting")
    {
        phase = StartupPhase::Starting;
        return true;
    }
    if (value->stringValue == "Healthy")
    {
        phase = StartupPhase::Healthy;
        return true;
    }
    if (value->stringValue == "Clean")
    {
        phase = StartupPhase::Clean;
        return true;
    }
    return false;
}

[[nodiscard]] bool TryReadNonNegativeInteger(
    const MemoryJson::Value* value,
    std::int64_t maximum,
    std::int64_t& result) noexcept
{
    if (value == nullptr
        || value->type != MemoryJson::ValueType::Integer
        || value->integerValue < 0
        || value->integerValue > maximum)
    {
        return false;
    }
    result = value->integerValue;
    return true;
}

[[nodiscard]] SmallFileReadResult ReadSmallFile(
    const std::filesystem::path& path,
    std::size_t maximumSize) noexcept
{
    SmallFileReadResult result;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        result.status = IsMissingFileError(error)
            ? SmallFileReadStatus::Missing
            : SmallFileReadStatus::IoFailure;
        return result;
    }

    result.sourceFileExists = true;
    if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        != 0)
    {
        return result;
    }

    const ScopedHandle file(CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr));
    if (file.Get() == INVALID_HANDLE_VALUE)
    {
        return result;
    }

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.Get(), &size) || size.QuadPart < 0)
    {
        return result;
    }
    if (static_cast<unsigned long long>(size.QuadPart) > maximumSize)
    {
        result.status = SmallFileReadStatus::TooLarge;
        return result;
    }

    try
    {
        result.content.resize(static_cast<std::size_t>(size.QuadPart));
    }
    catch (...)
    {
        Log(L"Startup recovery state allocation failed; metadata was ignored.");
        return result;
    }

    std::size_t offset = 0;
    while (offset < result.content.size())
    {
        const std::size_t remaining = result.content.size() - offset;
        const DWORD requested = remaining > MAXDWORD
            ? MAXDWORD
            : static_cast<DWORD>(remaining);
        DWORD bytesRead = 0;
        if (!ReadFile(
                file.Get(),
                result.content.data() + offset,
                requested,
                &bytesRead,
                nullptr)
            || bytesRead == 0)
        {
            result.content.clear();
            return result;
        }
        offset += bytesRead;
    }

    result.status = SmallFileReadStatus::Success;
    return result;
}

[[nodiscard]] bool IsNormalDirectory(
    const std::filesystem::path& path) noexcept
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES
        && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0
        && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

[[nodiscard]] bool IsNormalFileOrMissing(
    const std::filesystem::path& path) noexcept
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        return IsMissingFileError(GetLastError());
    }
    return (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        == 0;
}

void RemoveStaleStartupState(
    const std::filesystem::path& path) noexcept
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        return;
    }
    if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        != 0)
    {
        return;
    }
    if (!DeleteFileW(path.c_str()))
    {
        LogFailure(L"stale state cleanup", GetLastError());
    }
}

[[nodiscard]] bool CanWritePrimaryConfig(
    const AIFriendsAppDataLayout& layout) noexcept
{
    if (!IsNormalDirectory(layout.rootDirectory))
    {
        return false;
    }

    const DWORD configAttributes =
        GetFileAttributesW(layout.configDirectory.c_str());
    if (configAttributes != INVALID_FILE_ATTRIBUTES)
    {
        if ((configAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0
            || (configAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
        {
            return false;
        }
    }
    else if (!IsMissingFileError(GetLastError()))
    {
        return false;
    }

    return IsNormalFileOrMissing(layout.runtimeConfigPath);
}

[[nodiscard]] bool IsExactNormalizedPath(
    const std::filesystem::path& actual,
    const std::filesystem::path& expected) noexcept
{
    try
    {
        return !actual.empty()
            && actual == actual.lexically_normal()
            && actual == expected.lexically_normal();
    }
    catch (...)
    {
        Log(L"Startup recovery path comparison failed; path was rejected.");
        return false;
    }
}

[[nodiscard]] bool ValidateLayout(
    const AIFriendsAppDataLayout& layout) noexcept
{
    try
    {
        if (layout.rootDirectory.empty()
            || !layout.rootDirectory.is_absolute()
            || layout.rootDirectory != layout.rootDirectory.lexically_normal())
        {
            return false;
        }

        const std::filesystem::path expectedConfig =
            layout.rootDirectory / L"config";
        const std::filesystem::path expectedRecovery =
            layout.rootDirectory / L"recovery";
        return IsExactNormalizedPath(layout.configDirectory, expectedConfig)
            && IsExactNormalizedPath(layout.recoveryDirectory, expectedRecovery)
            && IsExactNormalizedPath(
                layout.runtimeConfigPath,
                expectedConfig / L"runtime_tuning.json")
            && IsExactNormalizedPath(
                layout.startupStatePath,
                expectedRecovery / L"startup_state.json")
            && IsExactNormalizedPath(
                layout.runtimeTuningLastGoodPath,
                expectedRecovery / L"runtime_tuning.last_good.json");
    }
    catch (...)
    {
        Log(L"Startup recovery layout validation failed; recovery was disabled.");
        return false;
    }
}

[[nodiscard]] std::string SerializeState(const StartupState& state)
{
    std::string json;
    json.reserve(256);
    json += "{\n  \"formatVersion\": ";
    json += std::to_string(state.formatVersion);
    json += ",\n  \"phase\": \"";
    switch (state.phase)
    {
    case StartupPhase::Starting:
        json += "Starting";
        break;
    case StartupPhase::Healthy:
        json += "Healthy";
        break;
    case StartupPhase::Clean:
        json += "Clean";
        break;
    }
    json += "\",\n  \"consecutiveStartupFailures\": ";
    json += std::to_string(state.consecutiveStartupFailures);
    json += ",\n  \"sequence\": ";
    json += std::to_string(state.sequence);
    json += ",\n  \"processId\": ";
    json += std::to_string(state.processId);
    json += ",\n  \"updatedUnixMilliseconds\": ";
    json += std::to_string(state.updatedUnixMilliseconds);
    json += "\n}\n";
    return json;
}

[[nodiscard]] bool WriteAll(
    HANDLE file,
    std::string_view content,
    DWORD& error) noexcept
{
    std::size_t offset = 0;
    while (offset < content.size())
    {
        const std::size_t remaining = content.size() - offset;
        const DWORD requested = remaining > MAXDWORD
            ? MAXDWORD
            : static_cast<DWORD>(remaining);
        DWORD written = 0;
        if (!WriteFile(
                file,
                content.data() + offset,
                requested,
                &written,
                nullptr)
            || written == 0)
        {
            error = GetLastError();
            if (error == ERROR_SUCCESS)
            {
                error = ERROR_WRITE_FAULT;
            }
            return false;
        }
        offset += written;
    }
    return true;
}

[[nodiscard]] bool WriteAtomically(
    const std::filesystem::path& target,
    std::string_view content) noexcept
{
    if (content.size() > StartupRecoveryManager::MaximumStateSizeBytes
        || !target.has_parent_path()
        || !IsNormalDirectory(target.parent_path())
        || !IsNormalFileOrMissing(target))
    {
        return false;
    }

    std::filesystem::path temporaryPath;
    HANDLE temporaryHandle = INVALID_HANDLE_VALUE;
    DWORD error = ERROR_SUCCESS;
    try
    {
        for (unsigned int attempt = 0; attempt < 128; ++attempt)
        {
            temporaryPath = target.parent_path()
                / (L".startup_state." + std::to_wstring(GetCurrentProcessId())
                   + L"." + std::to_wstring(GetTickCount64()) + L"."
                   + std::to_wstring(attempt) + L".tmp");
            temporaryHandle = CreateFileW(
                temporaryPath.c_str(),
                GENERIC_WRITE,
                0,
                nullptr,
                CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH,
                nullptr);
            if (temporaryHandle != INVALID_HANDLE_VALUE)
            {
                break;
            }
            error = GetLastError();
            if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
            {
                LogFailure(L"temporary state creation", error);
                return false;
            }
        }
    }
    catch (...)
    {
        Log(L"Startup recovery temporary path creation failed.");
        return false;
    }

    if (temporaryHandle == INVALID_HANDLE_VALUE)
    {
        LogFailure(L"temporary state creation", ERROR_FILE_EXISTS);
        return false;
    }

    ScopedHandle temporaryFile(temporaryHandle);
    if (!WriteAll(temporaryFile.Get(), content, error)
        || !FlushFileBuffers(temporaryFile.Get()))
    {
        if (error == ERROR_SUCCESS)
        {
            error = GetLastError();
        }
        const HANDLE handle = temporaryFile.Release();
        static_cast<void>(CloseHandle(handle));
        static_cast<void>(DeleteFileW(temporaryPath.c_str()));
        LogFailure(L"state write", error);
        return false;
    }

    const HANDLE handle = temporaryFile.Release();
    if (!CloseHandle(handle))
    {
        error = GetLastError();
        static_cast<void>(DeleteFileW(temporaryPath.c_str()));
        LogFailure(L"state close", error);
        return false;
    }
    if (!MoveFileExW(
            temporaryPath.c_str(),
            target.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        error = GetLastError();
        static_cast<void>(DeleteFileW(temporaryPath.c_str()));
        LogFailure(L"atomic state replace", error);
        return false;
    }
    return true;
}

[[nodiscard]] bool HasPrefixAndSuffix(
    std::wstring_view value,
    std::wstring_view prefix,
    std::wstring_view suffix) noexcept
{
    return value.size() > prefix.size() + suffix.size()
        && value.starts_with(prefix)
        && value.ends_with(suffix);
}

[[nodiscard]] std::wstring BuildBackupFileName(
    const wchar_t* purpose,
    unsigned int attempt)
{
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t timestamp[32]{};
    swprintf_s(
        timestamp,
        _countof(timestamp),
        L"%04u%02u%02u-%02u%02u%02u",
        time.wYear,
        time.wMonth,
        time.wDay,
        time.wHour,
        time.wMinute,
        time.wSecond);
    return std::wstring(L"runtime_tuning.") + purpose + L"-" + timestamp
        + L"-" + std::to_wstring(GetCurrentProcessId()) + L"-"
        + std::to_wstring(GetTickCount64()) + L"-"
        + std::to_wstring(attempt) + JsonSuffix;
}
}

StartupRecoveryManager::StartupRecoveryManager(
    const AIFriendsAppDataLayout& layout) noexcept
{
    try
    {
        layout_ = layout;
        pathsControlled_ = ValidateLayout(layout_);
    }
    catch (...)
    {
        pathsControlled_ = false;
        Log(L"Startup recovery initialization failed; recovery was disabled.");
    }
}

StartupBeginResult StartupRecoveryManager::BeginStartup() noexcept
{
    if (beginCalled_)
    {
        return beginResult_;
    }

    beginCalled_ = true;
    trackingEnabled_ = pathsControlled_;
    beginResult_.recoveryPathsControlled = pathsControlled_;
    if (!pathsControlled_)
    {
        Log(L"Startup recovery paths were rejected; lifecycle tracking is disabled.");
        return beginResult_;
    }

    const StartupStateLoadResult loaded = LoadStartupState(
        layout_.startupStatePath);
    beginResult_.previousStateStatus = loaded.status;
    beginResult_.previousPhase = loaded.status == StartupStateLoadStatus::Loaded
        ? loaded.state.phase
        : StartupPhase::Clean;
    beginResult_.previousRuntimeExitWasUnclean =
        beginResult_.previousPhase == StartupPhase::Healthy;

    std::uint32_t failureCount = 0;
    if (beginResult_.previousPhase == StartupPhase::Starting)
    {
        failureCount = loaded.state.consecutiveStartupFailures;
        if (failureCount < std::numeric_limits<std::uint32_t>::max())
        {
            ++failureCount;
        }
    }
    beginResult_.consecutiveStartupFailures = failureCount;
    beginResult_.recoveryRequired =
        failureCount >= CrashLoopFailureThreshold;

    currentState_.formatVersion = CurrentStateFormatVersion;
    currentState_.phase = StartupPhase::Starting;
    currentState_.consecutiveStartupFailures = failureCount;
    currentState_.sequence = loaded.status == StartupStateLoadStatus::Loaded
        && loaded.state.sequence < std::numeric_limits<std::int64_t>::max()
        ? loaded.state.sequence + 1
        : 1;
    currentState_.processId = GetCurrentProcessId();
    currentState_.updatedUnixMilliseconds = CurrentUnixMilliseconds();
    beginResult_.statePersisted = PersistCurrentState();
    if (!beginResult_.statePersisted)
    {
        beginResult_.recoveryRequired = false;
        trackingEnabled_ = false;
        if (EnsureRecoveryDirectory())
        {
            RemoveStaleStartupState(layout_.startupStatePath);
        }
        Log(L"Startup recovery metadata could not be updated; crash-loop decisions were disabled for this session.");
    }

    try
    {
        Log(
            std::wstring(L"Startup previous phase=")
            + PhaseName(beginResult_.previousPhase) + L".");
        Log(
            std::wstring(L"Startup failure count=")
            + std::to_wstring(failureCount) + L".");
        if (beginResult_.recoveryRequired)
        {
            Log(L"Recovery mode is required after repeated startup failures.");
        }
    }
    catch (...)
    {
        OutputDebugStringW(L"Startup recovery state was updated.\n");
    }
    return beginResult_;
}

bool StartupRecoveryManager::MarkHealthy() noexcept
{
    if (!trackingEnabled_ || !beginCalled_)
    {
        return false;
    }
    currentState_.phase = StartupPhase::Healthy;
    currentState_.consecutiveStartupFailures = 0;
    currentState_.updatedUnixMilliseconds = CurrentUnixMilliseconds();
    const bool persisted = PersistCurrentState();
    if (!persisted)
    {
        trackingEnabled_ = false;
        if (EnsureRecoveryDirectory())
        {
            RemoveStaleStartupState(layout_.startupStatePath);
        }
        Log(L"Healthy state could not be persisted; stale startup metadata was discarded when possible.");
    }
    Log(L"Application startup reached Healthy.");
    return persisted;
}

bool StartupRecoveryManager::MarkClean() noexcept
{
    if (!trackingEnabled_
        || !beginCalled_
        || currentState_.phase != StartupPhase::Healthy)
    {
        return false;
    }
    currentState_.phase = StartupPhase::Clean;
    currentState_.consecutiveStartupFailures = 0;
    currentState_.updatedUnixMilliseconds = CurrentUnixMilliseconds();
    const bool persisted = PersistCurrentState();
    if (!persisted)
    {
        trackingEnabled_ = false;
        if (EnsureRecoveryDirectory())
        {
            RemoveStaleStartupState(layout_.startupStatePath);
        }
        Log(L"Clean state could not be persisted; stale lifecycle metadata was discarded when possible.");
    }
    Log(L"Application exited Clean.");
    return persisted;
}

void StartupRecoveryManager::DisableTracking() noexcept
{
    trackingEnabled_ = false;
}

RuntimeConfigRecoveryResult StartupRecoveryManager::ResolveRuntimeConfig(
    const RuntimeTuningLoadResult& primaryLoad,
    bool userRequestedSafeSettings) noexcept
{
    RuntimeConfigRecoveryResult result;
    try
    {
        result.config = primaryLoad.config;
        result.originalStatus = primaryLoad.status;
        result.sourceFileExisted = primaryLoad.sourceFileExists;

        const auto useInMemorySafeFallback = [&result]()
        {
            result.config = MakeSafeRecoveryConfig();
            result.action = RuntimeConfigRecoveryAction::InMemorySafeFallback;
            result.primaryConfigTrusted = false;
            result.persistentConfigWritesAllowed = false;
            result.autoStartupReconciliationAllowed = false;
            result.eligibleForLastKnownGood = false;
        };

        if (!pathsControlled_)
        {
            useInMemorySafeFallback();
            return result;
        }

        if (primaryLoad.status
                == RuntimeTuningLoadStatus::UnsupportedFutureSchema
            || primaryLoad.status == RuntimeTuningLoadStatus::IoFailure)
        {
            useInMemorySafeFallback();
            Log(primaryLoad.status
                    == RuntimeTuningLoadStatus::UnsupportedFutureSchema
                ? L"Future runtime config schema preserved; in-memory safe settings are used."
                : L"Runtime config I/O failure; in-memory safe settings are used.");
            return result;
        }

        if (!CanWritePrimaryConfig(layout_))
        {
            useInMemorySafeFallback();
            Log(L"Runtime config path is not a controlled regular path; in-memory safe settings are used.");
            return result;
        }

        if (primaryLoad.status == RuntimeTuningLoadStatus::Corrupt)
        {
            Log(L"Runtime config corruption detected.");
            std::filesystem::path backupPath;
            if (!CopyPrimaryToUniqueBackup(L"corrupt", backupPath))
            {
                useInMemorySafeFallback();
                Log(L"Corrupt runtime config backup failed; the original was not replaced.");
                return result;
            }
            result.corruptBackupCreated = true;

            const RuntimeTuningLoadResult backedUpOriginal =
                RuntimeTuningStore::LoadWithStatus(
                    backupPath,
                    {},
                    MakeSafeRecoveryConfig());
            if (!backedUpOriginal.sourceFileExists
                || backedUpOriginal.status != RuntimeTuningLoadStatus::Corrupt)
            {
                useInMemorySafeFallback();
                Log(L"Runtime config changed while it was being protected; the primary file was not replaced.");
                return result;
            }

            AIFriendsRuntimeConfig candidate;
            bool usingLastKnownGood = false;
            if (!userRequestedSafeSettings
                && TryLoadLastKnownGood(candidate))
            {
                usingLastKnownGood = true;
                candidate.onboardingCompleted = true;
                candidate.Validate();
            }
            else
            {
                candidate = MakeSafeRecoveryConfig();
            }

            result.config = candidate;
            result.usedLastKnownGood = usingLastKnownGood;
            if (!EnsureRecoveryDirectory()
                || !CanWritePrimaryConfig(layout_)
                || !RuntimeTuningStore::Save(
                    layout_.runtimeConfigPath,
                    candidate))
            {
                result.action = RuntimeConfigRecoveryAction::InMemorySafeFallback;
                result.primaryConfigTrusted = false;
                result.persistentConfigWritesAllowed = false;
                result.autoStartupReconciliationAllowed = false;
                Log(L"Recovered runtime config could not be persisted; in-memory settings are used.");
                return result;
            }

            result.primaryConfigPersisted = true;
            result.primaryConfigTrusted = true;
            result.persistentConfigWritesAllowed = true;
            result.autoStartupReconciliationAllowed = true;
            result.action = usingLastKnownGood
                ? RuntimeConfigRecoveryAction::RestoredLastKnownGood
                : (userRequestedSafeSettings
                    ? RuntimeConfigRecoveryAction::PersistedUserSafeSettings
                    : RuntimeConfigRecoveryAction::PersistedSafeFallback);
            Log(usingLastKnownGood
                ? L"Last-known-good runtime config restored."
                : L"Safe runtime config restored after corruption.");
            return result;
        }

        const bool parsedPrimary = primaryLoad.sourceFileExists
            && (primaryLoad.status == RuntimeTuningLoadStatus::Loaded
                || primaryLoad.status == RuntimeTuningLoadStatus::Migrated);
        if (userRequestedSafeSettings)
        {
            if (primaryLoad.sourceFileExists)
            {
                std::filesystem::path backupPath;
                if (!CopyPrimaryToUniqueBackup(L"before_safe", backupPath))
                {
                    useInMemorySafeFallback();
                    Log(L"Runtime settings backup failed; safe settings remain in memory only.");
                    return result;
                }
                result.originalSettingsBackupCreated = true;
            }

            result.config = MakeSafeRecoveryConfig();
            if (!EnsureRecoveryDirectory()
                || !CanWritePrimaryConfig(layout_)
                || !RuntimeTuningStore::Save(
                    layout_.runtimeConfigPath,
                    result.config))
            {
                result.action = RuntimeConfigRecoveryAction::InMemorySafeFallback;
                result.persistentConfigWritesAllowed = false;
                result.autoStartupReconciliationAllowed = false;
                return result;
            }
            result.action =
                RuntimeConfigRecoveryAction::PersistedUserSafeSettings;
            result.primaryConfigPersisted = true;
            result.primaryConfigTrusted = true;
            result.autoStartupReconciliationAllowed = true;
            result.eligibleForLastKnownGood = false;
            return result;
        }

        result.action = primaryLoad.status == RuntimeTuningLoadStatus::Missing
            ? RuntimeConfigRecoveryAction::UseFreshDefaults
            : RuntimeConfigRecoveryAction::UsePrimary;
        result.primaryConfigTrusted = parsedPrimary;
        result.autoStartupReconciliationAllowed = parsedPrimary;
        result.eligibleForLastKnownGood = parsedPrimary;
        return result;
    }
    catch (...)
    {
        result.config = MakeSafeRecoveryConfig();
        result.action = RuntimeConfigRecoveryAction::InMemorySafeFallback;
        result.primaryConfigTrusted = false;
        result.persistentConfigWritesAllowed = false;
        result.autoStartupReconciliationAllowed = false;
        result.eligibleForLastKnownGood = false;
        Log(L"Unexpected runtime recovery failure; in-memory safe settings are used.");
        return result;
    }
}

bool StartupRecoveryManager::UpdateLastKnownGood(
    const RuntimeConfigRecoveryResult& recoveryResult) noexcept
{
    try
    {
        if (!pathsControlled_
            || currentState_.phase != StartupPhase::Healthy
            || !recoveryResult.eligibleForLastKnownGood
            || !recoveryResult.primaryConfigTrusted
            || recoveryResult.originalStatus
                == RuntimeTuningLoadStatus::UnsupportedFutureSchema
            || recoveryResult.originalStatus == RuntimeTuningLoadStatus::Corrupt
            || recoveryResult.originalStatus == RuntimeTuningLoadStatus::IoFailure)
        {
            return false;
        }
        if (!EnsureRecoveryDirectory()
            || !IsNormalFileOrMissing(layout_.runtimeTuningLastGoodPath))
        {
            return false;
        }

        const RuntimeTuningLoadResult existing =
            RuntimeTuningStore::LoadWithStatus(
                layout_.runtimeTuningLastGoodPath,
                {},
                MakeSafeRecoveryConfig());
        if (existing.status
                == RuntimeTuningLoadStatus::UnsupportedFutureSchema
            || existing.status == RuntimeTuningLoadStatus::IoFailure)
        {
            Log(L"Last-known-good update skipped because its existing file is not safely replaceable.");
            return false;
        }

        if (!RuntimeTuningStore::Save(
                layout_.runtimeTuningLastGoodPath,
                recoveryResult.config))
        {
            Log(L"Last-known-good runtime config update failed.");
            return false;
        }
        Log(L"Last-known-good runtime config updated.");
        return true;
    }
    catch (...)
    {
        Log(L"Last-known-good update failed unexpectedly; startup will continue.");
        return false;
    }
}

bool StartupRecoveryManager::IsManagedRecoveryPath(
    const std::filesystem::path& path) const noexcept
{
    if (!pathsControlled_)
    {
        return false;
    }
    try
    {
        const std::filesystem::path normalized = path.lexically_normal();
        if (normalized != path
            || normalized.parent_path() != layout_.recoveryDirectory)
        {
            return false;
        }
        if (normalized == layout_.startupStatePath
            || normalized == layout_.runtimeTuningLastGoodPath)
        {
            return true;
        }
        const std::wstring name = normalized.filename().wstring();
        return HasPrefixAndSuffix(name, CorruptBackupPrefix, JsonSuffix)
            || HasPrefixAndSuffix(
                name,
                SafeSettingsBackupPrefix,
                JsonSuffix);
    }
    catch (...)
    {
        Log(L"Recovery metadata path inspection failed; path was rejected.");
        return false;
    }
}

bool StartupRecoveryManager::AreRecoveryPathsControlled() const noexcept
{
    return pathsControlled_;
}

AIFriendsRuntimeConfig
StartupRecoveryManager::MakeSafeRecoveryConfig() noexcept
{
    AIFriendsRuntimeConfig config = AIFriendsRuntimeConfig::BuiltInDefaults();
    config.schemaVersion = AIFriendsRuntimeConfig::CurrentSchemaVersion;
    config.onboardingCompleted = true;
    config.display.mode = DisplayMode::Floating;
    config.display.floatingAlwaysOnTop = false;
    config.startup.enabled = false;
    config.character = CharacterTuningConfig::Defaults();
    config.desktop.targetMonitorDevice.clear();
    config.voice.enabled = false;
    config.proactive.enabled = false;
    config.proactive.returnGreetingEnabled = false;
    config.proactive.voiceEnabled = false;
    config.reminder.voiceEnabled = false;
    config.Validate();
    return config;
}

StartupStateLoadResult StartupRecoveryManager::LoadStartupState(
    const std::filesystem::path& path) noexcept
{
    StartupStateLoadResult result;
    const SmallFileReadResult read = ReadSmallFile(
        path,
        MaximumStateSizeBytes);
    result.sourceFileExists = read.sourceFileExists;
    if (read.status == SmallFileReadStatus::Missing)
    {
        result.status = StartupStateLoadStatus::Missing;
        return result;
    }
    if (read.status == SmallFileReadStatus::IoFailure)
    {
        result.status = StartupStateLoadStatus::IoFailure;
        return result;
    }
    if (read.status == SmallFileReadStatus::TooLarge)
    {
        result.status = StartupStateLoadStatus::Corrupt;
        return result;
    }

    try
    {
        const MemoryJson::Value root = MemoryJson::Parse(read.content);
        if (!root.HasExactlyMembers({
                "formatVersion",
                "phase",
                "consecutiveStartupFailures",
                "sequence",
                "processId",
                "updatedUnixMilliseconds"}))
        {
            result.status = StartupStateLoadStatus::Corrupt;
            return result;
        }

        std::int64_t formatVersion = 0;
        std::int64_t failureCount = 0;
        std::int64_t sequence = 0;
        std::int64_t processId = 0;
        std::int64_t updated = 0;
        StartupPhase phase = StartupPhase::Clean;
        if (!TryReadNonNegativeInteger(
                root.FindMember("formatVersion"),
                std::numeric_limits<int>::max(),
                formatVersion)
            || formatVersion != CurrentStateFormatVersion
            || !TryParsePhase(root.FindMember("phase"), phase)
            || !TryReadNonNegativeInteger(
                root.FindMember("consecutiveStartupFailures"),
                std::numeric_limits<std::uint32_t>::max(),
                failureCount)
            || !TryReadNonNegativeInteger(
                root.FindMember("sequence"),
                std::numeric_limits<std::int64_t>::max(),
                sequence)
            || !TryReadNonNegativeInteger(
                root.FindMember("processId"),
                std::numeric_limits<std::uint32_t>::max(),
                processId)
            || !TryReadNonNegativeInteger(
                root.FindMember("updatedUnixMilliseconds"),
                std::numeric_limits<std::int64_t>::max(),
                updated))
        {
            result.status = StartupStateLoadStatus::Corrupt;
            return result;
        }

        result.state.formatVersion = static_cast<int>(formatVersion);
        result.state.phase = phase;
        result.state.consecutiveStartupFailures =
            static_cast<std::uint32_t>(failureCount);
        result.state.sequence = sequence;
        result.state.processId = static_cast<std::uint32_t>(processId);
        result.state.updatedUnixMilliseconds = updated;
        result.status = StartupStateLoadStatus::Loaded;
        return result;
    }
    catch (const std::exception&)
    {
        result.status = StartupStateLoadStatus::Corrupt;
        Log(L"Startup recovery state is corrupt; metadata was reset.");
        return result;
    }
    catch (...)
    {
        result.status = StartupStateLoadStatus::IoFailure;
        Log(L"Startup recovery state could not be interpreted; metadata was ignored.");
        return result;
    }
}

bool StartupRecoveryManager::PersistCurrentState() noexcept
{
    if (!trackingEnabled_ || !EnsureRecoveryDirectory())
    {
        return false;
    }
    try
    {
        const std::string json = SerializeState(currentState_);
        return WriteAtomically(layout_.startupStatePath, json);
    }
    catch (...)
    {
        Log(L"Startup recovery state serialization failed; startup will continue.");
        return false;
    }
}

bool StartupRecoveryManager::EnsureRecoveryDirectory() const noexcept
{
    if (!pathsControlled_)
    {
        return false;
    }
    try
    {
        const DWORD rootAttributes =
            GetFileAttributesW(layout_.rootDirectory.c_str());
        if (rootAttributes != INVALID_FILE_ATTRIBUTES
            && ((rootAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0
                || (rootAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0))
        {
            return false;
        }

        std::error_code error;
        std::filesystem::create_directories(layout_.recoveryDirectory, error);
        return !error
            && IsNormalDirectory(layout_.rootDirectory)
            && IsNormalDirectory(layout_.recoveryDirectory);
    }
    catch (...)
    {
        Log(L"Startup recovery directory preparation failed; startup will continue.");
        return false;
    }
}

bool StartupRecoveryManager::CopyPrimaryToUniqueBackup(
    const wchar_t* purpose,
    std::filesystem::path& backupPath) const noexcept
{
    backupPath.clear();
    if (!EnsureRecoveryDirectory() || !CanWritePrimaryConfig(layout_))
    {
        return false;
    }
    const DWORD sourceAttributes =
        GetFileAttributesW(layout_.runtimeConfigPath.c_str());
    if (sourceAttributes == INVALID_FILE_ATTRIBUTES
        || (sourceAttributes
            & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
    {
        return false;
    }

    try
    {
        for (unsigned int attempt = 0; attempt < 128; ++attempt)
        {
            const std::filesystem::path candidate =
                layout_.recoveryDirectory
                / BuildBackupFileName(purpose, attempt);
            if (!IsManagedRecoveryPath(candidate))
            {
                return false;
            }
            if (CopyFileW(
                    layout_.runtimeConfigPath.c_str(),
                    candidate.c_str(),
                    TRUE))
            {
                backupPath = candidate;
                return true;
            }
            const DWORD error = GetLastError();
            if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
            {
                LogFailure(L"runtime config backup", error);
                return false;
            }
        }
    }
    catch (...)
    {
        Log(L"Runtime config backup path creation failed; the original was preserved.");
        return false;
    }
    return false;
}

bool StartupRecoveryManager::TryLoadLastKnownGood(
    AIFriendsRuntimeConfig& config) const noexcept
{
    try
    {
        if (!IsNormalFileOrMissing(layout_.runtimeTuningLastGoodPath))
        {
            return false;
        }
        const RuntimeTuningLoadResult lastKnownGood =
            RuntimeTuningStore::LoadWithStatus(
                layout_.runtimeTuningLastGoodPath,
                {},
                MakeSafeRecoveryConfig());
        if (!lastKnownGood.sourceFileExists
            || (lastKnownGood.status != RuntimeTuningLoadStatus::Loaded
                && lastKnownGood.status != RuntimeTuningLoadStatus::Migrated))
        {
            return false;
        }
        config = lastKnownGood.config;
        return true;
    }
    catch (...)
    {
        Log(L"Last-known-good runtime config could not be loaded safely.");
        return false;
    }
}
