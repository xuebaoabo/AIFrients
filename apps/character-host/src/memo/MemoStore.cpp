#include "memo/MemoStore.h"
#include "memo/LocalCreationStorage.h"

#include "memory/MemoryJson.h"
#include "memory/LongTermMemoryItem.h"

#include <Windows.h>
#include <objbase.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace
{
constexpr std::uintmax_t MaximumStoreBytes = 16 * 1024 * 1024;

bool ValidTimestamp(std::string_view stamp) noexcept
{
    // Reuse the project's UTC wire format, then validate the actual calendar fields.
    if (!IsValidLongTermMemoryTimestamp(stamp)) return false;
    auto number = [stamp](std::size_t start, std::size_t length)
    {
        WORD value = 0;
        for (std::size_t i = start; i < start + length; ++i)
            value = static_cast<WORD>(value * 10 + stamp[i] - '0');
        return value;
    };
    SYSTEMTIME time{};
    time.wYear = number(0, 4);
    time.wMonth = number(5, 2);
    time.wDay = number(8, 2);
    time.wHour = number(11, 2);
    time.wMinute = number(14, 2);
    time.wSecond = number(17, 2);
    FILETIME fileTime{};
    return SystemTimeToFileTime(&time, &fileTime) != FALSE;
}

std::string ReadString(const MemoryJson::Value& value, const char* name)
{
    const auto* member = value.FindMember(name);
    if (!member || member->type != MemoryJson::ValueType::String)
        throw std::runtime_error("Invalid memo field");
    return member->stringValue;
}
}

MemoStore::Document MemoStore::LoadDocument(const std::filesystem::path& path)
{
    Document document;
    auto snapshot = LocalCreationStorage::Read(path);
    document.baselineBytes.swap(snapshot.bytes); document.baselineExists = snapshot.exists;
    if (!document.baselineExists) return document;
    const auto root = MemoryJson::Parse(document.baselineBytes);
    const auto* version = root.FindMember("version");
    const auto* entries = root.FindMember("items");
    if (!version || version->type != MemoryJson::ValueType::Integer
        || (version->integerValue != 1 && version->integerValue != 2 && version->integerValue != 3)
        || !(version->integerValue == 1 ? root.HasExactlyMembers({"version", "items"})
            : root.HasExactlyMembers({"version", "items", "creations"}))
        || !entries || entries->type != MemoryJson::ValueType::Array
        || entries->values.size() > MaximumMemoItems)
        throw std::runtime_error("Unsupported memo document");

    std::vector<MemoItem> result;
    std::unordered_set<std::wstring> ids;
    for (const auto& entry : entries->values)
    {
        if (!(version->integerValue == 3
            ? entry.HasExactlyMembers({"id", "text", "createdAtUtc", "updatedAtUtc", "attachments"})
            : entry.HasExactlyMembers({"id", "text", "createdAtUtc", "updatedAtUtc"})))
            throw std::runtime_error("Invalid memo schema");
        MemoItem item{MemoryJson::Utf8ToWide(ReadString(entry, "id")),
            MemoryJson::Utf8ToWide(ReadString(entry, "text")),
            ReadString(entry, "createdAtUtc"), ReadString(entry, "updatedAtUtc")};
        if (version->integerValue == 3) item.attachments = ParseLocalAttachments(*entry.FindMember("attachments"));
        GUID guid{};
        wchar_t canonicalId[40]{};
        if (item.id.size() != 38 || FAILED(CLSIDFromString(item.id.c_str(), &guid))
            || !StringFromGUID2(guid, canonicalId, 40) || item.id != canonicalId
            || !ids.insert(item.id).second || !IsValidMemoText(item.text)
            || !ValidTimestamp(item.createdAtUtc) || !ValidTimestamp(item.updatedAtUtc))
            throw std::runtime_error("Invalid memo content");
        result.push_back(std::move(item));
    }
    document.items.swap(result);
    if (version->integerValue >= 2) document.creations = LocalCreationStorage::ParseReceipts(root);
    return document;
}

std::vector<MemoItem> MemoStore::Load(const std::filesystem::path& path)
{ return LoadDocument(path).items; }

LocalStoreSaveOutcome MemoStore::SaveDocument(const std::filesystem::path& path,
    const std::vector<MemoItem>& items, const std::vector<LocalCreateReceipt>& creations,
    const std::string& baseline, bool baselineExists, std::string* savedBytes) noexcept
{
    try
    {
        if (path.empty() || items.size() > MaximumMemoItems) return LocalStoreSaveOutcome::Failed;
        const bool withAttachments = std::any_of(items.begin(),items.end(),[](const auto& item) { return !item.attachments.empty(); });
        for (const auto& item : items) if (!ValidLocalAttachments(item.attachments)) return LocalStoreSaveOutcome::Failed;
        std::string document = withAttachments ? "{\"version\":3,\"items\":[" : creations.empty() ? "{\"version\":1,\"items\":[" : "{\"version\":2,\"items\":[";
        for (const auto& item : items)
        {
            if (!IsValidMemoText(item.text)) return LocalStoreSaveOutcome::Failed;
            if (document.back() != '[') document += ',';
            document += "{\"id\":";
            MemoryJson::AppendEscapedString(document, item.id);
            document += ",\"text\":";
            MemoryJson::AppendEscapedString(document, item.text);
            document += ",\"createdAtUtc\":";
            MemoryJson::AppendEscapedString(document, item.createdAtUtc);
            document += ",\"updatedAtUtc\":";
            MemoryJson::AppendEscapedString(document, item.updatedAtUtc);
            if (withAttachments) { document += ",\"attachments\":"; AppendLocalAttachments(document,item.attachments); }
            document += '}';
        }
        document += ']';
        if (withAttachments || !creations.empty()) LocalCreationStorage::AppendReceipts(document, creations);
        document += "}\n";
        if (document.size() > MaximumStoreBytes) return LocalStoreSaveOutcome::Failed;
        return LocalCreationStorage::Save(path, std::move(document), baseline, baselineExists, savedBytes);
    }
    catch (...)
    {
        return LocalStoreSaveOutcome::Failed;
    }
}

bool MemoStore::Save(const std::filesystem::path& path, const std::vector<MemoItem>& items) noexcept
{
    try
    {
        auto document = LoadDocument(path);
        LocalCreationStorage::Reconcile(document.creations, items);
        return SaveDocument(path, items, document.creations, document.baselineBytes, document.baselineExists, nullptr)
            == LocalStoreSaveOutcome::Saved;
    }
    catch (...) { return false; }
}
