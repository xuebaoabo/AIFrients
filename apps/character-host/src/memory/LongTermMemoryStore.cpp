#include "memory/LongTermMemoryStore.h"

#include "memory/MemoryJson.h"
#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_set>
#include <utility>

namespace
{
constexpr std::int64_t LegacyMemoryFormatVersion = 1;
constexpr std::int64_t MemoryFormatVersion = 2;
constexpr std::uintmax_t MaximumMemoryFileBytes = 4U * 1024U * 1024U;

void LogCount(std::wstring_view operation, std::size_t count) noexcept
{
    try
    {
        std::wostringstream message;
        message << L"Long-term memory " << operation << L": "
                << count << L" items";
        DesktopPresentationDebugLog::Write(message.str());
    }
    catch (...)
    {
        OutputDebugStringW(L"Long-term memory log formatting failed.\n");
    }
}

void LogFailure(
    std::wstring_view operation,
    const std::filesystem::path& path,
    std::wstring_view reason) noexcept
{
    try
    {
        std::wostringstream message;
        message << L"Long-term memory " << operation << L" failed: "
                << reason << L" [" << path.wstring() << L"]";
        DesktopPresentationDebugLog::Write(message.str());
    }
    catch (...)
    {
        OutputDebugStringW(L"Long-term memory failure logging failed.\n");
    }
}

void LogException(
    std::wstring_view operation,
    const std::filesystem::path& path,
    const std::exception& exception) noexcept
{
    wchar_t reason[512]{};
    if (MultiByteToWideChar(
            CP_ACP,
            0,
            exception.what(),
            -1,
            reason,
            static_cast<int>(_countof(reason))) == 0)
    {
        LogFailure(operation, path, L"unknown error");
    }
    else
    {
        LogFailure(operation, path, reason);
    }
}

struct MemoryHeader final
{
    std::int64_t version = 0;
    std::uint64_t lastAllocatedId = 0;
};

MemoryHeader ParseVersionLine(std::string_view line)
{
    const MemoryJson::Value root = MemoryJson::Parse(line);
    const MemoryJson::Value* version = root.FindMember("version");
    if (version == nullptr
        || version->type != MemoryJson::ValueType::Integer
        || (version->integerValue != MemoryFormatVersion
            && version->integerValue != LegacyMemoryFormatVersion))
    {
        throw std::runtime_error("long-term memory version is unsupported");
    }
    if (version->integerValue == LegacyMemoryFormatVersion)
    {
        if (!root.HasExactlyMembers({"version"}))
        {
            throw std::runtime_error("long-term memory legacy version line is invalid");
        }
        return {LegacyMemoryFormatVersion, 0};
    }
    const MemoryJson::Value* lastId = root.FindMember("lastId");
    if (!root.HasExactlyMembers({"version", "lastId"})
        || lastId == nullptr || lastId->type != MemoryJson::ValueType::Integer
        || lastId->integerValue < 0)
    {
        throw std::runtime_error("long-term memory allocated-ID metadata is invalid");
    }
    return {MemoryFormatVersion, static_cast<std::uint64_t>(lastId->integerValue)};
}

LongTermMemoryItem ParseItemLine(std::string_view line)
{
    const MemoryJson::Value root = MemoryJson::Parse(line);
    if (!root.HasExactlyMembers(
            {"id", "category", "text", "importance", "updatedAt"}))
    {
        throw std::runtime_error("long-term memory item schema is invalid");
    }

    const MemoryJson::Value* id = root.FindMember("id");
    const MemoryJson::Value* category = root.FindMember("category");
    const MemoryJson::Value* text = root.FindMember("text");
    const MemoryJson::Value* importance = root.FindMember("importance");
    const MemoryJson::Value* updatedAt = root.FindMember("updatedAt");
    if (id == nullptr
        || id->type != MemoryJson::ValueType::Integer
        || id->integerValue <= 0
        || category == nullptr
        || category->type != MemoryJson::ValueType::String
        || !IsAllowedLongTermMemoryCategory(category->stringValue)
        || text == nullptr
        || text->type != MemoryJson::ValueType::String
        || importance == nullptr
        || importance->type != MemoryJson::ValueType::Integer
        || importance->integerValue < 1
        || importance->integerValue > 3
        || updatedAt == nullptr
        || updatedAt->type != MemoryJson::ValueType::String
        || !IsValidLongTermMemoryTimestamp(updatedAt->stringValue))
    {
        throw std::runtime_error("long-term memory item fields are invalid");
    }

    std::wstring memoryText = TrimLongTermMemoryText(
        MemoryJson::Utf8ToWide(text->stringValue));
    if (!IsSafeLongTermMemoryText(memoryText))
    {
        throw std::runtime_error("long-term memory text is unsafe or invalid");
    }

    return LongTermMemoryItem{
        static_cast<std::uint64_t>(id->integerValue),
        category->stringValue,
        std::move(memoryText),
        static_cast<int>(importance->integerValue),
        updatedAt->stringValue};
}

std::string SerializeItem(const LongTermMemoryItem& item)
{
    if (item.id == 0
        || item.id > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())
        || !IsAllowedLongTermMemoryCategory(item.category)
        || item.importance < 1
        || item.importance > 3
        || !IsValidLongTermMemoryTimestamp(item.updatedAt)
        || !IsSafeLongTermMemoryText(item.text))
    {
        throw std::runtime_error("long-term memory item cannot be serialized");
    }

