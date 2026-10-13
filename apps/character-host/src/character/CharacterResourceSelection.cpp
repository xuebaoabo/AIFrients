#include "character/CharacterResourceSelection.h"
#include "character/CharacterAppearanceCatalog.h"
#include "memory/MemoryJson.h"
#include "tuning/RuntimeTuningStore.h"

#include <Windows.h>
#include <bcrypt.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <limits>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>

namespace CharacterResourceSelection
{
namespace
{
constexpr std::size_t MaximumChoiceBytes = 16 * 1024;
constexpr std::size_t MaximumConfigBytes = 2 * 1024 * 1024;

struct Handle final
{
    HANDLE value = INVALID_HANDLE_VALUE;
    Handle() = default;
    explicit Handle(HANDLE source) : value(source) {}
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(std::exchange(other.value, INVALID_HANDLE_VALUE)) {}
    Handle& operator=(Handle&& other) noexcept
    {
        if (this != &other)
        {
            if (value != INVALID_HANDLE_VALUE) CloseHandle(value);
            value = std::exchange(other.value, INVALID_HANDLE_VALUE);
        }
        return *this;
    }
};

BY_HANDLE_FILE_INFORMATION Info(HANDLE handle)
{
    BY_HANDLE_FILE_INFORMATION value{};
    if (!GetFileInformationByHandle(handle, &value)) throw std::runtime_error("Cannot inspect file identity");
    if (value.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) throw std::runtime_error("Reparse paths are not allowed");
    return value;
}

std::uint64_t Number(DWORD high, DWORD low) noexcept
{
    return static_cast<std::uint64_t>(high) << 32 | low;
}

std::string Identity(const BY_HANDLE_FILE_INFORMATION& value, bool includeTime)
{
    std::string result = std::to_string(value.dwVolumeSerialNumber) + ":"
        + std::to_string(Number(value.nFileIndexHigh, value.nFileIndexLow));
    if (includeTime) result += ":" + std::to_string(Number(value.ftLastWriteTime.dwHighDateTime,
        value.ftLastWriteTime.dwLowDateTime));
    return result;
}

std::string Hash(std::string_view bytes)
{
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    // The CNG hash object must outlive BCryptDestroyHash.
    std::vector<unsigned char> object;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        throw std::runtime_error("Cannot initialize SHA256");
    struct Cleanup final
    {
        BCRYPT_ALG_HANDLE* algorithm;
        BCRYPT_HASH_HANDLE* hash;
        ~Cleanup() { if (*hash) BCryptDestroyHash(*hash); if (*algorithm) BCryptCloseAlgorithmProvider(*algorithm, 0); }
    } cleanup{&algorithm, &hash};
    DWORD length = 0, written = 0;
    if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&length),
        sizeof(length), &written, 0) < 0) throw std::runtime_error("Cannot initialize SHA256 object");
    object.resize(length);
    if (BCryptCreateHash(algorithm, &hash, object.data(), length, nullptr, 0, 0) < 0)
        throw std::runtime_error("Cannot initialize SHA256 hash");
    if (bytes.size() > std::numeric_limits<ULONG>::max()) throw std::runtime_error("Hash input too large");
    if (BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
        static_cast<ULONG>(bytes.size()), 0) < 0) throw std::runtime_error("Cannot hash file");
    std::array<unsigned char, 32> digest{};
    if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0)
        throw std::runtime_error("Cannot finish SHA256");
    constexpr char digits[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(64);
    for (const auto value : digest) { result += digits[value >> 4]; result += digits[value & 15]; }
    return result;
}

