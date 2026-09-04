#pragma once

#include "InstallerPaths.h"

#include "installer/InstallerSafetyPolicy.h"

#include <cstdint>
#include <filesystem>

namespace aifriends::installer
{
void MoveDirectory(
    const std::filesystem::path& source,
    const std::filesystem::path& destination);
void RemoveVerifiedInstallRoot(
    const std::filesystem::path& root,
    const std::filesystem::path& localAppData);
void RemoveVerifiedInstallRootNoThrow(
    const std::filesystem::path& root,
    const std::filesystem::path& localAppData) noexcept;
void RemoveInstallerWorkingDirectory(
    const std::filesystem::path& root,
    const ProductPaths& paths,
    InstallerOwnedDirectoryKind expectedKind);
void RemoveInstallerWorkingDirectoryNoThrow(
    const std::filesystem::path& root,
    const ProductPaths& paths,
    InstallerOwnedDirectoryKind expectedKind) noexcept;
void ValidateInstalledPayload(const std::filesystem::path& root);
[[nodiscard]] std::uint64_t CalculateDirectorySize(
    const std::filesystem::path& root);
void LaunchCharacterHost(const ProductPaths& paths);
}
