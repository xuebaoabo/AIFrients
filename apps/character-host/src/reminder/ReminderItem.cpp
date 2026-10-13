#include "reminder/ReminderItem.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cwctype>
#include <stdexcept>

namespace
{
bool ContainsInsensitive(
    std::wstring_view text,
    std::wstring_view pattern) noexcept
{
    if (pattern.empty() || pattern.size() > text.size())
    {
        return false;
    }
    for (std::size_t start = 0; start + pattern.size() <= text.size(); ++start)
    {
        bool matches = true;
        for (std::size_t offset = 0; offset < pattern.size(); ++offset)
        {
            if (std::towlower(text[start + offset])
                != std::towlower(pattern[offset]))
            {
                matches = false;
                break;
            }
        }
        if (matches)
        {
            return true;
        }
    }
    return false;
}

bool ContainsLongDigitSequence(std::wstring_view text) noexcept
{
    std::size_t consecutiveDigits = 0;
    for (const wchar_t character : text)
    {
        if (character >= L'0' && character <= L'9')
        {
            ++consecutiveDigits;
            if (consecutiveDigits >= 12)
            {
                return true;
            }
        }
        else
        {
            consecutiveDigits = 0;
        }
    }
    return false;
}

std::uint64_t FileTimeValue(const FILETIME& fileTime) noexcept
{
    ULARGE_INTEGER value{};
    value.LowPart = fileTime.dwLowDateTime;
    value.HighPart = fileTime.dwHighDateTime;
    return value.QuadPart;
}

FILETIME ToFileTime(std::uint64_t value) noexcept
{
    ULARGE_INTEGER integer{};
    integer.QuadPart = value;
    return FILETIME{integer.LowPart, integer.HighPart};
}
}

std::wstring TrimReminderText(std::wstring_view text)
{
    std::size_t first = 0;
    while (first < text.size() && std::iswspace(text[first]) != 0)
    {
        ++first;
    }
    std::size_t last = text.size();
    while (last > first && std::iswspace(text[last - 1]) != 0)
    {
        --last;
    }
    return std::wstring(text.substr(first, last - first));
}

std::size_t CountReminderTextCharacters(std::wstring_view text) noexcept
{
    std::size_t characters = 0;
    for (std::size_t index = 0; index < text.size(); ++index)
    {
        if (text[index] >= 0xD800 && text[index] <= 0xDBFF
            && index + 1 < text.size() && text[index + 1] >= 0xDC00 && text[index + 1] <= 0xDFFF)
            ++index;
        ++characters;
    }
    return characters;
}

bool IsSafeReminderText(std::wstring_view text) noexcept
{
    std::size_t characters = 0;
    for (std::size_t index = 0; index < text.size(); ++index)
    {
        const wchar_t value = text[index];
        if (value < 0x20 || (value >= 0x7F && value <= 0x9F)
            || value == 0x2028 || value == 0x2029)
        {
            return false;
        }
        if (value >= 0xD800 && value <= 0xDBFF)
        {
            if (index + 1 >= text.size()
                || text[index + 1] < 0xDC00
                || text[index + 1] > 0xDFFF)
            {
                return false;
            }
            ++index;
        }
        else if (value >= 0xDC00 && value <= 0xDFFF)
        {
            return false;
        }
        ++characters;
        if (characters > MaximumReminderTextCharacters)
        {
            return false;
        }
    }
    if (characters == 0 || ContainsLongDigitSequence(text))
    {
        return false;
    }

    constexpr std::array<std::wstring_view, 13> SecretPatterns{
        L"password", L"api key", L"apikey", L"access token",
        L"private key", L"one-time password", L"otp",
        L"密码", L"密钥", L"访问令牌", L"验证码", L"银行卡", L"令牌"};
    return std::none_of(
        SecretPatterns.begin(),
        SecretPatterns.end(),
        [text](std::wstring_view pattern)
        {
            return ContainsInsensitive(text, pattern);
        });
}

std::uint64_t GetCurrentReminderUtcFileTime() noexcept
{
    FILETIME fileTime{};
    GetSystemTimeAsFileTime(&fileTime);
    return FileTimeValue(fileTime);
}

bool TryParseReminderUtcTimestamp(
    std::string_view timestamp,
    std::uint64_t& fileTimeValue) noexcept
{
    try
    {
        if (timestamp.size() != 20 || timestamp[4] != '-'
            || timestamp[7] != '-' || timestamp[10] != 'T'
            || timestamp[13] != ':' || timestamp[16] != ':'
            || timestamp[19] != 'Z')
        {
            return false;
        }
        unsigned int year = 0;
        unsigned int month = 0;
        unsigned int day = 0;
        unsigned int hour = 0;
        unsigned int minute = 0;
        unsigned int second = 0;
        if (sscanf_s(
                std::string(timestamp).c_str(),
                "%4u-%2u-%2uT%2u:%2u:%2uZ",
                &year, &month, &day, &hour, &minute, &second) != 6)
        {
            return false;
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
            return false;
        }
        SYSTEMTIME roundTrip{};
        if (!FileTimeToSystemTime(&fileTime, &roundTrip)
            || roundTrip.wYear != systemTime.wYear
            || roundTrip.wMonth != systemTime.wMonth
            || roundTrip.wDay != systemTime.wDay
            || roundTrip.wHour != systemTime.wHour
            || roundTrip.wMinute != systemTime.wMinute
            || roundTrip.wSecond != systemTime.wSecond)
        {
            return false;
        }
        fileTimeValue = FileTimeValue(fileTime);
        return fileTimeValue != 0;
    }
    catch (...)
    {
        return false;
    }
}

std::string FormatReminderUtcTimestamp(std::uint64_t fileTimeValue)
{
    if (fileTimeValue == 0)
    {
        throw std::invalid_argument("reminder UTC FILETIME must not be zero");
    }
    SYSTEMTIME systemTime{};
    const FILETIME fileTime = ToFileTime(fileTimeValue);
    if (!FileTimeToSystemTime(&fileTime, &systemTime))
    {
        throw std::runtime_error("reminder UTC FILETIME is invalid");
    }
    char timestamp[21]{};
    const int length = sprintf_s(
        timestamp,
        "%04u-%02u-%02uT%02u:%02u:%02uZ",
        static_cast<unsigned int>(systemTime.wYear),
        static_cast<unsigned int>(systemTime.wMonth),
        static_cast<unsigned int>(systemTime.wDay),
        static_cast<unsigned int>(systemTime.wHour),
        static_cast<unsigned int>(systemTime.wMinute),
        static_cast<unsigned int>(systemTime.wSecond));
    if (length != 20)
    {
        throw std::runtime_error("reminder UTC timestamp formatting failed");
    }
    return std::string(timestamp, 20);
}
