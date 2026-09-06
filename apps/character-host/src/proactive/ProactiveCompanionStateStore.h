#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

struct ProactiveCompanionState final
{
    std::string localDate;
    int dailyCount = 0;
    std::uint64_t lastShownFileTime = 0;
    std::uint64_t companionPauseUntilFileTime = 0;
};

class ProactiveCompanionStateStore final
{
public:
    [[nodiscard]] static std::string FormatUtcTimestamp(std::uint64_t value);
    [[nodiscard]] static ProactiveCompanionState Load(
        const std::filesystem::path& path) noexcept;
    [[nodiscard]] static bool Save(
        const std::filesystem::path& path,
        const ProactiveCompanionState& state) noexcept;
};
