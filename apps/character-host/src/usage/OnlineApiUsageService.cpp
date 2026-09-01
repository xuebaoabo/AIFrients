#include "usage/OnlineApiUsageService.h"

#include "usage/OnlineApiUsageStore.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <deque>
#include <utility>

namespace
{
constexpr std::size_t RecentCallLimit = 50;

bool GetLocalTimeForRecord(
    std::uint64_t timestamp,
    SYSTEMTIME& local) noexcept
{
    ULARGE_INTEGER value{};
    value.QuadPart = timestamp;
    FILETIME utcFileTime{value.LowPart, value.HighPart};
    FILETIME localFileTime{};
    return FileTimeToLocalFileTime(&utcFileTime, &localFileTime)
        && FileTimeToSystemTime(&localFileTime, &local);
}

void AddToSummary(
    OnlineApiUsageSummary& summary,
    const OnlineApiUsageRecord& record) noexcept
{
    ++summary.callCount;
    if (record.success)
    {
        ++summary.successCount;
    }
    else
    {
        ++summary.failureCount;
    }
    summary.promptTokens += record.promptTokens;
    summary.promptCacheHitTokens += record.promptCacheHitTokens;
    summary.promptCacheMissTokens += record.promptCacheMissTokens;
    summary.completionTokens += record.completionTokens;
    summary.totalTokens += record.totalTokens;
    summary.totalLatencyMilliseconds += record.latencyMilliseconds;
    if (record.hasEstimate)
    {
        summary.estimatedCostUsd += record.estimatedCostUsd;
    }
    else if (record.success)
    {
        summary.hasUnavailableEstimate = true;
    }
}

std::size_t SourceIndex(OnlineApiUsageSource source) noexcept
{
    switch (source)
    {
    case OnlineApiUsageSource::Conversation: return 0;
    case OnlineApiUsageSource::LongTermMemory: return 1;
    case OnlineApiUsageSource::Reminder: return 2;
    case OnlineApiUsageSource::Proactive: return 3;
    case OnlineApiUsageSource::Other: return 4;
    }
    return 4;
}
}

OnlineApiUsageService& OnlineApiUsageService::Instance() noexcept
{
    static OnlineApiUsageService service;
    return service;
}

void OnlineApiUsageService::Configure(std::filesystem::path storePath)
{
    auto store = std::make_shared<OnlineApiUsageStore>(std::move(storePath));
    std::lock_guard lock(mutex_);
    store_ = std::move(store);
}

void OnlineApiUsageService::SetNotificationWindow(HWND windowHandle) noexcept
{
    std::lock_guard lock(mutex_);
    notificationWindow_ = windowHandle;
}

void OnlineApiUsageService::Submit(OnlineApiUsageRecord record) noexcept
{
    std::shared_ptr<OnlineApiUsageStore> store;
    {
        std::lock_guard lock(mutex_);
        store = store_;
    }
    if (store == nullptr || !store->Append(record))
    {
        return;
    }
    // Keep notification lookup and PostMessage synchronized with window teardown.
    std::lock_guard lock(mutex_);
    if (notificationWindow_ != nullptr)
    {
        static_cast<void>(PostMessageW(
            notificationWindow_, RecordsChangedMessage, 0, 0));
    }
}

OnlineApiUsageSnapshot OnlineApiUsageService::CreateSnapshot() const
{
    OnlineApiUsageSnapshot snapshot;
    const std::array<OnlineApiUsageSource, 5> sources{
        OnlineApiUsageSource::Conversation,
        OnlineApiUsageSource::LongTermMemory,
        OnlineApiUsageSource::Reminder,
        OnlineApiUsageSource::Proactive,
        OnlineApiUsageSource::Other};
    for (std::size_t index = 0; index < sources.size(); ++index)
    {
        snapshot.currentMonthBySource[index].source = sources[index];
    }

    std::shared_ptr<OnlineApiUsageStore> store;
    {
        std::lock_guard lock(mutex_);
        store = store_;
    }
    if (store == nullptr)
    {
        return snapshot;
    }

    SYSTEMTIME now{};
    GetLocalTime(&now);
    std::deque<OnlineApiUsageRecord> recent;
    store->VisitRecords(
        [&snapshot, &recent, &now](const OnlineApiUsageRecord& record)
        {
            SYSTEMTIME local{};
            if (!GetLocalTimeForRecord(record.timestampFileTimeUtc, local))
            {
                return;
            }
            const bool currentMonth = local.wYear == now.wYear
                && local.wMonth == now.wMonth;
            if (currentMonth)
            {
                AddToSummary(snapshot.currentMonth, record);
                ++snapshot.currentMonthBySource[SourceIndex(record.source)].callCount;
                if (local.wDay == now.wDay)
                {
                    AddToSummary(snapshot.today, record);
                }
            }
            recent.push_back(record);
            if (recent.size() > RecentCallLimit)
            {
                recent.pop_front();
            }
        });
    snapshot.recentCalls.assign(recent.rbegin(), recent.rend());
    return snapshot;
}
