#include "InstallerFileOperations.h"

#include "installer/InstallerSafetyPolicy.h"
#include "installer/InstallerProductModel.h"

#include <Windows.h>

#include <array>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <vector>

namespace aifriends::installer
{
namespace
{
[[noreturn]] void ThrowLastError(const char* operation)
{
    throw std::system_error(
        static_cast<int>(GetLastError()), std::system_category(), operation);
}

bool IsMissingError(DWORD error) noexcept
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

void MakeDeletable(const std::filesystem::path& path, DWORD attributes)
{
    const DWORD writableAttributes =
        attributes & ~(FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN
            | FILE_ATTRIBUTE_SYSTEM);
    if (writableAttributes != attributes
        && SetFileAttributesW(path.c_str(), writableAttributes) == FALSE)
    {
        ThrowLastError("Could not make an installed item deletable");
    }
}

void RemoveSingleItem(
    const std::filesystem::path& path,
    DWORD attributes)
{
    MakeDeletable(path, attributes);
    const bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const BOOL removed = directory
        ? RemoveDirectoryW(path.c_str())
        : DeleteFileW(path.c_str());
    if (removed == FALSE)
    {
        const DWORD error = GetLastError();
        if (!IsMissingError(error))
        {
            throw std::system_error(
                static_cast<int>(error),
                std::system_category(),
                "Could not remove an installed item");
        }
    }
}

void RemoveDirectoryTreeImpl(const std::filesystem::path& root)
{
    const DWORD rootAttributes = GetFileAttributesW(root.c_str());
    if (rootAttributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        if (IsMissingError(error))
        {
            return;
        }
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "Could not inspect an installed directory");
    }

