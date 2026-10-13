#include "data/UserDataManager.h"

#include <Windows.h>

#include <array>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

namespace
{
struct FileMapping final
{
    std::filesystem::path source;
    std::filesystem::path destination;
};

template<std::size_t Size>
UserDataOperationReport CopyExistingFiles(
    const std::array<FileMapping, Size>& files,
    bool commitAtomically,
    bool destinationExistsIsFailure) noexcept
{
    UserDataOperationReport report;
    for (const FileMapping& file : files)
    {
        std::error_code error;
        const bool sourceExists = std::filesystem::exists(file.source, error);
        if (error)
        {
            ++report.failedFileCount;
            continue;
        }
        if (!sourceExists)
        {
            ++report.skippedFileCount;
            continue;
        }

        const bool destinationExists =
            std::filesystem::exists(file.destination, error);
        if (error)
        {
            ++report.failedFileCount;
            continue;
        }
        if (destinationExists)
        {
            if (destinationExistsIsFailure)
            {
                ++report.failedFileCount;
            }
            else
            {
                ++report.skippedFileCount;
            }
            continue;
        }

        std::filesystem::create_directories(
            file.destination.parent_path(), error);
        if (error)
        {
            ++report.failedFileCount;
            continue;
        }
        std::filesystem::path copyDestination = file.destination;
        if (commitAtomically)
        {
            copyDestination += L".migration-v1.tmp";
            std::filesystem::remove(copyDestination, error);
            error.clear();
        }
        if (!std::filesystem::copy_file(
                file.source,
                copyDestination,
                std::filesystem::copy_options::none,
                error))
        {
            if (commitAtomically)
            {
                std::error_code cleanupError;
                std::filesystem::remove(copyDestination, cleanupError);
            }
            if (error == std::errc::file_exists && !commitAtomically)
            {
                if (destinationExistsIsFailure)
                {
                    ++report.failedFileCount;
                }
                else
                {
                    ++report.skippedFileCount;
                }
            }
            else
            {
                ++report.failedFileCount;
            }
            continue;
        }
        if (!commitAtomically)
        {
            ++report.completedFileCount;
            continue;
        }

        std::filesystem::rename(copyDestination, file.destination, error);
        if (!error)
        {
            ++report.completedFileCount;
            continue;
        }
        std::error_code destinationError;
        const bool destinationCreated =
            std::filesystem::exists(file.destination, destinationError);
        std::error_code cleanupError;
        std::filesystem::remove(copyDestination, cleanupError);
        if (!destinationError && destinationCreated)
        {
            ++report.skippedFileCount;
        }
        else
        {
            ++report.failedFileCount;
        }
    }
    return report;
}

bool WriteMigrationMarker(const std::filesystem::path& path) noexcept
{
    try
    {
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        if (error)
        {
            return false;
        }
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << "1\n";
        output.flush();
        return static_cast<bool>(output);
    }
    catch (...)
    {
        return false;
    }
}

template<std::size_t Size>
UserDataOperationReport RemoveFiles(
    const std::array<std::filesystem::path, Size>& paths) noexcept
{
    UserDataOperationReport report;
    for (const std::filesystem::path& path : paths)
    {
        std::error_code error;
        const bool exists = std::filesystem::exists(path, error);
        if (error)
        {
            ++report.failedFileCount;
            continue;
        }
        if (!exists)
        {
            ++report.skippedFileCount;
            continue;
        }
        if (std::filesystem::remove(path, error) && !error)
        {
            ++report.completedFileCount;
        }
        else
        {
            ++report.failedFileCount;
        }
    }
    return report;
}

std::filesystem::path AppendSuffix(
    std::filesystem::path path,
    std::wstring_view suffix)
{
    path += suffix;
    return path;
}

UserDataOperationReport RemoveRuntimeConfigTemporaryFiles(
    const std::filesystem::path& configDirectory) noexcept
{
    UserDataOperationReport report;
    std::error_code error;
    if (!std::filesystem::exists(configDirectory, error))
    {
        if (error)
        {
            ++report.failedFileCount;
        }
        return report;
    }

    std::filesystem::directory_iterator iterator(configDirectory, error);
    const std::filesystem::directory_iterator end;
    while (!error && iterator != end)
    {
        const std::filesystem::path path = iterator->path();
        const std::wstring fileName = path.filename().wstring();
        if (fileName.starts_with(L"runtime_tuning.")
            && fileName.ends_with(L".tmp"))
        {
            std::error_code removeError;
            if (std::filesystem::remove(path, removeError) && !removeError)
            {
                ++report.completedFileCount;
            }
            else
            {
                ++report.failedFileCount;
            }
        }
        iterator.increment(error);
    }
    if (error)
    {
        ++report.failedFileCount;
    }
    return report;
}

bool IsProjectTemporaryName(std::wstring_view name) noexcept
{
    std::wstring_view prefix;
    for (const auto candidate : {std::wstring_view(L"project_spaces.json."),
                                 std::wstring_view(L"local_plans.json."),
                                 std::wstring_view(L"memos.json."),
                                 std::wstring_view(L"practice_review.json."),
                                 std::wstring_view(L"character_appearance.json."),
                                 std::wstring_view(L"todos.json.")})
        if (name.starts_with(candidate)) { prefix = candidate; break; }
    if (prefix.empty() || !name.ends_with(L".tmp")
        || name.size() != prefix.size() + 38 + 4) return false;
    const auto guid = name.substr(prefix.size(), 38);
    if (guid.front() != L'{' || guid.back() != L'}') return false;
    for (std::size_t i = 1; i < 37; ++i)
    {
        if (i == 9 || i == 14 || i == 19 || i == 24)
        { if (guid[i] != L'-') return false; }
        else if (!((guid[i] >= L'0' && guid[i] <= L'9')
            || (guid[i] >= L'A' && guid[i] <= L'F')
            || (guid[i] >= L'a' && guid[i] <= L'f'))) return false;
    }
    return true;
}

UserDataOperationReport RemoveProjectTemporaryFiles(const AIFriendsAppDataLayout& layout) noexcept
{
    UserDataOperationReport report;
    try
    {
        if (layout.rootDirectory.empty() || layout.dataDirectory.lexically_normal()
            != (layout.rootDirectory / L"data").lexically_normal())
        { ++report.failedFileCount; return report; }
        std::error_code error;
        if (!std::filesystem::exists(layout.dataDirectory, error))
        { if (error) ++report.failedFileCount; return report; }
        const DWORD attributes = GetFileAttributesW(layout.dataDirectory.c_str());
        if (error || attributes == INVALID_FILE_ATTRIBUTES
            || !(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        { ++report.failedFileCount; return report; }
        std::filesystem::directory_iterator iterator(layout.dataDirectory, error), end;
        while (!error && iterator != end)
        {
            const auto path = iterator->path();
            if (IsProjectTemporaryName(path.filename().wstring()))
            {
                std::error_code removeError;
                // Only this module's exact temporary file names; never recurse.
                if (iterator->is_regular_file(removeError) && !removeError
                    && std::filesystem::remove(path, removeError) && !removeError)
                    ++report.completedFileCount;
                else ++report.failedFileCount;
            }
            iterator.increment(error);
        }
        if (error) ++report.failedFileCount;
    }
    catch (...) { ++report.failedFileCount; }
    return report;
}

bool IsExactRecoveryDirectory(
    const AIFriendsAppDataLayout& layout) noexcept
{
    try
    {
        if (layout.rootDirectory.empty() || layout.recoveryDirectory.empty())
        {
            return false;
        }
        const std::filesystem::path root =
            layout.rootDirectory.lexically_normal();
        const std::filesystem::path expected =
            (root / L"recovery").lexically_normal();
        return expected != root
            && layout.recoveryDirectory.lexically_normal() == expected;
    }
    catch (...)
    {
        return false;
    }
}

UserDataOperationReport RemoveRecoveryDirectory(
    const AIFriendsAppDataLayout& layout) noexcept
{
    UserDataOperationReport report;
    if (!IsExactRecoveryDirectory(layout))
    {
        ++report.failedFileCount;
        return report;
    }

    const DWORD attributes = GetFileAttributesW(
        layout.recoveryDirectory.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        {
            ++report.skippedFileCount;
        }
        else
        {
            ++report.failedFileCount;
        }
        return report;
    }

    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        const BOOL removed = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0
            ? RemoveDirectoryW(layout.recoveryDirectory.c_str())
            : DeleteFileW(layout.recoveryDirectory.c_str());
        if (removed)
        {
            ++report.completedFileCount;
        }
        else
        {
            ++report.failedFileCount;
        }
        return report;
    }

    std::error_code error;
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
    {
        static_cast<void>(std::filesystem::remove_all(
            layout.recoveryDirectory, error));
    }
    else
    {
        static_cast<void>(std::filesystem::remove(
            layout.recoveryDirectory, error));
    }
    if (error)
    {
        ++report.failedFileCount;
    }
    else
    {
        ++report.completedFileCount;
    }
    return report;
}
}

UserDataOperationReport UserDataManager::MigrateLegacyData(
    const AIFriendsLegacyDataLayout& legacyLayout,
    const AIFriendsAppDataLayout& destinationLayout) noexcept
{
    std::error_code markerError;
    if (std::filesystem::exists(
            destinationLayout.legacyMigrationMarkerPath, markerError)
        && !markerError)
    {
        UserDataOperationReport report;
        report.migrationAlreadyCompleted = true;
        return report;
    }

    const std::array files{
        FileMapping{legacyLayout.runtimeConfigPath,
                    destinationLayout.runtimeConfigPath},
        FileMapping{legacyLayout.characterConfigPath,
                    destinationLayout.compatibilityCharacterConfigPath},
        FileMapping{legacyLayout.conversationHistoryPath,
                    destinationLayout.conversationHistoryPath},
        FileMapping{legacyLayout.longTermMemoryPath,
                    destinationLayout.longTermMemoryPath},
        FileMapping{legacyLayout.remindersPath,
                    destinationLayout.remindersPath},
        FileMapping{legacyLayout.proactiveStatePath,
                    destinationLayout.proactiveStatePath}};
    UserDataOperationReport report = CopyExistingFiles(files, true, false);
    if (report.Succeeded()
        && !WriteMigrationMarker(destinationLayout.legacyMigrationMarkerPath))
    {
        ++report.failedFileCount;
    }
    return report;
}

UserDataOperationReport UserDataManager::ExportToDirectory(
    const AIFriendsAppDataLayout& sourceLayout,
    const std::filesystem::path& exportDirectory) noexcept
{
    std::error_code directoryError;
    std::filesystem::create_directories(exportDirectory, directoryError);
    if (directoryError)
    {
        UserDataOperationReport report;
        ++report.failedFileCount;
        return report;
    }
    const std::array files{
        FileMapping{sourceLayout.runtimeConfigPath,
                    exportDirectory / L"config" / L"runtime_tuning.json"},
        FileMapping{sourceLayout.conversationHistoryPath,
                    exportDirectory / L"data" / L"conversation_history.jsonl"},
        FileMapping{sourceLayout.longTermMemoryPath,
                    exportDirectory / L"data" / L"long_term_memory.jsonl"},
        FileMapping{sourceLayout.remindersPath,
                    exportDirectory / L"data" / L"reminders.jsonl"},
        FileMapping{sourceLayout.memosPath,
                    exportDirectory / L"data" / L"memos.json"},
        FileMapping{sourceLayout.todosPath,
                    exportDirectory / L"data" / L"todos.json"},
        FileMapping{sourceLayout.desktopCardsPath,
                    exportDirectory / L"data" / L"desktop_cards.json"},
        FileMapping{sourceLayout.dataDirectory / L"productivity_drafts.json",
                    exportDirectory / L"data" / L"productivity_drafts.json"},
        FileMapping{sourceLayout.dataDirectory / L"project_spaces.json",
                    exportDirectory / L"data" / L"project_spaces.json"},
        FileMapping{sourceLayout.dataDirectory / L"local_plans.json",
                    exportDirectory / L"data" / L"local_plans.json"},
        FileMapping{sourceLayout.dataDirectory / L"practice_review.json",
                    exportDirectory / L"data" / L"practice_review.json"},
        FileMapping{sourceLayout.dataDirectory / L"character_appearance.json",
                    exportDirectory / L"data" / L"character_appearance.json"},
        FileMapping{sourceLayout.proactiveStatePath,
                    exportDirectory / L"data" / L"proactive_state.json"},
        FileMapping{sourceLayout.onlineApiUsagePath,
                    exportDirectory / L"data" / L"online_api_usage.jsonl"}};
    return CopyExistingFiles(files, false, true);
}

UserDataOperationReport UserDataManager::Reset(
    const AIFriendsAppDataLayout& layout) noexcept
{
    const std::array paths{
        layout.runtimeConfigPath,
        layout.compatibilityCharacterConfigPath,
        layout.conversationHistoryPath,
        layout.longTermMemoryPath,
        layout.remindersPath,
        layout.proactiveStatePath,
        layout.onlineApiUsagePath,
        layout.memosPath,
        layout.memosTemporaryPath,
        layout.todosPath,
        layout.todosTemporaryPath,
        layout.desktopCardsPath,
        AppendSuffix(layout.desktopCardsPath, L".tmp"),
        layout.dataDirectory / L"productivity_drafts.json",
        layout.dataDirectory / L"productivity_drafts.json.tmp",
        layout.dataDirectory / L"project_spaces.json",
        layout.dataDirectory / L"project_spaces.json.tmp",
        layout.dataDirectory / L"local_plans.json",
        layout.dataDirectory / L"local_plans.json.tmp",
        layout.dataDirectory / L"practice_review.json",
        layout.dataDirectory / L"practice_review.json.tmp",
        layout.dataDirectory / L"character_appearance.json",
        layout.dataDirectory / L"character_appearance.json.tmp",
        AppendSuffix(layout.conversationHistoryPath, L".tmp"),
        AppendSuffix(layout.longTermMemoryPath, L".tmp"),
        AppendSuffix(layout.remindersPath, L".tmp"),
        AppendSuffix(layout.proactiveStatePath, L".tmp"),
        AppendSuffix(layout.runtimeConfigPath, L".migration-v1.tmp"),
        AppendSuffix(
            layout.compatibilityCharacterConfigPath, L".migration-v1.tmp"),
        AppendSuffix(layout.conversationHistoryPath, L".migration-v1.tmp"),
        AppendSuffix(layout.longTermMemoryPath, L".migration-v1.tmp"),
        AppendSuffix(layout.remindersPath, L".migration-v1.tmp"),
        AppendSuffix(layout.proactiveStatePath, L".migration-v1.tmp")};
    UserDataOperationReport report = RemoveFiles(paths);
    const auto projectTemporaryFiles = RemoveProjectTemporaryFiles(layout);
    report.completedFileCount += projectTemporaryFiles.completedFileCount;
    report.skippedFileCount += projectTemporaryFiles.skippedFileCount;
    report.failedFileCount += projectTemporaryFiles.failedFileCount;
    const UserDataOperationReport runtimeTemporaryFiles =
        RemoveRuntimeConfigTemporaryFiles(layout.configDirectory);
    report.completedFileCount += runtimeTemporaryFiles.completedFileCount;
    report.skippedFileCount += runtimeTemporaryFiles.skippedFileCount;
    report.failedFileCount += runtimeTemporaryFiles.failedFileCount;
    const UserDataOperationReport recoveryDirectory =
        RemoveRecoveryDirectory(layout);
    report.completedFileCount += recoveryDirectory.completedFileCount;
    report.skippedFileCount += recoveryDirectory.skippedFileCount;
    report.failedFileCount += recoveryDirectory.failedFileCount;
    return report;
}
