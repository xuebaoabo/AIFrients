#pragma once

#include "memo/MemoItem.h"
#include "productivity/LocalCreateOperation.h"

#include <filesystem>
#include <vector>

namespace MemoStore
{
struct Document final
{
    std::vector<MemoItem> items;
    std::vector<LocalCreateReceipt> creations;
    std::string baselineBytes;
    bool baselineExists = false;
};
// Missing is an empty store; malformed/unsupported files throw and remain untouched.
[[nodiscard]] std::vector<MemoItem> Load(const std::filesystem::path& path);
[[nodiscard]] bool Save(const std::filesystem::path& path,
    const std::vector<MemoItem>& items) noexcept;
[[nodiscard]] Document LoadDocument(const std::filesystem::path& path);
[[nodiscard]] LocalStoreSaveOutcome SaveDocument(const std::filesystem::path& path,
    const std::vector<MemoItem>& items, const std::vector<LocalCreateReceipt>& creations,
    const std::string& baseline, bool baselineExists, std::string* savedBytes) noexcept;
}
