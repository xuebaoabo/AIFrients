#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

// Local media audio and its playback clock. Engine calls stay on one MTA worker.
// Loading only preloads; audio starts only after Play, and defaults to muted.
class DesktopMediaAudioClock final
{
public:
    enum class State { Stopped, Loading, Ready, Playing, Paused, Ended, Failed };
    struct Snapshot final
    {
        std::uint64_t generation = 0;
        State state = State::Stopped;
        double positionSeconds = 0.0;
        bool hasAudio = false;
        bool ended = false;
        std::wstring error;
    };

    DesktopMediaAudioClock();
    ~DesktopMediaAudioClock();
    DesktopMediaAudioClock(const DesktopMediaAudioClock&) = delete;
    DesktopMediaAudioClock& operator=(const DesktopMediaAudioClock&) = delete;

    // The caller's video generation is returned unchanged in snapshots. A
    // separate internal serial invalidates old callbacks, even if it is reused.
    // A source without usable audio may report Ready/hasAudio=false or Failed
    // with a diagnostic (AUDIOONLY engines can reject video-only resources).
    // Neither case supplies a playback clock; callers can continue silent video.
    void Load(const std::filesystem::path& path, std::uint64_t generation);
    void Play();
    void Pause();
    void Stop();
    void SetAudioOptions(bool enabled, float volume);
    [[nodiscard]] Snapshot Sample() const;

private:
    friend struct DesktopMediaAudioClockTestAccess;
    using Notification = std::function<void(std::uint32_t, std::uintptr_t, std::uint32_t)>;
    [[nodiscard]] Notification CaptureNotificationForTests() const;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
