#include "InstallerPayload.h"

#include "CharacterHostProcess.h"
#include "InstallerFileOperations.h"
#include "InstallerRegistry.h"
#include "InstallerShortcut.h"
#include "InstallerTransaction.h"

#include "Version.h"
#include "installer/InstallerSafetyPolicy.h"
#include "installer/InstallerProductModel.h"
#include "installer/PackageReader.h"
#include "installer/DeltaPackage.h"
#include "platform/WindowsMaintenanceLock.h"

#include <Windows.h>
#include <objbase.h>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <limits>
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
            throw std::system_error(static_cast<int>(result), std::system_category(),
                "Could not initialize COM for shortcut creation");
    }
    ~ComApartment() { CoUninitialize(); }
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;
};

void ReportProgress(const InstallationProgressCallback& callback,
    std::uint64_t completed, std::wstring status, bool warning = false) noexcept
{
    try
    {
        if (callback) callback(InstallationProgress{completed, 1000, std::move(status), warning});
    }
    catch (...) {}
}

std::uint64_t ScaleExtractionProgress(const PackageExtractionProgress& progress) noexcept
{
    if (progress.totalBytes == 0) return 780;
    const long double ratio = static_cast<long double>(progress.completedBytes)
        / static_cast<long double>(progress.totalBytes);
    return 50ULL + static_cast<std::uint64_t>(std::clamp(ratio, 0.0L, 1.0L) * 730.0L);
}

std::wstring ErrorText(const std::exception& error)
{
    const int size = MultiByteToWideChar(CP_UTF8, 0, error.what(), -1, nullptr, 0);
    if (size <= 0) return L"请重新运行安装器重试。";
    std::wstring text(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, error.what(), -1, text.data(), size);
    text.pop_back();
    return text;
}
}

