#pragma once

#include <Windows.h>

#include <cstdint>
#include <string>
#include <string_view>

enum class ReminderTimeChoice { None, TenMinutes, ThirtyMinutes, OneHour, Today, Tomorrow };
enum class ReminderListDateFilter { All, Today, Tomorrow };

// A read-only list predicate using one caller-captured UTC clock and time zone.
// All retains every pending item; date filters reject invalid clock values.
[[nodiscard]] bool MatchesReminderListDate(std::uint64_t dueUtc, ReminderListDateFilter filter,
    std::uint64_t nowUtc, const DYNAMIC_TIME_ZONE_INFORMATION& timeZone) noexcept;

// An editor handoff, never a scheduling operation. Relative minutes keep their
// save-time origin; absolute values retain the full Windows FILETIME precision.
struct ReminderEditorDraft final
{
    std::uint64_t absoluteDue = 0;
    int minutes = 30;
    std::wstring originalText;
    std::uint64_t originalDue = 0;
    std::uint64_t originalCreatedAt = 0;
};

// Calendar choices are resolved in the Windows local time zone, including DST.
[[nodiscard]] std::uint64_t ResolveReminderTime(ReminderTimeChoice choice,
    std::wstring_view clock, std::uint64_t now) noexcept;
[[nodiscard]] std::wstring FormatReminderDue(std::uint64_t due, std::uint64_t now);
[[nodiscard]] std::uint64_t ResolveReminderTimeOnDate(unsigned year, unsigned month, unsigned day,
    std::wstring_view clock) noexcept;
