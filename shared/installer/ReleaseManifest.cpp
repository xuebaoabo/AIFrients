#include "installer/ReleaseManifest.h"

#include "installer/InstallerSafetyPolicy.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <tuple>

namespace aifriends::installer
{
namespace
{
constexpr std::array<std::uint8_t, 8> Magic{'A', 'I', 'F', 'R', 'E', 'L', '0', '1'};

void AppendInteger(std::vector<std::uint8_t>& bytes, std::uint64_t value, std::size_t size)
{
    for (std::size_t index = 0; index < size; ++index)
        bytes.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
}

std::uint64_t ReadInteger(std::span<const std::uint8_t> bytes, std::size_t& offset, std::size_t size)
{
    if (offset > bytes.size() || size > bytes.size() - offset)
        throw std::invalid_argument("Release manifest is truncated.");
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < size; ++index)
        value |= static_cast<std::uint64_t>(bytes[offset++]) << (8 * index);
    return value;
}

struct PathComparator final
{
    bool operator()(const std::string& left, const std::string& right) const
    { return ReleasePathLess(left, right); }
};

void ValidateManifest(const ReleaseManifest& manifest)
{
    if (!manifest.version.IsValid() || manifest.files.empty()
        || manifest.files.size() > MaximumReleaseFileCount)
        throw std::invalid_argument("Release manifest version or file count is invalid.");
    std::set<std::string, PathComparator> paths;
    std::string previous;
    std::uint64_t encodedSize = 36;
    for (const auto& file : manifest.files)
    {
        const auto path = NormalizePayloadPath(file.path);
        if (EncodePayloadPathUtf8(path) != file.path || IsReleaseMetadataPath(path))
            throw std::invalid_argument("Release manifest contains a noncanonical or reserved path.");
        if (!previous.empty() && !ReleasePathLess(previous, file.path))
            throw std::invalid_argument("Release manifest contains duplicate or unsorted paths.");
        encodedSize += 44 + file.path.size();
        if (encodedSize > MaximumReleaseManifestBytes)
            throw std::invalid_argument("Release manifest exceeds its size limit.");
        paths.insert(file.path);
        previous = file.path;
    }
    for (const auto& file : manifest.files)
    {
        auto parent = NormalizePayloadPath(file.path).parent_path();
        while (!parent.empty())
        {
            if (paths.contains(EncodePayloadPathUtf8(parent)))
                throw std::invalid_argument("Release manifest has a file/directory conflict.");
            parent = parent.parent_path();
        }
    }
    static_cast<void>(ReleasePayloadBytes(manifest));
}
}

bool ReleasePathLess(std::string_view left, std::string_view right)
{
    const auto leftPath = NormalizePayloadPath(left).native();
    const auto rightPath = NormalizePayloadPath(right).native();
    return CompareStringOrdinal(leftPath.data(), static_cast<int>(leftPath.size()),
        rightPath.data(), static_cast<int>(rightPath.size()), TRUE) == CSTR_LESS_THAN;
}

bool ReleaseVersionsIncrease(const ProductVersion& base, const ProductVersion& target) noexcept
{
    return std::tie(base.major, base.minor, base.patch, base.revision)
        < std::tie(target.major, target.minor, target.patch, target.revision);
}

bool IsReleaseMetadataPath(const std::filesystem::path& relativePath)
{
    if (relativePath.empty()) return false;
    const auto first = relativePath.begin()->native();
    return CompareStringOrdinal(first.c_str(), -1, ReleaseManifestFileName, -1, TRUE) == CSTR_EQUAL
        || CompareStringOrdinal(first.c_str(), -1, UpdateManifestFileName, -1, TRUE) == CSTR_EQUAL;
}

