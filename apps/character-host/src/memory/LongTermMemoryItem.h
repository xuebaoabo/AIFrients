#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct LongTermMemoryItem final
{
    std::uint64_t id = 0;
    std::string category;
    std::wstring text;
    int importance = 1;
    std::string updatedAt;
};

inline constexpr std::size_t MaximumLongTermMemoryItems = 40;
inline constexpr std::size_t MaximumLongTermMemoryTextCharacters = 200;

[[nodiscard]] bool IsAllowedLongTermMemoryCategory(
    std::string_view category) noexcept;
[[nodiscard]] std::wstring TrimLongTermMemoryText(std::wstring_view text);
[[nodiscard]] bool IsSafeLongTermMemoryText(std::wstring_view text) noexcept;
[[nodiscard]] bool IsValidLongTermMemoryTimestamp(
    std::string_view timestamp) noexcept;
[[nodiscard]] std::string CreateLongTermMemoryUtcTimestamp();
void EnforceLongTermMemoryLimit(std::vector<LongTermMemoryItem>& items) noexcept;
