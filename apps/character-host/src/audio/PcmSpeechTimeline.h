#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>

// Cues are positioned in post-DSP samples, in the same FIFO as submitted PCM.
// Advance only with an active device cursor; elapsed wall time is not playback.
class PcmSpeechTimeline final
{
public:
    void Add(std::uint64_t firstSample, std::wstring text)
    {
        cues_.push_back({firstSample, std::move(text)});
    }

    [[nodiscard]] std::optional<std::wstring> Advance(std::uint64_t playingSample)
    {
        std::optional<std::wstring> text;
        while (!cues_.empty() && cues_.front().firstSample <= playingSample)
        {
            text = std::move(cues_.front().text);
            cues_.pop_front();
        }
        return text;
    }

private:
    struct Cue final
    {
        std::uint64_t firstSample;
        std::wstring text;
    };
    std::deque<Cue> cues_;
};
