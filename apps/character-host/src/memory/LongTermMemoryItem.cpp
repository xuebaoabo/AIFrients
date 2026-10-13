#include "memory/LongTermMemoryItem.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cwctype>
#include <limits>
#include <set>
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

bool IsCjk(wchar_t character) noexcept
{
    return (character >= 0x3400 && character <= 0x9FFF)
        || (character >= 0xF900 && character <= 0xFAFF);
}

std::wstring NormalizeMemoryText(std::wstring_view text)
{
    std::wstring normalized;
    bool spacePending = false;
    for (const wchar_t character : text)
    {
        if (std::iswspace(character) != 0)
        {
            spacePending = !normalized.empty();
            continue;
        }
        if (spacePending)
        {
            normalized.push_back(L' ');
            spacePending = false;
        }
        normalized.push_back(static_cast<wchar_t>(std::towlower(character)));
    }
    while (!normalized.empty()
        && (normalized.back() == L'.' || normalized.back() == L'。'
            || normalized.back() == L'!' || normalized.back() == L'！'))
    {
        normalized.pop_back();
    }
    return normalized;
}

std::set<std::wstring> MemorySearchTerms(std::wstring_view text)
{
    constexpr std::array<std::wstring_view, 23> StopWords{
        L"the", L"and", L"for", L"that", L"this", L"you", L"your", L"with",
        L"what", L"have", L"about", L"from", L"can", L"are", L"was",
        L"我想", L"帮我", L"可以", L"什么", L"今天", L"现在", L"一下", L"一个"};
    std::set<std::wstring> terms;
    for (std::size_t index = 0; index < text.size();)
    {
        if (IsCjk(text[index]))
        {
            if (index + 1 < text.size() && IsCjk(text[index + 1]))
            {
                terms.emplace(text.substr(index, 2));
            }
            ++index;
            continue;
        }
        if ((text[index] >= L'a' && text[index] <= L'z')
            || (text[index] >= L'0' && text[index] <= L'9'))
        {
            const std::size_t start = index++;
            while (index < text.size()
                && ((text[index] >= L'a' && text[index] <= L'z')
                    || (text[index] >= L'0' && text[index] <= L'9')))
            {
                ++index;
            }
            if (index - start >= 2)
            {
                terms.emplace(text.substr(start, index - start));
            }
            continue;
        }
        ++index;
    }
    for (const std::wstring_view stopWord : StopWords)
    {
        terms.erase(std::wstring(stopWord));
    }
    return terms;
}

