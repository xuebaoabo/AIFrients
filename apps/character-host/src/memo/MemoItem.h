#pragma once

#include "attachments/LocalAttachment.h"
#include <cstddef>
#include <string>
#include <string_view>

struct MemoItem final
{
    std::wstring id;
    std::wstring text;
    std::string createdAtUtc;
    std::string updatedAtUtc;
    std::vector<LocalAttachment> attachments;
};

inline constexpr std::size_t MaximumMemoCharacters = 2000;
inline constexpr std::size_t MaximumMemoItems = 1000;

[[nodiscard]] bool IsValidMemoText(std::wstring_view text) noexcept;
