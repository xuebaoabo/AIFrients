#pragma once
#include "character/CharacterVisualState.h"
#include <array>
#include <chrono>
#include <algorithm>
#include <string_view>

class RestCompanionController final
{
public:
    using Clock = std::chrono::steady_clock;
    enum class State { Ready, Running, Paused, Finished, Cancelled };
    struct Phase final { std::wstring_view label, text; CharacterExpression expression; CharacterEffect effect; };
    inline static constexpr std::array Phases{
        Phase{L"放下手头的事", L"这一小段时间先留给自己。放松双手，暂时把手头的事放一放。", CharacterExpression::Relieved, CharacterEffect::None},
        Phase{L"安静歇一会儿", L"可以看看远处，或者闭目片刻。不用做什么，小棉会安静陪着你。", CharacterExpression::Sleepy, CharacterEffect::Sleep},
        Phase{L"慢慢准备回来", L"按自己的节奏回来。想继续休息也可以，不必急着开始下一件事。", CharacterExpression::Smile, CharacterEffect::None}
    };
    struct Snapshot final
    {
        State state; int phase, phaseSeconds, totalSeconds, skipped;
        bool naturalFinish, characterFollowing;
    };
    bool Start(int seconds, Clock::time_point now) noexcept
    {
        if (IsActive() || (seconds != 90 && seconds != 180 && seconds != 300)
            || now > Clock::time_point::max() - std::chrono::seconds(seconds)) return false;
        duration_ = seconds; phase_ = 0; skipped_ = 0; naturalFinish_ = false;
        state_ = State::Running; remaining_ = PhaseDuration(0); started_ = now; deadline_ = now + remaining_;
        return true;
    }
    bool Update(Clock::time_point now) noexcept
    {
        if (state_ != State::Running || now < deadline_) return false;
        do
        {
            if (++phase_ == 3) { state_ = State::Finished; remaining_ = Clock::duration::zero(); naturalFinish_ = skipped_ == 0; return true; }
            remaining_ = PhaseDuration(phase_); started_ = deadline_; deadline_ += remaining_;
        } while (now >= deadline_);
        return true;
    }
    bool Pause(Clock::time_point now) noexcept
    {
        Update(now);
        if (state_ != State::Running || now < started_) return false;
        remaining_ = deadline_ - now; state_ = State::Paused; return true;
    }
    bool Resume(Clock::time_point now) noexcept
    {
        if (state_ != State::Paused || now < started_
            || now > Clock::time_point::max() - RemainingDuration(now)) return false;
        started_ = now; deadline_ = now + remaining_; state_ = State::Running; return true;
    }
    bool Next(Clock::time_point now) noexcept
    {
        Update(now);
        if (!IsActive() || now < started_ || now > Clock::time_point::max() - RemainingDuration(now)) return false;
        ++skipped_;
        if (++phase_ == 3) { state_ = State::Finished; remaining_ = Clock::duration::zero(); naturalFinish_ = false; return true; }
        remaining_ = PhaseDuration(phase_); started_ = now;
        if (state_ == State::Running) deadline_ = now + remaining_;
        return true;
    }
    bool Cancel() noexcept
    { if (!IsActive()) return false; state_ = State::Cancelled; naturalFinish_ = false; return true; }
    bool IsActive() const noexcept { return state_ == State::Running || state_ == State::Paused; }
    void SetCharacterFollowing(bool value) noexcept { characterFollowing_ = value; }
    Snapshot Sample(Clock::time_point now) const noexcept
    {
        const auto phaseLeft = CurrentRemaining(now);
        return {state_, std::min(phase_, 2), static_cast<int>(std::chrono::ceil<std::chrono::seconds>(phaseLeft).count()),
            static_cast<int>(std::chrono::ceil<std::chrono::seconds>(RemainingDuration(now)).count()), skipped_, naturalFinish_, characterFollowing_};
    }
private:
    Clock::duration PhaseDuration(int phase) const noexcept
    { return std::chrono::seconds(phase == 1 ? duration_ * 2 / 3 : duration_ / 6); }
    Clock::duration CurrentRemaining(Clock::time_point now) const noexcept
    {
        if (!IsActive()) return Clock::duration::zero();
        if (state_ == State::Paused || now < started_) return remaining_;
        return now >= deadline_ ? Clock::duration::zero() : deadline_ - now;
    }
    Clock::duration RemainingDuration(Clock::time_point now) const noexcept
    {
        auto left = CurrentRemaining(now);
        if (IsActive()) for (int phase = phase_ + 1; phase < 3; ++phase) left += PhaseDuration(phase);
        return left;
    }
    State state_ = State::Ready;
    int duration_ = 180, phase_ = 0, skipped_ = 0;
    bool naturalFinish_ = false, characterFollowing_ = true;
    Clock::duration remaining_{};
    Clock::time_point started_{}, deadline_{};
};
