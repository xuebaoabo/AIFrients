#include "InstallerTransaction.h"
#include "installer/ReleaseManifest.h"

#include "InstallerFileOperations.h"
#include "installer/InstallerSafetyPolicy.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace aifriends::installer
{
namespace
{
constexpr std::uint32_t JournalMagic = 0x31464E41; // ANF1
constexpr std::uint32_t MaximumJournalBytes = 16U * 1024U * 1024U;

[[noreturn]] void ThrowLastError(const char* operation)
{
    throw std::system_error(static_cast<int>(GetLastError()),
        std::system_category(), operation);
}

class FileHandle final
{
public:
    explicit FileHandle(HANDLE handle, const char* operation = "无法打开安装恢复记录") : handle_(handle)
    {
        if (handle_ == INVALID_HANDLE_VALUE)
            ThrowLastError(operation);
    }
    ~FileHandle() { CloseHandle(handle_); }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    HANDLE Get() const { return handle_; }
private:
    HANDLE handle_;
};

bool Exists(const std::filesystem::path& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) return true;
    const DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return false;
    ThrowLastError("无法检查安装事务路径");
}

void RequireSafeItem(const std::filesystem::path& path, bool directory)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) ThrowLastError("无法检查待保留的语音文件");
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0
        || ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != directory)
        throw std::runtime_error("安装事务发现不安全的文件或目录链接，已停止操作。");
}

std::filesystem::path JournalPath(const ProductPaths& paths)
{
    ValidateInstallRoot(paths.installRoot, paths.localAppData);
    if (paths.installParent != paths.installRoot.parent_path())
        throw std::invalid_argument("安装父目录不符合安全策略。");
    return paths.installParent / L".AIFriendsNext.transaction";
}

void ValidateDirectories(const ProductPaths& paths, const InstallerTransactionPaths& directories)
{
    ValidateInstallRoot(paths.installRoot, paths.localAppData);
    for (const auto& directory : {directories.stagingRoot, directories.backupRoot, directories.removalRoot})
        if (!ClassifyInstallerOwnedDirectory(directory, paths.localAppData))
            throw std::runtime_error("安装恢复目录未通过安全校验：" + directory.string());
    if (directories.installRoot != paths.installRoot
        || ValidateInstallerOwnedDirectory(directories.stagingRoot, paths.localAppData)
            != InstallerOwnedDirectoryKind::InstallStaging
        || ValidateInstallerOwnedDirectory(directories.backupRoot, paths.localAppData)
            != InstallerOwnedDirectoryKind::Backup
        || ValidateInstallerOwnedDirectory(directories.removalRoot, paths.localAppData)
            != InstallerOwnedDirectoryKind::RemovalStaging)
        throw std::invalid_argument("安装恢复记录中的目录不符合安全策略。");
    // All three names must identify the same transaction.
    const auto suffix = [](const std::filesystem::path& path) {
        const auto name = path.filename().native();
        return name.substr(name.find(L'-'));
    };
    if (suffix(directories.stagingRoot) != suffix(directories.backupRoot)
        || suffix(directories.stagingRoot) != suffix(directories.removalRoot))
        throw std::invalid_argument("安装恢复记录中的事务编号不一致。");
}

void ValidateJournalHandle(HANDLE file)
{
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info)) ThrowLastError("无法检查安装恢复记录");
    if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0
        || info.nNumberOfLinks != 1)
        throw std::runtime_error("安装恢复记录不能是目录、链接或硬链接。");
}

class Encoder final
{
public:
    std::vector<std::byte> data;
    void Integer(std::uint32_t value)
    {
        const auto* bytes = reinterpret_cast<const std::byte*>(&value);
        data.insert(data.end(), bytes, bytes + sizeof(value));
    }
    void Bytes(std::span<const std::byte> bytes)
    {
        if (bytes.size() > MaximumJournalBytes || data.size() + bytes.size() > MaximumJournalBytes)
            throw std::length_error("安装恢复记录过大。");
        Integer(static_cast<std::uint32_t>(bytes.size()));
        data.insert(data.end(), bytes.begin(), bytes.end());
    }
    void String(const std::wstring& value)
    {
        Bytes(std::as_bytes(std::span(value.data(), value.size())));
    }
};

