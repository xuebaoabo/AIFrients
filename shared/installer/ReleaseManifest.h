#pragma once

#include "installer/PackageFormat.h"

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace aifriends::installer
{
inline constexpr wchar_t ReleaseManifestFileName[] = L".aifriends-release";
inline constexpr wchar_t UpdateManifestFileName[] = L".aifriends-update";
inline constexpr std::uint64_t MaximumReleaseManifestBytes = 32ULL * 1024 * 1024;
inline constexpr std::uint64_t MaximumReleaseFileCount = MaximumPackageEntryCount - 2;

// Stable wire header (36 bytes): "AIFREL01", uint32 format=1,
// four uint32 version components, uint64 entry count. All integers are LE.
// Each entry: uint32 UTF-8 path length, uint64 file length, SHA-256[32], path.
// Entries are strictly ordered by Windows ordinal case-insensitive path.
struct ReleaseFile final
{
    std::string path;
    std::uint64_t size = 0;
    Sha256Digest sha256{};
};

struct ReleaseManifest final
{
    ProductVersion version;
    std::vector<ReleaseFile> files;
};

[[nodiscard]] bool ReleasePathLess(std::string_view left, std::string_view right);
[[nodiscard]] bool ReleaseVersionsIncrease(const ProductVersion& base, const ProductVersion& target) noexcept;
[[nodiscard]] bool IsReleaseMetadataPath(const std::filesystem::path& relativePath);
void RequireSafeReleasePath(const std::filesystem::path& path, bool directory);
[[nodiscard]] std::vector<std::uint8_t> SerializeReleaseManifest(const ReleaseManifest& manifest);
[[nodiscard]] ReleaseManifest ParseReleaseManifest(std::span<const std::uint8_t> bytes);
[[nodiscard]] ReleaseManifest ReadReleaseManifest(const std::filesystem::path& path);
void WriteReleaseManifest(const std::filesystem::path& path, const ReleaseManifest& manifest);
[[nodiscard]] ReleaseManifest CreateReleaseManifest(const std::filesystem::path& root, ProductVersion version);
[[nodiscard]] std::uint64_t ReleasePayloadBytes(const ReleaseManifest& manifest);
void VerifyReleaseFile(const std::filesystem::path& root, const ReleaseFile& file);
}