    std::string line = "{\"id\":" + std::to_string(item.id) + ",\"category\":";
    MemoryJson::AppendEscapedString(line, item.category);
    line += ",\"text\":";
    MemoryJson::AppendEscapedString(line, item.text);
    line += ",\"importance\":" + std::to_string(item.importance);
    line += ",\"updatedAt\":";
    MemoryJson::AppendEscapedString(line, item.updatedAt);
    line.push_back('}');
    return line;
}
}

void LongTermMemoryStore::SetPath(std::filesystem::path path)
{
    path_ = std::move(path);
    lastLoadStatus_ = StoreLoadStatus::NotLoaded;
    lastAllocatedId_ = 0;
}

std::vector<LongTermMemoryItem> LongTermMemoryStore::Load() const noexcept
{
    lastLoadStatus_ = StoreLoadStatus::Error;
    lastAllocatedId_ = 0;
    if (path_.empty())
    {
        return {};
    }

    try
    {
        std::error_code fileError;
        if (!std::filesystem::exists(path_, fileError))
        {
            if (fileError)
            {
                throw std::system_error(fileError, "memory file lookup failed");
            }
            lastLoadStatus_ = StoreLoadStatus::Missing;
            LogCount(L"loaded", 0);
            return {};
        }

        const std::uintmax_t fileSize = std::filesystem::file_size(path_, fileError);
        if (fileError)
        {
            throw std::system_error(fileError, "memory file size lookup failed");
        }
        if (fileSize == 0)
        {
            lastLoadStatus_ = StoreLoadStatus::Loaded;
            LogCount(L"loaded", 0);
            return {};
        }
        if (fileSize > MaximumMemoryFileBytes)
        {
            throw std::runtime_error("long-term memory file exceeds the safety limit");
        }

        std::ifstream input(path_, std::ios::binary);
        if (!input)
        {
            throw std::runtime_error("long-term memory file could not be opened");
        }

        std::string line;
        bool versionRead = false;
        MemoryHeader header;
        std::uint64_t maximumItemId = 0;
        std::vector<LongTermMemoryItem> items;
        std::unordered_set<std::uint64_t> ids;
        while (std::getline(input, line))
        {
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            if (line.empty())
            {
                continue;
            }

            if (!versionRead)
            {
                header = ParseVersionLine(line);
                versionRead = true;
                continue;
            }

            LongTermMemoryItem item = ParseItemLine(line);
            if (!ids.insert(item.id).second)
            {
                throw std::runtime_error("long-term memory contains a duplicate id");
            }
            maximumItemId = std::max(maximumItemId, item.id);
            items.push_back(std::move(item));
        }
        if (input.bad())
        {
            throw std::runtime_error("long-term memory file read failed");
        }
        if (!versionRead)
        {
            throw std::runtime_error("long-term memory version is missing");
        }
        if (header.version == MemoryFormatVersion && header.lastAllocatedId < maximumItemId)
        {
            throw std::runtime_error("long-term memory allocated-ID metadata is below an existing id");
        }

        EnforceLongTermMemoryLimit(items);
        LogCount(L"loaded", items.size());
        lastLoadStatus_ = StoreLoadStatus::Loaded;
        // Read the complete legacy archive before retention can discard its highest ID.
        lastAllocatedId_ = header.version == LegacyMemoryFormatVersion
            ? maximumItemId : header.lastAllocatedId;
        return items;
    }
    catch (const std::exception& exception)
    {
        LogException(L"load", path_, exception);
    }
    catch (...)
    {
        LogFailure(L"load", path_, L"unknown error");
    }
    return {};
}

