#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace aifriends::installer
{
inline constexpr wchar_t ProductInstallDirectoryName[] = L"AI Friends Next";

enum class InstallerOwnedDirectoryKind
{
    InstallRoot,
    InstallStaging,
    Backup,
    RemovalStaging,
};

[[nodiscard]] std::filesystem::path NormalizePayloadPath(
    std::string_view relativePathUtf8);
[[nodiscard]] std::string EncodePayloadPathUtf8(
    const std::filesystem::path& relativePath);
[[nodiscard]] std::filesystem::path ResolvePayloadPath(
    const std::filesystem::path& stagingRoot,
    std::string_view relativePathUtf8);

[[nodiscard]] std::filesystem::path GetExpectedInstallRoot(
    const std::filesystem::path& localAppData);
[[nodiscard]] bool IsSafeInstallRoot(
    const std::filesystem::path& candidate,
    const std::filesystem::path& localAppData) noexcept;
void ValidateInstallRoot(
    const std::filesystem::path& candidate,
    const std::filesystem::path& localAppData);
[[nodiscard]] std::optional<InstallerOwnedDirectoryKind>
ClassifyInstallerOwnedDirectory(
    const std::filesystem::path& candidate,
    const std::filesystem::path& localAppData) noexcept;
[[nodiscard]] InstallerOwnedDirectoryKind ValidateInstallerOwnedDirectory(
    const std::filesystem::path& candidate,
    const std::filesystem::path& localAppData);
}