class Decoder final
{
public:
    explicit Decoder(std::span<const std::byte> data) : data_(data) {}
    std::uint32_t Integer()
    {
        if (data_.size() < sizeof(std::uint32_t)) Invalid();
        std::uint32_t result;
        std::memcpy(&result, data_.data(), sizeof(result));
        data_ = data_.subspan(sizeof(result));
        return result;
    }
    bool Boolean()
    {
        const auto value = Integer();
        if (value > 1) Invalid();
        return value != 0;
    }
    std::vector<std::byte> Bytes()
    {
        const auto length = Integer();
        if (length > data_.size()) Invalid();
        std::vector<std::byte> result(data_.begin(), data_.begin() + length);
        data_ = data_.subspan(length);
        return result;
    }
    std::wstring String()
    {
        const auto bytes = Bytes();
        if (bytes.size() % sizeof(wchar_t) != 0) Invalid();
        std::wstring result(bytes.size() / sizeof(wchar_t), L'\0');
        if (!bytes.empty()) std::memcpy(result.data(), bytes.data(), bytes.size());
        if (result.find(L'\0') != std::wstring::npos) Invalid();
        return result;
    }
    void RequireEnd() { if (!data_.empty()) Invalid(); }
    [[noreturn]] static void Invalid()
    {
        throw std::runtime_error("安装恢复记录损坏。已保留程序及备份目录，请勿手动删除备份。");
    }
private:
    std::span<const std::byte> data_;
};

MaintenanceTransaction ReadTransaction(const ProductPaths& paths)
{
    const auto journal = JournalPath(paths);
    FileHandle file(CreateFileW(journal.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    ValidateJournalHandle(file.Get());
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.Get(), &size)) ThrowLastError("无法读取安装恢复记录大小");
    if (size.QuadPart <= 0 || size.QuadPart > MaximumJournalBytes) Decoder::Invalid();
    std::vector<std::byte> bytes(static_cast<std::size_t>(size.QuadPart));
    DWORD read = 0;
    if (!ReadFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr)
        || read != bytes.size()) ThrowLastError("无法读取完整的安装恢复记录");
    Decoder decoder(bytes);
    if (decoder.Integer() != JournalMagic) Decoder::Invalid();
    MaintenanceTransaction transaction;
    const auto phase = decoder.Integer();
    if (phase < 1 || phase > 5) Decoder::Invalid();
    transaction.phase = static_cast<MaintenancePhase>(phase);
    transaction.hadInstallation = decoder.Boolean();
    auto readPath = [&] {
        const std::filesystem::path leaf(decoder.String());
        if (leaf.empty() || leaf.has_parent_path() || leaf.has_root_path()) Decoder::Invalid();
        return paths.installParent / leaf;
    };
    transaction.directories = {paths.installRoot, readPath(), readPath(), readPath()};
    transaction.registry.existed = decoder.Boolean();
    const auto count = decoder.Integer();
    if (count > 1024) Decoder::Invalid();
    for (std::uint32_t index = 0; index < count; ++index)
    {
        RegistryValueSnapshot value;
        value.name = decoder.String();
        value.type = decoder.Integer();
        value.data = decoder.Bytes();
        transaction.registry.values.push_back(std::move(value));
    }
    transaction.shortcuts = {decoder.Boolean(), decoder.Boolean()};
    decoder.RequireEnd();
    ValidateDirectories(paths, transaction.directories);
    return transaction;
}

void DeleteJournal(const ProductPaths& paths)
{
    const auto journal = JournalPath(paths);
    if (!DeleteFileW(journal.c_str())) ThrowLastError("无法清理安装恢复记录，请重新运行安装器重试");
}

template<typename Visitor>
void VisitAsr(const ProductPaths& paths, Visitor&& visitor)
{
    ValidateInstallRoot(paths.installRoot, paths.localAppData);
    const auto runtime = paths.installRoot / L"runtime";
    if (!Exists(runtime)) return;
    RequireSafeItem(runtime, true);
    const auto asr = runtime / L"asr";
    if (!Exists(asr)) return;
    RequireSafeItem(asr, true);
    for (const auto& item : std::filesystem::recursive_directory_iterator(asr))
    {
        const bool directory = item.is_directory();
        RequireSafeItem(item.path(), directory);
        if (!directory && !item.is_regular_file())
            throw std::runtime_error("语音组件包含不支持的文件类型。");
        visitor(item, directory, item.path().lexically_relative(asr));
    }
}
}

