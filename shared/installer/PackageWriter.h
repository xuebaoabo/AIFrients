#pragma once

#include "installer/PackageFormat.h"

#include <cstdint>
#include <filesystem>

namespace aifriends::installer
{
struct PackageWriteResult final
{
    std::uint64_t entryCount = 0;
    std::uint64_t totalPayloadBytes = 0;
    std::uint64_t outputBytes = 0;
    ProductVersion productVersion;
};

[[nodiscard]] PackageWriteResult WriteSelfExtractingPackage(
    const std::filesystem::path& stubPath,
    const std::filesystem::path& payloadRoot,
    const std::filesystem::path& outputPath,
    const ProductVersion& productVersion);
}
