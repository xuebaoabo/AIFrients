#include "character/DesktopLifeController.h"
#include "memory/MemoryJson.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
using namespace std::chrono_literals;
using Clock = DesktopLifeController::Clock;
constexpr auto Scene = L"realistic_xiaomian_sofa_v3";
constexpr auto CartoonScene = L"cartoon_xiaomian_sofa_v1";
enum class Mode { GreetOnly, SitStandLoop, CreamRoute, WardrobeCycle };

const char* ModeName(Mode mode)
{
    switch (mode)
    {
    case Mode::SitStandLoop: return "sit-stand-loop";
    case Mode::CreamRoute: return "cream-route";
    case Mode::WardrobeCycle: return "wardrobe-cycle";
    default: return "greet-only";
    }
}

void Require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}

std::string Quote(std::wstring_view value)
{
    std::string result;
    MemoryJson::AppendEscapedString(result, value);
    return result;
}

std::string Quote(std::string_view value)
{
    std::string result;
    MemoryJson::AppendEscapedString(result, value);
    return result;
}

const char* PoseName(SofaPose pose)
{
    switch (pose)
    {
    case SofaPose::SeatedCream: return "seated_cream";
    case SofaPose::StandingCream: return "standing_cream";
    case SofaPose::AwayCream: return "away_cream";
    case SofaPose::SeatedBlue: return "seated_blue";
    case SofaPose::StandingBlue: return "standing_blue";
    case SofaPose::AwayBlue: return "away_blue";
    default: return "unknown_pose";
    }
}

bool CreamPose(SofaPose pose)
{
    return pose == SofaPose::SeatedCream || pose == SofaPose::StandingCream || pose == SofaPose::AwayCream;
}

bool GreetingFile(std::wstring_view file)
{
    return file == L"greet.mp4" || file == L"greet_blue.mp4";
}

std::wstring ReadGreetingCaption(const std::filesystem::path& path, bool allowEmpty)
{
    if (allowEmpty && !std::filesystem::exists(path)) return {};
    Require(std::filesystem::is_regular_file(path) && std::filesystem::file_size(path) <= 65536,
        "Missing or oversized installed greeting speech metadata.");
    std::ifstream stream(path, std::ios::binary);
    std::string json(65537, '\0');
    stream.read(json.data(), static_cast<std::streamsize>(json.size()));
    json.resize(static_cast<std::size_t>(stream.gcount()));
    Require(!stream.bad() && json.size() <= 65536, "Cannot read installed speech metadata.");
    const auto value = MemoryJson::Parse(json);
    const auto* caption = value.FindMember("caption");
    Require(caption && caption->type == MemoryJson::ValueType::String
        && (allowEmpty || !caption->stringValue.empty()),
        "The installed greeting has invalid or missing fixed caption metadata.");
    return MemoryJson::Utf8ToWide(caption->stringValue);
}

struct ObservedClip final
{
    std::uint64_t generation = 0;
    std::uint64_t lastFrame = 0;
    bool advanced = false;
    bool caption = false;
    bool audioClock = false;
    bool envelope = false;
};

