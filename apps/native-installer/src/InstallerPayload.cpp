#include "InstallerPayload.h"

#include "CharacterHostProcess.h"
#include "InstallerFileOperations.h"
#include "InstallerRegistry.h"
#include "InstallerShortcut.h"

#include "Version.h"
#include "installer/InstallerSafetyPolicy.h"
#include "installer/InstallerProductModel.h"
#include "installer/PackageReader.h"

#include <Windows.h>
#include <objbase.h>

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace aifriends::installer
{
namespace
{
class ComApartment final
{
public:
    ComApartment()
    {
        const HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(result))
        {
            throw std::system_error(
                static_cast<int>(result),
                std::system_category(),
                "Could not initialize COM for shortcut creation");
        }
        initialized_ = true;
    }

    ~ComApartment()
    {
        if (initialized_)
        {
            CoUninitialize();
        }
    }

    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

private:
    bool initialized_ = false;
};

void ReportProgress(
    const InstallationProgressCallback& callback,
    std::uint64_t completed,
    std::wstring status) noexcept
{
    try
    {
        if (callback)
        {
            callback(InstallationProgress{completed, 1000, std::move(status)});
        }
    }
    catch (...)
    {
    }
}

std::uint64_t ScaleExtractionProgress(
    const PackageExtractionProgress& progress) noexcept
{
    if (progress.totalBytes == 0)
    {
        return 800;
    }
    const long double ratio = static_cast<long double>(progress.completedBytes)
        / static_cast<long double>(progress.totalBytes);
    return 50ULL + static_cast<std::uint64_t>(
        std::clamp(ratio, 0.0L, 1.0L) * 750.0L);
}

bool PathExists(const std::filesystem::path& path)
{
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    if (error)
    {
        throw std::filesystem::filesystem_error(
            "Could not inspect the installation directory.", path, error);
    }
    return exists;
}

void RequireDirectoryIfPresent(const std::filesystem::path& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        {
            return;
        }
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "Could not inspect the existing installation");
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0
        || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        throw std::runtime_error(
            "The product install path is not a safe directory.");
    }
}

void RestoreDirectoryAfterFailure(
    const ProductPaths& paths,
    const std::filesystem::path& backup,
    const std::filesystem::path& removal,
    bool backupExists,
    bool replacementExists) noexcept
{
    bool replacementMovedToRemoval = false;
    if (replacementExists)
    {
        try
        {
            ValidateInstallRoot(paths.installRoot, paths.localAppData);
            if (ValidateInstallerOwnedDirectory(
                    removal, paths.localAppData)
                    != InstallerOwnedDirectoryKind::RemovalStaging)
            {
                throw std::invalid_argument(
                    "Rollback removal directory failed safety validation.");
            }
            MoveDirectory(paths.installRoot, removal);
            replacementMovedToRemoval = true;
        }
        catch (...)
        {
            RemoveVerifiedInstallRootNoThrow(
                paths.installRoot, paths.localAppData);
        }
    }
    if (backupExists)
    {
        try
        {
            if (!PathExists(paths.installRoot))
            {
                MoveDirectory(backup, paths.installRoot);
            }
        }
        catch (...)
        {
        }
    }

    if (replacementMovedToRemoval)
    {
        RemoveInstallerWorkingDirectoryNoThrow(
            removal,
            paths,
            InstallerOwnedDirectoryKind::RemovalStaging);
    }
}
}

