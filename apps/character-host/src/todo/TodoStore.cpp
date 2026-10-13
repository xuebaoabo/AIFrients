#include "todo/TodoStore.h"
#include "memo/LocalCreationStorage.h"
#include "memory/MemoryJson.h"
#include "memory/LongTermMemoryItem.h"

#include <Windows.h>
#include <objbase.h>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace
{
constexpr std::uintmax_t MaximumStoreBytes = 16 * 1024 * 1024;

bool ValidId(const std::wstring& id) noexcept
{
    GUID guid{};
    wchar_t canonical[40]{};
    return id.size() == 38 && SUCCEEDED(CLSIDFromString(id.c_str(), &guid))
        && StringFromGUID2(guid, canonical, 40) && id == canonical;
}

bool ValidTimestamp(std::string_view stamp) noexcept
{
    if (!IsValidLongTermMemoryTimestamp(stamp)) return false;
    const auto number = [stamp](std::size_t start, std::size_t length)
    {
        WORD value = 0;
        for (std::size_t i = start; i < start + length; ++i)
            value = static_cast<WORD>(value * 10 + stamp[i] - '0');
        return value;
    };
    SYSTEMTIME time{};
    time.wYear = number(0, 4); time.wMonth = number(5, 2); time.wDay = number(8, 2);
    time.wHour = number(11, 2); time.wMinute = number(14, 2); time.wSecond = number(17, 2);
    FILETIME fileTime{};
    return SystemTimeToFileTime(&time, &fileTime) != FALSE;
}

void Validate(const TodoItem& item, std::unordered_set<std::wstring>& ids,
    std::unordered_set<std::wstring>& sources)
{
    if (!ValidId(item.id) || !ids.insert(item.id).second || !IsValidTodoText(item.text)
        || !ValidTimestamp(item.createdAtUtc) || !ValidTimestamp(item.updatedAtUtc)
        || (item.completed ? !ValidTimestamp(item.completedAtUtc) : !item.completedAtUtc.empty())
        || (!item.sourceMemoId.empty()
            && (!ValidId(item.sourceMemoId) || !sources.insert(item.sourceMemoId).second)))
        throw std::runtime_error("Invalid todo content");
    static_cast<void>(MemoryJson::WideToUtf8(item.text));
}

std::string ReadString(const MemoryJson::Value& value, const char* name)
{
    const auto* member = value.FindMember(name);
    if (!member || member->type != MemoryJson::ValueType::String)
        throw std::runtime_error("Invalid todo field");
    return member->stringValue;
}
}

TodoStore::Document TodoStore::LoadDocument(const std::filesystem::path& path)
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
        || entries->values.size() > MaximumTodoItems)
        throw std::runtime_error("Unsupported todo document");

    std::vector<TodoItem> result;
    std::unordered_set<std::wstring> ids, sources;
    for (const auto& entry : entries->values)
    {
        if (!(version->integerValue == 3
            ? entry.HasExactlyMembers({"id", "text", "createdAtUtc", "updatedAtUtc", "completed", "completedAtUtc", "sourceMemoId", "attachments"})
            : entry.HasExactlyMembers({"id", "text", "createdAtUtc", "updatedAtUtc", "completed", "completedAtUtc", "sourceMemoId"})))
            throw std::runtime_error("Invalid todo schema");
        const auto* completed = entry.FindMember("completed");
        if (!completed || completed->type != MemoryJson::ValueType::Boolean)
            throw std::runtime_error("Invalid todo completion state");
        TodoItem item{MemoryJson::Utf8ToWide(ReadString(entry, "id")),
            MemoryJson::Utf8ToWide(ReadString(entry, "text")),
            ReadString(entry, "createdAtUtc"), ReadString(entry, "updatedAtUtc"),
            completed->booleanValue, ReadString(entry, "completedAtUtc"),
            MemoryJson::Utf8ToWide(ReadString(entry, "sourceMemoId"))};
        if (version->integerValue == 3) item.attachments = ParseLocalAttachments(*entry.FindMember("attachments"));
        Validate(item, ids, sources);
        result.push_back(std::move(item));
    }
    document.items.swap(result);
    if (version->integerValue >= 2) document.creations = LocalCreationStorage::ParseReceipts(root);
    return document;
}

std::vector<TodoItem> TodoStore::Load(const std::filesystem::path& path)
{ return LoadDocument(path).items; }

LocalStoreSaveOutcome TodoStore::SaveDocument(const std::filesystem::path& path,
    const std::vector<TodoItem>& items, const std::vector<LocalCreateReceipt>& creations,
    const std::string& baseline, bool baselineExists, std::string* savedBytes) noexcept
{
    try
    {
        if (path.empty() || items.size() > MaximumTodoItems) return LocalStoreSaveOutcome::Failed;
        std::unordered_set<std::wstring> ids, sources;
        const bool withAttachments = std::any_of(items.begin(),items.end(),[](const auto& item) { return !item.attachments.empty(); });
        for (const auto& item : items) if (!ValidLocalAttachments(item.attachments)) return LocalStoreSaveOutcome::Failed;
        std::string document = withAttachments ? "{\"version\":3,\"items\":[" : creations.empty() ? "{\"version\":1,\"items\":[" : "{\"version\":2,\"items\":[";
        for (const auto& item : items)
        {
            Validate(item, ids, sources);
            if (document.back() != '[') document += ',';
            document += "{\"id\":"; MemoryJson::AppendEscapedString(document, item.id);
            document += ",\"text\":"; MemoryJson::AppendEscapedString(document, item.text);
            document += ",\"createdAtUtc\":"; MemoryJson::AppendEscapedString(document, item.createdAtUtc);
            document += ",\"updatedAtUtc\":"; MemoryJson::AppendEscapedString(document, item.updatedAtUtc);
            document += item.completed ? ",\"completed\":true" : ",\"completed\":false";
            document += ",\"completedAtUtc\":"; MemoryJson::AppendEscapedString(document, item.completedAtUtc);
            document += ",\"sourceMemoId\":"; MemoryJson::AppendEscapedString(document, item.sourceMemoId);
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

bool TodoStore::Save(const std::filesystem::path& path, const std::vector<TodoItem>& items) noexcept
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
