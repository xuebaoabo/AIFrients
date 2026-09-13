#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// Scheduling only: PCM and the device cursor remain owned by PcmPlayer.
class PcmBufferingPolicy final
{
public:
    void Reset(int prebufferMs, float playbackRate, bool waitForCompletion = false) noexcept
    {
        *this = {};
        waitForCompletion_ = waitForCompletion;
        targetMs_ = static_cast<std::uint64_t>(std::clamp(prebufferMs, 0, 3000));
        rate_ = std::isfinite(playbackRate)
            ? std::clamp(static_cast<double>(playbackRate), 0.75, 1.25) : 1.0;
    }

    void ObserveChunk(std::uint64_t nowMs, std::uint64_t bytes) noexcept
    {
        largestChunkMs_ = std::max(largestChunkMs_, OutputDurationMs(bytes));
        if (hasArrival_)
        {
            largestGapMs_ = std::max(largestGapMs_, nowMs - lastArrivalMs_);
        }
        hasArrival_ = true;
        lastArrivalMs_ = nowMs;
        if (recovering_)
        {
            UpdateRecoveryTarget();
        }
    }

    void OnUnderrun() noexcept
    {
        recovering_ = true;
        UpdateRecoveryTarget();
    }

    [[nodiscard]] bool Ready(std::uint64_t bytes, bool inputComplete) const noexcept
    {
        return bytes != 0 && (inputComplete
            || (!waitForCompletion_ && OutputDurationMs(bytes) >= targetMs_));
    }

    [[nodiscard]] std::uint64_t TargetMs() const noexcept { return targetMs_; }

private:
    void UpdateRecoveryTarget() noexcept
    {
        // A packet only a few milliseconds late must not force a second full
        // codec packet of waiting. Build a reserve when observed supply gaps
        // actually exceed the duration of an audio chunk.
        const auto supplyTargetMs = largestGapMs_ > largestChunkMs_ + 40
            ? largestGapMs_ + 80 : largestChunkMs_;
        targetMs_ = std::min<std::uint64_t>(3000,
            std::max({targetMs_, std::uint64_t{240}, supplyTargetMs}));
    }

    [[nodiscard]] std::uint64_t OutputDurationMs(std::uint64_t bytes) const noexcept
    {
        // 24 kHz mono PCM16. Prebuffer duration is measured after playback speed.
        return static_cast<std::uint64_t>(static_cast<double>(bytes) / (48.0 * rate_));
    }

    double rate_ = 1.0;
    std::uint64_t targetMs_ = 0;
    std::uint64_t largestChunkMs_ = 0;
    std::uint64_t largestGapMs_ = 0;
    std::uint64_t lastArrivalMs_ = 0;
    bool hasArrival_ = false;
    bool recovering_ = false;
    bool waitForCompletion_ = false;
};