struct Parents final
{
    std::filesystem::path path;
    std::vector<Handle> handles;
    explicit Parents(const std::filesystem::path& source)
    {
        if (!source.is_absolute() || source.root_name().wstring().starts_with(L"\\\\"))
            throw std::runtime_error("Only absolute local profile paths are allowed");
        for (const auto& part : source.relative_path())
        {
            const auto name = part.wstring();
            if (name.empty() || name == L"." || name == L".." || name.find(L':') != std::wstring::npos
                || name.back() == L'.' || name.back() == L' ')
                throw std::runtime_error("Unsafe profile path component");
        }
        path = source;
        auto current = source.root_path();
        const auto pin = [this](const std::filesystem::path& directory)
        {
            Handle handle(CreateFileW(directory.c_str(), FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
            if (handle.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Profile directory is unavailable");
            if (!(Info(handle.value).dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                throw std::runtime_error("Profile parent is not a directory");
            handles.push_back(std::move(handle));
        };
        pin(current);
        for (const auto& part : source.parent_path().relative_path()) { current /= part; pin(current); }
    }
    const Handle& Parent() const { return handles.back(); }
};

struct ReadResult final
{
    bool exists = false;
    std::string bytes;
    std::string token;
};

ReadResult Read(Parents& parents, std::size_t limit, bool missingDirectoryVersion)
{
    Handle handle(CreateFileW(parents.path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (handle.value == INVALID_HANDLE_VALUE)
    {
        const auto error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND) throw std::runtime_error("Profile file cannot be read safely");
        return {false, {}, "M:" + Hash(Identity(Info(parents.Parent().value), missingDirectoryVersion))};
    }
    const auto before = Info(handle.value);
    if (before.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) throw std::runtime_error("Profile file is a directory");
    const auto size = Number(before.nFileSizeHigh, before.nFileSizeLow);
    if (size > limit) throw std::runtime_error("Profile file exceeds its size limit");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    std::size_t offset = 0;
    while (offset < bytes.size())
    {
        DWORD count = 0;
        if (!ReadFile(handle.value, bytes.data() + offset,
            static_cast<DWORD>(bytes.size() - offset), &count, nullptr) || count == 0)
            throw std::runtime_error("Profile file could not be read completely");
        offset += count;
    }
    const auto after = Info(handle.value);
    if (Identity(before, true) != Identity(after, true)
        || Number(after.nFileSizeHigh, after.nFileSizeLow) != size)
        throw std::runtime_error("Profile file changed while being read");
    return {true, bytes, "F:" + Hash(Identity(after, true) + ":" + Hash(bytes))};
}

const MemoryJson::Value& Member(const MemoryJson::Value& object, std::string_view name,
    MemoryJson::ValueType type)
{
    const auto* member = object.FindMember(name);
    if (!member || member->type != type) throw std::runtime_error("Invalid appearance preference field");
    return *member;
}

Snapshot Decode(ReadResult raw, const Base& base)
{
    Snapshot result;
    result.rawToken = std::move(raw.token);
    result.originalBytes = std::move(raw.bytes);
    if (!raw.exists) return result;
    result.status = Status::Invalid;
    result.diagnostic = L"外观选择存档无法识别；原文件已保留。恢复默认可另存原件后重建。";
    try
    {
        const auto json = MemoryJson::Parse(result.originalBytes);
        if (json.type != MemoryJson::ValueType::Object
            || !json.HasExactlyMembers({"version", "revision", "appearanceId", "baseToken"})) return result;
        if (Member(json, "version", MemoryJson::ValueType::Integer).integerValue != 1) return result;
        const auto revision = Member(json, "revision", MemoryJson::ValueType::Integer).integerValue;
        const auto id = MemoryJson::Utf8ToWide(Member(json, "appearanceId", MemoryJson::ValueType::String).stringValue);
        const auto token = Member(json, "baseToken", MemoryJson::ValueType::String).stringValue;
        if (revision < 1 || !IsKnownCharacterAppearance(id) || token.size() != 66
            || (token.substr(0, 2) != "F:" && token.substr(0, 2) != "M:")
            || !std::all_of(token.begin() + 2, token.end(), [](char value)
                { return (value >= '0' && value <= '9') || (value >= 'A' && value <= 'F'); })) return result;
        result.status = Status::Loaded;
        result.revision = static_cast<std::uint64_t>(revision);
        result.appearanceId = id;
        result.baseToken = token;
        result.matchesBase = base.trusted && !base.sourceToken.empty() && token == base.sourceToken;
        result.diagnostic = result.matchesBase ? L"外观选择已保存，配置来源版本一致。"
            : L"原设置版本已改变或未安全载入；旧外观选择未启用。可在资源页重新明确应用。";
    }
    catch (...) { /* Preserve invalid source bytes and the diagnostic. */ }
    return result;
}

std::wstring Nonce()
{
    GUID value{};
    if (FAILED(CoCreateGuid(&value))) throw std::runtime_error("Cannot create an appearance operation identifier");
    wchar_t text[40]{};
    if (StringFromGUID2(value, text, static_cast<int>(std::size(text))) == 0)
        throw std::runtime_error("Cannot format an appearance operation identifier");
    return text;
}

void WriteNew(const std::filesystem::path& path, std::string_view bytes)
{
    Handle handle(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (handle.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot create appearance preference staging file");
    DWORD count = 0;
    if (bytes.size() > std::numeric_limits<DWORD>::max()
        || !WriteFile(handle.value, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr)
        || count != bytes.size() || !FlushFileBuffers(handle.value))
        throw std::runtime_error("Cannot flush appearance preference staging file");
}

std::string Encode(std::uint64_t revision, std::wstring_view id, std::string_view baseToken)
{
    std::string json = "{\n  \"version\": 1,\n  \"revision\": " + std::to_string(revision)
        + ",\n  \"appearanceId\": ";
    MemoryJson::AppendEscapedString(json, id);
    json += ",\n  \"baseToken\": ";
    MemoryJson::AppendEscapedString(json, baseToken);
    json += "\n}\n";
    return json;
}

void SetDiagnostic(std::wstring& target, std::wstring_view text) noexcept
{
    try { target = text; } catch (...) { /* OOM must not escape a no-throw recovery API. */ }
}
}

Base CaptureBase(const std::filesystem::path& configPath,
    std::wstring_view configuredAppearanceId, bool trusted) noexcept
{
    Base result;
    try
    {
        result.configurationPath = configPath;
        result.appearanceId = configuredAppearanceId;
        if (!trusted || !IsKnownCharacterAppearance(configuredAppearanceId))
        {
            SetDiagnostic(result.diagnostic, L"原设置未安全载入；本次保留原件，不启用或保存外观覆盖。");
            return result;
        }
        Parents parents(configPath);
        const auto read = Read(parents, MaximumConfigBytes, true);
        if (read.exists)
        {
            // Pin the checked leaf across the configuration parser's filename
            // read, preventing replacement by an unchecked file or reparse link.
            Handle sourcePin(CreateFileW(configPath.c_str(), GENERIC_READ, FILE_SHARE_READ,
                nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (sourcePin.value == INVALID_HANDLE_VALUE
                || Info(sourcePin.value).dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY
                || Read(parents, MaximumConfigBytes, true).token != read.token)
                throw std::runtime_error("Configuration source changed before parsing");
            // Reuse the real safe configuration parser and bind its result to
            // the exact source version, rather than trusting a stale loaded ID.
            const auto loaded = RuntimeTuningStore::LoadWithStatus(configPath, {},
                AIFriendsRuntimeConfig::BuiltInDefaults());
            if ((loaded.status != RuntimeTuningLoadStatus::Loaded
                    && loaded.status != RuntimeTuningLoadStatus::Migrated)
                || loaded.config.character.appearanceId != configuredAppearanceId
                || Read(parents, MaximumConfigBytes, true).token != read.token)
                throw std::runtime_error("Configuration load and source version do not agree");
        }
        result.sourceToken = read.token.substr(0, 2)
            + Hash(read.token + ":" + MemoryJson::WideToUtf8(configuredAppearanceId));
        result.trusted = true;
    }
    catch (...) { SetDiagnostic(result.diagnostic, L"无法安全读取原设置版本；外观存档保持原样。"); }
    return result;
}

Snapshot Load(const std::filesystem::path& choicePath, const Base& base) noexcept
{
    try { Parents parents(choicePath); return Decode(Read(parents, MaximumChoiceBytes, false), base); }
    catch (...)
    {
        Snapshot result;
        result.status = Status::IoFailure;
        SetDiagnostic(result.diagnostic, L"外观选择存档暂时无法安全读取；未写入或启用它。");
        return result;
    }
}

WriteResult Save(const std::filesystem::path& choicePath, const Base& base,
    const Snapshot& expected, std::wstring_view appearanceId, bool allowRecovery) noexcept
{
    WriteResult result;
    try
    {
        result.snapshot = expected;
        if (!base.trusted || base.sourceToken.empty() || !IsKnownCharacterAppearance(appearanceId))
            throw std::runtime_error("Appearance or configuration base is not trusted");
        if (allowRecovery && appearanceId != L"chibi_v1")
            throw std::runtime_error("Preference recovery is restricted to explicit default restoration");
        if (expected.status == Status::IoFailure || expected.rawToken.empty()
            || (expected.status == Status::Invalid && !allowRecovery))
            throw std::runtime_error("Appearance preference source is protected");
        Parents parents(choicePath);
        auto lockPath = choicePath; lockPath += L".lock";
        Handle writer(CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (writer.value == INVALID_HANDLE_VALUE || Info(writer.value).dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            throw std::runtime_error("Appearance preference is busy");
        const auto freshBase = CaptureBase(base.configurationPath, base.appearanceId, base.trusted);
        if (!freshBase.trusted || freshBase.sourceToken != base.sourceToken)
            throw std::runtime_error("Configuration source changed; reopen the resource page");
        auto current = Decode(Read(parents, MaximumChoiceBytes, false), base);
        if (current.rawToken != expected.rawToken || current.status != expected.status
            || current.revision != expected.revision)
            throw std::runtime_error("Appearance preference changed; reopen the resource page");
        if (current.status == Status::Loaded && current.appearanceId == appearanceId && current.matchesBase)
        {
            result.saved = true;
            result.snapshot = std::move(current);
            return result;
        }
        if (current.revision >= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
            throw std::runtime_error("Appearance preference revision capacity reached");
        if (current.status == Status::Invalid)
        {
            result.recoveryArchive = parents.path.parent_path()
                / (parents.path.filename().wstring() + L".recovery-" + Nonce() + L".json");
            WriteNew(result.recoveryArchive, current.originalBytes);
        }
        const auto newBytes = Encode(current.revision + 1, appearanceId, base.sourceToken);
        auto temporaryPath = parents.path;
        temporaryPath += L"." + Nonce() + L".tmp";
        WriteNew(temporaryPath, newBytes);
        // The source is checked again after staging. A failed publish keeps both
        // the original preference and its newly staged evidence for recovery.
        if (Read(parents, MaximumChoiceBytes, false).token != expected.rawToken)
            throw std::runtime_error("Appearance preference changed during staging");
        const auto lastBase = CaptureBase(base.configurationPath, base.appearanceId, base.trusted);
        if (!lastBase.trusted || lastBase.sourceToken != base.sourceToken)
            throw std::runtime_error("Configuration source changed during staging");
        if (!MoveFileExW(temporaryPath.c_str(), parents.path.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Cannot atomically publish appearance preference");
        result.snapshot = Decode(Read(parents, MaximumChoiceBytes, false), base);
        result.saved = result.snapshot.status == Status::Loaded && result.snapshot.matchesBase
            && result.snapshot.appearanceId == appearanceId;
        if (!result.saved) throw std::runtime_error("Appearance preference publication could not be verified");
    }
    catch (...)
    {
        result.saved = false;
        SetDiagnostic(result.diagnostic, L"外观选择未确认保存。原设置未改；请重新打开资源页核对存档与配置状态。");
    }
    return result;
}
}
