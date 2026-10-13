#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <random>

enum class CharacterAutoScene { Quiet, Wander };
enum class CharacterAutoScenePhase { Waiting, Entering, Holding, Exiting };

// Schedules complete scene episodes. The existing renderer and eight-direction
// roam controller still own artwork, foot timing, world position and bounds.
class CharacterAutoSceneController final
{
public:
    using Clock = std::chrono::steady_clock;

    explicit CharacterAutoSceneController(std::uint32_t seed = std::random_device{}())
        : random_(seed) {}

    void Start(Clock::time_point now, CharacterAutoScene first = CharacterAutoScene::Quiet) noexcept
    {
        enabled_ = true;
        scene_ = first;
        phase_ = CharacterAutoScenePhase::Entering;
        deadline_ = now + std::chrono::milliseconds(600);
        lastTick_ = now;
        exitSettling_ = false;
        lastWalkFrameSeen_ = false;
        sceneHasHeld_ = false;
    }

    void Stop() noexcept
    {
        enabled_ = false;
        phase_ = CharacterAutoScenePhase::Waiting;
        exitSettling_ = false;
        lastWalkFrameSeen_ = false;
    }

    void Tick(Clock::time_point now, bool allowed, bool moving, bool canWander) noexcept
    {
        if (!enabled_ || now < lastTick_) return;
        lastTick_ = now;
        if (!allowed)
        {
            // User interaction wins. Resume with a quiet interval after it ends.
            phase_ = CharacterAutoScenePhase::Waiting;
            deadline_ = now + std::chrono::seconds(12);
            exitSettling_ = false;
            lastWalkFrameSeen_ = false;
            return;
        }
        if (phase_ != CharacterAutoScenePhase::Waiting
            && scene_ == CharacterAutoScene::Wander && !canWander)
        {
            phase_ = CharacterAutoScenePhase::Exiting;
        }
        if (phase_ == CharacterAutoScenePhase::Waiting)
        {
            if (now < deadline_ || moving) return;
            if (sceneHasHeld_)
                scene_ = canWander && scene_ != CharacterAutoScene::Wander
                    ? CharacterAutoScene::Wander : CharacterAutoScene::Quiet;
            else if (scene_ == CharacterAutoScene::Wander && !canWander)
                scene_ = CharacterAutoScene::Quiet;
            sceneHasHeld_ = false;
            phase_ = CharacterAutoScenePhase::Entering;
            deadline_ = now + std::chrono::milliseconds(600);
        }
        else if (phase_ == CharacterAutoScenePhase::Entering)
        {
            if (now < deadline_ || moving) return;
            phase_ = CharacterAutoScenePhase::Holding;
            sceneHasHeld_ = true;
            const bool wander = scene_ == CharacterAutoScene::Wander;
            deadline_ = now + std::chrono::seconds(RandomSeconds(wander ? 60 : 180, wander ? 180 : 600));
        }
        else if (phase_ == CharacterAutoScenePhase::Holding)
        {
            if (now < deadline_) return;
            phase_ = CharacterAutoScenePhase::Exiting;
            exitSettling_ = false;
            lastWalkFrameSeen_ = false;
        }
        if (phase_ == CharacterAutoScenePhase::Exiting)
        {
            if (moving) return; // Caller finishes the current walking cycle.
            if (!exitSettling_)
            {
                exitSettling_ = true;
                deadline_ = now + std::chrono::milliseconds(600);
                return;
            }
            if (now < deadline_) return;
            phase_ = CharacterAutoScenePhase::Waiting;
            deadline_ = now + std::chrono::seconds(RandomSeconds(12, 28));
            exitSettling_ = false;
        }
    }

    [[nodiscard]] bool IsEnabled() const noexcept { return enabled_; }
    [[nodiscard]] CharacterAutoScene GetScene() const noexcept { return scene_; }
    [[nodiscard]] CharacterAutoScenePhase GetPhase() const noexcept { return phase_; }
    [[nodiscard]] bool AllowsNewRoam() const noexcept
    {
        return !enabled_ || (scene_ == CharacterAutoScene::Wander
            && phase_ == CharacterAutoScenePhase::Holding);
    }
    [[nodiscard]] bool ShouldFinishWalkingCycle() const noexcept
    {
        return enabled_ && scene_ == CharacterAutoScene::Wander
            && phase_ == CharacterAutoScenePhase::Exiting;
    }
    [[nodiscard]] bool ShouldStopAfterWalkFrame(std::size_t frame, std::size_t count) noexcept
    {
        if (!ShouldFinishWalkingCycle() || count == 0 || frame >= count) return false;
        if (lastWalkFrameSeen_ && frame == 0) return true;
        if (frame + 1 == count) lastWalkFrameSeen_ = true;
        return false;
    }

private:
    int RandomSeconds(int low, int high) noexcept
    {
        return std::uniform_int_distribution<int>(low, high)(random_);
    }

    std::mt19937 random_;
    bool enabled_ = false;
    bool exitSettling_ = false;
    bool lastWalkFrameSeen_ = false;
    bool sceneHasHeld_ = false;
    CharacterAutoScene scene_ = CharacterAutoScene::Quiet;
    CharacterAutoScenePhase phase_ = CharacterAutoScenePhase::Waiting;
    Clock::time_point deadline_{};
    Clock::time_point lastTick_{};
};
