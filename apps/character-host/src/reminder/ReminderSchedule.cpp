#include "reminder/ReminderSchedule.h"

#include <Windows.h>
#include <cstdio>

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
    if (clock.size() != 5 || clock[2] != L':') return 0;
    for (const int index : {0, 1, 3, 4})
        if (clock[index] < L'0' || clock[index] > L'9') return 0;
    const int hour = (clock[0] - L'0') * 10 + clock[1] - L'0';
    const int minute = (clock[3] - L'0') * 10 + clock[4] - L'0';
    if (hour > 23 || minute > 59) return 0;
    SYSTEMTIME local{};
    if (!Local(now, local)) return 0;
    const auto date = File(CalendarDay(local) + (choice == ReminderTimeChoice::Tomorrow ? Day : 0));
    if (!FileTimeToSystemTime(&date, &local)) return 0;
    local.wHour = static_cast<WORD>(hour);
    local.wMinute = static_cast<WORD>(minute);
    SYSTEMTIME utc{}, roundTrip{};
    FILETIME file{};
    if (!TzSpecificLocalTimeToSystemTime(nullptr, &local, &utc)
        || !SystemTimeToFileTime(&utc, &file)
        || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &roundTrip)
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
    else
        swprintf_s(text, L"%u/%u %02u:%02u", local.wMonth, local.wDay, local.wHour, local.wMinute);
    return text;
}
