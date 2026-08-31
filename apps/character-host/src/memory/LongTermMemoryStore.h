#pragma once

#include "memory/LongTermMemoryItem.h"

#include <filesystem>
#include <vector>

class LongTermMemoryStore final
{
public:
    static std::filesystem::path GetMemoryPath(
        const std::filesystem::path& executableDirectory);

    void SetPath(std::filesystem::path path);
    [[nodiscard]] std::vector<LongTermMemoryItem> Load() const noexcept;
    [[nodiscard]] bool Save(
        const std::vector<LongTermMemoryItem>& items) const noexcept;

private:
    std::filesystem::path path_;
};
