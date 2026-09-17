#pragma once

#include "installer/PackageFormat.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace aifriends::installer
{
struct PackageEntry final
{
    std::string relativePathUtf8;
    std::filesystem::path relativePath;
    std::uint64_t size = 0;
    Sha256Digest sha256{};
    std::uint64_t dataOffset = 0;
    std::uint64_t storedSize = 0;
    std::uint32_t flags = 0;
};

struct PackageExtractionProgress final
{
    std::uint64_t completedBytes = 0;
    std::uint64_t totalBytes = 0;
    std::filesystem::path relativePath;
};

using PackageProgressCallback =
    std::function<void(const PackageExtractionProgress&)>;

class PackageReader final
{
public:
    [[nodiscard]] static PackageReader Open(
        const std::filesystem::path& executablePath);

    [[nodiscard]] const std::filesystem::path& SourcePath() const noexcept;
    [[nodiscard]] const std::vector<PackageEntry>& Entries() const noexcept;
    [[nodiscard]] std::uint64_t TotalPayloadBytes() const noexcept;
    [[nodiscard]] ProductVersion Version() const noexcept;

    // Re-read and hash every payload file without materializing an extraction.
    // Open() already verifies the container hash and all metadata boundaries.
    void VerifyPayload() const;

    // Small authenticated metadata only; callers must provide a strict bound.
    [[nodiscard]] std::vector<std::uint8_t> ReadSmallEntry(
        std::string_view relativePathUtf8, std::uint64_t maximumBytes) const;

    void ExtractTo(
        const std::filesystem::path& stagingRoot,
        const PackageProgressCallback& progress = {}) const;

private:
    std::filesystem::path sourcePath_;
    std::vector<PackageEntry> entries_;
    std::uint64_t totalPayloadBytes_ = 0;
    ProductVersion productVersion_;
};
}
