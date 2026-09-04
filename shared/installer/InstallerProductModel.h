#pragma once

#include "installer/InstallerSafetyPolicy.h"
#include "installer/PackageFormat.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace aifriends::installer
{
inline constexpr const wchar_t* ProductDisplayName =
    ProductInstallDirectoryName;
inline constexpr wchar_t ProductPublisher[] = L"AI Friends Next";
inline constexpr wchar_t ProductId[] =
    L"{2FEF7886-847C-4E6C-82B4-80BE6526BF7F}";
inline constexpr wchar_t CharacterHostExecutableName[] =
    L"AIFriendsCharacterHost.exe";
inline constexpr wchar_t UninstallerExecutableName[] =
    L"AIFriendsNextUninstaller.exe";
inline constexpr wchar_t CharacterHostMutexName[] =
    LR"(Local\AIFriendsNext.CharacterHost)";
inline constexpr wchar_t AutoStartupValueName[] = L"AI Friends Next";
inline constexpr wchar_t InstalledAppsRegistrySubkey[] =
    LR"(Software\Microsoft\Windows\CurrentVersion\Uninstall\{2FEF7886-847C-4E6C-82B4-80BE6526BF7F})";
inline constexpr wchar_t AutoStartupRegistrySubkey[] =
    LR"(Software\Microsoft\Windows\CurrentVersion\Run)";

struct InstallerProductPaths
{
    std::filesystem::path installRoot;
    std::filesystem::path characterHostExecutable;
    std::filesystem::path uninstallerExecutable;
    std::filesystem::path userDataRoot;
    std::filesystem::path startMenuDirectory;
    std::filesystem::path startMenuShortcut;
    std::filesystem::path desktopShortcut;
};

struct InstallerTransactionPaths final
{
    std::filesystem::path installRoot;
    std::filesystem::path stagingRoot;
    std::filesystem::path backupRoot;
    std::filesystem::path removalRoot;
};

struct InstalledAppValues final
{
    std::wstring displayName;
    std::wstring displayVersion;
    std::wstring publisher;
    std::wstring installLocation;
    std::wstring displayIcon;
    std::wstring uninstallString;
    std::uint32_t noModify = 1;
    std::uint32_t noRepair = 1;
    std::uint32_t estimatedSizeKilobytes = 0;
};

struct ShortcutPolicy final
{
    std::filesystem::path startMenuShortcut;
    std::filesystem::path desktopShortcut;
    bool createStartMenuShortcut = true;
    bool createDesktopShortcut = false;
};

struct DirectoryReplacementPolicy final
{
    InstallerTransactionPaths paths;
    bool replaceWholeInstallDirectory = true;
    bool removeBackupAfterCommit = true;
    bool restoreBackupOnFailure = true;
    bool preserveUserDataRoot = true;
};

[[nodiscard]] InstallerProductPaths BuildProductPaths(
    const std::filesystem::path& localAppData,
    const std::filesystem::path& startMenuProgramsDirectory,
    const std::filesystem::path& desktopDirectory);
[[nodiscard]] InstallerTransactionPaths BuildTransactionPaths(
    const std::filesystem::path& installRoot,
    std::uint32_t processId,
    std::uint64_t nonce);
[[nodiscard]] InstalledAppValues BuildInstalledAppValues(
    const std::filesystem::path& installRoot,
    const ProductVersion& productVersion,
    std::uint64_t installedBytes);
[[nodiscard]] ShortcutPolicy BuildShortcutPolicy(
    const InstallerProductPaths& paths,
    bool createDesktopShortcut);
[[nodiscard]] DirectoryReplacementPolicy BuildDirectoryReplacementPolicy(
    const InstallerTransactionPaths& paths) noexcept;
}
