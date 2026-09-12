#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>

namespace PcmSpeechEnvelope
{
// The player submits mono, signed little-endian PCM16 at 24 kHz after DSP.
inline constexpr std::uint64_t SamplesPerWindow = 480;

[[nodiscard]] inline float LevelAt(
    std::span<const std::uint8_t> pcm,
    std::uint64_t samplePosition) noexcept
{
    const std::uint64_t sampleCount = pcm.size() / sizeof(std::int16_t);
    if (samplePosition >= sampleCount)
    {
        return 0.0f;
    }
    const std::uint64_t first =
        samplePosition / SamplesPerWindow * SamplesPerWindow;
    const std::uint64_t end = std::min(first + SamplesPerWindow, sampleCount);
    double squares = 0.0;
    for (std::uint64_t index = first; index < end; ++index)
    {
        std::int16_t sample = 0;
        std::memcpy(&sample, pcm.data() + index * sizeof(sample), sizeof(sample));
        const double normalized = static_cast<double>(sample) / 32768.0;
        squares += normalized * normalized;
    }
    return static_cast<float>(std::clamp(
        std::sqrt(squares / static_cast<double>(end - first)), 0.0, 1.0));
}

// WinMM positions are 32-bit counters. Reset this tracker with the audio device.
class PositionCounter final
{
public:
    [[nodiscard]] std::uint64_t Extend(std::uint32_t position) noexcept
    {
        if (position < previous_ && previous_ - position > 0x80000000U)
        {
            wraps_ += 1ULL << 32U;
        }
        else if (position < previous_)
        {
            return wraps_ + previous_;
        }
        previous_ = position;
        return wraps_ + position;
    }

private:
    std::uint64_t wraps_ = 0;
    std::uint32_t previous_ = 0;
};
}
