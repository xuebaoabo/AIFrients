#include "installer/PackageWriter.h"
#include "installer/DeltaPackage.h"

#include "installer/InstallerSafetyPolicy.h"
#include "installer/PackageReader.h"
#include "installer/PackageCompression.h"
#include "installer/Sha256.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace aifriends::installer
{
namespace
{
struct SourceEntry final
{
    std::filesystem::path sourcePath;
    std::filesystem::path relativePath;
    std::string relativePathUtf8;
    std::uint64_t size = 0;
    std::filesystem::file_time_type lastWriteTime;
    Sha256Digest sha256{};
};

void WriteUint32(
    std::span<std::uint8_t> destination,
    std::size_t offset,
    std::uint32_t value) noexcept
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
    std::uint64_t value) noexcept
{
    for (std::size_t index = 0; index < sizeof(value); ++index)
    {
        destination[offset + index] = static_cast<std::uint8_t>(
            value >> (index * 8));
    }
}

void CheckedAdd(std::uint64_t& value, std::uint64_t amount)
{
    if (value > (std::numeric_limits<std::uint64_t>::max)() - amount)
    {
        throw std::overflow_error("Package size exceeds uint64 capacity.");
    }
    value += amount;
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

bool PathsEqualIgnoreCase(
    const std::filesystem::path& left,
    const std::filesystem::path& right) noexcept
{
    return EqualsOrdinalIgnoreCase(left.native(), right.native());
}

bool IsReparsePoint(const std::filesystem::path& path) noexcept
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES
        && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

class UniqueFileHandle final
{
public:
    explicit UniqueFileHandle(HANDLE handle = INVALID_HANDLE_VALUE) noexcept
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

    void FlushAndClose()
    {
        if (handle_ == INVALID_HANDLE_VALUE)
        {
            return;
        }
        if (!FlushFileBuffers(handle_))
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "Could not flush the temporary setup package");
        }
        if (!CloseHandle(handle_))
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "Could not close the temporary setup package");
        }
        handle_ = INVALID_HANDLE_VALUE;
    }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

std::filesystem::path CanonicalExistingPath(
    const std::filesystem::path& path,
    const char* errorMessage)
{
    std::error_code error;
    const std::filesystem::path absolute = std::filesystem::absolute(path, error);
    if (error)
    {
        throw std::system_error(error, errorMessage);
    }
    const std::filesystem::path canonical =
        std::filesystem::canonical(absolute, error);
    if (error)
    {
        throw std::system_error(error, errorMessage);
    }
    return canonical;
}

std::filesystem::path PrepareOutputPath(const std::filesystem::path& path)
{
    std::error_code error;
    const std::filesystem::path absolute =
        std::filesystem::absolute(path, error).lexically_normal();
    if (error || absolute.filename().empty())
    {
        throw std::invalid_argument("Package output path is invalid.");
    }
    const std::filesystem::path canonicalOutput =
        std::filesystem::weakly_canonical(absolute, error);
    if (error)
    {
        throw std::system_error(error, "Could not resolve the package output path");
    }
    return canonicalOutput;
}

void EnsureOutputDirectory(const std::filesystem::path& outputPath)
{
    std::error_code error;
    std::filesystem::create_directories(outputPath.parent_path(), error);
    if (error)
    {
        throw std::system_error(error, "Could not create the package output directory");
    }
}

std::uint64_t GetRegularFileSize(const std::filesystem::path& path)
{
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    if (error || size > (std::numeric_limits<std::uint64_t>::max)())
    {
        throw std::runtime_error("Could not determine a package source file size.");
    }
    return static_cast<std::uint64_t>(size);
}

void ValidateSetupStub(const std::filesystem::path& path)
{
    if (GetRegularFileSize(path) < 2)
    {
        throw std::invalid_argument("Setup stub is empty or truncated.");
    }
    std::ifstream input(path, std::ios::binary);
    std::array<char, 2> signature{};
    input.read(signature.data(), static_cast<std::streamsize>(signature.size()));
    if (input.gcount() != static_cast<std::streamsize>(signature.size())
        || signature[0] != 'M' || signature[1] != 'Z')
    {
        throw std::invalid_argument("Setup stub is not a Windows executable.");
    }
}

