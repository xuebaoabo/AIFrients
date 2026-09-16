#pragma once

#include "platform/windows/LocalAppDataPaths.h"
#include "recovery/StartupRecoveryManager.h"

#include <cstdint>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

// Closed vocabularies only: callers cannot pass chat text, paths or error text.
enum class ProductEventKind { FirstLaunch, Session, MeaningfulInteraction, ProactiveShown,
    ProactiveSuppressed, PauseOrMute, Crash, RuntimeError, Count };
enum class ProductEventSource { Recorder, Host, Chat, Character, Memo, Todo, Focus, Reminder,
    ProactiveIdle, ProactiveReturn, CompanionBoundary, VoiceSettings, ProactiveSettings, Count };
enum class ProductEventAction { RecordingEnabled, Started, Healthy, CleanEnd, ControlledEnd,
    FatalEnd, PreviousUncleanUnknown, Accepted, Saved, Deleted, Completed, Restored, Copied, Paused,
    Resumed, Ended, Created, Rescheduled, Cancelled, Shown, Suppressed, Muted, Unmuted,
    Disabled, Enabled, FatalException, OptionalFailure, Count };
enum class ProductEventReason { None, RecorderFirstObserved, RecoveryClean, RecoveryStarting,
    RecoveryHealthy, RecoveryUnavailable, MainStdException, MainUnknownException,
    FocusActive, CompanionPaused, ServiceUnavailable, Disabled, RuntimeNotReady, UiBusy,
    InFlight, Backoff, QuietHours, DailyLimit, Presence, WindowsNotifications, Cooldown,
    StaleInteraction, NoOutput, ShowFailed, PreparationFailed, Consumed, Expired,
    Eligibility, Duration, Today, Tonight, SettingChanged, OptionalStartupFailure, QueueRejected, Count };
enum class ProductEventStorageStatus { NotStarted, Starting, Ready, WriteFailed, ReadFailed, Busy, Unavailable };

struct LocalProductEvent final
{
    ProductEventKind kind = ProductEventKind::Session;
    ProductEventSource source = ProductEventSource::Host;
    ProductEventAction action = ProductEventAction::Started;
    ProductEventReason reason = ProductEventReason::None;
    std::string sessionId;
    std::int64_t firstUtcSeconds = 0, lastUtcSeconds = 0;
    std::uint32_t count = 1;
};

struct LocalProductEventSnapshot final
{
    ProductEventStorageStatus status = ProductEventStorageStatus::NotStarted;
    std::int64_t recordingStartedUtcSeconds = 0;
    std::uint64_t droppedThisRun = 0, evictedThisRun = 0;
    std::size_t pendingCount = 0;
    bool writeInProgress = false;
    std::vector<LocalProductEvent> events;
};

class LocalProductEvents final
{
public:
    // Lifecycle/producer/snapshot calls stay on the host UI/main thread. The
    // storage worker shares only the bounded State behind its mutex.
    static constexpr std::size_t MaximumRecords = 2048;
    static constexpr std::size_t MaximumStoreBytes = 1024 * 1024;
    static constexpr std::size_t MaximumPending = 256;
    static constexpr int RetentionDays = 30;
    static constexpr int MergeWindowSeconds = 60;

    static LocalProductEvents& Instance() noexcept;
    ~LocalProductEvents();
    void Start(const AIFriendsAppDataLayout& layout, const StartupBeginResult& recovery) noexcept;
    void Record(ProductEventKind kind, ProductEventSource source, ProductEventAction action,
        ProductEventReason reason = ProductEventReason::None) noexcept;
    // Called by main's existing return/catch paths, after application teardown.
    void Finish(bool clean, ProductEventReason fatal = ProductEventReason::None) noexcept;
    void Shutdown() noexcept;
    [[nodiscard]] LocalProductEventSnapshot Snapshot() const noexcept;

    [[nodiscard]] static std::string SerializeEvents(const LocalProductEventSnapshot& snapshot);
    [[nodiscard]] static const char* StorageStatusName(ProductEventStorageStatus status) noexcept;

private:
    LocalProductEvents() = default;
    struct State;
    std::shared_ptr<State> state_;
};
