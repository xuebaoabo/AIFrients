#include "usage/OnlineApiUsageStore.h"

#include "memory/MemoryJson.h"
#include "platform/windows/LocalAppDataPaths.h"

#include <Windows.h>

#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace
{
constexpr std::size_t MaximumRecordBytes = 64 * 1024;
std::mutex StoreMutex;

std::uint64_t CurrentFileTime() noexcept
{
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    ULARGE_INTEGER value{};
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    return value.QuadPart;
}

std::string FormatTimestamp(std::uint64_t timestamp)
{
    ULARGE_INTEGER value{};
    value.QuadPart = timestamp;
    FILETIME fileTime{value.LowPart, value.HighPart};
    SYSTEMTIME utc{};
    if (!FileTimeToSystemTime(&fileTime, &utc))
    {
        throw std::runtime_error("usage timestamp is invalid");
    }
    char text[25]{};
    sprintf_s(text, "%04u-%02u-%02uT%02u:%02u:%02uZ",
        static_cast<unsigned int>(utc.wYear),
        static_cast<unsigned int>(utc.wMonth),
        static_cast<unsigned int>(utc.wDay),
        static_cast<unsigned int>(utc.wHour),
        static_cast<unsigned int>(utc.wMinute),
        static_cast<unsigned int>(utc.wSecond));
    return text;
}

std::uint64_t ParseTimestamp(std::string_view text)
{
    if (text.size() != 20 || text[4] != '-' || text[7] != '-'
        || text[10] != 'T' || text[13] != ':' || text[16] != ':'
        || text[19] != 'Z')
    {
        throw std::runtime_error("usage timestamp format is invalid");
    }
    auto read = [text](std::size_t offset, std::size_t length)
    {
        unsigned int result = 0;
        const auto parsed = std::from_chars(
            text.data() + offset, text.data() + offset + length, result);
        if (parsed.ec != std::errc{} || parsed.ptr != text.data() + offset + length)
        {
            throw std::runtime_error("usage timestamp component is invalid");
        }
        return result;
    };
    SYSTEMTIME utc{};
    utc.wYear = static_cast<WORD>(read(0, 4));
    utc.wMonth = static_cast<WORD>(read(5, 2));
    utc.wDay = static_cast<WORD>(read(8, 2));
    utc.wHour = static_cast<WORD>(read(11, 2));
    utc.wMinute = static_cast<WORD>(read(14, 2));
    utc.wSecond = static_cast<WORD>(read(17, 2));
    FILETIME fileTime{};
    if (!SystemTimeToFileTime(&utc, &fileTime))
    {
        throw std::runtime_error("usage timestamp value is invalid");
    }
    ULARGE_INTEGER value{};
    value.LowPart = fileTime.dwLowDateTime;
    value.HighPart = fileTime.dwHighDateTime;
    return value.QuadPart;
}

const MemoryJson::Value& Require(
    const MemoryJson::Value& object,
    std::string_view name,
    MemoryJson::ValueType type)
{
    const MemoryJson::Value* value = object.FindMember(name);
    if (value == nullptr || value->type != type)
    {
        throw std::runtime_error("usage record field is missing or invalid");
    }
    return *value;
}

std::uint64_t ReadUnsigned(const MemoryJson::Value& object, std::string_view name)
{
    const std::int64_t value = Require(
        object, name, MemoryJson::ValueType::Integer).integerValue;
    if (value < 0)
    {
        throw std::runtime_error("usage record integer is negative");
    }
    return static_cast<std::uint64_t>(value);
}

OnlineApiUsageRecord ParseRecord(std::string_view line)
{
    const MemoryJson::Value root = MemoryJson::Parse(line);
    if (root.type != MemoryJson::ValueType::Object
        || ReadUnsigned(root, "version") != 1)
    {
        throw std::runtime_error("usage record schema is invalid");
    }
    OnlineApiUsageRecord record;
    record.timestampFileTimeUtc = ParseTimestamp(
        Require(root, "timestampUtc", MemoryJson::ValueType::String).stringValue);
    const std::string& provider = Require(
        root, "provider", MemoryJson::ValueType::String).stringValue;
    if (provider != "DeepSeek")
    {
        throw std::runtime_error("usage record provider is invalid");
    }
    record.provider = ChatProvider::DeepSeek;
    record.model = MemoryJson::Utf8ToWide(
        Require(root, "model", MemoryJson::ValueType::String).stringValue);
    record.source = ParseOnlineApiUsageSource(
        Require(root, "source", MemoryJson::ValueType::String).stringValue);
    record.success = Require(
        root, "success", MemoryJson::ValueType::Boolean).booleanValue;
    record.httpStatus = static_cast<int>(ReadUnsigned(root, "httpStatus"));
    record.latencyMilliseconds = ReadUnsigned(root, "latencyMs");
    record.promptTokens = ReadUnsigned(root, "promptTokens");
    record.promptCacheHitTokens = ReadUnsigned(root, "promptCacheHitTokens");
    record.promptCacheMissTokens = ReadUnsigned(root, "promptCacheMissTokens");
    record.promptCacheDetailsAvailable = Require(
        root, "promptCacheDetailsAvailable",
        MemoryJson::ValueType::Boolean).booleanValue;
    record.completionTokens = ReadUnsigned(root, "completionTokens");
    record.totalTokens = ReadUnsigned(root, "totalTokens");
    record.hasEstimate = Require(
        root, "hasEstimate", MemoryJson::ValueType::Boolean).booleanValue;
    const std::string& costText = Require(
        root, "estimatedCostUsd", MemoryJson::ValueType::String).stringValue;
    std::size_t consumed = 0;
    record.estimatedCostUsd = std::stod(costText, &consumed);
    if (consumed != costText.size() || !std::isfinite(record.estimatedCostUsd)
        || record.estimatedCostUsd < 0.0)
    {
        throw std::runtime_error("usage cost is invalid");
    }
    record.pricingProfileId = Require(
        root, "pricingProfileId", MemoryJson::ValueType::String).stringValue;
    record.errorCategory = Require(
        root, "errorCategory", MemoryJson::ValueType::String).stringValue;
    return record;
}

std::string SerializeRecord(const OnlineApiUsageRecord& record)
{
    std::string json = "{\"version\":1,\"timestampUtc\":";
    MemoryJson::AppendEscapedString(json, FormatTimestamp(
        record.timestampFileTimeUtc == 0 ? CurrentFileTime() : record.timestampFileTimeUtc));
    json += ",\"provider\":\"DeepSeek\",\"model\":";
    MemoryJson::AppendEscapedString(json, record.model);
    json += ",\"source\":";
    MemoryJson::AppendEscapedString(json, GetOnlineApiUsageSourceId(record.source));
    json += ",\"success\":";
    json += record.success ? "true" : "false";
    auto appendInteger = [&json](std::string_view name, std::uint64_t value)
    {
        json += ",\"";
        json += name;
        json += "\":" + std::to_string(value);
    };
    appendInteger("httpStatus", static_cast<std::uint64_t>(
        record.httpStatus < 0 ? 0 : record.httpStatus));
    appendInteger("latencyMs", record.latencyMilliseconds);
    appendInteger("promptTokens", record.promptTokens);
    appendInteger("promptCacheHitTokens", record.promptCacheHitTokens);
    appendInteger("promptCacheMissTokens", record.promptCacheMissTokens);
    json += ",\"promptCacheDetailsAvailable\":";
    json += record.promptCacheDetailsAvailable ? "true" : "false";
    appendInteger("completionTokens", record.completionTokens);
    appendInteger("totalTokens", record.totalTokens);
    json += ",\"hasEstimate\":";
    json += record.hasEstimate ? "true" : "false";
    std::ostringstream cost;
    cost << std::setprecision(17) << record.estimatedCostUsd;
    json += ",\"estimatedCostUsd\":";
    MemoryJson::AppendEscapedString(json, cost.str());
    json += ",\"pricingProfileId\":";
    MemoryJson::AppendEscapedString(json, record.pricingProfileId);
    json += ",\"errorCategory\":";
    MemoryJson::AppendEscapedString(json, record.errorCategory);
    json.push_back('}');
    return json;
}
}

