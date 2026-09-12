#include "audio/PcmSpeechEnvelope.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>

namespace
{
void Expect(bool condition, std::string_view message, int& failures)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

std::vector<std::uint8_t> Pcm(std::initializer_list<std::int16_t> levels)
{
    std::vector<std::uint8_t> bytes;
    for (const std::int16_t level : levels)
    {
        for (std::uint64_t index = 0; index < PcmSpeechEnvelope::SamplesPerWindow; ++index)
        {
            const std::size_t offset = bytes.size();
            bytes.resize(offset + sizeof(level));
            std::memcpy(bytes.data() + offset, &level, sizeof(level));
        }
    }
    return bytes;
}
}

int main()
{
    int failures = 0;
    using PcmSpeechEnvelope::LevelAt;
    const auto pcm = Pcm({0, 16384, 0, -32768, 8192});
    Expect(LevelAt(pcm, 0) == 0.0f, "leading silence closes mouth", failures);
    Expect(LevelAt(pcm, 479) == 0.0f, "future audio does not open silent window", failures);
    Expect(std::abs(LevelAt(pcm, 480) - 0.5f) < 0.00001f,
        "cursor crossing selects actual half-scale PCM window", failures);
    Expect(LevelAt(pcm, 960) == 0.0f, "in-stream silence closes mouth", failures);
    Expect(LevelAt(pcm, 1440) == 1.0f, "minimum PCM16 sample cannot overflow RMS", failures);
    Expect(std::abs(LevelAt(pcm, 1920) - 0.25f) < 0.00001f,
        "volume-adjusted PCM is reflected without renormalization", failures);
    Expect(LevelAt(pcm, 2400) == 0.0f, "exact end has no playing sample", failures);
    Expect(LevelAt(pcm, std::numeric_limits<std::uint64_t>::max()) == 0.0f,
        "out-of-range device cursor is safely silent", failures);
    Expect(LevelAt({}, 0) == 0.0f, "empty PCM is silent", failures);

    auto alternating = Pcm({16384});
    for (std::size_t sample = 0; sample < 480; sample += 2)
    {
        const std::int16_t negative = -16384;
        std::memcpy(alternating.data() + sample * sizeof(negative), &negative, sizeof(negative));
    }
    Expect(std::abs(LevelAt(alternating, 10) - 0.5f) < 0.00001f,
        "opposite waveform signs do not cancel RMS", failures);
    alternating.resize(6);
    Expect(std::abs(LevelAt(alternating, 2) - 0.5f) < 0.00001f,
        "partial final window uses available sample count", failures);
    alternating.push_back(255);
    Expect(LevelAt(alternating, 3) == 0.0f,
        "incomplete PCM16 tail is never read", failures);

    PcmSpeechEnvelope::PositionCounter counter;
    Expect(counter.Extend(100) == 100, "device cursor begins at device position", failures);
    Expect(counter.Extend(98) == 100, "small driver regressions do not move lips backward", failures);
    Expect(counter.Extend(0xfffffff0U) == 0xfffffff0ULL,
        "large device counter remains intact", failures);
    Expect(counter.Extend(32) == 0x100000020ULL,
        "32-bit playback counter wraps without restarting mouth sequence", failures);
    counter = {};
    Expect(counter.Extend(0) == 0,
        "new stream resets device counter history", failures);

    std::cout << "PcmSpeechEnvelopeTests: " << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}