bool LongTermMemoryStore::Clear() const noexcept
{
    if (path_.empty())
    {
        return false;
    }
    try
    {
        std::filesystem::path temporaryPath = path_;
        temporaryPath += L".tmp";
        const std::array paths{path_, temporaryPath};
        for (const std::filesystem::path& path : paths)
        {
            std::error_code error;
            if (std::filesystem::exists(path, error)
                && !std::filesystem::remove(path, error))
            {
                return false;
            }
            if (error)
            {
                return false;
            }
        }
        LogCount(L"cleared", 0);
        lastAllocatedId_ = 0;
        lastLoadStatus_ = StoreLoadStatus::Missing;
        return true;
    }
    catch (...)
    {
    }
    LogFailure(L"clear", path_, L"file removal failed");
    return false;
}

bool LongTermMemoryStore::Save(
    const std::vector<LongTermMemoryItem>& items) const noexcept
{
    if (lastLoadStatus_ == StoreLoadStatus::NotLoaded)
    {
        static_cast<void>(Load());
    }
    std::uint64_t lastAllocatedId = lastAllocatedId_;
    for (const LongTermMemoryItem& item : items)
    {
        lastAllocatedId = std::max(lastAllocatedId, item.id);
    }
    return Save(items, lastAllocatedId);
}

bool LongTermMemoryStore::Save(
    const std::vector<LongTermMemoryItem>& items,
    std::uint64_t lastAllocatedId) const noexcept
{
    if (path_.empty())
    {
        return false;
    }
    if (lastLoadStatus_ == StoreLoadStatus::NotLoaded)
    {
        static_cast<void>(Load());
    }
    if (lastLoadStatus_ == StoreLoadStatus::Error)
    {
        LogFailure(L"save", path_, L"unreadable existing memory must be recovered first");
        return false;
    }

    std::filesystem::path temporaryPath = path_;
    temporaryPath += L".tmp";
    try
    {
        if (lastAllocatedId > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())
            || lastAllocatedId < lastAllocatedId_)
        {
            throw std::runtime_error("long-term memory allocated-ID metadata cannot be serialized");
        }
        std::unordered_set<std::uint64_t> ids;
        for (const LongTermMemoryItem& item : items)
        {
            if (item.id > lastAllocatedId || !ids.insert(item.id).second)
            {
                throw std::runtime_error("long-term memory save contains invalid allocated ids");
            }
            // Validate even entries that the retention limit would discard.
            static_cast<void>(SerializeItem(item));
        }
        std::vector<LongTermMemoryItem> persistedItems = items;
        EnforceLongTermMemoryLimit(persistedItems);

        std::error_code directoryError;
        std::filesystem::create_directories(path_.parent_path(), directoryError);
        if (directoryError)
        {
            throw std::system_error(directoryError, "memory directory creation failed");
        }

        std::ofstream output(
            temporaryPath,
            std::ios::binary | std::ios::trunc);
        if (!output)
        {
            throw std::runtime_error("temporary memory file could not be opened");
        }

        output << "{\"version\":" << MemoryFormatVersion
               << ",\"lastId\":" << lastAllocatedId << "}\n";
        for (const LongTermMemoryItem& item : persistedItems)
        {
            output << SerializeItem(item) << '\n';
        }
        output.flush();
        if (!output)
        {
            throw std::runtime_error("temporary memory file write failed");
        }
        output.close();
        if (!output)
        {
            throw std::runtime_error("temporary memory file close failed");
        }

        if (!MoveFileExW(
                temporaryPath.c_str(),
                path_.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            const DWORD error = GetLastError();
            std::wostringstream reason;
            reason << L"atomic replace failed with Win32 error " << error;
            LogFailure(L"save", path_, reason.str());
            std::error_code cleanupError;
            std::filesystem::remove(temporaryPath, cleanupError);
            return false;
        }

        LogCount(L"saved", persistedItems.size());
        lastAllocatedId_ = lastAllocatedId;
        return true;
    }
    catch (const std::exception& exception)
    {
        LogException(L"save", path_, exception);
    }
    catch (...)
    {
        LogFailure(L"save", path_, L"unknown error");
    }

    std::error_code cleanupError;
    std::filesystem::remove(temporaryPath, cleanupError);
    return false;
}