std::filesystem::file_time_type GetLastWriteTime(
    const std::filesystem::path& path)
{
    std::error_code error;
    const std::filesystem::file_time_type value =
        std::filesystem::last_write_time(path, error);
    if (error)
    {
        throw std::system_error(
            error,
            "Could not inspect a package source file timestamp");
    }
    return value;
}

std::vector<SourceEntry> EnumeratePayload(
    const std::filesystem::path& payloadRoot,
    std::uint64_t& totalPayloadBytes)
{
    if (IsReparsePoint(payloadRoot))
    {
        throw std::invalid_argument("Payload root must not be a reparse point.");
    }

    std::vector<SourceEntry> entries;
    std::error_code error;
    std::filesystem::recursive_directory_iterator iterator(payloadRoot, error);
    const std::filesystem::recursive_directory_iterator end;
    if (error)
    {
        throw std::system_error(error, "Could not enumerate the payload root");
    }
    while (iterator != end)
    {
        const std::filesystem::directory_entry directoryEntry = *iterator;
        if (IsReparsePoint(directoryEntry.path()))
        {
            throw std::invalid_argument(
                "Payload must not contain symbolic links or reparse points.");
        }

        const std::filesystem::file_status status =
            directoryEntry.symlink_status(error);
        if (error)
        {
            throw std::system_error(error, "Could not inspect a payload entry");
        }
        if (std::filesystem::is_regular_file(status))
        {
            SourceEntry entry;
            entry.sourcePath = directoryEntry.path();
            entry.relativePath = entry.sourcePath.lexically_relative(payloadRoot);
            entry.relativePathUtf8 = EncodePayloadPathUtf8(entry.relativePath);
            if (entry.relativePathUtf8.size() > MaximumPackagePathByteLength)
            {
                throw std::invalid_argument("Payload path exceeds the package limit.");
            }
            entry.size = GetRegularFileSize(entry.sourcePath);
            entry.lastWriteTime = GetLastWriteTime(entry.sourcePath);
            entry.sha256 = ComputeFileSha256(entry.sourcePath);
            if (GetRegularFileSize(entry.sourcePath) != entry.size
                || GetLastWriteTime(entry.sourcePath) != entry.lastWriteTime)
            {
                throw std::runtime_error(
                    "A payload file changed while its SHA-256 was computed.");
            }
            CheckedAdd(totalPayloadBytes, entry.size);
            entries.push_back(std::move(entry));
        }
        else if (!std::filesystem::is_directory(status))
        {
            throw std::invalid_argument(
                "Payload contains an unsupported non-file entry.");
        }

        iterator.increment(error);
        if (error)
        {
            throw std::system_error(error, "Could not continue payload enumeration");
        }
    }

    if (entries.empty())
    {
        throw std::invalid_argument("Payload root contains no files.");
    }
    if (entries.size() > MaximumPackageEntryCount)
    {
        throw std::invalid_argument("Payload contains too many files.");
    }
    std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) {
        return PathLessIgnoreCase(left.relativePath, right.relativePath);
    });
    for (std::size_t index = 1; index < entries.size(); ++index)
    {
        if (IsPrefixPathIgnoreCase(
                entries[index - 1].relativePath,
                entries[index].relativePath)
            || IsPrefixPathIgnoreCase(
                entries[index].relativePath,
                entries[index - 1].relativePath))
        {
            throw std::invalid_argument(
                "Payload contains duplicate or file/directory-conflicting paths.");
        }
    }
    std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) {
        return left.relativePathUtf8 < right.relativePathUtf8;
    });
    return entries;
}

void WriteRaw(
    HANDLE output,
    std::span<const std::uint8_t> bytes,
    const char* errorMessage)
{
    std::size_t position = 0;
    while (position < bytes.size())
    {
        const DWORD requested = static_cast<DWORD>(std::min<std::size_t>(
            bytes.size() - position,
            (std::numeric_limits<DWORD>::max)()));
        DWORD written = 0;
        if (!WriteFile(
                output,
                bytes.data() + position,
                requested,
                &written,
                nullptr))
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                errorMessage);
        }
        if (written != requested)
        {
            throw std::runtime_error(errorMessage);
        }
        position += written;
    }
}

