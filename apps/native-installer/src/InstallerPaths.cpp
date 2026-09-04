#include "InstallerPaths.h"

#include <Windows.h>
#include <ShlObj.h>

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <stdexcept>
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

std::filesystem::path GetKnownFolder(REFKNOWNFOLDERID folderId)
{
    PWSTR rawPath = nullptr;
    const HRESULT result = SHGetKnownFolderPath(
        folderId, KF_FLAG_DEFAULT, nullptr, &rawPath);
    if (FAILED(result) || rawPath == nullptr)
    {
        if (rawPath != nullptr)
        {
            CoTaskMemFree(rawPath);
        }
        throw std::system_error(
            static_cast<int>(result),
            std::system_category(),
            "SHGetKnownFolderPath failed");
    }

    std::filesystem::path path(rawPath);
    CoTaskMemFree(rawPath);
    if (path.empty())
    {
        throw std::runtime_error("A required Windows known folder was empty.");
    }
    return path;
}

std::filesystem::path LexicallyAbsolute(const std::filesystem::path& path)
{
    std::error_code error;
    std::filesystem::path absolute = std::filesystem::absolute(path, error);
    if (error)
    {
        throw std::filesystem::filesystem_error(
            "Could not make a path absolute.", path, error);
    }
    return absolute.lexically_normal();
}
}

ProductPaths ResolveProductPaths()
{
    ProductPaths paths;
    paths.localAppData = GetKnownFolder(FOLDERID_LocalAppData);
    const InstallerProductPaths productPaths = BuildProductPaths(
        paths.localAppData,
        GetKnownFolder(FOLDERID_Programs),
        GetKnownFolder(FOLDERID_Desktop));
    paths.installRoot = productPaths.installRoot;
    paths.characterHostExecutable = productPaths.characterHostExecutable;
    paths.uninstallerExecutable = productPaths.uninstallerExecutable;
    paths.userDataRoot = productPaths.userDataRoot;
    paths.startMenuDirectory = productPaths.startMenuDirectory;
    paths.startMenuShortcut = productPaths.startMenuShortcut;
    paths.desktopShortcut = productPaths.desktopShortcut;
    paths.installParent = paths.installRoot.parent_path();
    return paths;
}

InstallerProductPaths ToInstallerProductPaths(const ProductPaths& paths)
{
    return InstallerProductPaths{
        paths.installRoot,
        paths.characterHostExecutable,
        paths.uninstallerExecutable,
        paths.userDataRoot,
        paths.startMenuDirectory,
        paths.startMenuShortcut,
        paths.desktopShortcut};
}

std::filesystem::path GetCurrentExecutablePath()
{
    std::vector<wchar_t> buffer(512U, L'\0');
    for (;;)
    {
        SetLastError(ERROR_SUCCESS);
        const DWORD copied = GetModuleFileNameW(
            nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (copied == 0)
        {
            ThrowLastError("GetModuleFileNameW failed");
        }
        if (copied < buffer.size() - 1U)
        {
            return std::filesystem::path(
                std::wstring_view(buffer.data(), copied));
        }
        if (buffer.size() >= 32768U)
        {
            throw std::runtime_error("The executable path is too long.");
        }
        buffer.resize(buffer.size() * 2U, L'\0');
    }
}

std::filesystem::path GetTemporaryDirectory()
{
    std::vector<wchar_t> buffer(512U, L'\0');
    for (;;)
    {
        const DWORD copied = GetTempPathW(
            static_cast<DWORD>(buffer.size()), buffer.data());
        if (copied == 0)
        {
            ThrowLastError("GetTempPathW failed");
        }
        if (copied < buffer.size())
        {
            return std::filesystem::path(
                std::wstring_view(buffer.data(), copied));
        }
        buffer.resize(static_cast<std::size_t>(copied) + 1U, L'\0');
    }
}

InstallerTransactionPaths CreateUniqueTransactionPaths(
    const ProductPaths& paths)
{
    const DWORD processId = GetCurrentProcessId();
    const std::uint64_t tick = std::max<std::uint64_t>(1, GetTickCount64());
    for (unsigned int attempt = 0; attempt < 100U; ++attempt)
    {
        const InstallerTransactionPaths transaction = BuildTransactionPaths(
            paths.installRoot,
            processId,
            tick + attempt);
        std::error_code error;
        const bool stagingExists =
            std::filesystem::exists(transaction.stagingRoot, error);
        if (error)
        {
            throw std::filesystem::filesystem_error(
                "Could not inspect a temporary installer path.",
                transaction.stagingRoot,
                error);
        }
        const bool backupExists =
            std::filesystem::exists(transaction.backupRoot, error);
        if (error)
        {
            throw std::filesystem::filesystem_error(
                "Could not inspect a backup installer path.",
                transaction.backupRoot,
                error);
        }
        const bool removalExists =
            std::filesystem::exists(transaction.removalRoot, error);
        if (error)
        {
            throw std::filesystem::filesystem_error(
                "Could not inspect a removal installer path.",
                transaction.removalRoot,
                error);
        }
        if (!stagingExists && !backupExists && !removalExists)
        {
            return transaction;
        }
    }
    throw std::runtime_error("Could not allocate a unique installer path.");
}

std::filesystem::path CreateTemporaryUninstallerPath()
{
    const std::filesystem::path temporaryDirectory = GetTemporaryDirectory();
    const DWORD processId = GetCurrentProcessId();
    const std::uint64_t tick = std::max<std::uint64_t>(1, GetTickCount64());
    for (unsigned int attempt = 0; attempt < 100U; ++attempt)
    {
        const std::wstring name = L"AIFriendsNext-Uninstall-"
            + std::to_wstring(processId) + L"-"
            + std::to_wstring(tick + attempt) + L".exe";
        const std::filesystem::path candidate = temporaryDirectory / name;
        std::error_code error;
        const bool exists = std::filesystem::exists(candidate, error);
        if (error)
        {
            throw std::filesystem::filesystem_error(
                "Could not inspect a temporary uninstaller path.",
                candidate,
                error);
        }
        if (!exists)
        {
            return candidate;
        }
    }
    throw std::runtime_error("Could not allocate a temporary uninstaller path.");
}

std::filesystem::path NormalizeAbsolutePath(const std::filesystem::path& path)
{
    const std::filesystem::path absolute = LexicallyAbsolute(path);
    std::error_code error;
    const std::filesystem::path canonical =
        std::filesystem::weakly_canonical(absolute, error);
    return error ? absolute : canonical.lexically_normal();
}

bool PathsEqual(
    const std::filesystem::path& left,
    const std::filesystem::path& right) noexcept
{
    try
    {
        const std::wstring normalizedLeft =
            NormalizeAbsolutePath(left).native();
        const std::wstring normalizedRight =
            NormalizeAbsolutePath(right).native();
        return CompareStringOrdinal(
            normalizedLeft.c_str(),
            static_cast<int>(normalizedLeft.size()),
            normalizedRight.c_str(),
            static_cast<int>(normalizedRight.size()),
            TRUE) == CSTR_EQUAL;
    }
    catch (...)
    {
        return false;
    }
}
}
