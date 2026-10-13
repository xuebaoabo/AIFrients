#include "reminder/ReminderStore.h"

#include "memory/MemoryJson.h"
#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <algorithm>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>

namespace
{
constexpr std::int64_t StoreFormatVersion = 1;
constexpr std::uintmax_t MaximumStoreBytes = 1024 * 1024;

void LogFailure(std::wstring_view operation, const std::filesystem::path& path) noexcept
{
    DesktopPresentationDebugLog::Write(
        std::wstring(L"Reminder store ") + std::wstring(operation)
        + L" failed for " + path.wstring() + L"; pending reminders use safe fallback state.");
}

bool IsWhitespaceOnly(std::string_view text) noexcept
{
    return std::all_of(
        text.begin(),
        text.end(),
        [](char value)
        {
            return value == ' ' || value == '\t' || value == '\r' || value == '\n';
        });
}

ReminderItem ParseReminderLine(std::string_view line, bool withAttachments)
{
    const MemoryJson::Value root = MemoryJson::Parse(line);
    if (!(withAttachments ? root.HasExactlyMembers({"id", "text", "dueAtUtc", "createdAtUtc", "attachments"})
        : root.HasExactlyMembers({"id", "text", "dueAtUtc", "createdAtUtc"})))
    {
        throw std::runtime_error("reminder item schema is invalid");
    }
    const MemoryJson::Value* id = root.FindMember("id");
    const MemoryJson::Value* text = root.FindMember("text");
    const MemoryJson::Value* dueAtUtc = root.FindMember("dueAtUtc");
    const MemoryJson::Value* createdAtUtc = root.FindMember("createdAtUtc");
    if (id == nullptr || id->type != MemoryJson::ValueType::Integer
        || id->integerValue <= 0
        || text == nullptr || text->type != MemoryJson::ValueType::String
        || dueAtUtc == nullptr || dueAtUtc->type != MemoryJson::ValueType::String
        || createdAtUtc == nullptr
        || createdAtUtc->type != MemoryJson::ValueType::String)
    {
        throw std::runtime_error("reminder item values are invalid");
    }

    ReminderItem item;
    if (withAttachments) item.attachments = ParseLocalAttachments(*root.FindMember("attachments"));
    item.id = static_cast<std::uint64_t>(id->integerValue);
    item.text = TrimReminderText(MemoryJson::Utf8ToWide(text->stringValue));
    if (!IsSafeReminderText(item.text)
        || !TryParseReminderUtcTimestamp(
            dueAtUtc->stringValue, item.dueAtFileTime)
        || !TryParseReminderUtcTimestamp(
            createdAtUtc->stringValue, item.createdAtFileTime)
        || item.dueAtFileTime <= item.createdAtFileTime)
    {
        throw std::runtime_error("reminder item content is invalid");
    }
    return item;
}
}

std::vector<ReminderItem> ReminderStore::Load(
    const std::filesystem::path& path) noexcept
{
    StoreLoadStatus status;
    return Load(path, status);
}

