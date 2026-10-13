#include "reminder/ReminderSchedule.h"

#include <Windows.h>
#include <cstdio>
#include <cwctype>

namespace
{
constexpr std::uint64_t Minute = 600000000ULL;
constexpr std::uint64_t Day = 1440 * Minute;
FILETIME File(std::uint64_t value) noexcept
{
    return {static_cast<DWORD>(value), static_cast<DWORD>(value >> 32)};
}
std::uint64_t Value(const FILETIME& file) noexcept
{
    return (static_cast<std::uint64_t>(file.dwHighDateTime) << 32) | file.dwLowDateTime;
}
bool Local(std::uint64_t value, SYSTEMTIME& local) noexcept
{
    const auto file = File(value);
    SYSTEMTIME utc{};
    return FileTimeToSystemTime(&file, &utc)
        && SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local);
}
std::uint64_t CalendarDay(SYSTEMTIME date) noexcept
{
    date.wHour = date.wMinute = date.wSecond = date.wMilliseconds = 0;
    FILETIME file{};
    return SystemTimeToFileTime(&date, &file) ? Value(file) : 0;
}
bool LocalForListDate(std::uint64_t value, const DYNAMIC_TIME_ZONE_INFORMATION& timeZone,
    SYSTEMTIME& local) noexcept
{
    if (!value) return false;
    const auto file = File(value);
    SYSTEMTIME utc{};
    if (!FileTimeToSystemTime(&file, &utc)) return false;
    BOOL converted = FALSE;
    if (timeZone.TimeZoneKeyName[0] && !timeZone.DynamicDaylightTimeDisabled)
        converted = SystemTimeToTzSpecificLocalTimeEx(&timeZone, &utc, &local);
    else
    {
        // Ex requires a registered zone key. Explicit static rules also retain
        // fixed DST transitions when only dynamic year updates are disabled.
        TIME_ZONE_INFORMATION fixed{};
        fixed.Bias = timeZone.Bias;
        fixed.StandardBias = timeZone.StandardBias;
        fixed.DaylightBias = timeZone.DaylightBias;
        fixed.StandardDate = timeZone.StandardDate;
        fixed.DaylightDate = timeZone.DaylightDate;
        converted = SystemTimeToTzSpecificLocalTime(&fixed, &utc, &local);
    }
    return converted && local.wYear >= 1601 && local.wYear <= 9999;
}
}

bool MatchesReminderListDate(std::uint64_t dueUtc, ReminderListDateFilter filter,
    std::uint64_t nowUtc, const DYNAMIC_TIME_ZONE_INFORMATION& timeZone) noexcept
{
    if (filter == ReminderListDateFilter::All) return true;
    if (filter != ReminderListDateFilter::Today && filter != ReminderListDateFilter::Tomorrow) return false;
    SYSTEMTIME target{}, due{};
    if (!LocalForListDate(nowUtc, timeZone, target) || !LocalForListDate(dueUtc, timeZone, due)) return false;
    if (filter == ReminderListDateFilter::Tomorrow)
    {
        // Advance a neutral LOCAL calendar date, never the UTC instant: a local
        // daylight-saving day can contain either 23 or 25 hours.
        target.wHour = target.wMinute = target.wSecond = target.wMilliseconds = 0;
        FILETIME neutral{};
        if (!SystemTimeToFileTime(&target, &neutral)) return false;
        const auto next = File(Value(neutral) + Day);
        if (!FileTimeToSystemTime(&next, &target) || target.wYear > 9999) return false;
    }
    return due.wYear == target.wYear && due.wMonth == target.wMonth && due.wDay == target.wDay;
}

std::uint64_t ResolveReminderTime(ReminderTimeChoice choice,
    std::wstring_view clock, std::uint64_t now) noexcept
{
    if (!now) return 0;
    const int minutes = choice == ReminderTimeChoice::TenMinutes ? 10
        : choice == ReminderTimeChoice::ThirtyMinutes ? 30
        : choice == ReminderTimeChoice::OneHour ? 60 : 0;
    if (minutes) return now + minutes * Minute;
    if (choice != ReminderTimeChoice::Today && choice != ReminderTimeChoice::Tomorrow) return 0;
    SYSTEMTIME local{};
    if (!Local(now, local)) return 0;
    const auto date = File(CalendarDay(local) + (choice == ReminderTimeChoice::Tomorrow ? Day : 0));
    if (!FileTimeToSystemTime(&date, &local)) return 0;
    return ResolveReminderTimeOnDate(local.wYear, local.wMonth, local.wDay, clock);
}

std::uint64_t ResolveReminderTimeOnDate(unsigned year, unsigned month, unsigned day,
    std::wstring_view clock) noexcept
{
    while (!clock.empty() && std::iswspace(clock.front())) clock.remove_prefix(1);
    while (!clock.empty() && std::iswspace(clock.back())) clock.remove_suffix(1);
    if (clock.size() != 4 && clock.size() != 5) return 0;
    const auto colon = clock.size() - 3;
    if (clock[colon] != L':' && clock[colon] != L'：') return 0;
    unsigned hour = 0, minute = 0;
    for (std::size_t i = 0; i < clock.size(); ++i)
    {
        if (i == colon) continue;
        if (clock[i] < L'0' || clock[i] > L'9') return 0;
        auto& value = i < colon ? hour : minute;
        value = value * 10 + clock[i] - L'0';
    }
    if (hour > 23 || minute > 59 || year < 1601 || year > 9999 || month < 1 || month > 12 || day < 1 || day > 31) return 0;
    SYSTEMTIME local{};
    local.wYear = static_cast<WORD>(year); local.wMonth = static_cast<WORD>(month); local.wDay = static_cast<WORD>(day);
    local.wHour = static_cast<WORD>(hour); local.wMinute = static_cast<WORD>(minute);
    SYSTEMTIME utc{}, roundTrip{};
    FILETIME file{};
    if (!TzSpecificLocalTimeToSystemTime(nullptr, &local, &utc)
        || !SystemTimeToFileTime(&utc, &file)
        || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &roundTrip)
        || roundTrip.wYear != local.wYear || roundTrip.wMonth != local.wMonth
        || roundTrip.wDay != local.wDay || roundTrip.wHour != local.wHour
        || roundTrip.wMinute != local.wMinute) return 0;
    return Value(file);
}

std::wstring FormatReminderDue(std::uint64_t due, std::uint64_t now)
{
    SYSTEMTIME local{}, today{};
    if (!Local(due, local) || !Local(now, today)) return {};
    wchar_t text[40]{};
    const auto day = CalendarDay(local), currentDay = CalendarDay(today);
    if (day == currentDay || day == currentDay + Day)
        swprintf_s(text, L"%s %02u:%02u", day == currentDay ? L"今天" : L"明天", local.wHour, local.wMinute);
    else if (local.wYear != today.wYear)
        swprintf_s(text, L"%u/%u/%u %02u:%02u", local.wYear, local.wMonth, local.wDay, local.wHour, local.wMinute);
    else
        swprintf_s(text, L"%u/%u %02u:%02u", local.wMonth, local.wDay, local.wHour, local.wMinute);
    return text;
}