// This console reads the real deployment in place. It creates no fixture media,
// opens no application window, and keeps both native audio players muted.
class Smoke final
{
public:
    Smoke(std::filesystem::path root, Mode mode, std::wstring scene)
        : root_(std::move(root)), mode_(mode), scene_(std::move(scene))
    {
        if (mode_ == Mode::WardrobeCycle)
        {
            expectedClips_ = {L"greet.mp4", L"stand_cream.mp4", L"leave_cream.mp4", L"change_blue.mp4",
                L"sit_blue.mp4", L"greet_blue.mp4", L"stand_blue.mp4", L"leave_blue.mp4",
                L"return_blue.mp4", L"sit_blue.mp4", L"stand_blue.mp4", L"leave_blue.mp4",
                L"change_cream.mp4", L"sit_cream.mp4", L"greet.mp4"};
            expectedPoses_ = {SofaPose::SeatedCream, SofaPose::StandingCream, SofaPose::AwayCream,
                SofaPose::StandingBlue, SofaPose::SeatedBlue, SofaPose::StandingBlue, SofaPose::AwayBlue,
                SofaPose::StandingBlue, SofaPose::SeatedBlue, SofaPose::StandingBlue, SofaPose::AwayBlue,
                SofaPose::StandingCream, SofaPose::SeatedCream};
        }
        else if (mode_ == Mode::CreamRoute)
        {
            expectedClips_ = {L"greet.mp4", L"stand_cream.mp4", L"leave_cream.mp4",
                L"return_cream.mp4", L"sit_cream.mp4", L"greet.mp4"};
            expectedPoses_ = {SofaPose::SeatedCream, SofaPose::StandingCream, SofaPose::AwayCream,
                SofaPose::StandingCream, SofaPose::SeatedCream};
        }
        else if (mode_ == Mode::SitStandLoop)
        {
            expectedClips_ = {L"greet.mp4", L"stand_cream.mp4", L"sit_cream.mp4", L"greet.mp4"};
            expectedPoses_ = {SofaPose::SeatedCream, SofaPose::StandingCream, SofaPose::SeatedCream};
        }
        else
        {
            expectedClips_ = {L"greet.mp4"};
            expectedPoses_ = {SofaPose::SeatedCream};
        }
        folder_ = DesktopLifeFolder(root_, scene_);
        for (const auto& file : expectedClips_)
            if (!std::filesystem::is_regular_file(folder_ / L"clips" / file))
                throw std::runtime_error("Required real deployed clip is missing: "
                    + MemoryJson::WideToUtf8((folder_ / L"clips" / file).wstring()));
        Require(std::filesystem::is_regular_file(folder_ / L"manifest.json"), "Installed manifest is missing.");
        caption_ = ReadGreetingCaption(folder_ / L"clips/greet.speech.json", scene_ == CartoonScene);
        if (mode_ == Mode::WardrobeCycle)
            blueCaption_ = ReadGreetingCaption(folder_ / L"clips/greet_blue.speech.json", scene_ == CartoonScene);
        controller_.SetAudioOptions(false, 0.0f);
        controller_.Configure(root_, true, false, scene_);
        controller_.SetActive(true);
        Require(Poll().enabled && !controller_.IsPaused(), "Installed scene is unavailable.");
    }