bool ContainsAny(std::wstring_view query, std::initializer_list<std::wstring_view> patterns)
{
    return std::any_of(patterns.begin(), patterns.end(), [query](std::wstring_view pattern)
    {
        return query.find(pattern) != std::wstring_view::npos;
    });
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

bool AreEquivalentLongTermMemoryTexts(std::wstring_view left, std::wstring_view right)
{
    return NormalizeMemoryText(left) == NormalizeMemoryText(right);
}

std::string_view ClassifyExplicitLongTermMemoryText(std::wstring_view text) noexcept
{
    constexpr std::array<std::wstring_view, 4> ProfilePrefixes{
        L"我叫", L"我的名字是", L"你可以叫我", L"我的生日是"};
    constexpr std::array<std::wstring_view, 6> PreferencePrefixes{
        L"我喜欢", L"我不喜欢", L"我讨厌", L"我偏好", L"我爱喝", L"我爱吃"};
    for (const auto prefix : ProfilePrefixes)
        if (text.starts_with(prefix)) return "profile";
    for (const auto prefix : PreferencePrefixes)
        if (text.starts_with(prefix)) return "preference";
    return "other";
}

std::vector<LongTermMemoryItem> SelectRelevantLongTermMemories(
    const std::vector<LongTermMemoryItem>& items,
    std::wstring_view query,
    std::size_t maximumItems,
    std::size_t maximumTextCharacters)
{
    const std::wstring normalizedQuery = NormalizeMemoryText(query);
    const std::set<std::wstring> queryTerms = MemorySearchTerms(normalizedQuery);
    const bool overview = normalizedQuery.empty() || ContainsAny(normalizedQuery,
        {L"记住了什么", L"记得我什么", L"查看记忆", L"remember about me"});
    struct RankedItem final
    {
        const LongTermMemoryItem* item;
        std::size_t score;
    };
    std::vector<RankedItem> ranked;
    for (const LongTermMemoryItem& item : items)
    {
        if (!IsSafeLongTermMemoryText(item.text))
        {
            continue;
        }
        const auto terms = MemorySearchTerms(NormalizeMemoryText(item.text));
        const std::string_view category = item.category == "other"
            ? ClassifyExplicitLongTermMemoryText(item.text) : std::string_view(item.category);
        std::size_t score = 0;
        for (const std::wstring& term : queryTerms)
        {
            if (terms.contains(term))
            {
                ++score;
            }
        }
        if ((category == "preference" && ContainsAny(normalizedQuery,
                {L"喜欢", L"偏好", L"爱吃", L"爱喝", L"喝什么", L"吃什么", L"讨厌", L"like", L"prefer"}))
            || (category == "profile" && ContainsAny(normalizedQuery,
                {L"名字", L"叫什么", L"生日", L"住哪", L"工作", L"name", L"birthday"}))
            || ((category == "plan" || category == "event")
                && ContainsAny(normalizedQuery,
                    {L"计划", L"安排", L"约定", L"行程", L"plan", L"schedule"})))
        {
            ++score;
        }
        if (overview || score > 0)
        {
            ranked.push_back({&item, score});
        }
    }
    if (ranked.empty() && !overview)
    {
        for (const LongTermMemoryItem& item : items)
        {
            const std::string_view category = item.category == "other"
                ? ClassifyExplicitLongTermMemoryText(item.text) : std::string_view(item.category);
            if (item.importance == 3
                && (category == "profile" || category == "relationship")
                && IsSafeLongTermMemoryText(item.text))
                ranked.push_back({&item, 0});
        }
        maximumItems = std::min(maximumItems, std::size_t{2});
    }
    std::sort(ranked.begin(), ranked.end(), [](const RankedItem& left, const RankedItem& right)
    {
        if (left.score != right.score) return left.score > right.score;
        if (left.item->importance != right.item->importance)
            return left.item->importance > right.item->importance;
        if (left.item->updatedAt != right.item->updatedAt)
            return left.item->updatedAt > right.item->updatedAt;
        return left.item->id > right.item->id;
    });
    std::vector<LongTermMemoryItem> selected;
    std::size_t characters = 0;
    for (const RankedItem& rankedItem : ranked)
    {
        if (selected.size() >= maximumItems) break;
        if (rankedItem.item->text.size() > maximumTextCharacters - characters) continue;
        selected.push_back(*rankedItem.item);
        characters += rankedItem.item->text.size();
    }
    return selected;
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
    if (!std::all_of(
        DigitPositions.begin(),
        DigitPositions.end(),
        [timestamp](std::size_t position)
        {
            return IsDigit(timestamp[position]);
        }))
    {
        return false;
    }
    const auto number = [timestamp](std::size_t position, std::size_t length)
    {
        unsigned int value = 0;
        for (std::size_t index = position; index < position + length; ++index)
            value = value * 10 + static_cast<unsigned int>(timestamp[index] - '0');
        return value;
    };
    const unsigned int year = number(0, 4);
    const unsigned int month = number(5, 2);
    const unsigned int day = number(8, 2);
    constexpr std::array<unsigned int, 12> days{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (year == 0 || month == 0 || month > 12 || day == 0
        || number(11, 2) > 23 || number(14, 2) > 59 || number(17, 2) > 59)
        return false;
    const bool leapYear = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return day <= days[month - 1] + (month == 2 && leapYear ? 1U : 0U);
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
