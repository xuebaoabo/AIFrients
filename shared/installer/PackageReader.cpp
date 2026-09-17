#include "installer/PackageReader.h"

#include "installer/InstallerSafetyPolicy.h"
#include "installer/PackageCompression.h"
#include "installer/Sha256.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace aifriends::installer
{
namespace
{
std::uint16_t ReadUint16(const std::uint8_t* source, std::size_t offset) noexcept
{
    return static_cast<std::uint16_t>(source[offset])
        | (static_cast<std::uint16_t>(source[offset + 1]) << 8);
}

std::uint32_t ReadUint32(
    const std::uint8_t* source,
    std::size_t offset) noexcept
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
    const std::uint8_t* source,
    std::size_t offset) noexcept
{
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < sizeof(value); ++index)
    {
        value |= static_cast<std::uint64_t>(source[offset + index])
            << (index * 8);
    }
    return value;
}

std::uint64_t GetStreamLength(std::ifstream& input)
{
    input.seekg(0, std::ios::end);
    const std::streamoff end = input.tellg();
    if (end < 0)
    {
        throw std::runtime_error("Could not determine the setup executable size.");
    }
    return static_cast<std::uint64_t>(end);
}

void SeekInput(std::ifstream& input, std::uint64_t offset)
{
    if (offset > static_cast<std::uint64_t>((std::numeric_limits<std::streamoff>::max)()))
    {
        throw std::overflow_error("Package offset is too large to seek.");
    }
    input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!input)
    {
        throw std::runtime_error("Could not seek within the setup package.");
    }
}

void ReadExact(
    std::ifstream& input,
    std::span<std::uint8_t> destination,
    const char* errorMessage)
{
    if (destination.size()
        > static_cast<std::size_t>((std::numeric_limits<std::streamsize>::max)()))
    {
        throw std::overflow_error("Package read is too large for the stream API.");
    }
    input.read(
        reinterpret_cast<char*>(destination.data()),
        static_cast<std::streamsize>(destination.size()));
    if (input.gcount() != static_cast<std::streamsize>(destination.size()))
    {
        throw std::runtime_error(errorMessage);
    }
}

struct FooterLocation final
{
    std::uint64_t offset = 0;
    std::uint64_t minimumPackageOffset = 0;
};

struct BlockSizes final
{
    std::uint32_t raw = 0;
    std::uint32_t stored = 0;
};

BlockSizes ReadBlockHeader(std::ifstream& input, std::uint64_t remainingRaw,
    std::uint64_t remainingStored)
{
    if (remainingStored < PackageBlockHeaderSize)
    {
        throw std::invalid_argument("Package block header is truncated.");
    }
    std::array<std::uint8_t, PackageBlockHeaderSize> header{};
    ReadExact(input, header, "Package block header is truncated.");
    const BlockSizes sizes{ReadUint32(header.data(), 0), ReadUint32(header.data(), 4)};
    if (sizes.raw == 0 || sizes.raw != std::min<std::uint64_t>(remainingRaw, MaximumPackageBlockBytes)
        || sizes.stored == 0 || sizes.stored > sizes.raw
        || sizes.stored > remainingStored - PackageBlockHeaderSize)
    {
        throw std::invalid_argument("Package block sizes are invalid or exceed their limits.");
    }
    return sizes;
}

