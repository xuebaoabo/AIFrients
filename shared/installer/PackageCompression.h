#pragma once

#include <Windows.h>
#include <compressapi.h>

#include <cstdint>
#include <span>
#include <stdexcept>
#include <system_error>

namespace aifriends::installer::detail
{
// Each call is an independent XPRESS_HUFF raw block. All caller buffers are
// bounded by MaximumPackageBlockBytes, irrespective of the input file size.
class PackageCompressor final
{
public:
    PackageCompressor()
    {
        if (!CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF | COMPRESS_RAW, nullptr, &handle_))
        {
            throw std::system_error(static_cast<int>(GetLastError()),
                std::system_category(), "Could not create the package compressor");
        }
    }
    ~PackageCompressor() { CloseCompressor(handle_); }
    PackageCompressor(const PackageCompressor&) = delete;
    PackageCompressor& operator=(const PackageCompressor&) = delete;

    // Zero means store this block raw; expanding blocks never grow the buffer.
    [[nodiscard]] std::size_t CompressBlock(
        std::span<const std::uint8_t> source,
        std::span<std::uint8_t> destination) const
    {
        SIZE_T size = 0;
        if (!Compress(handle_, source.data(), source.size(),
                destination.data(), destination.size(), &size))
        {
            const DWORD error = GetLastError();
            if (error == ERROR_INSUFFICIENT_BUFFER)
            {
                return 0;
            }
            throw std::system_error(static_cast<int>(error),
                std::system_category(), "Could not compress a package block");
        }
        return size < source.size() ? size : 0;
    }

private:
    COMPRESSOR_HANDLE handle_ = nullptr;
};

class PackageDecompressor final
{
public:
    PackageDecompressor()
    {
        if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF | COMPRESS_RAW, nullptr, &handle_))
        {
            throw std::system_error(static_cast<int>(GetLastError()),
                std::system_category(), "Could not create the package decompressor");
        }
    }
    ~PackageDecompressor() { CloseDecompressor(handle_); }
    PackageDecompressor(const PackageDecompressor&) = delete;
    PackageDecompressor& operator=(const PackageDecompressor&) = delete;

    void DecompressBlock(std::span<const std::uint8_t> source,
        std::span<std::uint8_t> destination) const
    {
        SIZE_T size = 0;
        if (!Decompress(handle_, source.data(), source.size(),
                destination.data(), destination.size(), &size)
            || size != destination.size())
        {
            throw std::invalid_argument("Compressed package block is invalid or has the wrong size.");
        }
    }

private:
    DECOMPRESSOR_HANDLE handle_ = nullptr;
};
}
