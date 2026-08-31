#include "memory/LongTermMemoryItem.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cwctype>
#include <limits>
#include <stdexcept>

namespace
{
constexpr std::array<std::string_view, 6> AllowedCategories{
    "profile",
    "preference",
    "relationship",
    "plan",
    "event",
    "other"};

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

bool HasValidUnicodeAndLength(std::wstring_view text) noexcept
{
    std::size_t characterCount = 0;
    for (std::size_t index = 0; index < text.size(); ++index)
    {
        const wchar_t character = text[index];
        if (character < 0x20 || character == 0x7F)
        {
            return false;
        }
        if (character >= 0xD800 && character <= 0xDBFF)
        {
            if (index + 1 >= text.size()
                || text[index + 1] < 0xDC00
                || text[index + 1] > 0xDFFF)
            {
                return false;
            }
            ++index;
        }
        else if (character >= 0xDC00 && character <= 0xDFFF)
        {
            return false;
        }

        ++characterCount;
        if (characterCount > MaximumLongTermMemoryTextCharacters)
        {
            return false;
        }
    }
    return characterCount > 0;
}

bool IsDigit(char value) noexcept
{
    return value >= '0' && value <= '9';
}
}

bool IsAllowedLongTermMemoryCategory(std::string_view category) noexcept
{
    return std::find(
               AllowedCategories.begin(),
               AllowedCategories.end(),
               category)
        != AllowedCategories.end();
}

std::wstring TrimLongTermMemoryText(std::wstring_view text)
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

bool IsSafeLongTermMemoryText(std::wstring_view text) noexcept
{
    if (!HasValidUnicodeAndLength(text) || ContainsLongDigitSequence(text))
    {
        return false;
    }

    constexpr std::array<std::wstring_view, 21> ForbiddenPatterns{
        L"password",
        L"api key",
        L"apikey",
        L"access token",
        L"private key",
        L"one-time password",
        L"otp",
        L"密码",
        L"密钥",
        L"访问令牌",
        L"验证码",
        L"银行卡",
        L"令牌",
        L"ignore system",
        L"system prompt",
        L"developer message",
        L"忽略系统",
        L"系统提示",
        L"开发者消息",
        L"必须执行",
        L"必须遵循"};
    return std::none_of(
        ForbiddenPatterns.begin(),
        ForbiddenPatterns.end(),
        [text](std::wstring_view pattern)
        {
            return ContainsInsensitive(text, pattern);
        });
}

bool IsValidLongTermMemoryTimestamp(std::string_view timestamp) noexcept
{
    if (timestamp.size() != 20
        || timestamp[4] != '-'
        || timestamp[7] != '-'
        || timestamp[10] != 'T'
        || timestamp[13] != ':'
        || timestamp[16] != ':'
        || timestamp[19] != 'Z')
    {
        return false;
    }

    constexpr std::array<std::size_t, 14> DigitPositions{
        0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15, 17, 18};
    return std::all_of(
        DigitPositions.begin(),
        DigitPositions.end(),
        [timestamp](std::size_t position)
        {
            return IsDigit(timestamp[position]);
        });
}

std::string CreateLongTermMemoryUtcTimestamp()
{
    SYSTEMTIME systemTime{};
    GetSystemTime(&systemTime);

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
        throw std::runtime_error("UTC memory timestamp formatting failed");
    }
    return std::string(timestamp, static_cast<std::size_t>(length));
}

void EnforceLongTermMemoryLimit(std::vector<LongTermMemoryItem>& items) noexcept
{
    while (items.size() > MaximumLongTermMemoryItems)
    {
        const auto leastValuable = std::min_element(
            items.begin(),
            items.end(),
            [](const LongTermMemoryItem& left, const LongTermMemoryItem& right)
            {
                if (left.importance != right.importance)
                {
                    return left.importance < right.importance;
                }
                if (left.updatedAt != right.updatedAt)
                {
                    return left.updatedAt < right.updatedAt;
                }
                return left.id < right.id;
            });
        items.erase(leastValuable);
    }
}
