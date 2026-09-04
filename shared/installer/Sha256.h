#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

namespace aifriends::installer
{
inline constexpr std::size_t Sha256DigestSize = 32;
using Sha256Digest = std::array<std::uint8_t, Sha256DigestSize>;

class Sha256Hasher final
{
public:
    Sha256Hasher();
    ~Sha256Hasher();

    Sha256Hasher(const Sha256Hasher&) = delete;
    Sha256Hasher& operator=(const Sha256Hasher&) = delete;
    Sha256Hasher(Sha256Hasher&&) = delete;
    Sha256Hasher& operator=(Sha256Hasher&&) = delete;

    void Update(std::span<const std::uint8_t> bytes);
    [[nodiscard]] Sha256Digest Finish();

private:
    class Implementation;
    std::unique_ptr<Implementation> implementation_;
    bool finished_ = false;
};

[[nodiscard]] Sha256Digest ComputeSha256(
    std::span<const std::uint8_t> bytes);
[[nodiscard]] Sha256Digest ComputeFileSha256(
    const std::filesystem::path& path);
[[nodiscard]] Sha256Digest ComputeFileSegmentSha256(
    const std::filesystem::path& path,
    std::uint64_t offset,
    std::uint64_t length);
[[nodiscard]] bool Sha256DigestsEqual(
    const Sha256Digest& left,
    const Sha256Digest& right) noexcept;
[[nodiscard]] std::string Sha256ToHex(const Sha256Digest& digest);
}