void InstallEmbeddedPayload(
    const InstallationRequest& request,
    const InstallationProgressCallback& progressCallback)
{
    ValidateInstallRoot(request.paths.installRoot, request.paths.localAppData);
    ComApartment comApartment;

    ReportProgress(progressCallback, 0, L"正在验证安装包…");
    const PackageReader reader = PackageReader::Open(request.setupExecutable);
    const ProductVersion expectedVersion{
        AIFRIENDS_VERSION_MAJOR,
        AIFRIENDS_VERSION_MINOR,
        AIFRIENDS_VERSION_PATCH,
        AIFRIENDS_VERSION_BUILD};
    if (reader.Version() != expectedVersion)
    {
        throw std::invalid_argument(
            "The setup stub and embedded package versions do not match.");
    }

    std::error_code directoryError;
    std::filesystem::create_directories(
        request.paths.installParent, directoryError);
    if (directoryError)
    {
        throw std::filesystem::filesystem_error(
            "Could not create the per-user Programs directory.",
            request.paths.installParent,
            directoryError);
    }

    const InstallerTransactionPaths transaction =
        CreateUniqueTransactionPaths(request.paths);
    const DirectoryReplacementPolicy replacementPolicy =
        BuildDirectoryReplacementPolicy(transaction);
    const std::filesystem::path& staging =
        replacementPolicy.paths.stagingRoot;
    const std::filesystem::path& backup =
        replacementPolicy.paths.backupRoot;
    const std::filesystem::path& removal =
        replacementPolicy.paths.removalRoot;
    const InstalledAppRegistrySnapshot registrySnapshot =
        CaptureInstalledAppRegistry();
    const ShortcutState shortcutSnapshot = CaptureShortcutState(request.paths);

    bool backupExists = false;
    bool replacementExists = false;
    bool commitStarted = false;
    try
    {
        reader.ExtractTo(
            staging,
            [&progressCallback](const PackageExtractionProgress& progress) {
                std::wstring status = L"正在解包";
                if (!progress.relativePath.empty())
                {
                    status += L"：";
                    status += progress.relativePath.native();
                }
                ReportProgress(
                    progressCallback,
                    ScaleExtractionProgress(progress),
                    std::move(status));
            });
        ReportProgress(progressCallback, 825, L"正在检查产品文件…");
        ValidateInstalledPayload(staging);
        RequireDirectoryIfPresent(request.paths.installRoot);
        if (GetCharacterHostState() != CharacterHostState::NotRunning)
        {
            throw std::runtime_error(
                "AI Friends Next is running. Exit Xiaomian and retry installation.");
        }

        ValidateInstallRoot(
            request.paths.installRoot, request.paths.localAppData);
        if (ValidateInstallerOwnedDirectory(
                staging, request.paths.localAppData)
                != InstallerOwnedDirectoryKind::InstallStaging
            || ValidateInstallerOwnedDirectory(
                backup, request.paths.localAppData)
                != InstallerOwnedDirectoryKind::Backup
            || ValidateInstallerOwnedDirectory(
                removal, request.paths.localAppData)
                != InstallerOwnedDirectoryKind::RemovalStaging)
        {
            throw std::invalid_argument(
                "Installer transaction directories failed safety validation.");
        }

        ReportProgress(progressCallback, 860, L"正在切换安装目录…");
        commitStarted = true;
        if (PathExists(request.paths.installRoot))
        {
            MoveDirectory(request.paths.installRoot, backup);
            backupExists = true;
        }
        MoveDirectory(staging, request.paths.installRoot);
        replacementExists = true;

        ReportProgress(progressCallback, 910, L"正在注册应用…");
        const std::uint64_t installedBytes =
            CalculateDirectorySize(request.paths.installRoot);
        WriteInstalledAppRegistry(
            request.paths.installRoot,
            expectedVersion,
            installedBytes);

        ReportProgress(progressCallback, 955, L"正在创建快捷方式…");
        CreateStartMenuShortcut(request.paths);
        ApplyDesktopShortcut(
            request.paths, request.createDesktopShortcut);

        if (backupExists && replacementPolicy.removeBackupAfterCommit)
        {
            RemoveInstallerWorkingDirectoryNoThrow(
                backup,
                request.paths,
                InstallerOwnedDirectoryKind::Backup);
            backupExists = false;
        }
        ReportProgress(progressCallback, 1000, L"安装完成");
    }
    catch (...)
    {
        if (commitStarted && replacementPolicy.restoreBackupOnFailure)
        {
            RestoreDirectoryAfterFailure(
                request.paths,
                backup,
                removal,
                backupExists,
                replacementExists);
            RestoreInstalledAppRegistry(registrySnapshot);
            RestoreProductShortcuts(request.paths, shortcutSnapshot);
        }
        RemoveInstallerWorkingDirectoryNoThrow(
            staging,
            request.paths,
            InstallerOwnedDirectoryKind::InstallStaging);
        throw;
    }
}
}
