#include "focus/FocusSession.h"

#include <algorithm>

void FocusSession::Start(Clock::time_point now) noexcept
{
    if (IsActive()) return;
    remaining_ = Duration;
    deadline_ = now + remaining_;
    state_ = FocusSessionState::Running;
}

void FocusSession::Pause(Clock::time_point now) noexcept
{
    if (state_ != FocusSessionState::Running) return;
    remaining_ = std::max(Clock::duration::zero(), deadline_ - now);
    // Leave expiry to Update so it can emit the single completion transition.
    if (remaining_ > Clock::duration::zero()) state_ = FocusSessionState::Paused;
}

void FocusSession::Resume(Clock::time_point now) noexcept
{
    if (state_ != FocusSessionState::Paused) return;
    deadline_ = now + remaining_;
    state_ = FocusSessionState::Running;
}

void FocusSession::End() noexcept
{
    state_ = FocusSessionState::Ready;
    remaining_ = Duration;
    deadline_ = {};
}

bool FocusSession::Update(Clock::time_point now) noexcept
{
    if (state_ != FocusSessionState::Running || now < deadline_) return false;
    remaining_ = Clock::duration::zero();
    state_ = FocusSessionState::Completed;
    return true;
}

int FocusSession::RemainingSeconds(Clock::time_point now) const noexcept
{
    const auto remaining = state_ == FocusSessionState::Running
        ? std::max(Clock::duration::zero(), deadline_ - now) : remaining_;
    return static_cast<int>(std::chrono::ceil<std::chrono::seconds>(remaining).count());
}