void InstallEmbeddedPayload(const InstallationRequest& request,
    const InstallationProgressCallback& progressCallback)
{
    ValidateInstallRoot(request.paths.installRoot, request.paths.localAppData);
    platform::WindowsMaintenanceLock maintenanceLock;
    ComApartment comApartment;
    if (GetCharacterHostState() != CharacterHostState::NotRunning)
        throw std::runtime_error("请先退出小棉和控制中心，再重试安装或更新。");

    ReportProgress(progressCallback, 0, L"正在检查并恢复上次安装…");
    const auto recovery = ProductMaintenanceRecoveryActions(request.paths);
    RecoverMaintenanceTransaction(request.paths, recovery);

    ReportProgress(progressCallback, 15, L"正在验证安装包…");
    const PackageReader reader = PackageReader::Open(request.setupExecutable);
    const ProductVersion expectedVersion{AIFRIENDS_VERSION_MAJOR, AIFRIENDS_VERSION_MINOR,
        AIFRIENDS_VERSION_PATCH, AIFRIENDS_VERSION_BUILD};
    if (reader.Version() != expectedVersion)
        throw std::invalid_argument("安装程序与内嵌安装包版本不一致。");
    const auto release = InspectReleasePackage(reader);
    if (release && release->base)
    {
        ReportProgress(progressCallback, 20, L"正在校验增量更新所需的已安装版本…");
        VerifyInstalledReleaseBase(*release, request.paths.installRoot,
            [&progressCallback, lastUpdate = GetTickCount64()](const PackageExtractionProgress& progress) mutable {
                const auto now = GetTickCount64();
                if (now - lastUpdate < 100 && progress.completedBytes != progress.totalBytes) return;
                lastUpdate = now;
                ReportProgress(progressCallback, 20,
                    L"正在校验已安装文件：" + progress.relativePath.native());
            });
    }

    std::filesystem::create_directories(request.paths.installParent);
    ReportProgress(progressCallback, 30, L"正在检查磁盘空间和本地语音组件…");
    const auto preservedBytes = MeasurePreservedAsr(request.paths);
    auto requiredBytes = release ? ReleasePayloadBytes(release->target) : reader.TotalPayloadBytes();
    if (release)
    {
        constexpr auto metadataAllowance = 2 * MaximumReleaseManifestBytes;
        if (requiredBytes > (std::numeric_limits<std::uint64_t>::max)() - metadataAllowance)
            throw std::overflow_error("更新后的安装大小超出支持范围。");
        requiredBytes += metadataAllowance;
    }
    RequireInstallationSpace(request.paths, requiredBytes, preservedBytes,
        release ? static_cast<std::uint64_t>(release->target.files.size()) + 2
            : static_cast<std::uint64_t>(reader.Entries().size()));

    MaintenanceTransaction transaction;
    transaction.directories = CreateUniqueTransactionPaths(request.paths);
    transaction.hadInstallation = std::filesystem::exists(request.paths.installRoot);
    transaction.registry = CaptureInstalledAppRegistry();
    transaction.shortcuts = CaptureShortcutState(request.paths);
    SaveMaintenanceTransaction(request.paths, transaction);

    bool committed = false;
    try
    {
        reader.ExtractTo(transaction.directories.stagingRoot,
            [&progressCallback](const PackageExtractionProgress& progress) {
                std::wstring status = L"正在解包…";
                if (!progress.relativePath.empty()) status = L"正在解包：" + progress.relativePath.native();
                ReportProgress(progressCallback, ScaleExtractionProgress(progress), std::move(status));
            });
        if (release)
        {
            ReportProgress(progressCallback, 785, L"正在合并并校验新版本文件…");
            CompleteReleaseStaging(*release, transaction.directories.stagingRoot, request.paths.installRoot,
                [&progressCallback, lastUpdate = GetTickCount64()](const PackageExtractionProgress& progress) mutable {
                    const auto now = GetTickCount64();
                    if (now - lastUpdate < 100 && progress.completedBytes != progress.totalBytes) return;
                    lastUpdate = now;
                    const auto completed = progress.totalBytes == 0 ? 799 : 785
                        + static_cast<std::uint64_t>(14.0L * progress.completedBytes / progress.totalBytes);
                    ReportProgress(progressCallback, completed,
                        L"正在准备新版本：" + progress.relativePath.native());
                });
        }
        ReportProgress(progressCallback, 800, L"正在保留已有语音识别组件和模型…");
        PreserveInstalledAsr(request.paths, transaction.directories.stagingRoot,
            release && release->base ? &*release->base : nullptr);
        ReportProgress(progressCallback, 825, L"正在检查产品文件…");
        ValidateInstalledPayload(transaction.directories.stagingRoot);
        ReportProgress(progressCallback, 840, L"正在保存安装文件…");
        FlushPreparedPayload(request.paths, transaction.directories.stagingRoot);
        if (GetCharacterHostState() != CharacterHostState::NotRunning)
            throw std::runtime_error("请先退出小棉和控制中心，再重试安装或更新。");

        ReportProgress(progressCallback, 860, L"正在安全切换到新版本…");
        transaction.phase = MaintenancePhase::Switching;
        SaveMaintenanceTransaction(request.paths, transaction);
        if (transaction.hadInstallation)
            MoveDirectory(request.paths.installRoot, transaction.directories.backupRoot);
        MoveDirectory(transaction.directories.stagingRoot, request.paths.installRoot);

        ReportProgress(progressCallback, 910, L"正在注册应用…");
        WriteInstalledAppRegistry(request.paths.installRoot, expectedVersion,
            CalculateDirectorySize(request.paths.installRoot));
        ReportProgress(progressCallback, 955, L"正在设置快捷方式…");
        CreateStartMenuShortcut(request.paths);
        ApplyDesktopShortcut(request.paths, request.createDesktopShortcut);

        transaction.phase = MaintenancePhase::Committed;
        SaveMaintenanceTransaction(request.paths, transaction);
        committed = true;
        ReportProgress(progressCallback, 980, L"正在清理旧版本…");
        RecoverMaintenanceTransaction(request.paths, recovery);
        ReportProgress(progressCallback, 1000, L"安装完成");
    }
    catch (const std::exception& error)
    {
        if (committed)
        {
            ReportProgress(progressCallback, 1000,
                L"安装完成，旧版本清理未完成。下次运行安装器将自动重试。\n" + ErrorText(error), true);
            return;
        }
        const std::exception_ptr original = std::current_exception();
        try
        {
            ReportProgress(progressCallback, 0, L"正在恢复安装前的状态…");
            RecoverMaintenanceTransaction(request.paths, recovery);
        }
        catch (const std::exception& recoveryError)
        {
            throw std::runtime_error(std::string(error.what())
                + "\n自动恢复未完成，恢复记录和备份已保留。请关闭相关程序后重新运行安装器。\n"
                + recoveryError.what());
        }
        std::rethrow_exception(original);
    }
}
}
