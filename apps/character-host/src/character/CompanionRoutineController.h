#pragma once

#include "tuning/RuntimeTuningConfig.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <string_view>
#include <utility>

enum class CompanionRoutineState { Accompany, Work, Study, Rest };

// Wall-clock minutes choose a daily state. A monotonic phase keeps focus cycles
// accurate after delayed updates and freezes their elapsed time while paused.
class CompanionRoutineController final
{
public:
    using Clock = std::chrono::steady_clock;

    [[nodiscard]] bool Configure(const CompanionRoutineRuntimeConfig& config,
        int localMinuteOfDay, Clock::time_point now = Clock::now())
    {
        auto candidate = config;
        candidate.Validate();
        if (configured_ && config_ == candidate) return false;
        config_ = std::move(candidate);
        configured_ = true;
        paused_ = false;
        frozenPhase_ = Clock::duration::zero();
        cycleAnchor_ = now;
        return SetState(ScheduledState(localMinuteOfDay, now));
    }

    [[nodiscard]] bool Update(int localMinuteOfDay, Clock::time_point now = Clock::now()) noexcept
    {
        return paused_ || !configured_ ? false : SetState(ScheduledState(localMinuteOfDay, now));
    }

    void Pause(Clock::time_point now = Clock::now()) noexcept
    {
        if (paused_) return;
        frozenPhase_ = CyclePhase(now);
        paused_ = true;
    }

    [[nodiscard]] bool SetManualState(CompanionRoutineState state,
        Clock::time_point now = Clock::now()) noexcept
    {
        Pause(now);
        return SetState(state);
    }

    [[nodiscard]] bool Resume(int localMinuteOfDay, Clock::time_point now = Clock::now()) noexcept
    {
        if (config_.mode == L"off") return false;
        if (paused_) cycleAnchor_ = now - frozenPhase_;
        paused_ = false;
        return SetState(ScheduledState(localMinuteOfDay, now));
    }

    [[nodiscard]] CompanionRoutineState CurrentState() const noexcept { return state_; }
    [[nodiscard]] bool IsPaused() const noexcept { return paused_; }
    [[nodiscard]] bool IsFocused() const noexcept
    { return state_ == CompanionRoutineState::Work || state_ == CompanionRoutineState::Study; }
    [[nodiscard]] std::string_view StateId() const noexcept
    {
        return state_ == CompanionRoutineState::Work ? "work"
            : state_ == CompanionRoutineState::Study ? "study"
            : state_ == CompanionRoutineState::Rest ? "rest" : "normal";
    }
    [[nodiscard]] std::wstring_view StateLabel() const noexcept
    {
        return state_ == CompanionRoutineState::Work ? L"工作时间"
            : state_ == CompanionRoutineState::Study ? L"学习时间"
            : state_ == CompanionRoutineState::Rest ? L"休息时间" : L"日常陪伴";
    }
    [[nodiscard]] const CompanionRoutineRuntimeConfig& Config() const noexcept { return config_; }

private:
    [[nodiscard]] Clock::duration CyclePhase(Clock::time_point now) const noexcept
    {
        const auto period = std::chrono::duration_cast<Clock::duration>(
            std::chrono::minutes(config_.focusMinutes + config_.restMinutes));
        const auto elapsed = std::max(Clock::duration::zero(), now - cycleAnchor_);
        return elapsed % period;
    }

    [[nodiscard]] CompanionRoutineState ScheduledState(int localMinuteOfDay,
        Clock::time_point now) const noexcept
    {
        if (config_.mode == L"off") return CompanionRoutineState::Accompany;
        if (config_.mode == L"cycle")
        {
            if (CyclePhase(now) >= std::chrono::minutes(config_.focusMinutes))
                return CompanionRoutineState::Rest;
            return config_.focusState == L"study"
                ? CompanionRoutineState::Study : CompanionRoutineState::Work;
        }
        const int minute = ((localMinuteOfDay % CompanionRoutineRuntimeConfig::MinutesPerDay)
            + CompanionRoutineRuntimeConfig::MinutesPerDay) % CompanionRoutineRuntimeConfig::MinutesPerDay;
        const std::array starts{
            std::pair{config_.workStartMinutes, CompanionRoutineState::Work},
            std::pair{config_.studyStartMinutes, CompanionRoutineState::Study},
            std::pair{config_.restStartMinutes, CompanionRoutineState::Rest}};
        int shortestDistance = CompanionRoutineRuntimeConfig::MinutesPerDay;
        auto state = CompanionRoutineState::Accompany;
        for (const auto& [start, candidate] : starts)
        {
            const int distance = (minute - start + CompanionRoutineRuntimeConfig::MinutesPerDay)
                % CompanionRoutineRuntimeConfig::MinutesPerDay;
            if (distance < shortestDistance)
            {
                shortestDistance = distance;
                state = candidate;
            }
        }
        return state;
    }

    [[nodiscard]] bool SetState(CompanionRoutineState state) noexcept
    {
        const bool changed = state_ != state;
        state_ = state;
        return changed;
    }

    CompanionRoutineRuntimeConfig config_;
    CompanionRoutineState state_ = CompanionRoutineState::Accompany;
    bool configured_ = false;
    bool paused_ = false;
    Clock::time_point cycleAnchor_{};
    Clock::duration frozenPhase_{};
};
