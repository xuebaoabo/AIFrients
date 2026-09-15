#pragma once

#include "memo/MemoItem.h"

#include <filesystem>
#include <vector>

namespace MemoStore
{
// Missing is an empty store; malformed/unsupported files throw and remain untouched.
[[nodiscard]] std::vector<MemoItem> Load(const std::filesystem::path& path);
[[nodiscard]] bool Save(const std::filesystem::path& path,
    const std::vector<MemoItem>& items) noexcept;
}