void WritePackageBytes(
    HANDLE output,
    Sha256Hasher& packageHasher,
    std::span<const std::uint8_t> bytes,
    std::uint64_t& packageSize,
    const char* errorMessage)
{
    WriteRaw(output, bytes, errorMessage);
    packageHasher.Update(bytes);
    CheckedAdd(packageSize, static_cast<std::uint64_t>(bytes.size()));
}

std::uint64_t CopyStub(
    const std::filesystem::path& stubPath,
    HANDLE output)
{
    const std::uint64_t expectedSize = GetRegularFileSize(stubPath);
    std::ifstream input(stubPath, std::ios::binary);
    if (!input)
    {
        throw std::runtime_error("Could not open the setup stub.");
    }

    std::array<std::uint8_t, 64 * 1024> buffer{};
    std::uint64_t remaining = expectedSize;
    while (remaining > 0)
    {
        const std::streamsize requested = static_cast<std::streamsize>(
            std::min<std::uint64_t>(remaining, buffer.size()));
        input.read(reinterpret_cast<char*>(buffer.data()), requested);
        if (input.gcount() != requested)
        {
            throw std::runtime_error("Setup stub changed while it was copied.");
        }
        WriteRaw(
            output,
            std::span<const std::uint8_t>(
                buffer.data(),
                static_cast<std::size_t>(requested)),
            "Could not copy the setup stub.");
        remaining -= static_cast<std::uint64_t>(requested);
    }
    char extra = 0;
    if (input.get(extra))
    {
        throw std::runtime_error("Setup stub grew while it was copied.");
    }
    return expectedSize;
}

void WriteSourceFile(
    const SourceEntry& entry,
    HANDLE output,
    Sha256Hasher& packageHasher,
    std::uint64_t& packageSize,
    detail::PackageCompressor& compressor,
    std::span<std::uint8_t> buffer,
    std::span<std::uint8_t> compressed)
{
    if (GetRegularFileSize(entry.sourcePath) != entry.size
        || GetLastWriteTime(entry.sourcePath) != entry.lastWriteTime)
    {
        throw std::runtime_error("A payload file changed before package writing.");
    }

    std::ifstream input(entry.sourcePath, std::ios::binary);
    if (!input)
    {
        throw std::runtime_error("Could not reopen a payload file.");
    }
    Sha256Hasher copiedFileHasher;
    std::uint64_t remaining = entry.size;
    while (remaining > 0)
    {
        const std::streamsize requested = static_cast<std::streamsize>(
            std::min<std::uint64_t>(remaining, buffer.size()));
        input.read(reinterpret_cast<char*>(buffer.data()), requested);
        if (input.gcount() != requested)
        {
            throw std::runtime_error("A payload file shrank while it was copied.");
        }
        const std::span<const std::uint8_t> bytes(
            buffer.data(),
            static_cast<std::size_t>(requested));
        const std::size_t compressedSize = compressor.CompressBlock(bytes, compressed.first(bytes.size()));
        const std::span<const std::uint8_t> stored = compressedSize == 0
            ? bytes : compressed.first(compressedSize);
        std::array<std::uint8_t, PackageBlockHeaderSize> blockHeader{};
        WriteUint32(blockHeader, 0, static_cast<std::uint32_t>(bytes.size()));
        WriteUint32(blockHeader, 4, static_cast<std::uint32_t>(stored.size()));
        WritePackageBytes(output, packageHasher, blockHeader, packageSize,
            "Could not write the package block header.");
        WritePackageBytes(
            output,
            packageHasher,
            stored,
            packageSize,
            "Could not write payload bytes to the setup package.");
        copiedFileHasher.Update(bytes);
        remaining -= static_cast<std::uint64_t>(requested);
    }
    char extra = 0;
    if (input.get(extra))
    {
        throw std::runtime_error("A payload file grew while it was copied.");
    }
    if (!Sha256DigestsEqual(copiedFileHasher.Finish(), entry.sha256)
        || GetRegularFileSize(entry.sourcePath) != entry.size
        || GetLastWriteTime(entry.sourcePath) != entry.lastWriteTime)
    {
        throw std::runtime_error(
            "A payload file changed after its package metadata was written.");
    }
}

