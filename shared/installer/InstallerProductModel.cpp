#include "installer/InstallerProductModel.h"

#include "installer/InstallerSafetyPolicy.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace aifriends::installer
{
namespace
{
std::filesystem::path RequireAbsoluteDirectoryPath(
    const std::filesystem::path& path,
    const char* description)
{
    if (path.empty() || !path.is_absolute())
    {
        throw std::invalid_argument(description);
    }
    return path.lexically_normal();
}

std::wstring QuoteCommandPath(const std::filesystem::path& path)
{
    const std::wstring value = path.native();
    if (value.find(L'"') != std::wstring::npos)
    {
        throw std::invalid_argument("Executable path contains a quote.");
    }
    return L"\"" + value + L"\"";
}
}

InstallerProductPaths BuildProductPaths(
    const std::filesystem::path& localAppData,
    const std::filesystem::path& startMenuProgramsDirectory,
    const std::filesystem::path& desktopDirectory)
{
    const std::filesystem::path normalizedLocalAppData =
        RequireAbsoluteDirectoryPath(
            localAppData,
            "LocalAppData path must be absolute.");
    const std::filesystem::path normalizedPrograms =
        RequireAbsoluteDirectoryPath(
            startMenuProgramsDirectory,
            "Start Menu Programs path must be absolute.");
    const std::filesystem::path normalizedDesktop =
        RequireAbsoluteDirectoryPath(
            desktopDirectory,
            "Desktop path must be absolute.");

    InstallerProductPaths paths;
    paths.installRoot = GetExpectedInstallRoot(normalizedLocalAppData);
    paths.characterHostExecutable =
        paths.installRoot / CharacterHostExecutableName;
    paths.uninstallerExecutable =
        paths.installRoot / UninstallerExecutableName;
    paths.userDataRoot = normalizedLocalAppData / L"AIFriendsNext";
    paths.startMenuDirectory = normalizedPrograms / ProductDisplayName;
    paths.startMenuShortcut =
        paths.startMenuDirectory / L"AI Friends Next.lnk";
    paths.desktopShortcut = normalizedDesktop / L"AI Friends Next.lnk";
    return paths;
}

InstallerTransactionPaths BuildTransactionPaths(
    const std::filesystem::path& installRoot,
    std::uint32_t processId,
    std::uint64_t nonce)
{
    if (installRoot.empty() || !installRoot.is_absolute()
        || processId == 0 || nonce == 0)
    {
        throw std::invalid_argument(
            "Transaction paths require an absolute install root and nonzero identifiers.");
    }
    const std::filesystem::path normalizedRoot = installRoot.lexically_normal();
    if (normalizedRoot.filename() != ProductDisplayName)
    {
        throw std::invalid_argument(
            "Transaction install root has the wrong product directory name.");
    }
    const std::wstring suffix = std::to_wstring(processId)
        + L"-" + std::to_wstring(nonce);
    InstallerTransactionPaths paths;
    paths.installRoot = normalizedRoot;
    paths.stagingRoot = normalizedRoot.parent_path()
        / (L".AIFriendsNext.install-" + suffix);
    paths.backupRoot = normalizedRoot.parent_path()
        / (L".AIFriendsNext.backup-" + suffix);
    paths.removalRoot = normalizedRoot.parent_path()
        / (L".AIFriendsNext.remove-" + suffix);
    return paths;
}

InstalledAppValues BuildInstalledAppValues(
    const std::filesystem::path& installRoot,
    const ProductVersion& productVersion,
    std::uint64_t installedBytes)
{
    if (installRoot.empty() || !installRoot.is_absolute()
        || !productVersion.IsValid())
    {
        throw std::invalid_argument(
            "Installed Apps values require an absolute install root and valid version.");
    }

    InstalledAppValues values;
    values.displayName = ProductDisplayName;
    values.displayVersion = FormatProductVersion(
        productVersion,
        productVersion.revision != 0);
    values.publisher = ProductPublisher;
    values.installLocation = installRoot.lexically_normal().native();
    values.displayIcon =
        (installRoot / CharacterHostExecutableName).lexically_normal().native();
    values.uninstallString = QuoteCommandPath(
        (installRoot / UninstallerExecutableName).lexically_normal());

    constexpr std::uint64_t BytesPerKilobyte = 1024;
    std::uint64_t kilobytes = installedBytes / BytesPerKilobyte;
    if (installedBytes % BytesPerKilobyte != 0)
    {
        ++kilobytes;
    }
    values.estimatedSizeKilobytes = static_cast<std::uint32_t>(
        std::min<std::uint64_t>(
            kilobytes,
            (std::numeric_limits<std::uint32_t>::max)()));
    return values;
}

ShortcutPolicy BuildShortcutPolicy(
    const InstallerProductPaths& paths,
    bool createDesktopShortcut)
{
    if (paths.startMenuShortcut.empty() || paths.desktopShortcut.empty())
    {
        throw std::invalid_argument("Shortcut paths must not be empty.");
    }
    return ShortcutPolicy{
        paths.startMenuShortcut,
        paths.desktopShortcut,
        true,
        createDesktopShortcut};
}

DirectoryReplacementPolicy BuildDirectoryReplacementPolicy(
    const InstallerTransactionPaths& paths) noexcept
{
    return DirectoryReplacementPolicy{paths, true, true, true, true};
}
}