    if ((rootAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0
        || (rootAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        RemoveSingleItem(root, rootAttributes);
        return;
    }

    WIN32_FIND_DATAW data{};
    const std::filesystem::path pattern = root / L"*";
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND)
        {
            throw std::system_error(
                static_cast<int>(error),
                std::system_category(),
                "Could not enumerate an installed directory");
        }
    }
    else
    {
        try
        {
            for (;;)
            {
                const std::wstring_view name(data.cFileName);
                if (name != L"." && name != L"..")
                {
                    const std::filesystem::path child = root / data.cFileName;
                    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0
                        && (data.dwFileAttributes
                            & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
                    {
                        RemoveDirectoryTreeImpl(child);
                    }
                    else
                    {
                        RemoveSingleItem(child, data.dwFileAttributes);
                    }
                }

                if (FindNextFileW(find, &data) == FALSE)
                {
                    const DWORD error = GetLastError();
                    if (error != ERROR_NO_MORE_FILES)
                    {
                        throw std::system_error(
                            static_cast<int>(error),
                            std::system_category(),
                            "Could not continue enumerating an installed directory");
                    }
                    break;
                }
            }
        }
        catch (...)
        {
            FindClose(find);
            throw;
        }
        FindClose(find);
    }

    const DWORD refreshedAttributes = GetFileAttributesW(root.c_str());
    if (refreshedAttributes != INVALID_FILE_ATTRIBUTES)
    {
        RemoveSingleItem(root, refreshedAttributes);
    }
}

void RequireRegularFile(const std::filesystem::path& path)
{
    std::error_code error;
    const std::filesystem::file_status status =
        std::filesystem::symlink_status(path, error);
    if (error || !std::filesystem::is_regular_file(status))
    {
        throw std::runtime_error(
            "The installer payload is missing a required product file.");
    }
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    if (error || size == 0)
    {
        throw std::runtime_error(
            "A required product file in the installer payload is empty.");
    }
}

void RequireDirectory(const std::filesystem::path& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES
        || (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0
        || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        throw std::runtime_error(
            "The installer payload is missing a safe required product directory.");
    }
    std::error_code error;
    const std::filesystem::file_status status =
        std::filesystem::symlink_status(path, error);
    if (error || !std::filesystem::is_directory(status))
    {
        throw std::runtime_error(
            "The installer payload is missing a required product directory.");
    }
}

void ValidateInstallerWorkingDirectory(
    const std::filesystem::path& root,
    const ProductPaths& paths,
    InstallerOwnedDirectoryKind expectedKind)
{
    const InstallerOwnedDirectoryKind kind =
        ValidateInstallerOwnedDirectory(root, paths.localAppData);
    if (kind != expectedKind
        || kind == InstallerOwnedDirectoryKind::InstallRoot)
    {
        throw std::invalid_argument(
            "Installer cleanup rejected an unexpected working directory.");
    }
}
}

void MoveDirectory(
    const std::filesystem::path& source,
    const std::filesystem::path& destination)
{
    if (MoveFileExW(
            source.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH)
        == FALSE)
    {
        ThrowLastError("Could not publish an installed directory");
    }
}

void RemoveVerifiedInstallRoot(
    const std::filesystem::path& root,
    const std::filesystem::path& localAppData)
{
    ValidateInstallRoot(root, localAppData);
    RemoveDirectoryTreeImpl(root);
}

void RemoveVerifiedInstallRootNoThrow(
    const std::filesystem::path& root,
    const std::filesystem::path& localAppData) noexcept
{
    try
    {
        RemoveVerifiedInstallRoot(root, localAppData);
    }
    catch (...)
    {
    }
}

void RemoveInstallerWorkingDirectory(
    const std::filesystem::path& root,
    const ProductPaths& paths,
    InstallerOwnedDirectoryKind expectedKind)
{
    ValidateInstallerWorkingDirectory(root, paths, expectedKind);
    RemoveDirectoryTreeImpl(root);
}

void RemoveInstallerWorkingDirectoryNoThrow(
    const std::filesystem::path& root,
    const ProductPaths& paths,
    InstallerOwnedDirectoryKind expectedKind) noexcept
{
    try
    {
        RemoveInstallerWorkingDirectory(root, paths, expectedKind);
    }
    catch (...)
    {
    }
}

void ValidateInstalledPayload(const std::filesystem::path& root)
{
    RequireRegularFile(root / CharacterHostExecutableName);
    RequireRegularFile(root / UninstallerExecutableName);
    RequireDirectory(root / L"assets");
    RequireDirectory(root / L"workers" / L"tts");
    RequireRegularFile(root / L"workers" / L"tts" / L"worker_main.py");
}

std::uint64_t CalculateDirectorySize(const std::filesystem::path& root)
{
    std::uint64_t total = 0;
    std::error_code error;
    std::filesystem::recursive_directory_iterator iterator(
        root,
        std::filesystem::directory_options::skip_permission_denied,
        error);
    const std::filesystem::recursive_directory_iterator end;
    if (error)
    {
        throw std::filesystem::filesystem_error(
            "Could not enumerate the installed product.", root, error);
    }
    for (; iterator != end; iterator.increment(error))
    {
        if (error)
        {
            throw std::filesystem::filesystem_error(
                "Could not enumerate the installed product.", root, error);
        }
        const std::filesystem::file_status status =
            iterator->symlink_status(error);
        if (error)
        {
            throw std::filesystem::filesystem_error(
                "Could not inspect an installed product item.",
                iterator->path(),
                error);
        }
        const DWORD attributes = GetFileAttributesW(iterator->path().c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
        {
            ThrowLastError("Could not inspect an installed product item");
        }
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0
            || std::filesystem::is_symlink(status))
        {
            iterator.disable_recursion_pending();
            throw std::runtime_error(
                "The installed product contains an unexpected reparse point.");
        }
        if (!std::filesystem::is_regular_file(status))
        {
            continue;
        }
        const std::uintmax_t fileSize = iterator->file_size(error);
        if (error)
        {
            throw std::filesystem::filesystem_error(
                "Could not measure an installed product item.",
                iterator->path(),
                error);
        }
        if (fileSize > std::numeric_limits<std::uint64_t>::max() - total)
        {
            throw std::overflow_error("The installed product size overflowed.");
        }
        total += static_cast<std::uint64_t>(fileSize);
    }
    if (error)
    {
        throw std::filesystem::filesystem_error(
            "Could not finish enumerating the installed product.",
            root,
            error);
    }
    return total;
}

void LaunchCharacterHost(const ProductPaths& paths)
{
    const std::filesystem::path executable =
        paths.installRoot / CharacterHostExecutableName;
    std::wstring commandLine = L"\"" + executable.native() + L"\"";
    std::vector<wchar_t> mutableCommandLine(
        commandLine.begin(), commandLine.end());
    mutableCommandLine.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(
            executable.c_str(),
            mutableCommandLine.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            paths.installRoot.c_str(),
            &startup,
            &process) == FALSE)
    {
        ThrowLastError("Could not launch AI Friends Next");
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}
}
