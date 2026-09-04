#pragma once

#include "reminder/ReminderItem.h"

#include <filesystem>
#include <vector>

class ReminderStore final
{
public:
    [[nodiscard]] static std::vector<ReminderItem> Load(
        const std::filesystem::path& path) noexcept;
    [[nodiscard]] static bool Save(
        const std::filesystem::path& path,
        const std::vector<ReminderItem>& reminders) noexcept;
};
