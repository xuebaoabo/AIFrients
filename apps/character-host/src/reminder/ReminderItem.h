#pragma once

#include "attachments/LocalAttachment.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

struct ReminderItem final
{
    std::uint64_t id = 0;
    std::wstring text;
    std::uint64_t dueAtFileTime = 0;
    std::uint64_t createdAtFileTime = 0;
    std::vector<LocalAttachment> attachments;
};

inline constexpr std::size_t MaximumPendingReminders = 32;
inline constexpr std::size_t MaximumReminderTextCharacters = 120;

[[nodiscard]] std::wstring TrimReminderText(std::wstring_view text);
[[nodiscard]] std::size_t CountReminderTextCharacters(std::wstring_view text) noexcept;
[[nodiscard]] bool IsSafeReminderText(std::wstring_view text) noexcept;
[[nodiscard]] std::uint64_t GetCurrentReminderUtcFileTime() noexcept;
[[nodiscard]] bool TryParseReminderUtcTimestamp(
    std::string_view timestamp,
    std::uint64_t& fileTimeValue) noexcept;
[[nodiscard]] std::string FormatReminderUtcTimestamp(
    std::uint64_t fileTimeValue);