class PayloadDecoder final
{
public:
    void ReadEntry(std::ifstream& input, const PackageEntry& entry,
        const std::function<void(std::span<const std::uint8_t>)>& consume = {})
    {
        SeekInput(input, entry.dataOffset);
        std::uint64_t remainingRaw = entry.size;
        std::uint64_t remainingStored = entry.storedSize;
        Sha256Hasher hasher;
        while (remainingRaw > 0)
        {
            std::size_t decodedSize = 0;
            if (entry.flags == PackageEntryFlagBlockCompression)
            {
                const BlockSizes sizes = ReadBlockHeader(input, remainingRaw, remainingStored);
                const auto source = std::span(encoded_).first(sizes.stored);
                ReadExact(input, source, "Compressed package block is truncated.");
                if (sizes.stored == sizes.raw)
                {
                    std::copy(source.begin(), source.end(), decoded_.begin());
                }
                else
                {
                    decompressor_.DecompressBlock(source, std::span(decoded_).first(sizes.raw));
                }
                decodedSize = sizes.raw;
                remainingStored -= PackageBlockHeaderSize + sizes.stored;
            }
            else
            {
                decodedSize = static_cast<std::size_t>(std::min<std::uint64_t>(remainingRaw, decoded_.size()));
                if (decodedSize > remainingStored)
                {
                    throw std::invalid_argument("Raw package entry size is invalid.");
                }
                ReadExact(input, std::span(decoded_).first(decodedSize), "Raw package data is truncated.");
                remainingStored -= decodedSize;
            }
            const auto bytes = std::span<const std::uint8_t>(decoded_).first(decodedSize);
            hasher.Update(bytes);
            if (consume)
            {
                consume(bytes);
            }
            remainingRaw -= decodedSize;
        }
        if (remainingStored != 0 || !Sha256DigestsEqual(hasher.Finish(), entry.sha256))
        {
            throw std::invalid_argument("Payload SHA-256 or stored size does not match the package entry.");
        }
    }

private:
    detail::PackageDecompressor decompressor_;
    std::vector<std::uint8_t> encoded_ = std::vector<std::uint8_t>(MaximumPackageBlockBytes);
    std::vector<std::uint8_t> decoded_ = std::vector<std::uint8_t>(MaximumPackageBlockBytes);
};

