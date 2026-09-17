#include "InstallerShortcut.h"

#include "installer/InstallerProductModel.h"

#include <Windows.h>
#include <ShObjIdl.h>

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>

namespace aifriends::installer
{
namespace
{
[[noreturn]] void ThrowHResult(HRESULT result, const char* operation)
{
    throw std::system_error(
        static_cast<int>(result), std::system_category(), operation);
}

[[noreturn]] void ThrowLastError(const char* operation)
{
    throw std::system_error(
        static_cast<int>(GetLastError()), std::system_category(), operation);
}

void RemoveFileIfPresent(const std::filesystem::path& path)
{
    if (DeleteFileW(path.c_str()) != FALSE)
    {
        return;
    }
    const DWORD error = GetLastError();
    if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
    {
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "Could not remove a product shortcut");
    }
}

std::filesystem::path CreateShortcutTemporaryPath(
    const std::filesystem::path& destination)
{
    const unsigned long long nonce = std::max<unsigned long long>(
        1ULL, GetTickCount64());
    for (unsigned int attempt = 0; attempt < 100U; ++attempt)
    {
        std::filesystem::path candidate = destination;
        candidate += L".tmp-" + std::to_wstring(GetCurrentProcessId())
            + L"-" + std::to_wstring(nonce + attempt);
        const DWORD attributes = GetFileAttributesW(candidate.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
        {
            const DWORD error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
            {
                return candidate;
            }
            throw std::system_error(
                static_cast<int>(error),
                std::system_category(),
                "Could not inspect a temporary shortcut path");
        }
    }
    throw std::runtime_error("Could not allocate a temporary shortcut path.");
}

void CreateShortcut(
    const std::filesystem::path& destination,
    const std::filesystem::path& target,
    const std::filesystem::path& workingDirectory)
{
    std::error_code error;
    std::filesystem::create_directories(destination.parent_path(), error);
    if (error)
    {
        throw std::filesystem::filesystem_error(
            "Could not create a shortcut directory.",
            destination.parent_path(),
            error);
    }

    IShellLinkW* shellLink = nullptr;
    HRESULT result = CoCreateInstance(
        CLSID_ShellLink,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&shellLink));
    if (FAILED(result) || shellLink == nullptr)
    {
        ThrowHResult(result, "Could not create IShellLinkW");
    }

    result = shellLink->SetPath(target.c_str());
    if (SUCCEEDED(result))
    {
        result = shellLink->SetWorkingDirectory(workingDirectory.c_str());
    }
    if (SUCCEEDED(result))
    {
        result = shellLink->SetDescription(L"把小棉带到你的桌面。");
    }
    if (SUCCEEDED(result))
    {
        result = shellLink->SetIconLocation(target.c_str(), 0);
    }

    IPersistFile* persistFile = nullptr;
    if (SUCCEEDED(result))
    {
        result = shellLink->QueryInterface(IID_PPV_ARGS(&persistFile));
    }

    const std::filesystem::path temporary =
        CreateShortcutTemporaryPath(destination);
    if (SUCCEEDED(result))
    {
        result = persistFile->Save(temporary.c_str(), TRUE);
    }
    if (persistFile != nullptr)
    {
        persistFile->Release();
    }
    shellLink->Release();

    if (FAILED(result))
    {
        DeleteFileW(temporary.c_str());
        ThrowHResult(result, "Could not save a product shortcut");
    }
    if (MoveFileExW(
            temporary.c_str(),
            destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == FALSE)
    {
        const DWORD moveError = GetLastError();
        DeleteFileW(temporary.c_str());
        SetLastError(moveError);
        ThrowLastError("Could not publish a product shortcut");
    }
}
}

ShortcutState CaptureShortcutState(const ProductPaths& paths) noexcept
{
    std::error_code error;
    const bool startMenu = std::filesystem::is_regular_file(
        std::filesystem::symlink_status(paths.startMenuShortcut, error));
    error.clear();
    const bool desktop = std::filesystem::is_regular_file(
        std::filesystem::symlink_status(paths.desktopShortcut, error));
    return {startMenu, desktop};
}

void CreateStartMenuShortcut(const ProductPaths& paths)
{
    const ShortcutPolicy policy = BuildShortcutPolicy(
        ToInstallerProductPaths(paths), false);
    CreateShortcut(
        policy.startMenuShortcut,
        paths.installRoot / CharacterHostExecutableName,
        paths.installRoot);
}

void ApplyDesktopShortcut(const ProductPaths& paths, bool createShortcut)
{
    const ShortcutPolicy policy =
        BuildShortcutPolicy(
            ToInstallerProductPaths(paths), createShortcut);
    if (policy.createDesktopShortcut)
    {
        CreateShortcut(
            policy.desktopShortcut,
            paths.installRoot / CharacterHostExecutableName,
            paths.installRoot);
        return;
    }
    RemoveFileIfPresent(policy.desktopShortcut);
}

void RemoveProductShortcuts(const ProductPaths& paths)
{
    RemoveFileIfPresent(paths.startMenuShortcut);
    RemoveDirectoryW(paths.startMenuDirectory.c_str());
    RemoveFileIfPresent(paths.desktopShortcut);
}

void RestoreProductShortcutsStrict(const ProductPaths& paths, const ShortcutState& state)
{
    if (state.startMenuExists)
    {
        CreateStartMenuShortcut(paths);
    }
    else
    {
        RemoveFileIfPresent(paths.startMenuShortcut);
        RemoveDirectoryW(paths.startMenuDirectory.c_str());
    }
    ApplyDesktopShortcut(paths, state.desktopExists);
}

void RestoreProductShortcuts(
    const ProductPaths& paths, const ShortcutState& state) noexcept
{
    try { RestoreProductShortcutsStrict(paths, state); }
    catch (...) {}
}
}
