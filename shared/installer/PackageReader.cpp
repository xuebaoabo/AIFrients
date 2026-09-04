#include "installer/PackageReader.h"

#include "installer/InstallerSafetyPolicy.h"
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

    const std::uint64_t footerOffset = executableSize - PackageFooterSize;
    SeekInput(input, footerOffset);
    std::array<std::uint8_t, PackageFooterSize> footerBytes{};
    ReadExact(input, footerBytes, "Setup executable has a truncated package footer.");
    const PackageFooter footer = ParsePackageFooter(footerBytes);

    if (footer.packageOffset > footerOffset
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
    if (formatVersion != PackageFormatVersion || headerSize != PackageHeaderSize)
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
            || flags != 0 || pathLength > packageEnd - currentOffset)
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
        if (fileSize > packageEnd - currentOffset)
        {
            throw std::invalid_argument("Package entry data is truncated.");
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
        entry.dataOffset = currentOffset;
        reader.entries_.push_back(std::move(entry));
        computedPayloadBytes += fileSize;
        currentOffset += fileSize;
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

        std::array<std::uint8_t, 64 * 1024> buffer{};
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

            SeekInput(input, entry.dataOffset);
            Sha256Hasher hasher;
            std::uint64_t remaining = entry.size;
            while (remaining > 0)
            {
                const std::streamsize requested = static_cast<std::streamsize>(
                    std::min<std::uint64_t>(remaining, buffer.size()));
                input.read(
                    reinterpret_cast<char*>(buffer.data()),
                    requested);
                if (input.gcount() != requested)
                {
                    throw std::runtime_error(
                        "Unexpected end of setup executable during extraction.");
                }
                const std::span<const std::uint8_t> bytes(
                    buffer.data(),
                    static_cast<std::size_t>(requested));
                WriteFileExact(output.Get(), bytes);
                hasher.Update(bytes);
                remaining -= static_cast<std::uint64_t>(requested);
                completedBytes += static_cast<std::uint64_t>(requested);
                if (progress)
                {
                    progress(PackageExtractionProgress{
                        completedBytes,
                        totalPayloadBytes_,
                        entry.relativePath});
                }
            }
            output.Close();
            if (!Sha256DigestsEqual(hasher.Finish(), entry.sha256))
            {
                throw std::invalid_argument(
                    "Extracted payload file SHA-256 does not match the package entry.");
            }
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
