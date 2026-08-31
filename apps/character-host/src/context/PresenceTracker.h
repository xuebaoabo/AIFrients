#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <thread>

enum class InputPresence
{
    Unknown,
    Present,
    Away
};

struct PresenceSnapshot final
{
    InputPresence inputPresence = InputPresence::Unknown;
    bool returnedRecently = false;
    std::optional<std::uint64_t> approximateAwayDurationMinutes;
};

struct RecentReturnSnapshot final
{
    std::uint64_t eventId = 0;
    std::chrono::steady_clock::time_point detectedAt{};
    std::optional<std::uint64_t> approximateAwayDurationMinutes;
};

class PresenceTracker final
{
public:
    static constexpr auto AwayThreshold = std::chrono::minutes(5);
    static constexpr auto PollInterval = std::chrono::seconds(15);
    static constexpr auto RecentReturnWindow = std::chrono::minutes(5);

    PresenceTracker() = default;
    ~PresenceTracker();

    PresenceTracker(const PresenceTracker&) = delete;
    PresenceTracker& operator=(const PresenceTracker&) = delete;

    void Start();
    void Stop() noexcept;
    void RefreshNow() noexcept;
    [[nodiscard]] InputPresence GetInputPresence() const noexcept;
    [[nodiscard]] std::optional<RecentReturnSnapshot>
        PeekRecentReturn() noexcept;
    [[nodiscard]] bool TryConsumeRecentReturn(
        std::uint64_t expectedEventId) noexcept;
    [[nodiscard]] PresenceSnapshot ConsumeSnapshotForChat() noexcept;

private:
    struct InputObservation final
    {
        InputPresence inputPresence = InputPresence::Unknown;
        std::chrono::milliseconds idleDuration{};
        std::chrono::steady_clock::time_point observedAt{};
    };

    struct ReturnEvent final
    {
        std::uint64_t eventId = 0;
        std::chrono::steady_clock::time_point detectedAt{};
        std::optional<std::uint64_t> approximateAwayDurationMinutes;
    };

    [[nodiscard]] static InputObservation ReadInputObservation() noexcept;
    void ApplyObservation(
        const InputObservation& observation,
        bool allowReturnEvent);
    void WorkerMain() noexcept;

    mutable std::mutex mutex_;
    std::condition_variable wakeCondition_;
    std::thread worker_;
    bool running_ = false;
    bool stopRequested_ = false;
    InputPresence inputPresence_ = InputPresence::Unknown;
    std::optional<std::chrono::steady_clock::time_point> awayStartedAt_;
    std::optional<ReturnEvent> recentReturn_;
    std::uint64_t nextReturnEventId_ = 1;
};