// Locate an Authenticode overlay by its PE data directory. This validates the
// container layout only; certificate trust is a separate WinVerifyTrust check.
FooterLocation LocatePackageFooter(std::ifstream& input, std::uint64_t fileSize)
{
    std::array<std::uint8_t, PackageFooterSize> footer{};
    SeekInput(input, fileSize - PackageFooterSize);
    ReadExact(input, footer, "Setup package footer is truncated.");
    const bool footerAtEnd = std::equal(PackageFooterMagic.begin(), PackageFooterMagic.end(), footer.begin());

    std::array<std::uint8_t, 64> dos{};
    SeekInput(input, 0);
    ReadExact(input, dos, "Signed setup DOS header is truncated.");
    const std::uint64_t peOffset = ReadUint32(dos.data(), 60);
    if (dos[0] != 'M' || dos[1] != 'Z' || peOffset < dos.size()
        || peOffset > fileSize || 24 > fileSize - peOffset)
    {
        if (footerAtEnd)
        {
            return {fileSize - PackageFooterSize, 0};
        }
        throw std::invalid_argument("Setup has no valid package footer or PE header.");
    }
    std::array<std::uint8_t, 24> coff{};
    SeekInput(input, peOffset);
    ReadExact(input, coff, "Signed setup PE header is truncated.");
    if (ReadUint32(coff.data(), 0) != 0x00004550)
    {
        if (footerAtEnd)
        {
            return {fileSize - PackageFooterSize, 0};
        }
        throw std::invalid_argument("Signed setup PE signature is invalid.");
    }
    const std::uint16_t sectionCount = ReadUint16(coff.data(), 6);
    const std::uint16_t optionalSize = ReadUint16(coff.data(), 20);
    const std::uint64_t optionalOffset = peOffset + coff.size();
    if (optionalSize < 2 || optionalSize > fileSize - optionalOffset)
    {
        throw std::invalid_argument("Signed setup optional header is truncated.");
    }
    // The optional header is bounded by its 16-bit size, not the payload size.
    std::vector<std::uint8_t> optional(optionalSize);
    ReadExact(input, optional, "Signed setup optional header is truncated.");
    const std::uint16_t magic = ReadUint16(optional.data(), 0);
    const std::size_t directoriesOffset = magic == 0x10b ? 96 : 112;
    if ((magic != 0x10b && magic != 0x20b)
        || optional.size() < directoriesOffset)
    {
        throw std::invalid_argument("Signed setup has no PE security directory.");
    }
    const std::uint32_t directoryCount = ReadUint32(optional.data(), directoriesOffset - 4);
    if (directoryCount > (optional.size() - directoriesOffset) / 8)
    {
        throw std::invalid_argument("Signed setup data directories are truncated.");
    }
    if (directoryCount < 5)
    {
        if (footerAtEnd)
        {
            return {fileSize - PackageFooterSize, 0};
        }
        throw std::invalid_argument("Setup has no package footer or certificate directory.");
    }
    const std::uint64_t certificateOffset = ReadUint32(optional.data(), directoriesOffset + 4 * 8);
    const std::uint64_t certificateSize = ReadUint32(optional.data(), directoriesOffset + 4 * 8 + 4);
    if (certificateOffset == 0 && certificateSize == 0 && footerAtEnd)
    {
        return {fileSize - PackageFooterSize, 0};
    }
    if (certificateOffset < PackageFooterSize || certificateOffset % 8 != 0
        || certificateOffset > fileSize || certificateSize < 8
        || certificateSize != fileSize - certificateOffset)
    {
        throw std::invalid_argument("Signed setup certificate table boundary is invalid.");
    }

    const std::uint64_t sectionsOffset = optionalOffset + optionalSize;
    const std::uint64_t sectionsSize = static_cast<std::uint64_t>(sectionCount) * 40;
    const std::uint64_t headersSize = ReadUint32(optional.data(), 60);
    if (sectionsOffset > certificateOffset
        || sectionsSize > certificateOffset - sectionsOffset
        || headersSize < sectionsOffset + sectionsSize || headersSize > certificateOffset)
    {
        throw std::invalid_argument("Signed setup section headers overlap the certificate table.");
    }
    std::uint64_t imageEnd = headersSize;
    SeekInput(input, sectionsOffset);
    for (std::uint16_t index = 0; index < sectionCount; ++index)
    {
        std::array<std::uint8_t, 40> section{};
        ReadExact(input, section, "Signed setup section header is truncated.");
        const std::uint64_t rawSize = ReadUint32(section.data(), 16);
        const std::uint64_t rawOffset = ReadUint32(section.data(), 20);
        if (rawSize != 0)
        {
            if (rawOffset < headersSize || rawOffset > certificateOffset
                || rawSize > certificateOffset - rawOffset)
            {
                throw std::invalid_argument("Signed setup section data overlaps the certificate table.");
            }
            imageEnd = std::max(imageEnd, rawOffset + rawSize);
        }
    }

    // WIN_CERTIFICATE entries are 8-byte aligned. Do not allocate or decode
    // opaque PKCS#7 data, and cap the number of records in a malformed table.
    std::uint64_t certificatePosition = certificateOffset;
    std::uint32_t recordCount = 0;
    while (certificatePosition < fileSize)
    {
        if (fileSize - certificatePosition < 8 || ++recordCount > 1024)
        {
            throw std::invalid_argument("Signed setup certificate table is malformed.");
        }
        std::array<std::uint8_t, 8> certificate{};
        SeekInput(input, certificatePosition);
        ReadExact(input, certificate, "Signed setup certificate header is truncated.");
        const std::uint64_t length = ReadUint32(certificate.data(), 0);
        const std::uint16_t revision = ReadUint16(certificate.data(), 4);
        if (length <= 8 || (revision != 0x100 && revision != 0x200)
            || ReadUint16(certificate.data(), 6) != 2)
        {
            throw std::invalid_argument("Signed setup Authenticode record is invalid.");
        }
        const std::uint64_t alignedLength = (length + 7) & ~std::uint64_t{7};
        if (alignedLength > fileSize - certificatePosition)
        {
            throw std::invalid_argument("Signed setup certificate record exceeds its table.");
        }
        const std::size_t paddingSize = static_cast<std::size_t>(alignedLength - length);
        std::array<std::uint8_t, 7> padding{};
        SeekInput(input, certificatePosition + length);
        ReadExact(input, std::span(padding).first(paddingSize), "Certificate padding is truncated.");
        if (!std::all_of(padding.begin(), padding.end(), [](auto byte) { return byte == 0; }))
        {
            throw std::invalid_argument("Signed setup certificate padding is not zero.");
        }
        certificatePosition += alignedLength;
    }

    // Signing tools may add at most seven zero bytes before the table. Check
    // only these eight exact footer positions, all anchored to the PE header.
    for (std::uint64_t paddingSize = 0; paddingSize < 8; ++paddingSize)
    {
        if (certificateOffset < PackageFooterSize + paddingSize)
        {
            break;
        }
        const std::uint64_t candidate = certificateOffset - PackageFooterSize - paddingSize;
        if (candidate < imageEnd)
        {
            break;
        }
        SeekInput(input, candidate);
        ReadExact(input, footer, "Signed setup package footer is truncated.");
        if (!std::equal(PackageFooterMagic.begin(), PackageFooterMagic.end(), footer.begin()))
        {
            continue;
        }
        std::array<std::uint8_t, 7> padding{};
        ReadExact(input, std::span(padding).first(static_cast<std::size_t>(paddingSize)),
            "Signed setup footer padding is truncated.");
        if (!std::all_of(padding.begin(), padding.end(), [](auto byte) { return byte == 0; }))
        {
            throw std::invalid_argument("Signed setup footer alignment padding is not zero.");
        }
        return {candidate, imageEnd};
    }
    throw std::invalid_argument("Signed setup has no package footer before its certificate table.");
}