void RequireSafeReleasePath(const std::filesystem::path& path, bool directory)
{
    const auto absolute = std::filesystem::absolute(path).lexically_normal();
    auto current = absolute.root_path();
    const auto relative = absolute.relative_path();
    for (auto iterator = relative.begin(); iterator != relative.end(); ++iterator)
    {
        current /= *iterator;
        const DWORD attributes = GetFileAttributesW(current.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            throw std::runtime_error("Release file is missing or uses an unsafe reparse point.");
        const bool expectedDirectory = std::next(iterator) != relative.end() || directory;
        if (((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != expectedDirectory)
            throw std::runtime_error("Release path has an unexpected file type.");
    }
}

std::vector<std::uint8_t> SerializeReleaseManifest(const ReleaseManifest& manifest)
{
    ValidateManifest(manifest);
    std::vector<std::uint8_t> bytes(Magic.begin(), Magic.end());
    AppendInteger(bytes, 1, 4);
    AppendInteger(bytes, manifest.version.major, 4);
    AppendInteger(bytes, manifest.version.minor, 4);
    AppendInteger(bytes, manifest.version.patch, 4);
    AppendInteger(bytes, manifest.version.revision, 4);
    AppendInteger(bytes, manifest.files.size(), 8);
    for (const auto& file : manifest.files)
    {
        AppendInteger(bytes, file.path.size(), 4);
        AppendInteger(bytes, file.size, 8);
        bytes.insert(bytes.end(), file.sha256.begin(), file.sha256.end());
        bytes.insert(bytes.end(), file.path.begin(), file.path.end());
    }
    return bytes;
}

ReleaseManifest ParseReleaseManifest(std::span<const std::uint8_t> bytes)
{
    if (bytes.size() < 36 || bytes.size() > MaximumReleaseManifestBytes
        || !std::equal(Magic.begin(), Magic.end(), bytes.begin()))
        throw std::invalid_argument("Release manifest header or size is invalid.");
    std::size_t offset = 8;
    if (ReadInteger(bytes, offset, 4) != 1)
        throw std::invalid_argument("Release manifest format is not supported.");
    ReleaseManifest manifest;
    manifest.version.major = static_cast<std::uint32_t>(ReadInteger(bytes, offset, 4));
    manifest.version.minor = static_cast<std::uint32_t>(ReadInteger(bytes, offset, 4));
    manifest.version.patch = static_cast<std::uint32_t>(ReadInteger(bytes, offset, 4));
    manifest.version.revision = static_cast<std::uint32_t>(ReadInteger(bytes, offset, 4));
    const auto count = ReadInteger(bytes, offset, 8);
    if (count == 0 || count > MaximumReleaseFileCount || count > (bytes.size() - offset) / 45)
        throw std::invalid_argument("Release manifest file count is invalid.");
    manifest.files.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t index = 0; index < count; ++index)
    {
        const auto length = ReadInteger(bytes, offset, 4);
        ReleaseFile file;
        file.size = ReadInteger(bytes, offset, 8);
        if (length == 0 || length > MaximumPackagePathByteLength || offset > bytes.size()
            || 32 + length > bytes.size() - offset)
            throw std::invalid_argument("Release manifest file record is truncated or oversized.");
        std::copy_n(bytes.begin() + offset, 32, file.sha256.begin());
        offset += 32;
        file.path.assign(reinterpret_cast<const char*>(bytes.data() + offset), static_cast<std::size_t>(length));
        offset += static_cast<std::size_t>(length);
        manifest.files.push_back(std::move(file));
    }
    if (offset != bytes.size())
        throw std::invalid_argument("Release manifest has unexpected trailing data.");
    ValidateManifest(manifest);
    return manifest;
}

ReleaseManifest ReadReleaseManifest(const std::filesystem::path& path)
{
    RequireSafeReleasePath(path, false);
    const auto size = std::filesystem::file_size(path);
    if (size > MaximumReleaseManifestBytes)
        throw std::invalid_argument("Release manifest exceeds its size limit.");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    std::ifstream stream(path, std::ios::binary);
    stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream || stream.peek() != std::char_traits<char>::eof())
        throw std::runtime_error("Could not read a stable release manifest.");
    return ParseReleaseManifest(bytes);
}

void WriteReleaseManifest(const std::filesystem::path& path, const ReleaseManifest& manifest)
{
    const auto bytes = SerializeReleaseManifest(manifest);
    const auto absolute = std::filesystem::absolute(path).lexically_normal();
    std::filesystem::create_directories(absolute.parent_path());
    RequireSafeReleasePath(absolute.parent_path(), true);
    // Never overwrite a previous release baseline, including by accident.
    HANDLE handle = CreateFileW(absolute.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        throw std::runtime_error("Could not create release manifest; output may already exist.");
    DWORD written = 0;
    const bool success = WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)
        && written == bytes.size() && FlushFileBuffers(handle);
    CloseHandle(handle);
    if (!success)
    {
        DeleteFileW(absolute.c_str());
        throw std::runtime_error("Could not write the release manifest.");
    }
}

ReleaseManifest CreateReleaseManifest(const std::filesystem::path& root, ProductVersion version)
{
    RequireSafeReleasePath(root, true);
    ReleaseManifest manifest{version, {}};
    std::uint64_t metadataBytes = 36;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
    {
        const auto relative = entry.path().lexically_relative(root);
        if (IsReleaseMetadataPath(relative))
            throw std::invalid_argument("Payload uses a reserved release metadata path.");
        const DWORD attributes = GetFileAttributesW(entry.path().c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            throw std::invalid_argument("Payload contains an unsafe reparse point.");
        if (entry.is_directory()) continue;
        RequireSafeReleasePath(entry.path(), false);
        ReleaseFile file{EncodePayloadPathUtf8(relative), static_cast<std::uint64_t>(entry.file_size()),
            ComputeFileSha256(entry.path())};
        if (std::filesystem::file_size(entry.path()) != file.size)
            throw std::runtime_error("Payload changed while computing release hashes.");
        metadataBytes += 44 + file.path.size();
        if (manifest.files.size() >= MaximumReleaseFileCount || metadataBytes > MaximumReleaseManifestBytes)
            throw std::invalid_argument("Payload exceeds release manifest limits.");
        manifest.files.push_back(std::move(file));
    }
    std::sort(manifest.files.begin(), manifest.files.end(), [](const auto& left, const auto& right) {
        return ReleasePathLess(left.path, right.path);
    });
    ValidateManifest(manifest);
    return manifest;
}

std::uint64_t ReleasePayloadBytes(const ReleaseManifest& manifest)
{
    std::uint64_t size = 0;
    for (const auto& file : manifest.files)
    {
        if (size > (std::numeric_limits<std::uint64_t>::max)() - file.size)
            throw std::invalid_argument("Release file lengths overflow.");
        size += file.size;
    }
    return size;
}

void VerifyReleaseFile(const std::filesystem::path& root, const ReleaseFile& file)
{
    const auto path = root / NormalizePayloadPath(file.path);
    RequireSafeReleasePath(path, false);
    if (std::filesystem::file_size(path) != file.size
        || !Sha256DigestsEqual(ComputeFileSha256(path), file.sha256))
        throw std::runtime_error("安装文件校验失败。请使用完整安装包修复后再更新。 File: " + file.path);
}
}
