#pragma once

#include "installer/PackageFormat.h"

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace aifriends::installer
{
struct RegistryValueSnapshot final
{
    std::wstring name;
    DWORD type = REG_NONE;
    std::vector<std::byte> data;
};

struct InstalledAppRegistrySnapshot final
{
    bool existed = false;
    std::vector<RegistryValueSnapshot> values;
};

[[nodiscard]] InstalledAppRegistrySnapshot CaptureInstalledAppRegistry();
void RestoreInstalledAppRegistryStrict(
    const InstalledAppRegistrySnapshot& snapshot);
void RestoreInstalledAppRegistry(
    const InstalledAppRegistrySnapshot& snapshot) noexcept;
void WriteInstalledAppRegistry(
    const std::filesystem::path& installRoot,
    const ProductVersion& productVersion,
    std::uint64_t installedBytes);
void DeleteInstalledAppRegistry();
void DeleteInstalledAppRegistryNoThrow() noexcept;
[[nodiscard]] std::optional<std::filesystem::path>
    ReadRegisteredInstallLocation();
void DeleteAutoStartupEntry();
}
