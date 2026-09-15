#pragma once

#include <chrono>

enum class FocusSessionState { Ready, Running, Paused, Completed };

// Process-local countdown. Windows/UI timers only request a refresh; elapsed
// time always comes from this monotonic deadline, never a tick counter.
class FocusSession final
{
public:
    using Clock = std::chrono::steady_clock;
    static constexpr auto Duration = std::chrono::minutes(25);

    void Start(Clock::time_point now = Clock::now()) noexcept;
    void Pause(Clock::time_point now = Clock::now()) noexcept;
    void Resume(Clock::time_point now = Clock::now()) noexcept;
    void End() noexcept;
    // True only for the transition to Completed, so notification is once/session.
    [[nodiscard]] bool Update(Clock::time_point now = Clock::now()) noexcept;
    [[nodiscard]] int RemainingSeconds(Clock::time_point now = Clock::now()) const noexcept;
    [[nodiscard]] FocusSessionState State() const noexcept { return state_; }
    [[nodiscard]] bool IsActive() const noexcept
    {
        return state_ == FocusSessionState::Running || state_ == FocusSessionState::Paused;
    }

private:
    FocusSessionState state_ = FocusSessionState::Ready;
    Clock::duration remaining_ = Duration;
    Clock::time_point deadline_{};
};