HANDLE CreateTemporaryOutputFile(
    const std::filesystem::path& outputPath,
    std::filesystem::path& temporaryPath)
{
    const ULONGLONG tick = GetTickCount64();
    for (std::uint32_t attempt = 0; attempt < 100; ++attempt)
    {
        std::filesystem::path candidate = outputPath;
        candidate += L".tmp-" + std::to_wstring(GetCurrentProcessId())
            + L"-" + std::to_wstring(tick)
            + L"-" + std::to_wstring(attempt);
        HANDLE file = CreateFileW(
            candidate.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
            nullptr);
        if (file != INVALID_HANDLE_VALUE)
        {
            temporaryPath = std::move(candidate);
            return file;
        }
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
        {
            throw std::system_error(
                static_cast<int>(error),
                std::system_category(),
                "Could not exclusively create a temporary setup package");
        }
    }
    throw std::runtime_error(
        "Could not exclusively allocate a temporary package output path.");
}
}

PackageWriteResult WriteSelfExtractingPackage(
    const std::filesystem::path& stubPath,
    const std::filesystem::path& payloadRoot,
    const std::filesystem::path& outputPath,
    const ProductVersion& productVersion)
{
    if (!productVersion.IsValid())
    {
        throw std::invalid_argument("Product version must not be 0.0.0.0.");
    }

    std::error_code initialPathError;
    const std::filesystem::path absoluteStub =
        std::filesystem::absolute(stubPath, initialPathError);
    if (initialPathError || IsReparsePoint(absoluteStub))
    {
        throw std::invalid_argument("Setup stub must not be a reparse point.");
    }
    const std::filesystem::path absolutePayload =
        std::filesystem::absolute(payloadRoot, initialPathError);
    if (initialPathError || IsReparsePoint(absolutePayload))
    {
        throw std::invalid_argument("Payload root must not be a reparse point.");
    }

    const std::filesystem::path canonicalStub = CanonicalExistingPath(
        stubPath,
        "Could not resolve the setup stub");
    const std::filesystem::path canonicalPayload = CanonicalExistingPath(
        payloadRoot,
        "Could not resolve the payload root");
    std::error_code error;
    if (!std::filesystem::is_regular_file(canonicalStub, error) || error)
    {
        throw std::invalid_argument("Setup stub is not a regular file.");
    }
    if (!std::filesystem::is_directory(canonicalPayload, error) || error)
    {
        throw std::invalid_argument("Payload root is not a directory.");
    }
    if (IsReparsePoint(canonicalStub) || IsReparsePoint(canonicalPayload))
    {
        throw std::invalid_argument("Stub and payload root must not be reparse points.");
    }
    ValidateSetupStub(canonicalStub);

    const std::filesystem::path canonicalOutput = PrepareOutputPath(outputPath);
    if (IsReparsePoint(std::filesystem::absolute(outputPath)))
    {
        throw std::invalid_argument("Package output must not be a reparse point.");
    }
    if (PathsEqualIgnoreCase(canonicalOutput, canonicalStub)
        || IsPrefixPathIgnoreCase(canonicalPayload, canonicalStub)
        || IsPrefixPathIgnoreCase(canonicalPayload, canonicalOutput))
    {
        throw std::invalid_argument(
            "Stub and output must be distinct files outside the payload root.");
    }
    EnsureOutputDirectory(canonicalOutput);

    std::uint64_t totalPayloadBytes = 0;
    const std::vector<SourceEntry> entries = EnumeratePayload(
        canonicalPayload,
        totalPayloadBytes);
    std::filesystem::path temporaryOutput;

    try
    {
        UniqueFileHandle output(CreateTemporaryOutputFile(
            canonicalOutput,
            temporaryOutput));
        const std::uint64_t packageOffset = CopyStub(
            canonicalStub,
            output.Get());

        Sha256Hasher packageHasher;
        std::uint64_t packageSize = 0;
        std::array<std::uint8_t, PackageHeaderSize> header{};
        std::copy(
            PackageHeaderMagic.begin(),
            PackageHeaderMagic.end(),
            header.begin());
        WriteUint32(header, 8, PackageFormatVersion);
        WriteUint32(header, 12, PackageHeaderSize);
        WriteUint64(header, 16, static_cast<std::uint64_t>(entries.size()));
        WriteUint64(header, 24, totalPayloadBytes);
        WriteUint32(header, 32, productVersion.major);
        WriteUint32(header, 36, productVersion.minor);
        WriteUint32(header, 40, productVersion.patch);
        WriteUint32(header, 44, productVersion.revision);
        WritePackageBytes(
            output.Get(),
            packageHasher,
            header,
            packageSize,
            "Could not write the package header.");

        detail::PackageCompressor compressor;
        std::vector<std::uint8_t> sourceBuffer(MaximumPackageBlockBytes);
        std::vector<std::uint8_t> compressedBuffer(MaximumPackageBlockBytes);
        for (const SourceEntry& entry : entries)
        {
            std::array<std::uint8_t, PackageEntryHeaderSize> entryHeader{};
            WriteUint32(
                entryHeader,
                0,
                static_cast<std::uint32_t>(entry.relativePathUtf8.size()));
            WriteUint32(entryHeader, 4, PackageEntryFlagBlockCompression);
            WriteUint64(entryHeader, 8, entry.size);
            std::copy(
                entry.sha256.begin(),
                entry.sha256.end(),
                entryHeader.begin() + 16);
            WritePackageBytes(
                output.Get(),
                packageHasher,
                entryHeader,
                packageSize,
                "Could not write a package entry header.");
            WritePackageBytes(
                output.Get(),
                packageHasher,
                std::span<const std::uint8_t>(
                    reinterpret_cast<const std::uint8_t*>(
                        entry.relativePathUtf8.data()),
                    entry.relativePathUtf8.size()),
                packageSize,
                "Could not write a package entry path.");
            WriteSourceFile(
                entry,
                output.Get(),
                packageHasher,
                packageSize,
                compressor,
                sourceBuffer,
                compressedBuffer);
        }

        PackageFooter footer;
        footer.packageOffset = packageOffset;
        footer.packageSize = packageSize;
        footer.entryCount = static_cast<std::uint64_t>(entries.size());
        footer.totalPayloadBytes = totalPayloadBytes;
        footer.packageSha256 = packageHasher.Finish();
        const auto footerBytes = SerializePackageFooter(footer);
        WriteRaw(
            output.Get(),
            footerBytes,
            "Could not write the package footer.");
        output.FlushAndClose();

        // Read the completed file through the installer reader before replacing
        // a previously published Setup. Verification failures preserve it.
        const PackageReader verified = PackageReader::Open(temporaryOutput);
        verified.VerifyPayload();
        static_cast<void>(InspectReleasePackage(verified));
        if (verified.Version() != productVersion
            || verified.Entries().size() != entries.size()
            || verified.TotalPayloadBytes() != totalPayloadBytes)
        {
            throw std::runtime_error("Completed setup package metadata changed.");
        }

        if (!MoveFileExW(
                temporaryOutput.c_str(),
                canonicalOutput.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "Could not atomically publish the setup package");
        }

        std::uint64_t outputBytes = packageOffset;
        CheckedAdd(outputBytes, packageSize);
        CheckedAdd(outputBytes, PackageFooterSize);
        return PackageWriteResult{
            static_cast<std::uint64_t>(entries.size()),
            totalPayloadBytes,
            outputBytes,
            productVersion};
    }
    catch (...)
    {
        std::error_code ignored;
        static_cast<void>(std::filesystem::remove(temporaryOutput, ignored));
        throw;
    }
}
}