bool EqualsOrdinalIgnoreCase(
    std::wstring_view left,
    std::wstring_view right) noexcept
{
    if (left.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)())
        || right.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
    {
        return false;
    }
    return CompareStringOrdinal(
               left.data(),
               static_cast<int>(left.size()),
               right.data(),
               static_cast<int>(right.size()),
               TRUE)
        == CSTR_EQUAL;
}

bool IsPrefixPathIgnoreCase(
    const std::filesystem::path& prefix,
    const std::filesystem::path& path) noexcept
{
    auto prefixIterator = prefix.begin();
    auto pathIterator = path.begin();
    for (; prefixIterator != prefix.end(); ++prefixIterator, ++pathIterator)
    {
        if (pathIterator == path.end()
            || !EqualsOrdinalIgnoreCase(
                prefixIterator->native(),
                pathIterator->native()))
        {
            return false;
        }
    }
    return true;
}

bool PathLessIgnoreCase(
    const std::filesystem::path& left,
    const std::filesystem::path& right) noexcept
{
    auto leftIterator = left.begin();
    auto rightIterator = right.begin();
    while (leftIterator != left.end() && rightIterator != right.end())
    {
        const std::wstring& leftComponent = leftIterator->native();
        const std::wstring& rightComponent = rightIterator->native();
        const int comparison = CompareStringOrdinal(
            leftComponent.data(),
            static_cast<int>(leftComponent.size()),
            rightComponent.data(),
            static_cast<int>(rightComponent.size()),
            TRUE);
        if (comparison != CSTR_EQUAL)
        {
            return comparison == CSTR_LESS_THAN;
        }
        ++leftIterator;
        ++rightIterator;
    }
    return leftIterator == left.end() && rightIterator != right.end();
}

bool PackagePathsConflict(
    const std::filesystem::path& left,
    const std::filesystem::path& right) noexcept
{
    return IsPrefixPathIgnoreCase(left, right)
        || IsPrefixPathIgnoreCase(right, left);
}

bool IsReparsePoint(const std::filesystem::path& path) noexcept
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES
        && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

