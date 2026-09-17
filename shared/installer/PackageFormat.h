#pragma once

#include "installer/Sha256.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace aifriends::installer
{
// All package integers are unsigned little-endian values. The package is:
// [setup stub][48-byte header][entry headers + UTF-8 paths + encoded bytes]
// [80-byte footer][optional 0..7 zero alignment bytes + PE certificate table].
// The footer is at EOF for unsigned packages or immediately before the final
// Authenticode certificate table (and its alignment padding). Readers use the
// PE security directory, never an unbounded executable marker scan.
// Header: magic[8], formatVersion[4], headerSize[4], entryCount[8],
// totalPayloadBytes[8], ProductVersion major/minor/patch/revision[4 each].
// Entry: pathByteLength[4], flags/reserved[4], fileSize[8], sha256[32],
// then pathByteLength UTF-8 bytes and file data. Version 1 requires flags=0
// and stores fileSize raw bytes. Version 2 also allows flags=1: independent
// XPRESS_HUFF raw-mode blocks, each [rawSize:4][storedSize:4][stored bytes].
// rawSize is min(remaining file bytes, 1 MiB). storedSize is 1..rawSize;
// equal lengths mean raw fallback, smaller lengths mean compressed data.
// Empty files have no blocks. Entry hashes always cover uncompressed bytes.
// Magic bytes identify the family and stay unchanged across versions.
inline constexpr std::uint32_t LegacyPackageFormatVersion = 1;
inline constexpr std::uint32_t PackageFormatVersion = 2;
inline constexpr std::uint32_t PackageHeaderSize = 48;
inline constexpr std::uint32_t PackageEntryHeaderSize = 48;
inline constexpr std::uint32_t PackageFooterSize = 80;
inline constexpr std::uint32_t PackageEntryFlagBlockCompression = 1;
inline constexpr std::uint32_t PackageBlockHeaderSize = 8;
inline constexpr std::uint32_t MaximumPackageBlockBytes = 1024 * 1024;
inline constexpr std::uint32_t MaximumPackagePathByteLength = 32 * 1024;
inline constexpr std::uint64_t MaximumPackageEntryCount = 65'536;
inline constexpr std::uint32_t MaximumWindowsVersionComponent = 65'535;

inline constexpr std::array<std::uint8_t, 8> PackageHeaderMagic{
    'A', 'I', 'F', 'P', 'K', 'G', '0', '1'};
inline constexpr std::array<std::uint8_t, 8> PackageFooterMagic{
    'A', 'I', 'F', 'F', 'T', 'R', '0', '1'};

struct ProductVersion final
{
    std::uint32_t major = 0;
    std::uint32_t minor = 0;
    std::uint32_t patch = 0;
    std::uint32_t revision = 0;

    [[nodiscard]] bool IsValid() const noexcept
    {
        return (major != 0 || minor != 0 || patch != 0 || revision != 0)
            && major <= MaximumWindowsVersionComponent
            && minor <= MaximumWindowsVersionComponent
            && patch <= MaximumWindowsVersionComponent
            && revision <= MaximumWindowsVersionComponent;
    }

    friend bool operator==(
        const ProductVersion&,
        const ProductVersion&) noexcept = default;
};

// Footer byte layout: magic[8], formatVersion[4], footerSize[4],
// packageOffset[8], packageSize[8], entryCount[8], totalPayloadBytes[8],
// packageSha256[32]. The hash covers the header and every entry, not the stub
// or footer. ProductVersion lives in the hashed header at offsets 32..47.
struct PackageFooter final
{
    std::uint32_t formatVersion = PackageFormatVersion;
    std::uint64_t packageOffset = 0;
    std::uint64_t packageSize = 0;
    std::uint64_t entryCount = 0;
    std::uint64_t totalPayloadBytes = 0;
    Sha256Digest packageSha256{};
};

[[nodiscard]] std::array<std::uint8_t, PackageFooterSize>
SerializePackageFooter(const PackageFooter& footer);
[[nodiscard]] PackageFooter ParsePackageFooter(
    std::span<const std::uint8_t> bytes);
[[nodiscard]] ProductVersion ParseProductVersion(std::wstring_view value);
[[nodiscard]] std::wstring FormatProductVersion(
    const ProductVersion& version,
    bool includeRevision = true);
}
