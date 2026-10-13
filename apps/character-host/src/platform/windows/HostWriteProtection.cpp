#include "platform/windows/HostWriteProtection.h"

#include <stdexcept>
#include <string>
#include <system_error>

namespace aifriends::platform
{
namespace
{
class NativeHandle final
{
public:
    explicit NativeHandle(HANDLE value) noexcept : value_(value) {}
    ~NativeHandle()
    {
        if (value_ && value_ != INVALID_HANDLE_VALUE) CloseHandle(value_);
    }
    NativeHandle(const NativeHandle&) = delete;
    NativeHandle& operator=(const NativeHandle&) = delete;
    [[nodiscard]] HANDLE Get() const noexcept { return value_; }
    [[nodiscard]] HANDLE Release() noexcept
    { const auto value = value_; value_ = nullptr; return value; }

private:
    HANDLE value_;
};

[[noreturn]] void WindowsFailure(const char* message, DWORD error)
{
    throw std::system_error(static_cast<int>(error), std::system_category(), message);
}

BY_HANDLE_FILE_INFORMATION Information(HANDLE handle)
{
    BY_HANDLE_FILE_INFORMATION result{};
    if (!GetFileInformationByHandle(handle, &result))
        WindowsFailure("Could not inspect the profile write protection", GetLastError());
    if (GetFileType(handle) != FILE_TYPE_DISK)
        throw std::runtime_error("Profile write protection requires an ordinary filesystem object.");
    return result;
}

std::filesystem::path PhysicalPath(HANDLE handle)
{
    constexpr DWORD flags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
    const DWORD required = GetFinalPathNameByHandleW(handle, nullptr, 0, flags);
    if (!required) WindowsFailure("Could not resolve the profile directory", GetLastError());
    if (required > 32768)
        throw std::runtime_error("The profile write-protection path is too long.");
    std::wstring path(required, L'\0');
    const DWORD written = GetFinalPathNameByHandleW(handle, path.data(), required, flags);
    if (!written) WindowsFailure("Could not resolve the profile directory", GetLastError());
    if (written >= required)
        throw std::runtime_error("The profile directory changed while being resolved.");
    path.resize(written);
    // Preserve ordinary short DOS/UNC paths for existing shell and profile
    // consumers. Long paths retain the extended prefix required for file I/O.
    if (path.starts_with(L"\\\\?\\UNC\\") && path.size() - 6 < MAX_PATH)
        path = L"\\\\" + path.substr(8);
    else if (path.starts_with(L"\\\\?\\") && path.size() > 6
        && path[5] == L':' && path[6] == L'\\' && path.size() - 4 < MAX_PATH)
        path.erase(0, 4);
    return std::filesystem::path(path);
}

NativeHandle PinDirectory(const std::filesystem::path& path)
{
    // Follow legitimate Known Folder redirection and directory aliases, but
    // pin the resolved directory itself against replacement or renaming.
    NativeHandle handle(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (handle.Get() == INVALID_HANDLE_VALUE)
        WindowsFailure("Could not pin the profile directory", GetLastError());
    if (!(Information(handle.Get()).dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        throw std::runtime_error("The profile root must be a directory.");
    return NativeHandle(handle.Release());
}

bool SameIdentity(const BY_HANDLE_FILE_INFORMATION& left,
    const BY_HANDLE_FILE_INFORMATION& right) noexcept
{
    return left.dwVolumeSerialNumber == right.dwVolumeSerialNumber
        && left.nFileIndexHigh == right.nFileIndexHigh
        && left.nFileIndexLow == right.nFileIndexLow;
}

bool IsProfileDirectory(const std::filesystem::path& path)
{
    if (path.empty() || !path.is_absolute() || path == path.root_path()) return false;
    // Classify without filesystem access. A UNC share is a root even though
    // std::filesystem treats its share name as part of relative_path().
    std::wstring name = path.native();
    for (auto& character : name) if (character == L'/') character = L'\\';
    if (name.starts_with(L"\\\\?\\UNC\\")) name = L"\\\\" + name.substr(8);
    else if (name.starts_with(L"\\\\?\\")) name.erase(0, 4);
    while (name.size() > 3 && name.back() == L'\\') name.pop_back();
    if (name.size() == 3 && name[1] == L':' && name[2] == L'\\') return false;
    if (name.starts_with(L"\\\\"))
    {
        const auto serverEnd = name.find(L'\\', 2);
        if (serverEnd == std::wstring::npos || serverEnd == 2) return false;
        const auto shareEnd = name.find(L'\\', serverEnd + 1);
        if (shareEnd == std::wstring::npos || shareEnd == serverEnd + 1
            || shareEnd + 1 >= name.size()) return false;
    }
    return true;
}
}

HANDLE AcquireRunningMarker(std::wstring_view name)
{
    if (name.empty() || name.size() >= MAX_PATH || name.find(L'\0') != std::wstring_view::npos)
        throw std::invalid_argument("The Host running marker name is invalid.");
    const std::wstring ownedName(name);
    NativeHandle handle(CreateMutexW(nullptr, FALSE, ownedName.c_str()));
    const DWORD error = GetLastError();
    if (!handle.Get()) WindowsFailure("Could not publish the Host running state", error);
    if (error == ERROR_ALREADY_EXISTS)
        throw std::runtime_error("已有小棉运行，请返回原窗口；为保护资料，不启动第二个写入实例。");
    return handle.Release();
}

HostProfileWriteLock::HostProfileWriteLock(const std::filesystem::path& dataRoot)
    : dataRoot_(dataRoot.lexically_normal())
{
    if (!IsProfileDirectory(dataRoot_))
        throw std::invalid_argument("A profile write lock requires an absolute profile directory.");
    std::filesystem::create_directories(dataRoot_);
    auto directory = PinDirectory(dataRoot_);
    const auto identity = Information(directory.Get());
    physicalDataRoot_ = PhysicalPath(directory.Get());
    if (!IsProfileDirectory(physicalDataRoot_))
        throw std::invalid_argument("The physical profile directory must not be a drive or share root.");

    // Opening through the pinned root's physical name makes all ordinary aliases
    // contend for the same file. OPEN_ALWAYS neither truncates nor writes it.
    const auto lockPath = physicalDataRoot_ / L".session.lock";
    NativeHandle lock(CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE,
        0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (lock.Get() == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION)
            throw std::runtime_error("这份小棉资料已由另一个会话使用。请退出该会话后重试；本次没有载入或修改资料。");
        WindowsFailure("Could not acquire the profile write lock", error);
    }
    const auto lockInformation = Information(lock.Get());
    if ((lockInformation.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        || lockInformation.nNumberOfLinks != 1)
        throw std::runtime_error("The profile session lock must be an ordinary file without links.");

    auto parent = PinDirectory(PhysicalPath(lock.Get()).parent_path());
    if (!SameIdentity(identity, Information(parent.Get())))
        throw std::runtime_error("The profile write lock resolved outside the pinned directory.");
    lockHandle_ = lock.Release();
    directoryHandle_ = directory.Release();
}

HostProfileWriteLock::~HostProfileWriteLock()
{
    if (lockHandle_) CloseHandle(lockHandle_);
    if (directoryHandle_) CloseHandle(directoryHandle_);
}
}
