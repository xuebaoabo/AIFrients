#include "todo/TodoStore.h"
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

std::vector<TodoItem> TodoStore::Load(const std::filesystem::path& path)
{
    if (path.empty()) throw std::runtime_error("Todo path unavailable");
    if (!std::filesystem::exists(path)) return {};
    if (std::filesystem::file_size(path) > MaximumStoreBytes)
        throw std::runtime_error("Todo file too large");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Todo file unavailable");
    std::ostringstream content;
    content << input.rdbuf();
    if (input.bad()) throw std::runtime_error("Todo read failed");
    const auto root = MemoryJson::Parse(content.str());
    const auto* version = root.FindMember("version");
    const auto* entries = root.FindMember("items");
    if (!root.HasExactlyMembers({"version", "items"}) || !version
        || version->type != MemoryJson::ValueType::Integer || version->integerValue != 1
        || !entries || entries->type != MemoryJson::ValueType::Array
        || entries->values.size() > MaximumTodoItems)
        throw std::runtime_error("Unsupported todo document");

    std::vector<TodoItem> result;
    std::unordered_set<std::wstring> ids, sources;
    for (const auto& entry : entries->values)
    {
        if (!entry.HasExactlyMembers({"id", "text", "createdAtUtc", "updatedAtUtc",
                "completed", "completedAtUtc", "sourceMemoId"}))
            throw std::runtime_error("Invalid todo schema");
        const auto* completed = entry.FindMember("completed");
        if (!completed || completed->type != MemoryJson::ValueType::Boolean)
            throw std::runtime_error("Invalid todo completion state");
        TodoItem item{MemoryJson::Utf8ToWide(ReadString(entry, "id")),
            MemoryJson::Utf8ToWide(ReadString(entry, "text")),
            ReadString(entry, "createdAtUtc"), ReadString(entry, "updatedAtUtc"),
            completed->booleanValue, ReadString(entry, "completedAtUtc"),
            MemoryJson::Utf8ToWide(ReadString(entry, "sourceMemoId"))};
        Validate(item, ids, sources);
        result.push_back(std::move(item));
    }
    return result;
}

bool TodoStore::Save(const std::filesystem::path& path, const std::vector<TodoItem>& items) noexcept
{
    std::filesystem::path temporary;
    try
    {
        if (path.empty() || items.size() > MaximumTodoItems) return false;
        temporary = path; temporary += L".tmp";
        std::unordered_set<std::wstring> ids, sources;
        std::string document = "{\"version\":1,\"items\":[";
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
            document += '}';
        }
        document += "]}\n";
        if (document.size() > MaximumStoreBytes) return false;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output.write(document.data(), static_cast<std::streamsize>(document.size()));
        output.flush();
        if (!output) throw std::runtime_error("Todo write failed");
        output.close();
        if (!output || !MoveFileExW(temporary.c_str(), path.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Todo replace failed");
        return true;
    }
    catch (...)
    {
        if (!temporary.empty()) DeleteFileW(temporary.c_str());
        return false;
    }
}