void EnsureEmptyExtractionRoot(
    const std::filesystem::path& root,
    bool& createdRoot)
{
    if (!root.is_absolute() || root.filename().empty()
        || root.lexically_normal() != root)
    {
        throw std::invalid_argument(
            "Extraction root must be a canonical absolute directory path.");
    }
    for (const std::filesystem::path& component : root.relative_path())
    {
        if (component == L"." || component == L".." || component.empty())
        {
            throw std::invalid_argument(
                "Extraction root contains an unsafe path component.");
        }
    }

    std::error_code error;
    const bool exists = std::filesystem::exists(root, error);
    if (error)
    {
        throw std::system_error(
            error,
            "Could not inspect the package extraction root");
    }
    if (!exists)
    {
        createdRoot = std::filesystem::create_directories(root, error);
        if (error || !createdRoot)
        {
            throw std::system_error(
                error ? error : std::make_error_code(std::errc::io_error),
                "Could not create the package extraction root");
        }
    }
    else
    {
        if (IsReparsePoint(root))
        {
            throw std::invalid_argument(
                "Package extraction root must not be a reparse point.");
        }
        if (!std::filesystem::is_directory(root, error) || error)
        {
            throw std::invalid_argument(
                "Package extraction root is not a directory.");
        }
        if (!std::filesystem::is_empty(root, error) || error)
        {
            throw std::invalid_argument(
                "Package extraction root must be empty.");
        }
    }
    if (IsReparsePoint(root))
    {
        throw std::invalid_argument(
            "Package extraction root must not be a reparse point.");
    }
}

void CreateSafeParentDirectories(
    const std::filesystem::path& root,
    const std::filesystem::path& relativeParent,
    std::vector<std::filesystem::path>& createdDirectories)
{
    std::filesystem::path current = root;
    for (const std::filesystem::path& component : relativeParent)
    {
        current /= component;
        std::error_code error;
        if (std::filesystem::exists(current, error))
        {
            if (error || !std::filesystem::is_directory(current, error)
                || error || IsReparsePoint(current))
            {
                throw std::runtime_error(
                    "A payload parent path is not a safe directory.");
            }
            continue;
        }
        if (error || !std::filesystem::create_directory(current, error) || error)
        {
            throw std::system_error(
                error ? error : std::make_error_code(std::errc::io_error),
                "Could not create a payload directory");
        }
        createdDirectories.push_back(current);
    }
}

void CleanupCreatedPaths(
    const std::vector<std::filesystem::path>& files,
    const std::vector<std::filesystem::path>& directories,
    const std::filesystem::path& root,
    bool createdRoot) noexcept
{
    std::error_code ignored;
    for (auto iterator = files.rbegin(); iterator != files.rend(); ++iterator)
    {
        static_cast<void>(std::filesystem::remove(*iterator, ignored));
        ignored.clear();
    }
    for (auto iterator = directories.rbegin();
         iterator != directories.rend();
         ++iterator)
    {
        static_cast<void>(std::filesystem::remove(*iterator, ignored));
        ignored.clear();
    }
    if (createdRoot)
    {
        static_cast<void>(std::filesystem::remove(root, ignored));
    }
}

class UniqueFileHandle final
{
public:
    explicit UniqueFileHandle(HANDLE handle) noexcept
        : handle_(handle)
    {
    }

    ~UniqueFileHandle()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
        {
            CloseHandle(handle_);
        }
    }

    UniqueFileHandle(const UniqueFileHandle&) = delete;
    UniqueFileHandle& operator=(const UniqueFileHandle&) = delete;

    [[nodiscard]] HANDLE Get() const noexcept
    {
        return handle_;
    }

    void Close()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
        {
            if (!CloseHandle(handle_))
            {
                handle_ = INVALID_HANDLE_VALUE;
                throw std::system_error(
                    static_cast<int>(GetLastError()),
                    std::system_category(),
                    "Could not close an extracted payload file");
            }
            handle_ = INVALID_HANDLE_VALUE;
        }
    }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

