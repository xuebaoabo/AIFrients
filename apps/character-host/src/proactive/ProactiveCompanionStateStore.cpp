#include "proactive/ProactiveCompanionStateStore.h"

#include "memory/MemoryJson.h"
#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace
{
constexpr std::int64_t StateFormatVersion = 2;
constexpr std::uintmax_t MaximumStateBytes = 16 * 1024;

void LogFailure(std::wstring_view operation, const std::filesystem::path& path) noexcept
{
    DesktopPresentationDebugLog::Write(
        std::wstring(L"Proactive state ") + std::wstring(operation)
        + L" failed for " + path.wstring()
        + (operation == L"save" ? L"; in-process state remains active." : L"; safe defaults remain active."));
}

bool IsLocalDate(std::string_view value) noexcept
{
    if (value.size() != 10 || value[4] != '-' || value[7] != '-')
    {
        return false;
    }
    for (std::size_t index = 0; index < value.size(); ++index)
    {
        if (index != 4 && index != 7
            && (value[index] < '0' || value[index] > '9'))
        {
            return false;
        }
    }
    return true;
}

bool IsUtcTimestamp(std::string_view value) noexcept
{
    if (value.size() != 20 || value[4] != '-' || value[7] != '-'
        || value[10] != 'T' || value[13] != ':' || value[16] != ':'
        || value[19] != 'Z')
    {
        return false;
    }
    for (std::size_t index = 0; index < value.size(); ++index)
    {
        if (index != 4 && index != 7 && index != 10 && index != 13
            && index != 16 && index != 19
            && (value[index] < '0' || value[index] > '9'))
        {
            return false;
        }
    }
    return true;
}

std::uint64_t FileTimeValue(const FILETIME& value) noexcept
{
    ULARGE_INTEGER integer{};
    integer.LowPart = value.dwLowDateTime;
    integer.HighPart = value.dwHighDateTime;
    return integer.QuadPart;
}

FILETIME ToFileTime(std::uint64_t value) noexcept
{
    ULARGE_INTEGER integer{};
    integer.QuadPart = value;
    return FILETIME{integer.LowPart, integer.HighPart};
}

std::uint64_t ParseUtcTimestamp(std::string_view value)
{
    if (value.empty())
    {
        return 0;
    }
    unsigned int year = 0;
    unsigned int month = 0;
    unsigned int day = 0;
    unsigned int hour = 0;
    unsigned int minute = 0;
    unsigned int second = 0;
    if (!IsUtcTimestamp(value)
        || sscanf_s(
            std::string(value).c_str(),
            "%4u-%2u-%2uT%2u:%2u:%2uZ",
            &year,
            &month,
            &day,
            &hour,
            &minute,
            &second) != 6)
    {
        throw std::runtime_error("proactive state UTC timestamp is invalid");
    }
    SYSTEMTIME systemTime{};
    systemTime.wYear = static_cast<WORD>(year);
    systemTime.wMonth = static_cast<WORD>(month);
    systemTime.wDay = static_cast<WORD>(day);
    systemTime.wHour = static_cast<WORD>(hour);
    systemTime.wMinute = static_cast<WORD>(minute);
    systemTime.wSecond = static_cast<WORD>(second);
    FILETIME fileTime{};
    if (!SystemTimeToFileTime(&systemTime, &fileTime))
    {
        throw std::runtime_error("proactive state UTC timestamp is out of range");
    }
    return FileTimeValue(fileTime);
}

std::string FormatUtcTimestamp(std::uint64_t value)
{
    if (value == 0)
    {
        return {};
    }
    const FILETIME fileTime = ToFileTime(value);
    SYSTEMTIME systemTime{};
    if (!FileTimeToSystemTime(&fileTime, &systemTime))
    {
        throw std::runtime_error("proactive state FILETIME is invalid");
    }
    char text[21]{};
    const int length = sprintf_s(
        text,
        "%04u-%02u-%02uT%02u:%02u:%02uZ",
        static_cast<unsigned int>(systemTime.wYear),
        static_cast<unsigned int>(systemTime.wMonth),
        static_cast<unsigned int>(systemTime.wDay),
        static_cast<unsigned int>(systemTime.wHour),
        static_cast<unsigned int>(systemTime.wMinute),
        static_cast<unsigned int>(systemTime.wSecond));
    if (length != 20)
    {
        throw std::runtime_error("proactive state UTC timestamp formatting failed");
    }
    return std::string(text, static_cast<std::size_t>(length));
}
}