    void Run()
    {
        RunStep("desktop.greet", 1, SofaPose::SeatedCream, true);
        if (mode_ == Mode::WardrobeCycle)
        {
            RunStep("desktop.sofaChange", 4, SofaPose::SeatedBlue, false);
            RunStep("desktop.greet", 1, SofaPose::SeatedBlue, false);
            RunStep("desktop.sofaLeave", 2, SofaPose::AwayBlue, false);
            RunStep("desktop.sofaReturn", 2, SofaPose::SeatedBlue, false);
            RunStep("desktop.sofaChange", 4, SofaPose::SeatedCream, false);
            RunStep("desktop.greet", 1, SofaPose::SeatedCream, false);
        }
        else if (mode_ == Mode::CreamRoute)
        {
            RunStep("desktop.sofaLeave", 2, SofaPose::AwayCream, false);
            RunStep("desktop.sofaReturn", 2, SofaPose::SeatedCream, false);
            RunStep("desktop.greet", 1, SofaPose::SeatedCream, false);
        }
        else if (mode_ == Mode::SitStandLoop)
        {
            RunStep("desktop.sofaStand", 1, SofaPose::StandingCream, false);
            RunStep("desktop.sofaSit", 1, SofaPose::SeatedCream, false);
            RunStep("desktop.greet", 1, SofaPose::SeatedCream, false);
        }
        Require(clips_.size() == expectedClips_.size(), "Unexpected total decoded clip count.");
        Require(poses_ == expectedPoses_, "The actual committed cream pose route is incomplete.");
        Require(paused_ && resumed_, "Greeting pause/resume was not observed.");
        for (std::size_t index = 0; index < clips_.size(); ++index)
        {
            Require(clips_[index].advanced, "A decoded clip never advanced beyond its first observed frame.");
            if (GreetingFile(expectedClips_[index]))
            {
                const auto& expectedCaption = expectedClips_[index] == L"greet_blue.mp4" ? blueCaption_ : caption_;
                if (!expectedCaption.empty())
                    Require(clips_[index].caption && clips_[index].audioClock && clips_[index].envelope,
                        "Spoken greeting did not expose its caption, audio clock and measured envelope.");
                else
                    Require(!clips_[index].caption, "A quiet greeting displayed an invented speech caption.");
            }
        }
        controller_.Stop();
        holdingFrameRequired_ = false; // Explicit Stop is allowed to clear presentation.
        const auto stopped = Poll();
        Require(!stopped.frame && !stopped.audioPlaying && stopped.caption.empty(),
            "Stop did not clear media and caption.");
        std::cout << "{\"event\":\"passed\",\"mode\":" << Quote(ModeName(mode_))
            << ",\"scene\":" << Quote(scene_)
            << ",\"greeting_has_fixed_speech\":" << (caption_.empty() ? "false" : "true")
            << ",\"clips\":" << clips_.size() << ",\"samples\":" << samples_
            << ",\"pause_resume_verified\":true,\"standing_loop_verified\":"
            << (mode_ == Mode::SitStandLoop ? "true" : "false")
            << ",\"full_route_verified\":" << (mode_ == Mode::CreamRoute ? "true" : "false")
            << ",\"wearable_cycle_verified\":" << (mode_ == Mode::WardrobeCycle ? "true" : "false")
            << ",\"volume\":0,\"visual_continuity_acceptance\":false}\n";
    }

    void ReportFailure(const std::exception& error) const
    {
        std::cerr << "{\"event\":\"failed\",\"error\":" << Quote(std::string_view(error.what()))
            << ",\"step\":" << Quote(step_) << ",\"seen_generations\":" << clips_.size()
            << ",\"status\":" << Quote(lastStatus_) << "}\n";
    }

private:
    DesktopLifeController::Presentation Poll()
    {
        auto value = controller_.Sample(Clock::now());
        ++samples_;
        lastStatus_ = value.status;
        Require(value.opacity == 1.0f, "A sample introduced a blend or transparent presentation.");
        // Only the first decoder load may use the scene poster before any video
        // frame exists. Every subsequent boundary must retain a decoded frame.
        if (holdingFrameRequired_) Require(value.frame != nullptr, "A clip boundary lost its held frame.");
        if (value.frame)
        {
            holdingFrameRequired_ = true;
            Require(value.frame->width == 1024 && value.frame->height == 576
                && value.frame->stride == 4096 && value.frame->bgra.size() == 4096U * 576U,
                "Unexpected deployed frame shape or missing decoded pixels.");
        }
        const auto pose = controller_.CurrentSofaPose();
        Require(mode_ == Mode::WardrobeCycle || CreamPose(pose), "An ordinary cream route crossed into another outfit.");
        if (poses_.empty() || poses_.back() != pose)
        {
            if (!poses_.empty() && CreamPose(poses_.back()) != CreamPose(pose))
                Require(step_ == "desktop.sofaChange", "An ordinary action changed outfits without a change request.");
            const auto index = poses_.size();
            Require(index < expectedPoses_.size() && pose == expectedPoses_[index],
                "The committed pose sequence differs from the requested route.");
            poses_.push_back(pose);
            std::cout << "{\"event\":\"pose\",\"pose\":" << Quote(PoseName(pose)) << "}\n";
        }
        const bool aligned = value.frame && value.mediaGeneration != 0
            && value.frame->generation == value.mediaGeneration;
        if (aligned)
        {
            if (clips_.empty() || clips_.back().generation != value.mediaGeneration)
            {
                Require(generations_.insert(value.mediaGeneration).second, "An old decoder generation reappeared.");
                Require(clips_.size() < expectedClips_.size(), "The route played an unexpected extra clip.");
                const auto index = clips_.size();
                clips_.push_back({value.mediaGeneration, value.frame->index});
                std::cout << "{\"event\":\"decoded_clip\",\"ordinal\":" << index + 1
                    << ",\"generation\":" << value.mediaGeneration << ",\"first_observed_frame\":" << value.frame->index
                    << ",\"expected_file\":" << Quote((folder_ / L"clips" / expectedClips_[index]).wstring()) << "}\n";
            }
            auto& clip = clips_.back();
            Require(value.frame->index >= clip.lastFrame, "Frame indices went backwards within a decoded clip.");
            clip.advanced = clip.advanced || value.frame->index > clip.lastFrame;
            clip.lastFrame = value.frame->index;
            const auto& file = expectedClips_[clips_.size() - 1];
            const bool greeting = GreetingFile(file);
            const auto& expectedCaption = file == L"greet_blue.mp4" ? blueCaption_ : caption_;
            Require(value.caption.empty() || (greeting && value.caption == expectedCaption),
                "A transition displayed greeting text, or the actual greeting caption was incorrect.");
            clip.caption = clip.caption || !value.caption.empty();
            clip.audioClock = clip.audioClock || value.audioPlaying;
            clip.envelope = clip.envelope || value.speechLevel > 0.0f;
            if (paused_ && value.mediaPlaying && (expectedCaption.empty() || value.audioPlaying)
                && value.frame->generation == frozenGeneration_
                && value.frame->index > frozenIndex_) resumed_ = true;
        }
        else Require(value.caption.empty(), "Caption appeared before its actual decoded generation.");
        return value;
    }

