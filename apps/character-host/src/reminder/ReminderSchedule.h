#pragma once

#include <cstdint>
#include <string>
#include <string_view>

enum class ReminderTimeChoice { None, TenMinutes, ThirtyMinutes, OneHour, Today, Tomorrow };

// Calendar choices are resolved in the Windows local time zone, including DST.
[[nodiscard]] std::uint64_t ResolveReminderTime(ReminderTimeChoice choice,
    std::wstring_view clock, std::uint64_t now) noexcept;
[[nodiscard]] std::wstring FormatReminderDue(std::uint64_t due, std::uint64_t now);