void WriteFileExact(HANDLE file, std::span<const std::uint8_t> bytes)
{
    std::size_t position = 0;
    while (position < bytes.size())
    {
        const DWORD requested = static_cast<DWORD>(std::min<std::size_t>(
            bytes.size() - position,
            (std::numeric_limits<DWORD>::max)()));
        DWORD written = 0;
        if (!WriteFile(
                file,
                bytes.data() + position,
                requested,
                &written,
                nullptr)
            || written != requested)
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "Could not write an extracted payload file");
        }
        position += written;
    }
}
}

PackageReader PackageReader::Open(
    const std::filesystem::path& executablePath)
{
    std::error_code pathError;
    const std::filesystem::path absoluteSourcePath =
        std::filesystem::absolute(executablePath, pathError);
    if (pathError)
    {
        throw std::system_error(pathError, "Could not resolve the setup executable");
    }
    const std::filesystem::path sourcePath =
        std::filesystem::canonical(absoluteSourcePath, pathError);
    if (pathError)
    {
        throw std::system_error(pathError, "Could not resolve the setup executable");
    }
    std::ifstream input(sourcePath, std::ios::binary);
    if (!input)
    {
        throw std::runtime_error("Could not open the setup executable.");
    }
    const std::uint64_t executableSize = GetStreamLength(input);
    if (executableSize < PackageFooterSize)
    {
        throw std::invalid_argument("Setup executable has no package footer.");
    }

    const FooterLocation location = LocatePackageFooter(input, executableSize);
    const std::uint64_t footerOffset = location.offset;
    SeekInput(input, footerOffset);
    std::array<std::uint8_t, PackageFooterSize> footerBytes{};
    ReadExact(input, footerBytes, "Setup executable has a truncated package footer.");
    const PackageFooter footer = ParsePackageFooter(footerBytes);

    if (footer.packageOffset < location.minimumPackageOffset
        || footer.packageOffset > footerOffset
        || footer.packageSize != footerOffset - footer.packageOffset)
    {
        throw std::invalid_argument(
            "Package footer offsets do not match the setup executable boundary.");
    }
    const Sha256Digest packageDigest = ComputeFileSegmentSha256(
        sourcePath,
        footer.packageOffset,
        footer.packageSize);
    if (!Sha256DigestsEqual(packageDigest, footer.packageSha256))
    {
        throw std::invalid_argument("Setup package SHA-256 does not match its footer.");
    }

    SeekInput(input, footer.packageOffset);
    std::array<std::uint8_t, PackageHeaderSize> header{};
    ReadExact(input, header, "Setup executable has a truncated package header.");
    if (!std::equal(
            PackageHeaderMagic.begin(),
            PackageHeaderMagic.end(),
            header.begin()))
    {
        throw std::invalid_argument("Package header magic is invalid.");
    }
    const std::uint32_t formatVersion = ReadUint32(header.data(), 8);
    const std::uint32_t headerSize = ReadUint32(header.data(), 12);
    const std::uint64_t entryCount = ReadUint64(header.data(), 16);
    const std::uint64_t totalPayloadBytes = ReadUint64(header.data(), 24);
    if ((formatVersion != PackageFormatVersion && formatVersion != LegacyPackageFormatVersion)
        || formatVersion != footer.formatVersion || headerSize != PackageHeaderSize)
    {
        throw std::invalid_argument("Package header version or size is unsupported.");
    }
    if (entryCount != footer.entryCount
        || totalPayloadBytes != footer.totalPayloadBytes
        || entryCount > MaximumPackageEntryCount)
    {
        throw std::invalid_argument("Package header and footer metadata disagree.");
    }

    PackageReader reader;
    reader.sourcePath_ = sourcePath;
    reader.totalPayloadBytes_ = totalPayloadBytes;
    reader.productVersion_ = ProductVersion{
        ReadUint32(header.data(), 32),
        ReadUint32(header.data(), 36),
        ReadUint32(header.data(), 40),
        ReadUint32(header.data(), 44)};
    if (!reader.productVersion_.IsValid())
    {
        throw std::invalid_argument("Package product version is invalid.");
    }
    reader.entries_.reserve(static_cast<std::size_t>(entryCount));

    const std::uint64_t packageEnd = footerOffset;
    std::uint64_t currentOffset = footer.packageOffset + PackageHeaderSize;
    std::uint64_t computedPayloadBytes = 0;
    for (std::uint64_t index = 0; index < entryCount; ++index)
    {
        if (currentOffset > packageEnd
            || PackageEntryHeaderSize > packageEnd - currentOffset)
        {
            throw std::invalid_argument("Package entry header is truncated.");
        }
        SeekInput(input, currentOffset);
        std::array<std::uint8_t, PackageEntryHeaderSize> entryHeader{};
        ReadExact(input, entryHeader, "Package entry header is truncated.");
        currentOffset += PackageEntryHeaderSize;

        const std::uint32_t pathLength = ReadUint32(entryHeader.data(), 0);
        const std::uint32_t flags = ReadUint32(entryHeader.data(), 4);
        const std::uint64_t fileSize = ReadUint64(entryHeader.data(), 8);
        if (pathLength == 0 || pathLength > MaximumPackagePathByteLength
            || (flags != 0 && (formatVersion == LegacyPackageFormatVersion
                || flags != PackageEntryFlagBlockCompression))
            || pathLength > packageEnd - currentOffset)
        {
            throw std::invalid_argument("Package entry metadata is invalid.");
        }

        std::string pathUtf8(pathLength, '\0');
        ReadExact(
            input,
            std::span<std::uint8_t>(
                reinterpret_cast<std::uint8_t*>(pathUtf8.data()),
                pathUtf8.size()),
            "Package entry path is truncated.");
        currentOffset += pathLength;
        const std::filesystem::path relativePath = NormalizePayloadPath(pathUtf8);
        const std::uint64_t dataOffset = currentOffset;
        if (flags == PackageEntryFlagBlockCompression)
        {
            std::uint64_t remaining = fileSize;
            while (remaining > 0)
            {
                SeekInput(input, currentOffset);
                const BlockSizes sizes = ReadBlockHeader(input, remaining, packageEnd - currentOffset);
                currentOffset += PackageBlockHeaderSize + sizes.stored;
                remaining -= sizes.raw;
            }
        }
        else if (fileSize > packageEnd - currentOffset)
        {
            throw std::invalid_argument("Package entry data is truncated.");
        }
        else
        {
            currentOffset += fileSize;
        }
        if (computedPayloadBytes
            > (std::numeric_limits<std::uint64_t>::max)() - fileSize)
        {
            throw std::overflow_error("Package payload size overflows uint64.");
        }

        PackageEntry entry;
        entry.relativePathUtf8 = std::move(pathUtf8);
        entry.relativePath = relativePath;
        entry.size = fileSize;
        std::copy_n(
            entryHeader.begin() + 16,
            entry.sha256.size(),
            entry.sha256.begin());
        entry.dataOffset = dataOffset;
        entry.storedSize = currentOffset - dataOffset;
        entry.flags = flags;
        reader.entries_.push_back(std::move(entry));
        computedPayloadBytes += fileSize;
    }

    if (currentOffset != packageEnd
        || computedPayloadBytes != totalPayloadBytes)
    {
        throw std::invalid_argument(
            "Package entries do not exactly match the declared package boundary.");
    }

    std::vector<std::filesystem::path> sortedPaths;
    sortedPaths.reserve(reader.entries_.size());
    for (const PackageEntry& entry : reader.entries_)
    {
        sortedPaths.push_back(entry.relativePath);
    }
    std::sort(sortedPaths.begin(), sortedPaths.end(), PathLessIgnoreCase);
    for (std::size_t index = 1; index < sortedPaths.size(); ++index)
    {
        if (PackagePathsConflict(sortedPaths[index - 1], sortedPaths[index]))
        {
            throw std::invalid_argument(
                "Package contains duplicate or file/directory-conflicting paths.");
        }
    }
    return reader;
}

