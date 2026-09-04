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
