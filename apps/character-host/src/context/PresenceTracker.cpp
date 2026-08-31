#include "context/PresenceTracker.h"

#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <string>

namespace
{
std::wstring_view PresenceName(InputPresence presence) noexcept
{
    switch (presence)
    {
    case InputPresence::Unknown: return L"unknown";
    case InputPresence::Present: return L"present";
    case InputPresence::Away: return L"away";
    }
    return L"unknown";
}

void LogTransition(InputPresence previous, InputPresence current) noexcept
{
    try
    {
        std::wstring message = L"Presence state changed: ";
        message += PresenceName(previous);
        message += L" -> ";
        message += PresenceName(current);
        message += L".";
        DesktopPresentationDebugLog::Write(message);
    }
    catch (...)
    {
    }
}
}

PresenceTracker::~PresenceTracker()
{
    Stop();
}

void PresenceTracker::Start()
{
    const InputObservation initialObservation = ReadInputObservation();
    {
        const std::scoped_lock lock(mutex_);
        if (running_)
        {
            return;
        }
        stopRequested_ = false;
        inputPresence_ = InputPresence::Unknown;
        awayStartedAt_.reset();
        recentReturn_.reset();
        running_ = true;
        ApplyObservation(initialObservation, false);
    }

    try
    {
        worker_ = std::thread(&PresenceTracker::WorkerMain, this);
    }
    catch (...)
    {
        const std::scoped_lock lock(mutex_);
        running_ = false;
        stopRequested_ = true;
        inputPresence_ = InputPresence::Unknown;
        awayStartedAt_.reset();
        recentReturn_.reset();
        throw;
    }
}

void PresenceTracker::Stop() noexcept
{
    {
        const std::scoped_lock lock(mutex_);
        if (!running_ && !worker_.joinable())
        {
            return;
        }
        stopRequested_ = true;
    }
    wakeCondition_.notify_all();
    if (worker_.joinable())
    {
        worker_.join();
    }

    const std::scoped_lock lock(mutex_);
    running_ = false;
    inputPresence_ = InputPresence::Unknown;
    awayStartedAt_.reset();
    recentReturn_.reset();
}

void PresenceTracker::RefreshNow() noexcept
{
    const InputObservation observation = ReadInputObservation();
    InputPresence previousPresence = InputPresence::Unknown;
    InputPresence currentPresence = InputPresence::Unknown;
    {
        const std::scoped_lock lock(mutex_);
        if (!running_ || stopRequested_)
        {
            return;
        }
        previousPresence = inputPresence_;
        ApplyObservation(observation, true);
        currentPresence = inputPresence_;
    }
    if (previousPresence != currentPresence
        && previousPresence != InputPresence::Unknown
        && currentPresence != InputPresence::Unknown)
    {
        LogTransition(previousPresence, currentPresence);
    }
}

InputPresence PresenceTracker::GetInputPresence() const noexcept
{
    const std::scoped_lock lock(mutex_);
    return running_ && !stopRequested_
        ? inputPresence_
        : InputPresence::Unknown;
}

std::optional<RecentReturnSnapshot>
PresenceTracker::PeekRecentReturn() noexcept
{
    const auto now = std::chrono::steady_clock::now();
    const std::scoped_lock lock(mutex_);
    if (!running_ || stopRequested_ || !recentReturn_)
    {
        return std::nullopt;
    }
    if (now - recentReturn_->detectedAt > RecentReturnWindow)
    {
        recentReturn_.reset();
        return std::nullopt;
    }
    return RecentReturnSnapshot{
        recentReturn_->eventId,
        recentReturn_->detectedAt,
        recentReturn_->approximateAwayDurationMinutes};
}

bool PresenceTracker::TryConsumeRecentReturn(
    std::uint64_t expectedEventId) noexcept
{
    const auto now = std::chrono::steady_clock::now();
    bool consumed = false;
    {
        const std::scoped_lock lock(mutex_);
        if (!running_ || stopRequested_ || !recentReturn_)
        {
            return false;
        }
        if (now - recentReturn_->detectedAt > RecentReturnWindow)
        {
            recentReturn_.reset();
            return false;
        }
        if (recentReturn_->eventId != expectedEventId)
        {
            return false;
        }
        recentReturn_.reset();
        consumed = true;
    }
    if (consumed)
    {
        DesktopPresentationDebugLog::Write(
            L"Presence return event consumed.");
    }
    return consumed;
}