const std::filesystem::path& PackageReader::SourcePath() const noexcept
{
    return sourcePath_;
}

const std::vector<PackageEntry>& PackageReader::Entries() const noexcept
{
    return entries_;
}

std::uint64_t PackageReader::TotalPayloadBytes() const noexcept
{
    return totalPayloadBytes_;
}

ProductVersion PackageReader::Version() const noexcept
{
    return productVersion_;
}

void PackageReader::VerifyPayload() const
{
    std::ifstream input(sourcePath_, std::ios::binary);
    if (!input)
    {
        throw std::runtime_error("Could not reopen the package for verification.");
    }
    PayloadDecoder decoder;
    for (const PackageEntry& entry : entries_)
    {
        decoder.ReadEntry(input, entry);
    }
}

std::vector<std::uint8_t> PackageReader::ReadSmallEntry(
    std::string_view relativePathUtf8, std::uint64_t maximumBytes) const
{
    const auto found = std::find_if(entries_.begin(), entries_.end(),
        [&](const PackageEntry& entry) { return entry.relativePathUtf8 == relativePathUtf8; });
    if (found == entries_.end() || found->size > maximumBytes || maximumBytes > 32ULL * 1024 * 1024)
        throw std::invalid_argument("Package metadata is absent or exceeds its size limit.");
    std::ifstream input(sourcePath_, std::ios::binary);
    if (!input) throw std::runtime_error("Could not open package metadata.");
    std::vector<std::uint8_t> result;
    result.reserve(static_cast<std::size_t>(found->size));
    PayloadDecoder decoder;
    decoder.ReadEntry(input, *found, [&](std::span<const std::uint8_t> bytes) {
        result.insert(result.end(), bytes.begin(), bytes.end());
    });
    return result;
}

