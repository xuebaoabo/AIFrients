#include "installer/Sha256.h"

#include <Windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace aifriends::installer
{
namespace
{
[[noreturn]] void ThrowNtStatus(NTSTATUS status, const char* operation)
{
    throw std::system_error(
        static_cast<int>(status),
        std::system_category(),
        operation);
}

void CheckNtStatus(NTSTATUS status, const char* operation)
{
    if (!BCRYPT_SUCCESS(status))
    {
        ThrowNtStatus(status, operation);
    }
}

std::uint64_t GetStreamLength(std::ifstream& input)
{
    input.seekg(0, std::ios::end);
    const std::streamoff end = input.tellg();
    if (end < 0)
    {
        throw std::runtime_error("Could not determine the file size for SHA-256.");
    }
    input.seekg(0, std::ios::beg);
    return static_cast<std::uint64_t>(end);
}
}

class Sha256Hasher::Implementation final
{
public:
    Implementation()
    {
        CheckNtStatus(
            BCryptOpenAlgorithmProvider(
                &algorithm_,
                BCRYPT_SHA256_ALGORITHM,
                nullptr,
                0),
            "BCryptOpenAlgorithmProvider(SHA-256) failed");

        DWORD objectLength = 0;
        DWORD copiedLength = 0;
        try
        {
            CheckNtStatus(
                BCryptGetProperty(
                    algorithm_,
                    BCRYPT_OBJECT_LENGTH,
                    reinterpret_cast<PUCHAR>(&objectLength),
                    sizeof(objectLength),
                    &copiedLength,
                    0),
                "BCryptGetProperty(BCRYPT_OBJECT_LENGTH) failed");
            if (copiedLength != sizeof(objectLength) || objectLength == 0)
            {
                throw std::runtime_error(
                    "BCrypt returned an invalid SHA-256 object length.");
            }

            DWORD hashLength = 0;
            CheckNtStatus(
                BCryptGetProperty(
                    algorithm_,
                    BCRYPT_HASH_LENGTH,
                    reinterpret_cast<PUCHAR>(&hashLength),
                    sizeof(hashLength),
                    &copiedLength,
                    0),
                "BCryptGetProperty(BCRYPT_HASH_LENGTH) failed");
            if (copiedLength != sizeof(hashLength)
                || hashLength != Sha256DigestSize)
            {
                throw std::runtime_error(
                    "BCrypt returned an unexpected SHA-256 digest length.");
            }

            hashObject_.resize(objectLength);
            CheckNtStatus(
                BCryptCreateHash(
                    algorithm_,
                    &hash_,
                    hashObject_.data(),
                    static_cast<ULONG>(hashObject_.size()),
                    nullptr,
                    0,
                    0),
                "BCryptCreateHash(SHA-256) failed");
        }
        catch (...)
        {
            if (algorithm_ != nullptr)
            {
                BCryptCloseAlgorithmProvider(algorithm_, 0);
                algorithm_ = nullptr;
            }
            throw;
        }
    }

    ~Implementation()
    {
        if (hash_ != nullptr)
        {
            BCryptDestroyHash(hash_);
        }
        if (algorithm_ != nullptr)
        {
            BCryptCloseAlgorithmProvider(algorithm_, 0);
        }
    }

    void Update(std::span<const std::uint8_t> bytes)
    {
        std::size_t position = 0;
        while (position < bytes.size())
        {
            const std::size_t remaining = bytes.size() - position;
            const ULONG chunkLength = static_cast<ULONG>(std::min<std::size_t>(
                remaining,
                (std::numeric_limits<ULONG>::max)()));
            CheckNtStatus(
                BCryptHashData(
                    hash_,
                    const_cast<PUCHAR>(bytes.data() + position),
                    chunkLength,
                    0),
                "BCryptHashData(SHA-256) failed");
            position += chunkLength;
        }
    }

    Sha256Digest Finish()
    {
        Sha256Digest digest{};
        CheckNtStatus(
            BCryptFinishHash(
                hash_,
                digest.data(),
                static_cast<ULONG>(digest.size()),
                0),
            "BCryptFinishHash(SHA-256) failed");
        return digest;
    }

private:
    BCRYPT_ALG_HANDLE algorithm_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
    std::vector<std::uint8_t> hashObject_;
};

Sha256Hasher::Sha256Hasher()
    : implementation_(std::make_unique<Implementation>())
{
}

Sha256Hasher::~Sha256Hasher() = default;

void Sha256Hasher::Update(std::span<const std::uint8_t> bytes)
{
    if (finished_)
    {
        throw std::logic_error("Cannot update a finalized SHA-256 hash.");
    }
    if (!bytes.empty())
    {
        implementation_->Update(bytes);
    }
}

Sha256Digest Sha256Hasher::Finish()
{
    if (finished_)
    {
        throw std::logic_error("Cannot finalize a SHA-256 hash more than once.");
    }
    finished_ = true;
    return implementation_->Finish();
}

Sha256Digest ComputeSha256(std::span<const std::uint8_t> bytes)
{
    Sha256Hasher hasher;
    hasher.Update(bytes);
    return hasher.Finish();
}

Sha256Digest ComputeFileSha256(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        throw std::runtime_error("Could not open a file for SHA-256 hashing.");
    }
    const std::uint64_t length = GetStreamLength(input);
    input.close();
    return ComputeFileSegmentSha256(path, 0, length);
}

Sha256Digest ComputeFileSegmentSha256(
    const std::filesystem::path& path,
    std::uint64_t offset,
    std::uint64_t length)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        throw std::runtime_error("Could not open a file for SHA-256 hashing.");
    }

    const std::uint64_t fileLength = GetStreamLength(input);
    if (offset > fileLength || length > fileLength - offset)
    {
        throw std::invalid_argument(
            "The requested SHA-256 file segment is outside the file.");
    }
    if (offset > static_cast<std::uint64_t>((std::numeric_limits<std::streamoff>::max)()))
    {
        throw std::overflow_error("The SHA-256 file offset is not seekable.");
    }
    input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!input)
    {
        throw std::runtime_error("Could not seek to the SHA-256 file segment.");
    }

    Sha256Hasher hasher;
    std::array<std::uint8_t, 64 * 1024> buffer{};
    std::uint64_t remaining = length;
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
                "Unexpected end of file while computing SHA-256.");
        }
        hasher.Update(std::span<const std::uint8_t>(
            buffer.data(),
            static_cast<std::size_t>(requested)));
        remaining -= static_cast<std::uint64_t>(requested);
    }
    return hasher.Finish();
}

bool Sha256DigestsEqual(
    const Sha256Digest& left,
    const Sha256Digest& right) noexcept
{
    std::uint8_t difference = 0;
    for (std::size_t index = 0; index < left.size(); ++index)
    {
        difference = static_cast<std::uint8_t>(
            difference | (left[index] ^ right[index]));
    }
    return difference == 0;
}

std::string Sha256ToHex(const Sha256Digest& digest)
{
    constexpr char HexDigits[] = "0123456789abcdef";
    std::string result;
    result.resize(digest.size() * 2);
    for (std::size_t index = 0; index < digest.size(); ++index)
    {
        result[index * 2] = HexDigits[digest[index] >> 4];
        result[index * 2 + 1] = HexDigits[digest[index] & 0x0f];
    }
    return result;
}
}