const char* GetOnlineApiUsageSourceId(OnlineApiUsageSource source) noexcept
{
    switch (source)
    {
    case OnlineApiUsageSource::Conversation: return "conversation";
    case OnlineApiUsageSource::LongTermMemory: return "long_term_memory";
    case OnlineApiUsageSource::Reminder: return "reminder";
    case OnlineApiUsageSource::Proactive: return "proactive";
    case OnlineApiUsageSource::Other: return "other";
    }
    return "other";
}

OnlineApiUsageSource ParseOnlineApiUsageSource(const std::string& value) noexcept
{
    if (value == "conversation") return OnlineApiUsageSource::Conversation;
    if (value == "long_term_memory") return OnlineApiUsageSource::LongTermMemory;
    if (value == "reminder") return OnlineApiUsageSource::Reminder;
    if (value == "proactive") return OnlineApiUsageSource::Proactive;
    return OnlineApiUsageSource::Other;
}

std::filesystem::path OnlineApiUsageStore::GetStorePath()
{
    return GetAIFriendsLocalDataDirectory() / L"online_api_usage.jsonl";
}

OnlineApiUsageStore::OnlineApiUsageStore(std::filesystem::path path)
    : path_(std::move(path))
{
}

bool OnlineApiUsageStore::Append(const OnlineApiUsageRecord& record) const noexcept
{
    if (path_.empty())
    {
        return false;
    }
    try
    {
        const std::string line = SerializeRecord(record);
        std::lock_guard lock(StoreMutex);
        std::error_code error;
        std::filesystem::create_directories(path_.parent_path(), error);
        if (error)
        {
            return false;
        }
        std::ofstream output(path_, std::ios::binary | std::ios::app);
        if (!output)
        {
            return false;
        }
        output << line << '\n';
        output.flush();
        return static_cast<bool>(output);
    }
    catch (...)
    {
        return false;
    }
}

void OnlineApiUsageStore::VisitRecords(const RecordVisitor& visitor) const noexcept
{
    if (path_.empty() || !visitor)
    {
        return;
    }
    try
    {
        std::lock_guard lock(StoreMutex);
        std::ifstream input(path_, std::ios::binary);
        if (!input)
        {
            return;
        }
        std::string line;
        while (std::getline(input, line))
        {
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            if (line.empty() || line.size() > MaximumRecordBytes)
            {
                continue;
            }
            try
            {
                visitor(ParseRecord(line));
            }
            catch (...)
            {
                // A damaged JSONL record is isolated from every other record.
            }
        }
    }
    catch (...)
    {
        // Usage telemetry must never affect application startup or chat.
    }
}