void PackageReader::ExtractTo(
    const std::filesystem::path& stagingRoot,
    const PackageProgressCallback& progress) const
{
    bool createdRoot = false;
    std::vector<std::filesystem::path> createdFiles;
    std::vector<std::filesystem::path> createdDirectories;
    try
    {
        EnsureEmptyExtractionRoot(stagingRoot, createdRoot);
        std::ifstream input(sourcePath_, std::ios::binary);
        if (!input)
        {
            throw std::runtime_error(
                "Could not reopen the setup executable for extraction.");
        }

        PayloadDecoder decoder;
        std::uint64_t completedBytes = 0;
        for (const PackageEntry& entry : entries_)
        {
            const std::filesystem::path destination = ResolvePayloadPath(
                stagingRoot,
                entry.relativePathUtf8);
            CreateSafeParentDirectories(
                stagingRoot,
                entry.relativePath.parent_path(),
                createdDirectories);

            UniqueFileHandle output(CreateFileW(
                destination.c_str(),
                GENERIC_WRITE,
                0,
                nullptr,
                CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                nullptr));
            if (output.Get() == INVALID_HANDLE_VALUE)
            {
                throw std::system_error(
                    static_cast<int>(GetLastError()),
                    std::system_category(),
                    "Could not exclusively create a payload file");
            }
            createdFiles.push_back(destination);

            decoder.ReadEntry(input, entry, [&](std::span<const std::uint8_t> bytes) {
                WriteFileExact(output.Get(), bytes);
                completedBytes += static_cast<std::uint64_t>(bytes.size());
                if (progress)
                {
                    progress(PackageExtractionProgress{
                        completedBytes,
                        totalPayloadBytes_,
                        entry.relativePath});
                }
            });
            output.Close();
            if (entry.size == 0 && progress)
            {
                progress(PackageExtractionProgress{
                    completedBytes,
                    totalPayloadBytes_,
                    entry.relativePath});
            }
        }
    }
    catch (...)
    {
        CleanupCreatedPaths(
            createdFiles,
            createdDirectories,
            stagingRoot,
            createdRoot);
        throw;
    }
}
}