    void PauseGreeting()
    {
        controller_.Pause(Clock::now());
        const auto frozen = Poll();
        Require(frozen.frame && frozen.paused, "Greeting did not enter paused presentation.");
        frozenGeneration_ = frozen.frame->generation;
        frozenIndex_ = frozen.frame->index;
        const auto deadline = Clock::now() + 1s;
        while (Clock::now() < deadline)
        {
            std::this_thread::sleep_for(10ms);
            const auto value = Poll();
            Require(value.paused && value.frame == frozen.frame && !value.audioPlaying
                && !value.mediaPlaying && value.speechLevel == 0.0f, "Pause did not freeze the presented AV state.");
        }
        const auto resumeStarted = Clock::now();
        controller_.Resume(resumeStarted);
        const auto resumed = Poll();
        const auto resumeElapsed = Clock::now() - resumeStarted;
        std::cout << "{\"event\":\"resume_observation\",\"frozen_frame\":" << frozenIndex_
            << ",\"resumed_frame\":" << (resumed.frame ? resumed.frame->index : 0)
            << ",\"frozen_pts_us\":" << frozen.frame->timestamp.count()
            << ",\"resumed_pts_us\":" << (resumed.frame ? resumed.frame->timestamp.count() : 0)
            << ",\"call_elapsed_us\":" << std::chrono::duration_cast<std::chrono::microseconds>(
                resumeElapsed).count() << "}\n";
        // Audio pause is applied asynchronously after the displayed frame is
        // frozen. Its final clock can cross a frame boundary before stopping.
        // Keep the full frozen-second check strict and bound this catch-up.
        Require(resumeElapsed <= 80ms, "Resume observation was delayed by the test host scheduler.");
        Require(!resumed.paused && resumed.frame && resumed.frame->generation == frozenGeneration_
            && resumed.frame->index >= frozenIndex_ && resumed.frame->index - frozenIndex_ <= 2
            && resumed.frame->timestamp >= frozen.frame->timestamp
            && resumed.frame->timestamp - frozen.frame->timestamp <= 83334us,
            "Resume reset the generation, rewound, or skipped more than two 24-fps frames.");
        paused_ = true;
        std::cout << "{\"event\":\"pause_frozen\",\"duration_ms\":1000,\"generation\":"
            << frozenGeneration_ << ",\"frame\":" << frozenIndex_ << "}\n";
    }

