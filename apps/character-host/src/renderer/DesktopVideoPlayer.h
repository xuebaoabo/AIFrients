#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// Local MP4 playback. Media Foundation and decoding stay on worker threads;
// Sample only advances a bounded queue and returns immutable top-down BGRA.
class DesktopVideoPlayer final
{
public:
    using Clock = std::chrono::steady_clock;
    enum class State { Stopped, Loading, Ready, Playing, Paused, Ended, Failed };

    struct Frame final
    {
        std::uint64_t generation = 0;
        std::uint64_t index = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t stride = 0;
        std::chrono::microseconds timestamp{};
        std::chrono::microseconds duration{};
        std::vector<std::uint8_t> bgra; // Alpha is always 255; stride == width * 4.
    };

    struct Snapshot final
    {
        State state = State::Stopped;
        std::uint64_t generation = 0;
        std::shared_ptr<const Frame> frame;
        bool completed = false; // One Sample call per generation reports completion.
        std::wstring error;
        std::size_t bufferedFrames = 0; // Excludes the currently displayed frame.
        double positionSeconds = 0;
        bool hasAudio = false;
        bool audioPlaying = false;
        std::wstring audioError;
    };

    static constexpr std::size_t MaximumBufferedFrames = 3;

    DesktopVideoPlayer();
    ~DesktopVideoPlayer();
    DesktopVideoPlayer(const DesktopVideoPlayer&) = delete;
    DesktopVideoPlayer& operator=(const DesktopVideoPlayer&) = delete;

    // Invalid paths and decoder failures are reported asynchronously in Snapshot.
    // A fresh generation immediately discards all prior frames and notifications.
    std::uint64_t Load(const std::filesystem::path& path, bool playImmediately = true);
    // Starts or resumes this load. Use Load again to replay an ended clip.
    void Play(Clock::time_point now = Clock::now());
    void Resume(Clock::time_point now = Clock::now()) { Play(now); }
    void Pause(Clock::time_point now = Clock::now());
    void Stop();
    // Defaults to silent. This controls this clip only, never the system mixer.
    void SetAudioOptions(bool enabled, float volume);
    [[nodiscard]] Snapshot Sample(Clock::time_point now = Clock::now());

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
