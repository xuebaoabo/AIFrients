#pragma once

#include "productivity/LocalCreateOperation.h"
#include "memory/MemoryJson.h"
#include "memory/LongTermMemoryItem.h"

#include <Windows.h>
#include <objbase.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace LocalCreationStorage
{
inline constexpr std::uintmax_t MaximumBytes = 16 * 1024 * 1024;
struct FileSnapshot { std::string bytes; bool exists = false; };

inline bool ValidId(std::wstring_view value) noexcept
{
    if (value.size() != 38) return false;
    GUID guid{}; wchar_t canonical[40]{}, id[39]{};
    std::copy(value.begin(), value.end(), id);
    return SUCCEEDED(CLSIDFromString(id, &guid)) && StringFromGUID2(guid, canonical, 40)
        && value == canonical;
}

inline std::uint64_t FileTime(std::string_view stamp) noexcept
{
    if (!IsValidLongTermMemoryTimestamp(stamp)) return 0;
    const auto number = [stamp](std::size_t start, std::size_t count)
    {
        WORD value = 0;
        for (std::size_t index = start; index < start + count; ++index)
            value = static_cast<WORD>(value * 10 + stamp[index] - '0');
        return value;
    };
    SYSTEMTIME time{}; FILETIME result{};
    time.wYear = number(0, 4); time.wMonth = number(5, 2); time.wDay = number(8, 2);
    time.wHour = number(11, 2); time.wMinute = number(14, 2); time.wSecond = number(17, 2);
    if (!SystemTimeToFileTime(&time, &result)) return 0;
    return static_cast<std::uint64_t>(result.dwLowDateTime)
        | (static_cast<std::uint64_t>(result.dwHighDateTime) << 32);
}

inline FileSnapshot Read(const std::filesystem::path& path)
{
    if (path.empty()) throw std::runtime_error("Local business path unavailable");
    FileSnapshot snapshot;
    snapshot.exists = std::filesystem::exists(path);
    if (!snapshot.exists) return snapshot;
    const auto size = std::filesystem::file_size(path);
    if (size > MaximumBytes) throw std::runtime_error("Local business document too large");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Local business document unavailable");
    snapshot.bytes.resize(static_cast<std::size_t>(size));
    input.read(snapshot.bytes.data(), static_cast<std::streamsize>(size));
    if (input.gcount() != static_cast<std::streamsize>(size)
        || input.peek() != std::char_traits<char>::eof() || input.bad())
        throw std::runtime_error("Local business document changed during read");
    return snapshot;
}

template<typename FeedFields>
std::wstring Hash(FeedFields fields)
{
    BCRYPT_ALG_HANDLE algorithm = nullptr; BCRYPT_HASH_HANDLE hash = nullptr;
    std::vector<unsigned char> object;
    try
    {
        DWORD length = 0, copied = 0;
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0
            || BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&length),
                sizeof(length), &copied, 0) < 0) throw std::runtime_error("Local creation hash unavailable");
        object.resize(length);
        if (BCryptCreateHash(algorithm, &hash, object.data(), length, nullptr, 0, 0) < 0)
            throw std::runtime_error("Local creation hash unavailable");
        const auto feed = [hash](const void* data, std::size_t size)
        {
            if (size > (std::numeric_limits<ULONG>::max)()
                || BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<void*>(data)),
                    static_cast<ULONG>(size), 0) < 0) throw std::runtime_error("Local creation hash failed");
        };
        fields(feed);
        std::array<unsigned char, 32> digest{};
        if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0)
            throw std::runtime_error("Local creation hash failed");
        BCryptDestroyHash(hash); hash = nullptr;
        BCryptCloseAlgorithmProvider(algorithm, 0); algorithm = nullptr;
        constexpr wchar_t digits[] = L"0123456789abcdef";
        std::wstring result; result.reserve(64);
        for (const auto byte : digest) { result += digits[byte >> 4]; result += digits[byte & 15]; }
        return result;
    }
    catch (...)
    {
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
        throw;
    }
}

inline std::string ContentHash(std::wstring_view text)
{
    const auto utf8 = MemoryJson::WideToUtf8(text);
    return MemoryJson::WideToUtf8(Hash([&](const auto& feed)
    {
        constexpr char domain[] = "xiaomian-local-create-text-v1";
        feed(domain, sizeof(domain)); feed(utf8.data(), utf8.size());
    }));
}