    void RunStep(std::string_view action, std::size_t expectedCount, SofaPose destination, bool checkPause)
    {
        step_ = action;
        const auto previous = clips_.size();
        Require(controller_.RequestAction(action, Clock::now()), "The requested real-resource action is unavailable.");
        const auto deadline = Clock::now() + 30s;
        for (;;)
        {
            const auto value = Poll();
            if (controller_.CurrentAction().empty())
            {
                Require(value.status == L"安静陪伴中，可以选择下一个互动。", "Playback ended with a failure status.");
                break;
            }
            Require(Clock::now() < deadline, "A real wall-clock step exceeded its 30-second timeout.");
            if (checkPause && !paused_ && value.frame && value.mediaPlaying && (caption_.empty() || value.audioPlaying)
                && value.frame->index >= 24 && value.frame->generation == value.mediaGeneration) PauseGreeting();
            std::this_thread::sleep_for(10ms);
        }
        Require(clips_.size() - previous == expectedCount, "The step did not decode its expected number of real clips.");
        Require(controller_.CurrentSofaPose() == destination, "The step did not reach its expected committed pose.");
        std::cout << "{\"event\":\"step_completed\",\"action\":" << Quote(action)
            << ",\"clips\":" << clips_.size() - previous << ",\"pose\":" << Quote(PoseName(destination))
            << ",\"status\":" << Quote(lastStatus_) << "}\n";
    }

    std::filesystem::path root_, folder_;
    Mode mode_;
    std::wstring scene_;
    DesktopLifeController controller_;
    std::wstring caption_, blueCaption_, lastStatus_;
    std::string step_;
    std::vector<std::wstring> expectedClips_;
    std::vector<SofaPose> expectedPoses_, poses_;
    std::vector<ObservedClip> clips_;
    std::set<std::uint64_t> generations_;
    std::uint64_t samples_ = 0, frozenGeneration_ = 0, frozenIndex_ = 0;
    bool holdingFrameRequired_ = false, paused_ = false, resumed_ = false;
};
}

int wmain(int argc, wchar_t** argv)
{
    try
    {
        Require((argc == 3 || argc == 5) && (std::wstring_view(argv[2]) == L"--greet-only"
            || std::wstring_view(argv[2]) == L"--sit-stand-loop" || std::wstring_view(argv[2]) == L"--cream-route"
            || std::wstring_view(argv[2]) == L"--wardrobe-cycle"),
            "Usage: AIFriendsDesktopLifeInstalledSmoke <actual-install-root> --greet-only|--sit-stand-loop|--cream-route|--wardrobe-cycle [--scene <scene-id>]");
        const std::wstring scene = argc == 5 ? argv[4] : Scene;
        Require((argc == 3 || std::wstring_view(argv[3]) == L"--scene")
            && (scene == Scene || scene == CartoonScene), "Unsupported smoke scene selection.");
        const auto root = std::filesystem::canonical(argv[1]);
        const auto mode = std::wstring_view(argv[2]) == L"--wardrobe-cycle" ? Mode::WardrobeCycle
            : std::wstring_view(argv[2]) == L"--cream-route" ? Mode::CreamRoute
            : std::wstring_view(argv[2]) == L"--sit-stand-loop" ? Mode::SitStandLoop : Mode::GreetOnly;
        std::cout << "{\"event\":\"start\",\"root\":" << Quote(root.wstring())
            << ",\"scene\":" << Quote(scene) << ",\"mode\":" << Quote(ModeName(mode))
            << ",\"volume\":0,\"poll_interval_ms\":10,\"step_timeout_ms\":30000}\n";
        Smoke smoke(root, mode, scene);
        try { smoke.Run(); }
        catch (const std::exception& error) { smoke.ReportFailure(error); return 1; }
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "{\"event\":\"failed_preflight\",\"error\":" << Quote(std::string_view(error.what())) << "}\n";
        return 1;
    }
}
