#pragma once

#include "character/DesktopLifeCatalog.h"
#include "renderer/DesktopVideoPlayer.h"

#include <chrono>
#include <filesystem>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// UI-thread scene state machine. Two bounded decoder workers allow a successor
// to prepare without disturbing the visible clip.
class DesktopLifeController final
{
public:
    using Clock = DesktopVideoPlayer::Clock;
    struct Presentation final
    {
        bool enabled = false;
        bool paused = false;
        std::shared_ptr<const DesktopVideoPlayer::Frame> frame;
        float opacity = 1.0f;
        std::wstring status;
        std::uint64_t mediaGeneration = 0;
        bool mediaPlaying = false;
        bool audioPlaying = false;
        float speechLevel = 0;
        std::wstring caption;
    };

    void Configure(const std::filesystem::path& installRoot, bool enabled, bool autoplay,
        std::wstring_view sceneId = L"realistic_reading_v1");
    void SetActive(bool active);
    void SetAmbientAllowed(bool allowed) noexcept { ambientAllowed_ = allowed; }
    bool RequestAction(std::string_view action, Clock::time_point now = Clock::now());
    void Pause(Clock::time_point now = Clock::now());
    void Resume(Clock::time_point now = Clock::now());
    void Stop();
    void SetAudioOptions(bool enabled, float volume);
    [[nodiscard]] Presentation Sample(Clock::time_point now = Clock::now());
    [[nodiscard]] const std::vector<std::string>& AvailableActions() const noexcept { return available_; }
    [[nodiscard]] const std::filesystem::path& PosterPath() const noexcept { return poster_; }
    [[nodiscard]] const std::string& CurrentAction() const noexcept { return currentAction_; }
    [[nodiscard]] const std::string& PendingAction() const noexcept { return pendingAction_; }
    [[nodiscard]] bool IsPaused() const noexcept { return paused_; }
    [[nodiscard]] SofaPose CurrentSofaPose() const noexcept { return sofaPose_; }

private:
    enum class Phase { Dormant, Playing, Holding };
    struct Clip final
    {
        std::filesystem::path path;
        std::optional<SofaPose> destination;
    };
    bool Start(std::string_view action, Clock::time_point now);
    void StartNext(Clock::time_point now);
    void Prepare(const Clip& clip);
    void RefreshAvailable();
    void LoadSpeechMetadata();
    [[nodiscard]] std::vector<Clip> Plan(std::string_view action, SofaPose from) const;
    [[nodiscard]] SofaPose ProjectedPose() const noexcept;
    [[nodiscard]] bool Available(std::string_view action) const;

    std::unique_ptr<DesktopVideoPlayer> player_ = std::make_unique<DesktopVideoPlayer>();
    std::unique_ptr<DesktopVideoPlayer> standby_ = std::make_unique<DesktopVideoPlayer>();
    std::filesystem::path preparedPath_;
    Clip currentClip_;
    std::deque<Clip> sequence_;
    std::vector<std::size_t> sofaSegments_;
    std::vector<std::string> installedActions_;
    std::vector<std::string> stabilizedActions_;
    std::filesystem::path root_;
    std::filesystem::path poster_;
    std::wstring sceneId_ = L"realistic_reading_v1";
    std::vector<std::string> available_;
    std::string currentAction_;
    std::string pendingAction_;
    std::shared_ptr<const DesktopVideoPlayer::Frame> lastFrame_;
    std::wstring status_;
    Phase phase_ = Phase::Dormant;
    bool enabled_ = false;
    bool active_ = false;
    bool autoplay_ = true;
    bool paused_ = false;
    bool posterAvailable_ = false;
    bool ambientAllowed_ = true;
    bool initialAmbientPending_ = true;
    bool idleLoopAvailable_ = false;
    bool repeatIdle_ = false;
    bool blueGreetingAvailable_ = false;
    SofaPose sofaPose_ = SofaPose::SeatedCream;
    std::wstring clipCaption_;
    std::vector<float> clipLevels_;
    int clipLevelFps_ = 24;
};