inline std::wstring SourceVersion(std::string_view created, std::wstring_view text, bool todo = false)
{
    const auto stamp = MemoryJson::Utf8ToWide(created);
    std::wstring updated = stamp;
    if (todo)
    {
        std::string revision = "[";
        MemoryJson::AppendEscapedString(revision, created);
        revision += ",\"\",\"\"]";
        updated = MemoryJson::Utf8ToWide(revision);
    }
    return Hash([&](const auto& feed)
    {
        constexpr char domain[] = "xiaomian-project-source-v1"; feed(domain, sizeof(domain));
        const auto field = [&](std::wstring_view value)
        {
            const auto size = static_cast<std::uint64_t>(value.size()); feed(&size, sizeof(size));
            if (!value.empty()) feed(value.data(), value.size() * sizeof(wchar_t));
        };
        field(stamp); field(updated); field(text);
        const unsigned char completed = 0; const std::uint64_t due = 0;
        feed(&completed, sizeof(completed)); feed(&due, sizeof(due));
    });
}

inline bool ValidHash(std::string_view hash) noexcept
{
    return hash.size() == 64 && std::all_of(hash.begin(), hash.end(), [](char value)
        { return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'f'); });
}

inline void ValidateReceipts(const std::vector<LocalCreateReceipt>& receipts)
{
    if (receipts.size() > MaximumLocalCreateOperations) throw std::runtime_error("Local creation ledger full");
    std::unordered_set<std::wstring> operations, results;
    for (const auto& receipt : receipts)
        if (!ValidId(receipt.operationId) || !ValidId(receipt.resultId) || !ValidHash(receipt.contentHash)
            || !FileTime(receipt.createdAtUtc) || static_cast<int>(receipt.state) < 0
            || static_cast<int>(receipt.state) > 2 || !operations.insert(receipt.operationId).second
            || !results.insert(receipt.resultId).second) throw std::runtime_error("Invalid local creation ledger");
}

inline std::vector<LocalCreateReceipt> ParseReceipts(const MemoryJson::Value& root)
{
    const auto* entries = root.FindMember("creations");
    if (!entries || entries->type != MemoryJson::ValueType::Array
        || entries->values.size() > MaximumLocalCreateOperations) throw std::runtime_error("Invalid creation ledger");
    const auto string = [](const MemoryJson::Value& value, const char* name)
    {
        const auto* field = value.FindMember(name);
        if (!field || field->type != MemoryJson::ValueType::String) throw std::runtime_error("Invalid creation field");
        return field->stringValue;
    };
    std::vector<LocalCreateReceipt> result;
    for (const auto& value : entries->values)
    {
        const auto* state = value.FindMember("state");
        if (!value.HasExactlyMembers({"operationId", "resultId", "contentHash", "createdAtUtc", "state"})
            || !state || state->type != MemoryJson::ValueType::Integer || state->integerValue < 0
            || state->integerValue > 2) throw std::runtime_error("Invalid creation schema");
        result.push_back({MemoryJson::Utf8ToWide(string(value, "operationId")),
            MemoryJson::Utf8ToWide(string(value, "resultId")), string(value, "contentHash"),
            string(value, "createdAtUtc"), static_cast<LocalCreateReceiptState>(state->integerValue)});
    }
    ValidateReceipts(result); return result;
}

inline void AppendReceipts(std::string& document, const std::vector<LocalCreateReceipt>& receipts)
{
    ValidateReceipts(receipts); document += ",\"creations\":[";
    for (const auto& receipt : receipts)
    {
        if (document.back() != '[') document += ',';
        document += "{\"operationId\":"; MemoryJson::AppendEscapedString(document, receipt.operationId);
        document += ",\"resultId\":"; MemoryJson::AppendEscapedString(document, receipt.resultId);
        document += ",\"contentHash\":"; MemoryJson::AppendEscapedString(document, receipt.contentHash);
        document += ",\"createdAtUtc\":"; MemoryJson::AppendEscapedString(document, receipt.createdAtUtc);
        document += ",\"state\":" + std::to_string(static_cast<int>(receipt.state)) + '}';
    }
    document += ']';
}

template<typename Item>
bool Intact(const Item& item, const LocalCreateReceipt& receipt)
{
    if (item.createdAtUtc != receipt.createdAtUtc || item.updatedAtUtc != receipt.createdAtUtc
        || ContentHash(item.text) != receipt.contentHash) return false;
    if constexpr (requires { item.attachments; })
        if (!item.attachments.empty()) return false;
    if constexpr (requires { item.completed; })
        return !item.completed && item.completedAtUtc.empty() && item.sourceMemoId.empty();
    return true;
}

