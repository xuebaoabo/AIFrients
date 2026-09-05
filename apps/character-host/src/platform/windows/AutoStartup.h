#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

struct AutoStartupSystemOperations final
{
    std::function<bool(std::optional<std::wstring>&)> readCommand;
    std::function<bool(std::wstring_view)> writeCommand;
    std::function<bool()> removeCommand;
};

struct AutoStartupStatus final
{
    bool readable = false;
    bool entryExists = false;
    bool matchesExecutable = false;
};

class AutoStartup final
{
public:
    [[nodiscard]] static AutoStartupStatus ReadStatus(
        const std::filesystem::path& executablePath) noexcept;
    [[nodiscard]] static std::wstring BuildCommandLine(
        const std::filesystem::path& executablePath);
    [[nodiscard]] static bool Apply(
        bool enabled,
        const std::filesystem::path& executablePath) noexcept;
    [[nodiscard]] static bool Reconcile(
        bool enabled,
        const std::filesystem::path& executablePath) noexcept;

    [[nodiscard]] static bool Apply(
        bool enabled,
        const std::filesystem::path& executablePath,
        const AutoStartupSystemOperations& operations) noexcept;
};
