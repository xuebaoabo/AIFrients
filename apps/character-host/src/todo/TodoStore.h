#pragma once

#include "todo/TodoItem.h"
#include "productivity/LocalCreateOperation.h"
#include <filesystem>
#include <vector>

namespace TodoStore
{
struct Document final
{
    std::vector<TodoItem> items;
    std::vector<LocalCreateReceipt> creations;
    std::string baselineBytes;
    bool baselineExists = false;
};
// Only a missing file means an empty list. Malformed files are never overwritten.
[[nodiscard]] std::vector<TodoItem> Load(const std::filesystem::path& path);
[[nodiscard]] bool Save(const std::filesystem::path& path, const std::vector<TodoItem>& items) noexcept;
[[nodiscard]] Document LoadDocument(const std::filesystem::path& path);
[[nodiscard]] LocalStoreSaveOutcome SaveDocument(const std::filesystem::path& path,
    const std::vector<TodoItem>& items, const std::vector<LocalCreateReceipt>& creations,
    const std::string& baseline, bool baselineExists, std::string* savedBytes) noexcept;
}
