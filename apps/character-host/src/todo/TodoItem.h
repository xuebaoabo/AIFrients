#pragma once

#include "attachments/LocalAttachment.h"
#include <cstddef>
#include <string>
#include <string_view>

struct TodoItem final
{
    std::wstring id;
    std::wstring text;
    std::string createdAtUtc;
    std::string updatedAtUtc;
    bool completed = false;
    std::string completedAtUtc;
    // Optional provenance, not a cascading dependency on the memo store.
    std::wstring sourceMemoId;
    std::vector<LocalAttachment> attachments;
};

inline constexpr std::size_t MaximumTodoCharacters = 2000;
inline constexpr std::size_t MaximumTodoItems = 1000;
[[nodiscard]] bool IsValidTodoText(std::wstring_view text) noexcept;
