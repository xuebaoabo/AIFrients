#pragma once

#include "todo/TodoItem.h"
#include <filesystem>
#include <vector>

namespace TodoStore
{
// Only a missing file means an empty list. Malformed files are never overwritten.
[[nodiscard]] std::vector<TodoItem> Load(const std::filesystem::path& path);
[[nodiscard]] bool Save(const std::filesystem::path& path, const std::vector<TodoItem>& items) noexcept;
}
