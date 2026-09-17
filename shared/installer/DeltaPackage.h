#pragma once

#include "installer/PackageReader.h"
#include "installer/PackageWriter.h"
#include "installer/ReleaseManifest.h"

#include <optional>

namespace aifriends::installer
{
struct ReleasePackagePlan final
{
    ReleaseManifest target;
    std::optional<ReleaseManifest> base;
    std::vector<ReleaseFile> changedFiles;
    std::uint64_t removedFileCount = 0;
};

struct ReleasePackageResult final
{
    PackageWriteResult package;
    std::uint64_t addedOrChangedFiles = 0;
    std::uint64_t removedFiles = 0;
    std::uint64_t unchangedFiles = 0;
};

// nullopt allows legacy full packages; update metadata always requires a target.
[[nodiscard]] std::optional<ReleasePackagePlan> InspectReleasePackage(const PackageReader& reader);
[[nodiscard]] ReleasePackageResult WriteReleasePackage(
    const std::filesystem::path& stub, const std::filesystem::path& payloadRoot,
    const std::filesystem::path& output, ProductVersion version,
    const std::filesystem::path& releaseManifestOutput,
    const std::optional<std::filesystem::path>& baseManifestPath = std::nullopt);

// Validates the complete installed baseline before any installation mutation.
void VerifyInstalledReleaseBase(const ReleasePackagePlan& plan, const std::filesystem::path& installRoot,
    const PackageProgressCallback& progress = {});
// Called only after ExtractTo into a new empty staging root. Copies only known,
// verified unchanged files; omitted/removed and unrelated installed files stay out.
void CompleteReleaseStaging(const ReleasePackagePlan& plan,
    const std::filesystem::path& stagingRoot, const std::filesystem::path& installRoot,
    const PackageProgressCallback& progress = {});
}
