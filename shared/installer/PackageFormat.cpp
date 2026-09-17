#include "installer/PackageFormat.h"

#include <algorithm>
#include <cwctype>
#include <limits>
#include <stdexcept>

namespace aifriends::installer
{
namespace
{
void WriteUint32(
    std::span<std::uint8_t> destination,
    std::size_t offset,
    std::uint32_t value)
{
    for (std::size_t index = 0; index < sizeof(value); ++index)
    {
        destination[offset + index] = static_cast<std::uint8_t>(
            value >> (index * 8));
    }
}

void WriteUint64(
    std::span<std::uint8_t> destination,
    std::size_t offset,
    std::uint64_t value)
{
    for (std::size_t index = 0; index < sizeof(value); ++index)
    {
        destination[offset + index] = static_cast<std::uint8_t>(
            value >> (index * 8));
    }
}

std::uint32_t ReadUint32(
    std::span<const std::uint8_t> source,
    std::size_t offset)
{
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < sizeof(value); ++index)
    {
        value |= static_cast<std::uint32_t>(source[offset + index])
            << (index * 8);
    }
    return value;
}

std::uint64_t ReadUint64(
    std::span<const std::uint8_t> source,
    std::size_t offset)
{
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < sizeof(value); ++index)
    {
        value |= static_cast<std::uint64_t>(source[offset + index])
            << (index * 8);
    }
    return value;
}
}

std::array<std::uint8_t, PackageFooterSize> SerializePackageFooter(
    const PackageFooter& footer)
{
    if (footer.formatVersion != PackageFormatVersion
        && footer.formatVersion != LegacyPackageFormatVersion)
    {
        throw std::invalid_argument("Unsupported package footer version.");
    }
    if (footer.entryCount > MaximumPackageEntryCount)
    {
        throw std::invalid_argument("Package footer entry count is too large.");
    }

    std::array<std::uint8_t, PackageFooterSize> bytes{};
    std::copy(
        PackageFooterMagic.begin(),
        PackageFooterMagic.end(),
        bytes.begin());
    WriteUint32(bytes, 8, footer.formatVersion);
    WriteUint32(bytes, 12, PackageFooterSize);
    WriteUint64(bytes, 16, footer.packageOffset);
    WriteUint64(bytes, 24, footer.packageSize);
    WriteUint64(bytes, 32, footer.entryCount);
    WriteUint64(bytes, 40, footer.totalPayloadBytes);
    std::copy(
        footer.packageSha256.begin(),
        footer.packageSha256.end(),
        bytes.begin() + 48);
    return bytes;
}

PackageFooter ParsePackageFooter(std::span<const std::uint8_t> bytes)
{
    if (bytes.size() != PackageFooterSize)
    {
        throw std::invalid_argument("Package footer has an invalid size.");
    }
    if (!std::equal(
            PackageFooterMagic.begin(),
            PackageFooterMagic.end(),
            bytes.begin()))
    {
        throw std::invalid_argument("Package footer magic is invalid.");
    }

    PackageFooter footer;
    footer.formatVersion = ReadUint32(bytes, 8);
    const std::uint32_t footerSize = ReadUint32(bytes, 12);
    footer.packageOffset = ReadUint64(bytes, 16);
    footer.packageSize = ReadUint64(bytes, 24);
    footer.entryCount = ReadUint64(bytes, 32);
    footer.totalPayloadBytes = ReadUint64(bytes, 40);
    std::copy_n(bytes.begin() + 48, footer.packageSha256.size(), footer.packageSha256.begin());

    if (footer.formatVersion != PackageFormatVersion
        && footer.formatVersion != LegacyPackageFormatVersion)
    {
        throw std::invalid_argument("Package footer version is unsupported.");
    }
    if (footerSize != PackageFooterSize)
    {
        throw std::invalid_argument("Package footer size field is invalid.");
    }
    if (footer.packageSize < PackageHeaderSize)
    {
        throw std::invalid_argument("Package footer describes a truncated package.");
    }
    if (footer.entryCount > MaximumPackageEntryCount)
    {
        throw std::invalid_argument("Package footer entry count is too large.");
    }
    return footer;
}

ProductVersion ParseProductVersion(std::wstring_view value)
{
    ProductVersion version;
    std::array<std::uint32_t*, 4> components{
        &version.major,
        &version.minor,
        &version.patch,
        &version.revision};

    std::size_t componentIndex = 0;
    std::size_t componentStart = 0;
    while (componentStart < value.size())
    {
        if (componentIndex >= components.size())
        {
            throw std::invalid_argument("Product version has too many components.");
        }
        const std::size_t dot = value.find(L'.', componentStart);
        const std::size_t componentEnd =
            dot == std::wstring_view::npos ? value.size() : dot;
        if (componentEnd == componentStart)
        {
            throw std::invalid_argument("Product version contains an empty component.");
        }

        std::uint32_t component = 0;
        for (std::size_t index = componentStart; index < componentEnd; ++index)
        {
            const wchar_t character = value[index];
            if (character < L'0' || character > L'9')
            {
                throw std::invalid_argument(
                    "Product version contains a non-numeric component.");
            }
            const std::uint32_t digit = static_cast<std::uint32_t>(
                character - L'0');
            if (component > ((std::numeric_limits<std::uint32_t>::max)() - digit) / 10)
            {
                throw std::out_of_range("Product version component is too large.");
            }
            component = component * 10 + digit;
            if (component > MaximumWindowsVersionComponent)
            {
                throw std::out_of_range(
                    "Product version component exceeds the Windows version limit.");
            }
        }
        *components[componentIndex] = component;
        ++componentIndex;

        if (dot == std::wstring_view::npos)
        {
            break;
        }
        componentStart = dot + 1;
        if (componentStart == value.size())
        {
            throw std::invalid_argument("Product version ends with an empty component.");
        }
    }

    if (componentIndex != 3 && componentIndex != 4)
    {
        throw std::invalid_argument(
            "Product version must contain three or four numeric components.");
    }
    return version;
}

std::wstring FormatProductVersion(
    const ProductVersion& version,
    bool includeRevision)
{
    std::wstring result = std::to_wstring(version.major)
        + L"." + std::to_wstring(version.minor)
        + L"." + std::to_wstring(version.patch);
    if (includeRevision)
    {
        result += L"." + std::to_wstring(version.revision);
    }
    return result;
}
}