ProactiveCompanionState ProactiveCompanionStateStore::Load(
    const std::filesystem::path& path) noexcept
{
    try
    {
        std::error_code fileError;
        if (!std::filesystem::exists(path, fileError))
        {
            if (fileError)
            {
                LogFailure(L"load", path);
            }
            return {};
        }
        const std::uintmax_t fileSize = std::filesystem::file_size(path, fileError);
        if (fileError || fileSize > MaximumStateBytes)
        {
            throw std::runtime_error("proactive state file exceeds the safety limit");
        }
        std::ifstream input(path, std::ios::binary);
        if (!input)
        {
            throw std::runtime_error("proactive state file could not be opened");
        }
        std::ostringstream content;
        content << input.rdbuf();
        if (input.bad())
        {
            throw std::runtime_error("proactive state file read failed");
        }

        const MemoryJson::Value root = MemoryJson::Parse(content.str());
        const MemoryJson::Value* version = root.FindMember("version");
        if (version == nullptr || version->type != MemoryJson::ValueType::Integer
            || !((version->integerValue == 1 && root.HasExactlyMembers(
                    {"version", "localDate", "dailyCount", "lastShownAt"}))
                || (version->integerValue == StateFormatVersion && root.HasExactlyMembers(
                    {"version", "localDate", "dailyCount", "lastShownAt", "companionPauseUntil"}))))
        {
            throw std::runtime_error("proactive state schema is invalid");
        }
        const MemoryJson::Value* localDate = root.FindMember("localDate");
        const MemoryJson::Value* dailyCount = root.FindMember("dailyCount");
        const MemoryJson::Value* lastShownAt = root.FindMember("lastShownAt");
        const MemoryJson::Value* pauseUntil = root.FindMember("companionPauseUntil");
        if ((pauseUntil != nullptr && pauseUntil->type != MemoryJson::ValueType::String)
            || localDate == nullptr || localDate->type != MemoryJson::ValueType::String
            || !IsLocalDate(localDate->stringValue)
            || dailyCount == nullptr || dailyCount->type != MemoryJson::ValueType::Integer
            || dailyCount->integerValue < 0
            || dailyCount->integerValue > std::numeric_limits<int>::max()
            || lastShownAt == nullptr || lastShownAt->type != MemoryJson::ValueType::String)
        {
            throw std::runtime_error("proactive state values are invalid");
        }

        return ProactiveCompanionState{
            localDate->stringValue,
            static_cast<int>(dailyCount->integerValue),
            ParseUtcTimestamp(lastShownAt->stringValue),
            pauseUntil != nullptr ? ParseUtcTimestamp(pauseUntil->stringValue) : 0};
    }
    catch (const std::exception& exception)
    {
        OutputDebugStringA("Proactive state load failed: ");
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

bool ProactiveCompanionStateStore::Save(
    const std::filesystem::path& path,
    const ProactiveCompanionState& state) noexcept
{
    std::filesystem::path temporaryPath = path;
    temporaryPath += L".tmp";
    try
    {
        std::error_code directoryError;
        std::filesystem::create_directories(path.parent_path(), directoryError);
        if (directoryError)
        {
            throw std::system_error(directoryError, "proactive state directory creation failed");
        }

        std::string json = "{\n  \"version\": 2,\n  \"localDate\": ";
        MemoryJson::AppendEscapedString(json, state.localDate);
        json += ",\n  \"dailyCount\": ";
        json += std::to_string(state.dailyCount);
        json += ",\n  \"lastShownAt\": ";
        MemoryJson::AppendEscapedString(json, FormatUtcTimestamp(state.lastShownFileTime));
        json += ",\n  \"companionPauseUntil\": ";
        MemoryJson::AppendEscapedString(json, FormatUtcTimestamp(state.companionPauseUntilFileTime));
        json += "\n}\n";

        std::ofstream output(temporaryPath, std::ios::binary | std::ios::trunc);
        if (!output)
        {
            throw std::runtime_error("temporary proactive state file could not be opened");
        }
        output.write(json.data(), static_cast<std::streamsize>(json.size()));
        output.flush();
        if (!output)
        {
            throw std::runtime_error("temporary proactive state file write failed");
        }
        output.close();
        if (!output)
        {
            throw std::runtime_error("temporary proactive state file close failed");
        }
        if (!MoveFileExW(
                temporaryPath.c_str(),
                path.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "proactive state atomic replace failed");
        }
        return true;
    }
    catch (...)
    {
        LogFailure(L"save", path);
        std::error_code cleanupError;
        std::filesystem::remove(temporaryPath, cleanupError);
        return false;
    }
}

std::string ProactiveCompanionStateStore::FormatUtcTimestamp(std::uint64_t value)
{
    return ::FormatUtcTimestamp(value);
}