std::vector<ReminderItem> ReminderStore::Load(
    const std::filesystem::path& path, StoreLoadStatus& status) noexcept
{
    status = StoreLoadStatus::Error;
    try
    {
        std::error_code fileError;
        if (!std::filesystem::exists(path, fileError))
        {
            if (fileError)
            {
                LogFailure(L"load", path);
            }
            else
            {
                status = StoreLoadStatus::Missing;
            }
            return {};
        }
        const std::uintmax_t fileSize = std::filesystem::file_size(path, fileError);
        if (fileError || fileSize > MaximumStoreBytes)
        {
            throw std::runtime_error("reminder store exceeds the safety limit");
        }
        std::ifstream input(path, std::ios::binary);
        if (!input)
        {
            throw std::runtime_error("reminder store could not be opened");
        }
        std::ostringstream content;
        content << input.rdbuf();
        if (input.bad())
        {
            throw std::runtime_error("reminder store read failed");
        }
        const std::string document = content.str();
        if (document.empty() || IsWhitespaceOnly(document))
        {
            status = StoreLoadStatus::Loaded;
            return {};
        }

        std::istringstream lines(document);
        std::string line;
        if (!std::getline(lines, line))
        {
            return {};
        }
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        const MemoryJson::Value header = MemoryJson::Parse(line);
        const MemoryJson::Value* version = header.FindMember("version");
        if (!header.HasExactlyMembers({"version"})
            || version == nullptr
            || version->type != MemoryJson::ValueType::Integer
            || (version->integerValue != StoreFormatVersion && version->integerValue != 2))
        {
            throw std::runtime_error("reminder store version is unsupported");
        }

        std::vector<ReminderItem> reminders;
        std::unordered_set<std::uint64_t> ids;
        while (std::getline(lines, line))
        {
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            if (line.empty())
            {
                throw std::runtime_error("reminder store contains an empty item line");
            }
            ReminderItem item = ParseReminderLine(line, version->integerValue == 2);
            if (!ids.insert(item.id).second)
            {
                throw std::runtime_error("reminder store contains a duplicate id");
            }
            reminders.push_back(std::move(item));
            if (reminders.size() > MaximumPendingReminders)
            {
                throw std::runtime_error("reminder store exceeds the pending limit");
            }
        }
        status = StoreLoadStatus::Loaded;
        return reminders;
    }
    catch (const std::exception& exception)
    {
        OutputDebugStringA("Reminder store load failed: ");
        OutputDebugStringA(exception.what());
        OutputDebugStringA("\n");
        LogFailure(L"load", path);
    }
    catch (...)
    {
        LogFailure(L"load", path);
    }
    return {};
}

bool ReminderStore::Save(
    const std::filesystem::path& path,
    const std::vector<ReminderItem>& reminders) noexcept
{
    std::filesystem::path temporaryPath = path;
    temporaryPath += L".tmp";
    try
    {
        if (reminders.size() > MaximumPendingReminders)
        {
            throw std::runtime_error("too many pending reminders to save");
        }
        const bool withAttachments = std::any_of(reminders.begin(),reminders.end(),[](const auto& item) { return !item.attachments.empty(); });
        std::string document = withAttachments ? "{\"version\":2}\n" : "{\"version\":1}\n";
        for (const ReminderItem& item : reminders)
        {
            if (item.id == 0 || !ValidLocalAttachments(item.attachments) || !IsSafeReminderText(item.text)
                || item.createdAtFileTime == 0
                || item.dueAtFileTime <= item.createdAtFileTime)
            {
                throw std::runtime_error("invalid reminder item cannot be saved");
            }
            document += "{\"id\":" + std::to_string(item.id) + ",\"text\":";
            MemoryJson::AppendEscapedString(document, item.text);
            document += ",\"dueAtUtc\":";
            MemoryJson::AppendEscapedString(
                document, FormatReminderUtcTimestamp(item.dueAtFileTime));
            document += ",\"createdAtUtc\":";
            MemoryJson::AppendEscapedString(
                document, FormatReminderUtcTimestamp(item.createdAtFileTime));
            if (withAttachments) { document += ",\"attachments\":"; AppendLocalAttachments(document,item.attachments); }
            document += "}\n";
        }

        std::error_code directoryError;
        std::filesystem::create_directories(path.parent_path(), directoryError);
        if (directoryError)
        {
            throw std::system_error(
                directoryError, "reminder store directory creation failed");
        }
        std::ofstream output(temporaryPath, std::ios::binary | std::ios::trunc);
        if (!output)
        {
            throw std::runtime_error("temporary reminder store could not be opened");
        }
        output.write(document.data(), static_cast<std::streamsize>(document.size()));
        output.flush();
        if (!output)
        {
            throw std::runtime_error("temporary reminder store write failed");
        }
        output.close();
        if (!output)
        {
            throw std::runtime_error("temporary reminder store close failed");
        }
        if (!MoveFileExW(
                temporaryPath.c_str(),
                path.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "reminder store atomic replace failed");
        }
        return true;
    }
    catch (...)
    {
        DeleteFileW(temporaryPath.c_str());
        LogFailure(L"save", path);
        return false;
    }
}
