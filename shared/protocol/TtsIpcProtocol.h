#pragma once

#include <Windows.h>

#include <cstdint>

namespace TtsIpcProtocol
{
constexpr std::uint32_t Magic = 0x53545441; // "ATTS" in little-endian byte order.
constexpr std::uint16_t Version = 3;
constexpr std::uint32_t SampleRate = 24000;
constexpr std::uint16_t Channels = 1;
constexpr std::uint32_t SpeakPayloadVersion = 5;
constexpr std::uint32_t MultilingualSpeakPayloadVersion = 6;
constexpr std::uint32_t SpeakPayloadScalarScale = 100;
constexpr std::uint32_t MinimumCodecChunkFrames = 4;
constexpr std::uint32_t MaximumCodecChunkFrames = 24;
constexpr std::uint32_t MinimumSegmentationMinChars = 20;
constexpr std::uint32_t MaximumSegmentationMinChars = 200;
constexpr std::uint32_t MinimumSegmentationTargetChars = 20;
constexpr std::uint32_t MaximumSegmentationTargetChars = 250;
constexpr std::uint32_t MinimumSegmentationSoftMaxChars = 20;
constexpr std::uint32_t MaximumSegmentationSoftMaxChars = 300;
constexpr std::uint32_t MinimumSegmentationTailMergeMaxChars = 20;
constexpr std::uint32_t MaximumSegmentationTailMergeMaxChars = 400;
// SPEAK V4: version@0, seed_mode@4, seed@8, seven generation scalars@16,
// speaker_bytes@44, instruct_bytes@48, codec_chunk_frames@52, then
// speaker/instruct/text UTF-8 bytes.
// SPEAK V5 preserves V4 through offset 55, then segmentation_min_chars@56,
// segmentation_target_chars@60, segmentation_soft_max_chars@64,
// segmentation_tail_merge_max_chars@68, then speaker/instruct/text UTF-8 bytes.
constexpr std::uint32_t SpeakPayloadV2HeaderBytes =
    9U * sizeof(std::uint32_t) + sizeof(std::uint64_t);
constexpr std::uint32_t SpeakPayloadV3HeaderBytes =
    SpeakPayloadV2HeaderBytes + 2U * sizeof(std::uint32_t);
constexpr std::uint32_t SpeakPayloadV4HeaderBytes =
    SpeakPayloadV3HeaderBytes + sizeof(std::uint32_t);
constexpr std::uint32_t SpeakPayloadHeaderBytes =
    SpeakPayloadV4HeaderBytes + 4U * sizeof(std::uint32_t);
static_assert(SpeakPayloadV2HeaderBytes == 44U);
static_assert(SpeakPayloadV3HeaderBytes == 52U);
static_assert(SpeakPayloadV4HeaderBytes == 56U);
static_assert(SpeakPayloadHeaderBytes == 72U);
// V6 adds language@72 before the unchanged speaker/instruct/text UTF-8 bytes.
// V5 remains the emitted format for all default/ordinary Chinese requests.
constexpr std::uint32_t MultilingualSpeakPayloadHeaderBytes = SpeakPayloadHeaderBytes + 4U;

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
    // UTF-8 text for the following sentence's PCM, ordered on the same pipe.
    SpeechText = 11,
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