bool HasMaintenanceTransaction(const ProductPaths& paths)
{
    return Exists(JournalPath(paths));
}

void SaveMaintenanceTransaction(const ProductPaths& paths, const MaintenanceTransaction& transaction)
{
    ValidateDirectories(paths, transaction.directories);
    const auto journal = JournalPath(paths);
    auto temporary = journal;
    temporary += L".tmp";
    Encoder encoder;
    encoder.Integer(JournalMagic);
    encoder.Integer(static_cast<std::uint32_t>(transaction.phase));
    encoder.Integer(transaction.hadInstallation ? 1 : 0);
    encoder.String(transaction.directories.stagingRoot.filename().native());
    encoder.String(transaction.directories.backupRoot.filename().native());
    encoder.String(transaction.directories.removalRoot.filename().native());
    encoder.Integer(transaction.registry.existed ? 1 : 0);
    if (transaction.registry.values.size() > 1024) throw std::length_error("注册表恢复记录过大。");
    encoder.Integer(static_cast<std::uint32_t>(transaction.registry.values.size()));
    for (const auto& value : transaction.registry.values)
    {
        encoder.String(value.name);
        encoder.Integer(value.type);
        encoder.Bytes(value.data);
    }
    encoder.Integer(transaction.shortcuts.startMenuExists ? 1 : 0);
    encoder.Integer(transaction.shortcuts.desktopExists ? 1 : 0);
    if (Exists(journal))
    {
        FileHandle existing(CreateFileW(journal.c_str(), GENERIC_READ, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        ValidateJournalHandle(existing.Get());
    }
    {
        // OPEN_ALWAYS, inspect, then truncate: never truncate a hardlink target.
        FileHandle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
            OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH, nullptr));
        ValidateJournalHandle(file.Get());
        if (!SetEndOfFile(file.Get())) ThrowLastError("无法准备安装恢复记录");
        DWORD written = 0;
        if (!WriteFile(file.Get(), encoder.data.data(), static_cast<DWORD>(encoder.data.size()),
                &written, nullptr) || written != encoder.data.size() || !FlushFileBuffers(file.Get()))
            ThrowLastError("无法持久保存安装恢复记录");
    }
    if (!MoveFileExW(temporary.c_str(), journal.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        ThrowLastError("无法提交安装恢复记录");
}

void RecoverMaintenanceTransaction(const ProductPaths& paths, const MaintenanceRecoveryActions& actions)
{
    if (!HasMaintenanceTransaction(paths)) return;
    auto transaction = ReadTransaction(paths);
    const auto& dirs = transaction.directories;
    const auto clean = [&](const std::filesystem::path& directory, InstallerOwnedDirectoryKind kind) {
        RemoveInstallerWorkingDirectory(directory, paths, kind);
    };
    if (transaction.phase == MaintenancePhase::Removing)
    {
        if (Exists(paths.installRoot))
        {
            if (Exists(dirs.removalRoot))
                throw std::runtime_error("卸载恢复发现程序目录与清理目录同时存在，已停止以保护文件。");
            MoveDirectory(paths.installRoot, dirs.removalRoot);
        }
        if (!actions.removeMetadata) throw std::logic_error("缺少卸载恢复操作。");
        actions.removeMetadata();
        clean(dirs.removalRoot, InstallerOwnedDirectoryKind::RemovalStaging);
    }
    else if (transaction.phase == MaintenancePhase::Committed)
    {
        if (!Exists(paths.installRoot))
            throw std::runtime_error("已提交的安装目录缺失，备份已保留，请重新运行安装器或联系支持。");
        clean(dirs.backupRoot, InstallerOwnedDirectoryKind::Backup);
        clean(dirs.stagingRoot, InstallerOwnedDirectoryKind::InstallStaging);
        clean(dirs.removalRoot, InstallerOwnedDirectoryKind::RemovalStaging);
    }
    else
    {
        if (transaction.phase == MaintenancePhase::Switching)
        {
            if (transaction.hadInstallation)
            {
                if (Exists(dirs.backupRoot))
                {
                    if (Exists(paths.installRoot))
                    {
                        if (Exists(dirs.removalRoot))
                            throw std::runtime_error("回滚清理目录已存在，已停止以保护旧版本。");
                        MoveDirectory(paths.installRoot, dirs.removalRoot);
                    }
                    MoveDirectory(dirs.backupRoot, paths.installRoot);
                }
                else if (!Exists(paths.installRoot))
                    throw std::runtime_error("回滚所需的旧版本和备份均不可用，恢复记录已保留。");
            }
            else if (Exists(paths.installRoot))
            {
                if (Exists(dirs.removalRoot))
                    throw std::runtime_error("回滚清理目录已存在，已停止以保护文件。");
                MoveDirectory(paths.installRoot, dirs.removalRoot);
            }
            transaction.phase = MaintenancePhase::RestoringMetadata;
            SaveMaintenanceTransaction(paths, transaction);
        }
        if (transaction.phase == MaintenancePhase::RestoringMetadata)
        {
            if (!actions.restoreMetadata) throw std::logic_error("缺少安装回滚操作。");
            actions.restoreMetadata(transaction);
        }
        clean(dirs.stagingRoot, InstallerOwnedDirectoryKind::InstallStaging);
        clean(dirs.removalRoot, InstallerOwnedDirectoryKind::RemovalStaging);
    }
    DeleteJournal(paths);
}

MaintenanceRecoveryActions ProductMaintenanceRecoveryActions(const ProductPaths& paths)
{
    return {
        [paths](const MaintenanceTransaction& transaction) {
            RestoreInstalledAppRegistryStrict(transaction.registry);
            RestoreProductShortcutsStrict(paths, transaction.shortcuts);
        },
        [paths] {
            RemoveProductShortcuts(paths);
            DeleteAutoStartupEntry();
            DeleteInstalledAppRegistry();
        }};
}

std::uint64_t MeasurePreservedAsr(const ProductPaths& paths)
{
    std::uint64_t total = 0;
    VisitAsr(paths, [&](const auto& item, bool directory, const auto&) {
        if (directory) return;
        const auto size = item.file_size();
        if (size > std::numeric_limits<std::uint64_t>::max() - total)
            throw std::overflow_error("语音组件大小超出支持范围。");
        total += size;
    });
    return total;
}

void PreserveInstalledAsr(const ProductPaths& paths, const std::filesystem::path& staging,
    const ReleaseManifest* managedBase)
{
    if (ValidateInstallerOwnedDirectory(staging, paths.localAppData)
        != InstallerOwnedDirectoryKind::InstallStaging)
        throw std::invalid_argument("语音组件的保留目标不安全。");
    std::optional<ReleaseManifest> installedManifest;
    if (!managedBase && Exists(paths.installRoot / ReleaseManifestFileName))
    {
        // A full package can repair a broken baseline. Use valid ownership
        // metadata to respect deleted shipped ASR files, but do not make a
        // missing/corrupt old manifest prevent full-package repair.
        try
        {
            installedManifest = ReadReleaseManifest(paths.installRoot / ReleaseManifestFileName);
            managedBase = &*installedManifest;
        }
        catch (const std::exception&) {}
    }
    const auto target = staging / L"runtime" / L"asr";
    // Validate intermediate components even when the old tree is empty.
    for (const auto& parent : {staging / L"runtime", target})
        if (Exists(parent)) RequireSafeItem(parent, true);
    VisitAsr(paths, [&](const auto& item, bool directory, const auto& relative) {
        if (!directory && managedBase)
        {
            const auto installedRelative = EncodePayloadPathUtf8(std::filesystem::path(L"runtime/asr") / relative);
            const auto managed = std::lower_bound(managedBase->files.begin(), managedBase->files.end(), installedRelative,
                [](const auto& file, const auto& path) { return ReleasePathLess(file.path, path); });
            if (managed != managedBase->files.end()
                && !ReleasePathLess(installedRelative, managed->path)) return;
        }
        const auto destination = target / relative;
        if (Exists(destination))
        {
            RequireSafeItem(destination, directory);
            return; // Package files always win; never overwrite a shipped DLL/model.
        }
        std::filesystem::create_directories(destination.parent_path());
        if (directory) std::filesystem::create_directory(destination);
        else
        {
            std::filesystem::copy_file(item.path(), destination);
            // Only the newly created staging copy must be writable for the
            // durability barrier and future product cleanup; leave the source
            // model's bytes and attributes untouched until commit.
            const DWORD attributes = GetFileAttributesW(destination.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES)
                ThrowLastError("无法检查已保留的语音文件");
            if ((attributes & FILE_ATTRIBUTE_READONLY) != 0
                && !SetFileAttributesW(destination.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY))
                ThrowLastError("无法准备已保留的语音文件");
        }
    });
}

void FlushPreparedPayload(const ProductPaths& paths, const std::filesystem::path& staging)
{
    if (ValidateInstallerOwnedDirectory(staging, paths.localAppData)
        != InstallerOwnedDirectoryKind::InstallStaging)
        throw std::invalid_argument("安装文件的保存目标不安全。");
    RequireSafeItem(staging, true);
    for (const auto& item : std::filesystem::recursive_directory_iterator(staging))
    {
        const bool directory = item.is_directory();
        RequireSafeItem(item.path(), directory);
        if (directory) continue;
        if (!item.is_regular_file())
            throw std::runtime_error("安装暂存目录包含不支持的文件类型。");
        FileHandle file(CreateFileW(item.path().c_str(), GENERIC_WRITE, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr),
            "无法保存安装文件，请关闭占用该文件的程序后重试");
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(file.Get(), &info))
            ThrowLastError("无法确认待保存的安装文件");
        if (GetFileType(file.Get()) != FILE_TYPE_DISK
            || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0
            || info.nNumberOfLinks != 1)
            throw std::runtime_error("待保存的安装文件不能是目录、重解析点或硬链接。");
        if (!FlushFileBuffers(file.Get()))
            ThrowLastError("无法将安装文件保存到磁盘，旧版本已保留");
    }
}

void RequireInstallationSpace(const ProductPaths& paths, std::uint64_t payloadBytes,
    std::uint64_t preservedBytes, std::uint64_t fileCount)
{
    ValidateInstallRoot(paths.installRoot, paths.localAppData);
    // Existing installation remains in place during extraction, so available
    // space must hold the complete new tree plus copied local ASR resources.
    constexpr std::uint64_t Margin = 64ULL * 1024ULL * 1024ULL;
    std::array<wchar_t, MAX_PATH> volumeRoot{};
    if (!GetVolumePathNameW(paths.installParent.c_str(), volumeRoot.data(),
            static_cast<DWORD>(volumeRoot.size())))
        ThrowLastError("无法检查安装磁盘卷");
    DWORD sectorsPerCluster = 0, bytesPerSector = 0, freeClusters = 0, clusters = 0;
    if (!GetDiskFreeSpaceW(volumeRoot.data(), &sectorsPerCluster, &bytesPerSector,
            &freeClusters, &clusters))
        ThrowLastError("无法检查安装磁盘的分配单位");
    const std::uint64_t perFileAllowance =
        static_cast<std::uint64_t>(sectorsPerCluster) * bytesPerSector;
    if (perFileAllowance == 0) throw std::runtime_error("磁盘分配单位无效。");
    VisitAsr(paths, [&](const auto&, bool directory, const auto&) {
        if (!directory)
        {
            if (fileCount == std::numeric_limits<std::uint64_t>::max())
                throw std::overflow_error("语音文件数量超出支持范围。");
            ++fileCount;
        }
    });
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    if (payloadBytes > maximum - preservedBytes
        || payloadBytes + preservedBytes > maximum - Margin
        || fileCount > (maximum - payloadBytes - preservedBytes - Margin) / perFileAllowance)
        throw std::overflow_error("安装所需空间超出支持范围。");
    const auto required = payloadBytes + preservedBytes + Margin + fileCount * perFileAllowance;
    ULARGE_INTEGER available{};
    if (!GetDiskFreeSpaceExW(paths.installParent.c_str(), &available, nullptr, nullptr))
        ThrowLastError("无法检查目标磁盘的可用空间");
    if (available.QuadPart < required)
        throw std::runtime_error("安装磁盘空间不足。需要至少 "
            + std::to_string(required / (1024ULL * 1024ULL)
                + (required % (1024ULL * 1024ULL) != 0 ? 1 : 0))
            + " MiB 可用空间，请清理后重试。");
}
}
