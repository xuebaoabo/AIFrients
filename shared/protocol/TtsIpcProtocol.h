#pragma once

#include <Windows.h>

#include <cstdint>

namespace TtsIpcProtocol
{
constexpr std::uint32_t Magic = 0x53545441; // "ATTS" in little-endian byte order.
constexpr std::uint16_t Version = 1;
constexpr std::uint32_t SampleRate = 24000;
constexpr std::uint16_t Channels = 1;

enum class MessageType : std::uint16_t
{
    Hello = 1,
    Ready = 2,
    Speak = 3,
    Cancel = 4,
    Shutdown = 5,
    GenerationStarted = 6,
    Pcm = 7,
    Completed = 8,
    Cancelled = 9,
    Error = 10,
};

enum class SampleFormat : std::uint16_t
{
    None = 0,
    Signed16LittleEndian = 1,
};

#pragma pack(push, 1)
struct FrameHeader final
{
    std::uint32_t magic = Magic;
    std::uint16_t version = Version;
    MessageType messageType = MessageType::Hello;
    std::uint64_t requestId = 0;
    std::uint32_t payloadLength = 0;
    std::uint32_t sampleRate = 0;
    std::uint16_t channels = 0;
    SampleFormat sampleFormat = SampleFormat::None;
    std::uint32_t reserved = 0;
};
#pragma pack(pop)

static_assert(sizeof(FrameHeader) == 32);
constexpr std::uint32_t MaximumControlPayloadBytes = 4U * 1024U * 1024U;
constexpr std::uint32_t MaximumPcmPayloadBytes = 1024U * 1024U;
}