template<typename Item>
void Reconcile(std::vector<LocalCreateReceipt>& receipts, const std::vector<Item>& items)
{
    for (auto& receipt : receipts)
    {
        const auto found = std::find_if(items.begin(), items.end(), [&](const auto& item) { return item.id == receipt.resultId; });
        if (found == items.end()) receipt.state = LocalCreateReceiptState::Removed;
        else if (receipt.state == LocalCreateReceiptState::Intact && !Intact(*found, receipt))
            receipt.state = LocalCreateReceiptState::Changed;
    }
}

template<typename Item>
LocalCreateResult Query(const std::vector<LocalCreateReceipt>& receipts, const std::vector<Item>& items,
    std::wstring_view operation, std::wstring_view resultId, std::wstring_view text)
{
    LocalCreateResult result;
    result.resultId = resultId;
    const auto hash = ContentHash(text);
    const auto receipt = std::find_if(receipts.begin(), receipts.end(), [&](const auto& value) { return value.operationId == operation; });
    const auto item = std::find_if(items.begin(), items.end(), [&](const auto& value) { return value.id == resultId; });
    if (receipt == receipts.end())
    {
        const bool collision = item != items.end() || std::any_of(receipts.begin(), receipts.end(),
            [&](const auto& value) { return value.resultId == resultId; });
        result.outcome = collision ? LocalCreateOutcome::Conflict : LocalCreateOutcome::NotCreated;
        result.message = collision ? L"结果身份已被其他记录或操作使用，未重新创建。" : L"业务存档中尚无此创建结果。";
        return result;
    }
    if (receipt->resultId != resultId || receipt->contentHash != hash)
    { result.outcome = LocalCreateOutcome::Conflict; result.message = L"同一操作的内容或结果身份不同，已停止重试。"; return result; }
    if (receipt->state != LocalCreateReceiptState::Intact || item == items.end() || !Intact(*item, *receipt))
    { result.outcome = LocalCreateOutcome::Unknown; result.message = L"结果已编辑、删除或身份发生变化，未覆盖或重新创建。"; return result; }
    result.outcome = LocalCreateOutcome::Existing;
    result.createdAtUtc = receipt->createdAtUtc; result.updatedAtUtc = item->updatedAtUtc;
    result.createdAtFileTime = FileTime(receipt->createdAtUtc);
    constexpr bool todo = requires(const Item& value) { value.completed; };
    result.versionToken = SourceVersion(receipt->createdAtUtc, text, todo);
    result.message = L"已核对先前保存的同一步结果，未重复新增。";
    return result;
}

inline LocalStoreSaveOutcome Save(const std::filesystem::path& path, std::string document,
    const std::string& baseline, bool baselineExists, std::string* savedBytes) noexcept
{
    std::filesystem::path temporary; bool owned = false;
    try
    {
        if (document.size() > MaximumBytes) return LocalStoreSaveOutcome::Failed;
        const auto current = Read(path);
        if (current.exists != baselineExists || current.bytes != baseline) return LocalStoreSaveOutcome::Conflict;
        if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path());
        GUID guid{}; wchar_t id[40]{};
        if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, id, 40)) throw std::runtime_error("Temporary ID unavailable");
        temporary = path; temporary += std::wstring(L".") + id + L".tmp";
        const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Temporary file unavailable");
        owned = true; DWORD written = 0;
        const bool success = WriteFile(file, document.data(), static_cast<DWORD>(document.size()), &written, nullptr)
            && written == document.size() && FlushFileBuffers(file);
        const bool closed = CloseHandle(file) != FALSE;
        if (!success || !closed) throw std::runtime_error("Temporary write failed");
        const auto last = Read(path);
        if (last.exists != baselineExists || last.bytes != baseline)
        { DeleteFileW(temporary.c_str()); return LocalStoreSaveOutcome::Conflict; }
        if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Business replacement failed");
        owned = false;
        if (savedBytes) savedBytes->swap(document);
        return LocalStoreSaveOutcome::Saved;
    }
    catch (...) { if (owned) DeleteFileW(temporary.c_str()); return LocalStoreSaveOutcome::Failed; }
}
}
