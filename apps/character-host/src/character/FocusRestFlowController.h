#pragma once
#include "focus/FocusSession.h"
#include "character/RestCompanionController.h"
#include <string_view>

// A process-local plan over the existing timers. It owns no second countdown,
// writes no completion record and never starts the next stage without a click.
class FocusRestFlowController final
{
public:
    using Clock = FocusSession::Clock;
    enum class Stage { Idle, Focus, ReadyRest, Rest, ReadyFocus, Finished, Stopped, Interrupted };
    struct Change { bool focusChanged = false, focusCompleted = false; };
    struct Snapshot
    {
        Stage stage; int round, rounds, completedFocus, earlyFocus, completedRest, shortenedRest;
        int seconds; bool paused;
    };
    FocusRestFlowController(FocusSession& focus, RestCompanionController& rest) noexcept
        : focus_(focus), rest_(rest) {}
    bool Start(int rounds, int restSeconds, Clock::time_point now) noexcept
    {
        if (IsActive() || focus_.IsActive() || rest_.IsActive() || (rounds != 2 && rounds != 4)
            || (restSeconds != 90 && restSeconds != 180 && restSeconds != 300)
            || now > Clock::time_point::max() - FocusSession::Duration) return false;
        rounds_ = rounds; restSeconds_ = restSeconds; round_ = 1;
        completedFocus_ = earlyFocus_ = completedRest_ = shortenedRest_ = 0;
        focus_.End(); focus_.Start(now); ownsFocus_ = true; ownsRest_ = false; stage_ = Stage::Focus;
        return true;
    }
    void Observe() noexcept
    {
        if (stage_ == Stage::Focus)
        {
            if (focus_.State() == FocusSessionState::Completed)
            { ++completedFocus_; ownsFocus_ = false; stage_ = Stage::ReadyRest; }
            else if (focus_.State() == FocusSessionState::Ready || rest_.IsActive()) Interrupt();
        }
        else if (stage_ == Stage::Rest)
        {
            const auto rest = rest_.Sample(Clock::time_point{});
            if (focus_.IsActive()) { if (ownsRest_) rest_.Cancel(); Interrupt(); }
            else if (rest.state == RestCompanionController::State::Finished)
            {
                if (rest.naturalFinish) ++completedRest_; else ++shortenedRest_;
                ownsRest_ = false; stage_ = round_ == rounds_ ? Stage::Finished : Stage::ReadyFocus;
            }
            else if (!rest_.IsActive()) Interrupt();
        }
        else if ((stage_ == Stage::ReadyRest || stage_ == Stage::ReadyFocus)
            && (focus_.IsActive() || rest_.IsActive())) Interrupt();
    }
    Change Primary(Clock::time_point now) noexcept
    {
        Observe();
        if (stage_ == Stage::Focus)
        {
            if (focus_.Update(now)) { Observe(); return {true, true}; }
            if (focus_.State() == FocusSessionState::Running) focus_.Pause(now);
            else focus_.Resume(now);
            return {true, false};
        }
        if (stage_ == Stage::ReadyRest)
        {
            if (rest_.Start(restSeconds_, now)) { ownsRest_ = true; stage_ = Stage::Rest; }
        }
        else if (stage_ == Stage::Rest)
        {
            if (rest_.Sample(now).state == RestCompanionController::State::Running) rest_.Pause(now);
            else rest_.Resume(now);
            Observe();
        }
        else if (stage_ == Stage::ReadyFocus && now <= Clock::time_point::max() - FocusSession::Duration)
        {
            focus_.End(); focus_.Start(now); ownsFocus_ = true; ++round_; stage_ = Stage::Focus;
            return {true, false};
        }
        return {};
    }
    Change Next(Clock::time_point now) noexcept
    {
        Observe();
        if (stage_ == Stage::Focus)
        {
            if (focus_.Update(now)) { Observe(); return {true, true}; }
            focus_.End(); ownsFocus_ = false; ++earlyFocus_; stage_ = Stage::ReadyRest;
            return {true, false};
        }
        if (stage_ == Stage::Rest) { rest_.Next(now); Observe(); }
        return {};
    }
    Change Stop() noexcept
    {
        Observe(); Change change;
        if (stage_ == Stage::Focus && ownsFocus_ && focus_.IsActive())
        { focus_.End(); change.focusChanged = true; }
        if (stage_ == Stage::Rest && ownsRest_) rest_.Cancel();
        if (IsActive()) stage_ = Stage::Stopped;
        ownsFocus_ = ownsRest_ = false; return change;
    }
    bool IsActive() const noexcept
    { return stage_ == Stage::Focus || stage_ == Stage::ReadyRest || stage_ == Stage::Rest || stage_ == Stage::ReadyFocus; }
    Snapshot Sample(Clock::time_point now) const noexcept
    {
        const auto rest = rest_.Sample(now);
        return {stage_, round_, rounds_, completedFocus_, earlyFocus_, completedRest_, shortenedRest_,
            stage_ == Stage::Focus ? focus_.RemainingSeconds(now) : stage_ == Stage::Rest ? rest.totalSeconds : 0,
            stage_ == Stage::Focus ? focus_.State() == FocusSessionState::Paused
                : stage_ == Stage::Rest && rest.state == RestCompanionController::State::Paused};
    }
    static std::string_view StageId(Stage stage) noexcept
    {
        switch (stage)
        {
        case Stage::Focus: return "focus"; case Stage::ReadyRest: return "ready_rest";
        case Stage::Rest: return "rest"; case Stage::ReadyFocus: return "ready_focus";
        case Stage::Finished: return "finished"; case Stage::Stopped: return "stopped";
        case Stage::Interrupted: return "interrupted"; default: return "idle";
        }
    }
private:
    void Interrupt() noexcept { stage_ = Stage::Interrupted; ownsFocus_ = ownsRest_ = false; }
    FocusSession& focus_; RestCompanionController& rest_;
    Stage stage_ = Stage::Idle;
    int round_ = 0, rounds_ = 2, restSeconds_ = 180;
    int completedFocus_ = 0, earlyFocus_ = 0, completedRest_ = 0, shortenedRest_ = 0;
    bool ownsFocus_ = false, ownsRest_ = false;
};
