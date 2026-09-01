#pragma once

#include "chat/ChatProvider.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

enum class OnlineApiUsageSource
{
    Conversation,
    LongTermMemory,
    Reminder,
    Proactive,
    Other
};

struct OnlineApiUsageRecord final
{
    std::uint64_t timestampFileTimeUtc = 0;
    ChatProvider provider = ChatProvider::DeepSeek;
    std::wstring model;
    OnlineApiUsageSource source = OnlineApiUsageSource::Other;
    bool success = false;
    int httpStatus = 0;
    std::uint64_t latencyMilliseconds = 0;
    std::uint64_t promptTokens = 0;
    std::uint64_t promptCacheHitTokens = 0;
    std::uint64_t promptCacheMissTokens = 0;
    bool promptCacheDetailsAvailable = false;
    std::uint64_t completionTokens = 0;
    std::uint64_t totalTokens = 0;
    bool hasEstimate = false;
    double estimatedCostUsd = 0.0;
    std::string pricingProfileId;
    std::string errorCategory;
};

struct OnlineApiUsageSummary final
{
    std::uint64_t callCount = 0;
    std::uint64_t successCount = 0;
    std::uint64_t failureCount = 0;
    std::uint64_t promptTokens = 0;
    std::uint64_t promptCacheHitTokens = 0;
    std::uint64_t promptCacheMissTokens = 0;
    std::uint64_t completionTokens = 0;
    std::uint64_t totalTokens = 0;
    std::uint64_t totalLatencyMilliseconds = 0;
    double estimatedCostUsd = 0.0;
    bool hasUnavailableEstimate = false;
};

struct OnlineApiUsageSourceSummary final
{
    OnlineApiUsageSource source = OnlineApiUsageSource::Other;
    std::uint64_t callCount = 0;
};

struct OnlineApiUsageSnapshot final
{
    OnlineApiUsageSummary today;
    OnlineApiUsageSummary currentMonth;
    std::array<OnlineApiUsageSourceSummary, 5> currentMonthBySource{};
    std::vector<OnlineApiUsageRecord> recentCalls;
};

[[nodiscard]] const char* GetOnlineApiUsageSourceId(
    OnlineApiUsageSource source) noexcept;
[[nodiscard]] OnlineApiUsageSource ParseOnlineApiUsageSource(
    const std::string& value) noexcept;