PresenceSnapshot PresenceTracker::ConsumeSnapshotForChat() noexcept
{
    const auto now = std::chrono::steady_clock::now();
    PresenceSnapshot snapshot;
    bool consumedReturn = false;
    {
        const std::scoped_lock lock(mutex_);
        if (!running_ || stopRequested_)
        {
            return snapshot;
        }

        snapshot.inputPresence = inputPresence_;
        if (recentReturn_
            && now - recentReturn_->detectedAt <= RecentReturnWindow)
        {
            snapshot.returnedRecently = true;
            snapshot.approximateAwayDurationMinutes =
                recentReturn_->approximateAwayDurationMinutes;
            recentReturn_.reset();
            consumedReturn = true;
        }
        else if (recentReturn_)
        {
            recentReturn_.reset();
        }
    }
    if (consumedReturn)
    {
        DesktopPresentationDebugLog::Write(
            L"Presence return event consumed.");
    }
    return snapshot;
}

PresenceTracker::InputObservation PresenceTracker::ReadInputObservation() noexcept
{
    InputObservation observation;
    observation.observedAt = std::chrono::steady_clock::now();

    LASTINPUTINFO lastInput{};
    lastInput.cbSize = sizeof(lastInput);
    if (!GetLastInputInfo(&lastInput))
    {
        return observation;
    }

    const DWORD idleMilliseconds = GetTickCount() - lastInput.dwTime;
    observation.idleDuration = std::chrono::milliseconds(idleMilliseconds);
    observation.inputPresence = observation.idleDuration >= AwayThreshold
        ? InputPresence::Away
        : InputPresence::Present;
    return observation;
}

void PresenceTracker::ApplyObservation(
    const InputObservation& observation,
    bool allowReturnEvent)
{
    const InputPresence previousPresence = inputPresence_;
    if (observation.inputPresence == InputPresence::Unknown)
    {
        inputPresence_ = InputPresence::Unknown;
        awayStartedAt_.reset();
        return;
    }

    if (previousPresence == InputPresence::Unknown)
    {
        inputPresence_ = observation.inputPresence;
        if (inputPresence_ == InputPresence::Away)
        {
            awayStartedAt_ = observation.observedAt - observation.idleDuration;
        }
        return;
    }

    if (previousPresence == InputPresence::Present
        && observation.inputPresence == InputPresence::Away)
    {
        inputPresence_ = InputPresence::Away;
        awayStartedAt_ = observation.observedAt - observation.idleDuration;
        return;
    }

    if (previousPresence == InputPresence::Away
        && observation.inputPresence == InputPresence::Present)
    {
        inputPresence_ = InputPresence::Present;
        if (allowReturnEvent)
        {
            ReturnEvent event;
            event.eventId = nextReturnEventId_++;
            if (nextReturnEventId_ == 0)
            {
                nextReturnEventId_ = 1;
            }
            event.detectedAt = observation.observedAt;
            if (awayStartedAt_ && observation.observedAt >= *awayStartedAt_)
            {
                const auto awayMinutes = std::chrono::duration_cast<
                    std::chrono::minutes>(
                        observation.observedAt - *awayStartedAt_).count();
                if (awayMinutes >= AwayThreshold.count())
                {
                    event.approximateAwayDurationMinutes =
                        static_cast<std::uint64_t>(awayMinutes);
                }
            }
            recentReturn_ = event;
        }
        awayStartedAt_.reset();
        return;
    }

    inputPresence_ = observation.inputPresence;
    if (inputPresence_ == InputPresence::Away)
    {
        const auto observedAwayStart =
            observation.observedAt - observation.idleDuration;
        if (!awayStartedAt_ || observedAwayStart < *awayStartedAt_)
        {
            awayStartedAt_ = observedAwayStart;
        }
    }
}

void PresenceTracker::WorkerMain() noexcept
{
    std::unique_lock lock(mutex_);
    while (!stopRequested_)
    {
        if (wakeCondition_.wait_for(
                lock,
                PollInterval,
                [this]
                {
                    return stopRequested_;
                }))
        {
            break;
        }
        lock.unlock();
        RefreshNow();
        lock.lock();
    }
}
