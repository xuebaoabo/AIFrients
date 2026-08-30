#pragma once

#include <cstdint>
#include <vector>

class PcmAudioProcessor final
{
public:
    // Processes 24 kHz mono signed-16 little-endian PCM. On failure the input
    // buffer is left unchanged so playback can continue without DSP.
    [[nodiscard]] static bool Process(
        std::vector<std::uint8_t>& pcmBytes,
        float playbackRate,
        float pitchSemitones) noexcept;
};
