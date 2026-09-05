#pragma once

#include "memory/LongTermMemoryItem.h"
#include "data/StoreLoadStatus.h"

#include <filesystem>
#include <vector>

class LongTermMemoryStore final
{
public:
    void SetPath(std::filesystem::path path);
    [[nodiscard]] std::vector<LongTermMemoryItem> Load() const noexcept;
    [[nodiscard]] StoreLoadStatus GetLastLoadStatus() const noexcept { return lastLoadStatus_; }
    [[nodiscard]] bool Clear() const noexcept;
    [[nodiscard]] bool Save(
        const std::vector<LongTermMemoryItem>& items) const noexcept;

private:
    std::filesystem::path path_;
    mutable StoreLoadStatus lastLoadStatus_ = StoreLoadStatus::NotLoaded;
};
