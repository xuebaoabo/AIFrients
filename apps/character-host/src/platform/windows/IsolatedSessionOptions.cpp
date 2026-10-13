#include "platform/windows/IsolatedSessionOptions.h"

#include <Windows.h>

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace
{
constexpr std::wstring_view kRootArgument = L"--isolated-data-root";
constexpr std::wstring_view kCheckArgument = L"--isolated-startup-check";
constexpr std::wstring_view kResourceCheckArgument = L"--isolated-resource-check";
constexpr std::wstring_view kDisplayCheckArgument = L"--isolated-display-check";
constexpr std::wstring_view kCharacterSessionArgument = L"--isolated-character-session";
constexpr std::wstring_view kCompanionHubArgument = L"--isolated-companion-hub";
constexpr std::wstring_view kLockFilename = L".session.lock";

[[noreturn]] void Fail(const char* message)
{
    throw std::invalid_argument(message);
}

[[noreturn]] void FailWindows(const char* operation, DWORD error)
{
    throw std::system_error(
        static_cast<int>(error), std::system_category(), operation);
}

bool EqualIgnoringCase(std::wstring_view left, std::wstring_view right)
{
    if (left.size() != right.size()
        || left.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
    {
        return false;
    }
    return CompareStringOrdinal(
        left.data(), static_cast<int>(left.size()),
        right.data(), static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

bool IsReservedComponent(std::wstring_view component)
{
    const auto stem = component.substr(0, component.find(L'.'));
    if (EqualIgnoringCase(stem, L"CON") || EqualIgnoringCase(stem, L"PRN")
        || EqualIgnoringCase(stem, L"AUX") || EqualIgnoringCase(stem, L"NUL")
        || EqualIgnoringCase(stem, L"CONIN$") || EqualIgnoringCase(stem, L"CONOUT$"))
    {
        return true;
    }
    return stem.size() == 4
        && (EqualIgnoringCase(stem.substr(0, 3), L"COM")
            || EqualIgnoringCase(stem.substr(0, 3), L"LPT"))
        && ((stem[3] >= L'0' && stem[3] <= L'9')
            || stem[3] == L'\u00B9' || stem[3] == L'\u00B2' || stem[3] == L'\u00B3');
}

std::filesystem::path NormalizeDrivePath(const std::filesystem::path& path)
{
    std::wstring value = path.native();
    std::replace(value.begin(), value.end(), L'/', L'\\');
    const bool driveLetter = !value.empty()
        && ((value[0] >= L'A' && value[0] <= L'Z')
            || (value[0] >= L'a' && value[0] <= L'z'));
    if (value.size() < 3 || !driveLetter || value[1] != L':'
        || value[2] != L'\\' || value.find(L'\0') != std::wstring::npos)
    {
        Fail("Isolation requires an explicit absolute local drive path.");
    }

    for (std::size_t start = 3; start < value.size();)
    {
        const auto end = value.find(L'\\', start);
        const std::wstring_view component(value.data() + start,
            (end == std::wstring::npos ? value.size() : end) - start);
        if (component == L"..")
        {
            Fail("Parent traversal is not allowed in isolation paths.");
        }
        if (!component.empty() && component != L".")
        {
            if (component.back() == L'.' || component.back() == L' '
                || component.find_first_of(L"<>:\"|?*") != std::wstring_view::npos
                || IsReservedComponent(component)
                || std::any_of(component.begin(), component.end(),
                    [](wchar_t character) { return character < L' '; }))
            {
                Fail("Win32 aliases and device names are not isolation paths.");
            }
        }
        if (end == std::wstring::npos)
        {
            break;
        }
        start = end + 1;
    }

    value = std::filesystem::path(value).lexically_normal().native();
    while (value.size() > 3 && value.back() == L'\\')
    {
        value.pop_back();
    }
    const std::wstring driveRoot = value.substr(0, 3);
    const UINT type = GetDriveTypeW(driveRoot.c_str());
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE
        && type != DRIVE_RAMDISK && type != DRIVE_CDROM)
    {
        Fail("Isolation requires a local drive, excluding network drives.");
    }
    return std::filesystem::path(value);
}

bool IsStrictChildOf(
    const std::filesystem::path& candidate,
    const std::filesystem::path& base)
{
    const auto& candidateValue = candidate.native();
    const auto& baseValue = base.native();
    return candidateValue.size() > baseValue.size() + 1
        && EqualIgnoringCase(
            std::wstring_view(candidateValue).substr(0, baseValue.size()), baseValue)
        && candidateValue[baseValue.size()] == L'\\';
}

std::optional<DWORD> ReadAttributes(const std::filesystem::path& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES)
    {
        return attributes;
    }
    const DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
    {
        return std::nullopt;
    }
    FailWindows("Cannot inspect an isolation path", error);
}

void RequireDirectory(DWORD attributes)
{
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        Fail("Reparse points are not permitted in isolation paths.");
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
    {
        Fail("An isolation directory component is an existing file.");
    }
}

// Check from the drive root as well, so an allowed base cannot be reached through
// a junction above it. Missing suffixes are inspected again while being created.
void ValidateExistingDirectoryChain(const std::filesystem::path& path)
{
    auto current = path.root_path();
    if (const auto attributes = ReadAttributes(current))
    {
        RequireDirectory(*attributes);
    }
    else
    {
        Fail("The isolation drive root does not exist.");
    }
    for (const auto& component : path.relative_path())
    {
        current /= component;
        const auto attributes = ReadAttributes(current);
        if (!attributes)
        {
            return;
        }
        RequireDirectory(*attributes);
    }
}

bool HasProjectSentinels(const std::filesystem::path& directory)
{
    const auto cmake = ReadAttributes(directory / L"CMakeLists.txt");
    if (!cmake)
    {
        return false;
    }
    if ((*cmake & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        Fail("A project sentinel must not be a reparse point.");
    }
    if ((*cmake & FILE_ATTRIBUTE_DIRECTORY) != 0)
    {
        return false;
    }
    const auto apps = ReadAttributes(directory / L"apps");
    if (!apps)
    {
        return false;
    }
    RequireDirectory(*apps);
    const auto host = ReadAttributes(directory / L"apps" / L"character-host");
    if (!host)
    {
        return false;
    }
    RequireDirectory(*host);
    return true;
}

struct ValidatedRoot final
{
    std::filesystem::path root;
    std::filesystem::path anchor;
    std::filesystem::path base;
};

ValidatedRoot ValidateRoot(
    const std::filesystem::path& requestedRoot,
    const std::filesystem::path& executablePath)
{
    const auto root = NormalizeDrivePath(requestedRoot);
    const auto executable = NormalizeDrivePath(executablePath);
    const auto installRoot = executable.parent_path();
    if (installRoot.empty() || executable.filename().empty())
    {
        Fail("The executable path must include an executable filename.");
    }
    const auto installBase = installRoot / L"isolated-data";
    if (EqualIgnoringCase(root.native(), installBase.native()))
    {
        Fail("The isolation base itself cannot be used as a profile root.");
    }
    if (IsStrictChildOf(root, installBase))
    {
        ValidateExistingDirectoryChain(root);
        return {root, installRoot, installBase};
    }

    ValidateExistingDirectoryChain(installRoot);
    for (auto ancestor = installRoot; !ancestor.empty();)
    {
        if (HasProjectSentinels(ancestor))
        {
            // The nearest project is authoritative. Never continue upward to
            // broaden this request to a different ancestor project.
            const auto validationBase = ancestor / L"output" / L"validation";
            if (!IsStrictChildOf(root, validationBase))
            {
                Fail("The root is outside this project's isolation directories.");
            }
            ValidateExistingDirectoryChain(root);
            return {root, ancestor, validationBase};
        }
        const auto parent = ancestor.parent_path();
        if (parent == ancestor)
        {
            break;
        }
        ancestor = parent;
    }
    Fail("The root is outside the installation's isolation directory.");
}

class NativeHandle final
{
public:
    explicit NativeHandle(HANDLE handle) noexcept : handle_(handle) {}
    ~NativeHandle()
    {
        if (handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr)
        {
            CloseHandle(handle_);
        }
    }
    NativeHandle(const NativeHandle&) = delete;
    NativeHandle& operator=(const NativeHandle&) = delete;
    [[nodiscard]] HANDLE Get() const noexcept { return handle_; }
    [[nodiscard]] HANDLE Release() noexcept
    {
        const HANDLE result = handle_;
        handle_ = nullptr;
        return result;
    }

private:
    HANDLE handle_;
};

void ValidateHandlePath(HANDLE handle, const std::filesystem::path& expected)
{
    const DWORD length = GetFinalPathNameByHandleW(
        handle, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length == 0)
    {
        FailWindows("Cannot resolve an isolation handle", GetLastError());
    }
    std::wstring finalPath(length, L'\0');
    const DWORD written = GetFinalPathNameByHandleW(
        handle, finalPath.data(), length, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (written == 0 || written >= length)
    {
        FailWindows("Cannot resolve an isolation handle", written == 0
            ? GetLastError() : ERROR_INSUFFICIENT_BUFFER);
    }
    finalPath.resize(written);
    if (finalPath.starts_with(L"\\\\?\\"))
    {
        finalPath.erase(0, 4);
    }
    while (finalPath.size() > 3 && finalPath.back() == L'\\')
    {
        finalPath.pop_back();
    }
    if (!EqualIgnoringCase(finalPath, expected.native()))
    {
        Fail("An isolation handle resolved outside its explicit path.");
    }
}

void ValidateHandle(
    HANDLE handle, const std::filesystem::path& path, bool directory)
{
    BY_HANDLE_FILE_INFORMATION information{};
    if (!GetFileInformationByHandle(handle, &information))
    {
        FailWindows("Cannot inspect an isolation handle", GetLastError());
    }
    if ((information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0
        || ((information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            != directory
        || GetFileType(handle) != FILE_TYPE_DISK
        || (!directory && information.nNumberOfLinks != 1))
    {
        Fail("Isolation handles must refer to ordinary unredirected entries.");
    }
    ValidateHandlePath(handle, path);
}

void PinDirectory(
    const std::filesystem::path& directory, std::vector<void*>& handles)
{
    NativeHandle handle(CreateFileW(
        directory.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr));
    if (handle.Get() == INVALID_HANDLE_VALUE)
    {
        FailWindows("Cannot pin an isolation directory", GetLastError());
    }
    ValidateHandle(handle.Get(), directory, true);
    handles.push_back(handle.Get());
    (void)handle.Release();
}

void VerifyRequestedRootIdentity(
    HANDLE pinnedRoot, const std::filesystem::path& requestedRoot)
{
    // An ordinal ignore-case comparison is insufficient on case-sensitive NTFS.
    // Inspect directory metadata before reading any requested profile content.
    NativeHandle requested(CreateFileW(requestedRoot.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (requested.Get() == INVALID_HANDLE_VALUE)
    {
        FailWindows("Cannot verify the requested isolation root", GetLastError());
    }
    ValidateHandle(requested.Get(), requestedRoot, true);
    BY_HANDLE_FILE_INFORMATION pinnedInformation{};
    BY_HANDLE_FILE_INFORMATION requestedInformation{};
    if (!GetFileInformationByHandle(pinnedRoot, &pinnedInformation)
        || !GetFileInformationByHandle(requested.Get(), &requestedInformation))
    {
        FailWindows("Cannot compare isolation directory identities", GetLastError());
    }
    if (pinnedInformation.dwVolumeSerialNumber != requestedInformation.dwVolumeSerialNumber
        || pinnedInformation.nFileIndexHigh != requestedInformation.nFileIndexHigh
        || pinnedInformation.nFileIndexLow != requestedInformation.nFileIndexLow)
    {
        Fail("The requested isolation path aliases a different physical directory.");
    }
    // This checks startup identity. Subsequent string-path access is not a
    // race-free sandbox against externally replaced ordinary profile files.
}

void CreateAndPinDirectoryChain(
    const ValidatedRoot& validated, std::vector<void*>& handles)
{
    // The executable's installation or nearest project anchor must already
    // exist. Only the explicitly allowed isolation suffix is created.
    PinDirectory(validated.anchor, handles);
    auto current = validated.anchor;
    const auto profileSuffix = validated.root.native().substr(validated.base.native().size() + 1);
    const auto pinnedRootPath = validated.base / std::filesystem::path(profileSuffix);
    auto suffixStart = current.native().size();
    if (current.native().back() != L'\\')
    {
        ++suffixStart;
    }
    const auto suffix = pinnedRootPath.native().substr(suffixStart);
    for (const auto& component : std::filesystem::path(suffix))
    {
        current /= component;
        if (!CreateDirectoryW(current.c_str(), nullptr))
        {
            const DWORD error = GetLastError();
            if (error != ERROR_ALREADY_EXISTS)
            {
                FailWindows("Cannot create an isolation directory", error);
            }
        }
        PinDirectory(current, handles);
    }
    ValidateExistingDirectoryChain(validated.root);
}

class DirectoryEnumeration final
{
public:
    explicit DirectoryEnumeration(HANDLE handle) noexcept : handle_(handle) {}
    ~DirectoryEnumeration()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
        {
            FindClose(handle_);
        }
    }
    DirectoryEnumeration(const DirectoryEnumeration&) = delete;
    DirectoryEnumeration& operator=(const DirectoryEnumeration&) = delete;

private:
    HANDLE handle_;
};

template <typename Callback>
void EnumerateDirectory(const std::filesystem::path& directory, Callback callback)
{
    WIN32_FIND_DATAW entry{};
    const HANDLE raw = FindFirstFileW((directory / L"*").c_str(), &entry);
    DirectoryEnumeration enumeration(raw);
    if (raw == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND)
        {
            return;
        }
        FailWindows("Cannot inspect an isolation directory's entries", error);
    }
    do
    {
        const std::wstring_view name(entry.cFileName);
        if (name != L"." && name != L"..")
        {
            callback(name, entry.dwFileAttributes);
        }
    } while (FindNextFileW(raw, &entry));
    const DWORD error = GetLastError();
    if (error != ERROR_NO_MORE_FILES)
    {
        FailWindows("Cannot finish inspecting isolation entries", error);
    }
}

bool HasEntries(const std::filesystem::path& root, bool ignoreOwnedLock)
{
    bool found = false;
    EnumerateDirectory(root, [&](std::wstring_view name, DWORD)
    {
        if (!ignoreOwnedLock || !EqualIgnoringCase(name, kLockFilename))
        {
            found = true;
        }
    });
    return found;
}

HANDLE OpenValidatedMarker(const std::filesystem::path& marker)
{
    const auto attributes = ReadAttributes(marker);
    if (!attributes)
    {
        return nullptr;
    }
    if ((*attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0)
    {
        Fail("An isolated profile marker must be an ordinary file.");
    }
    NativeHandle handle(CreateFileW(
        marker.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (handle.Get() == INVALID_HANDLE_VALUE)
    {
        FailWindows("Cannot read the isolated profile marker", GetLastError());
    }
    ValidateHandle(handle.Get(), marker, false);
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(handle.Get(), &length))
    {
        FailWindows("Cannot measure the isolated profile marker", GetLastError());
    }
    if (length.QuadPart != static_cast<LONGLONG>(kIsolatedProfileMarkerContent.size()))
    {
        Fail("The isolated profile marker has an unsupported format.");
    }
    std::string content(kIsolatedProfileMarkerContent.size(), '\0');
    DWORD bytesRead = 0;
    if (!ReadFile(handle.Get(), content.data(), static_cast<DWORD>(content.size()),
        &bytesRead, nullptr))
    {
        FailWindows("Cannot read the isolated profile marker", GetLastError());
    }
    if (bytesRead != content.size() || content != kIsolatedProfileMarkerContent)
    {
        Fail("The isolated profile marker is not recognized.");
    }
    return handle.Release();
}

void CreateMarker(const std::filesystem::path& marker)
{
    NativeHandle handle(CreateFileW(
        marker.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (handle.Get() == INVALID_HANDLE_VALUE)
    {
        FailWindows("Cannot create an isolated profile marker", GetLastError());
    }
    ValidateHandle(handle.Get(), marker, false);
    DWORD bytesWritten = 0;
    if (!WriteFile(handle.Get(), kIsolatedProfileMarkerContent.data(),
        static_cast<DWORD>(kIsolatedProfileMarkerContent.size()), &bytesWritten,
        nullptr))
    {
        FailWindows("Cannot write an isolated profile marker", GetLastError());
    }
    if (bytesWritten != kIsolatedProfileMarkerContent.size())
    {
        FailWindows("Cannot finish writing an isolated profile marker", ERROR_WRITE_FAULT);
    }
    if (!FlushFileBuffers(handle.Get()))
    {
        FailWindows("Cannot flush an isolated profile marker", GetLastError());
    }
}

HANDLE OpenSessionLock(const std::filesystem::path& lockPath)
{
    if (const auto attributes = ReadAttributes(lockPath))
    {
        if ((*attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0)
        {
            Fail("The isolated session lock must be an ordinary file.");
        }
    }
    NativeHandle handle(CreateFileW(
        lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (handle.Get() == INVALID_HANDLE_VALUE)
    {
        FailWindows("Cannot acquire the isolated session lock", GetLastError());
    }
    ValidateHandle(handle.Get(), lockPath, false);
    return handle.Release();
}

void RejectProfileReparseEntries(
    const std::filesystem::path& root, std::vector<void*>& handles)
{
    std::vector<std::filesystem::path> pending{root};
    while (!pending.empty())
    {
        const auto directory = pending.back();
        pending.pop_back();
        EnumerateDirectory(directory, [&](std::wstring_view name, DWORD attributes)
        {
            if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            {
                Fail("Reparse entries are not permitted inside an isolated profile.");
            }
            const auto child = directory / std::wstring(name);
            const auto currentAttributes = ReadAttributes(child);
            if (!currentAttributes
                || (*currentAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            {
                Fail("An isolated profile entry changed during validation.");
            }
            if ((*currentAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            {
                PinDirectory(child, handles);
                pending.push_back(child);
            }
            else if (!(EqualIgnoringCase(directory.native(), root.native())
                && (EqualIgnoringCase(name, kIsolatedProfileMarkerFilename)
                    || EqualIgnoringCase(name, kLockFilename))))
            {
                // Hardlinks can redirect ordinary data without a reparse bit.
                // Inspect metadata only, and release this handle immediately
                // so normal atomic replacement of isolated data remains usable.
                NativeHandle file(CreateFileW(child.c_str(), FILE_READ_ATTRIBUTES,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
                if (file.Get() == INVALID_HANDLE_VALUE)
                {
                    FailWindows("Cannot inspect an isolated profile file", GetLastError());
                }
                ValidateHandle(file.Get(), child, false);
            }
        });
    }
}
}

HostLaunchOptions ParseHostLaunchOptions(
    const std::vector<std::wstring>& arguments,
    const std::filesystem::path& executablePath)
{
    const bool isolationRequested = std::any_of(
        arguments.begin(), arguments.end(), [](const std::wstring& argument)
        {
            constexpr std::wstring_view prefix = L"--isolated";
            return argument.size() >= prefix.size()
                && EqualIgnoringCase(std::wstring_view(argument).substr(0, prefix.size()), prefix);
        });
    if (!isolationRequested)
    {
        return {};
    }

    HostLaunchOptions options;
    for (std::size_t index = 0; index < arguments.size(); ++index)
    {
        const auto& argument = arguments[index];
        if (argument == kRootArgument)
        {
            if (options.isolatedDataRoot)
            {
                Fail("The isolated data root option must not be repeated.");
            }
            if (index + 1 >= arguments.size() || arguments[index + 1].empty()
                || arguments[index + 1].starts_with(L"--"))
            {
                Fail("The isolated data root option requires a path value.");
            }
            options.isolatedDataRoot = std::filesystem::path(arguments[++index]);
        }
        else if (argument == kCheckArgument)
        {
            if (options.isolatedStartupCheck)
            {
                Fail("The isolated startup check option must not be repeated.");
            }
            options.isolatedStartupCheck = true;
        }
        else if (argument == kResourceCheckArgument)
        {
            if (options.isolatedResourceCheck)
                Fail("The isolated resource check option must not be repeated.");
            options.isolatedResourceCheck = true;
        }
        else if (argument == kCharacterSessionArgument)
        {
            if (options.isolatedCharacterSession) Fail("The isolated character session must not be repeated.");
            options.isolatedCharacterSession = true;
        }
        else if (argument == kCompanionHubArgument)
        {
            if (options.isolatedCompanionHub) Fail("The companion hub option must not be repeated.");
            options.isolatedCompanionHub = true;
        }
        else if (argument == kDisplayCheckArgument)
        {
            if (options.isolatedDisplayCheck)
                Fail("The isolated display check option must not be repeated.");
            options.isolatedDisplayCheck = true;
        }
        else
        {
            Fail("Unknown arguments are not permitted in an isolated launch.");
        }
    }
    if (!options.isolatedDataRoot)
    {
        Fail("The isolated startup check requires an explicit isolated data root.");
    }
    options.isolatedDataRoot = ValidateRoot(
        *options.isolatedDataRoot, executablePath).root;
    if (options.isolatedCompanionHub && !options.isolatedCharacterSession)
        Fail("The companion hub requires an explicit isolated character session.");
    // Resource checks inherit the same hidden startup and shutdown boundaries.
    if (options.isolatedCharacterSession && (options.isolatedStartupCheck || options.isolatedResourceCheck || options.isolatedDisplayCheck))
        Fail("Interactive character sessions cannot be combined with bounded startup checks.");
    if (options.isolatedResourceCheck || options.isolatedDisplayCheck) options.isolatedStartupCheck = true;
    return options;
}

IsolatedSessionLock::IsolatedSessionLock(
    const HostLaunchOptions& options,
    const std::filesystem::path& executablePath)
{
    if (!options.IsIsolated())
    {
        Fail("An isolated session lock requires an explicit isolated data root.");
    }
    const auto validated = ValidateRoot(*options.isolatedDataRoot, executablePath);
    dataRoot_ = validated.root;
    try
    {
        CreateAndPinDirectoryChain(validated, directoryHandles_);
        const auto rootDirectoryHandle = directoryHandles_.back();
        VerifyRequestedRootIdentity(rootDirectoryHandle, dataRoot_);
        const auto marker = dataRoot_ / std::wstring(kIsolatedProfileMarkerFilename);
        markerHandle_ = OpenValidatedMarker(marker);
        if (!markerHandle_ && HasEntries(dataRoot_, false))
        {
            Fail("An existing nonempty directory without an isolation marker is refused.");
        }
        if (markerHandle_)
        {
            // Refuse redirected existing profiles before adding a lock file.
            RejectProfileReparseEntries(dataRoot_, directoryHandles_);
        }
        lockHandle_ = OpenSessionLock(dataRoot_ / std::wstring(kLockFilename));
        if (!markerHandle_)
        {
            // A concurrent initializer may have completed before we acquired
            // its lock. Otherwise only our already-held lock may be present.
            markerHandle_ = OpenValidatedMarker(marker);
            if (!markerHandle_)
            {
                if (HasEntries(dataRoot_, true))
                {
                    Fail("An unmarked directory changed before initialization.");
                }
                CreateMarker(marker);
                markerHandle_ = OpenValidatedMarker(marker);
                if (!markerHandle_)
                {
                    Fail("The newly created isolation marker disappeared.");
                }
            }
        }
        RejectProfileReparseEntries(dataRoot_, directoryHandles_);
        ValidateExistingDirectoryChain(dataRoot_);
        ValidateHandlePath(rootDirectoryHandle, dataRoot_);
        ValidateHandlePath(markerHandle_, marker);
        ValidateHandlePath(lockHandle_, dataRoot_ / std::wstring(kLockFilename));
    }
    catch (...)
    {
        CloseHandles();
        throw;
    }
}

IsolatedSessionLock::~IsolatedSessionLock()
{
    CloseHandles();
}

void IsolatedSessionLock::CloseHandles() noexcept
{
    if (lockHandle_)
    {
        CloseHandle(lockHandle_);
        lockHandle_ = nullptr;
    }
    if (markerHandle_)
    {
        CloseHandle(markerHandle_);
        markerHandle_ = nullptr;
    }
    for (auto handle = directoryHandles_.rbegin(); handle != directoryHandles_.rend(); ++handle)
    {
        CloseHandle(*handle);
    }
    directoryHandles_.clear();
}
