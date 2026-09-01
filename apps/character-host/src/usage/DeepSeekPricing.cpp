#include "usage/DeepSeekPricing.h"

#include <Windows.h>

namespace
{
struct Prices final
{
    double cacheHit;
    double cacheMiss;
    double output;
};

bool IsCurrentProfileEffective(std::uint64_t timestamp) noexcept
{
    SYSTEMTIME effectiveUtc{};
    effectiveUtc.wYear = 2026;
    effectiveUtc.wMonth = 8;
    effectiveUtc.wDay = 16;
    effectiveUtc.wHour = 16;
    FILETIME effectiveFileTime{};
    if (!SystemTimeToFileTime(&effectiveUtc, &effectiveFileTime))
    {
        return false;
    }
    ULARGE_INTEGER value{};
    value.LowPart = effectiveFileTime.dwLowDateTime;
    value.HighPart = effectiveFileTime.dwHighDateTime;
    return timestamp >= value.QuadPart;
}

bool IsPeak(std::uint64_t timestamp) noexcept
{
    ULARGE_INTEGER value{};
    value.QuadPart = timestamp;
    FILETIME fileTime{value.LowPart, value.HighPart};
    SYSTEMTIME utc{};
    if (!FileTimeToSystemTime(&fileTime, &utc)
        || utc.wDayOfWeek == 0 || utc.wDayOfWeek == 6)
    {
        return false;
    }
    return (utc.wHour >= 1 && utc.wHour < 4)
        || (utc.wHour >= 6 && utc.wHour < 10);
}
}

DeepSeekCostEstimate DeepSeekPricing::Estimate(
    std::wstring_view model,
    std::uint64_t timestampFileTimeUtc,
    std::uint64_t cacheHitTokens,
    std::uint64_t cacheMissTokens,
    std::uint64_t completionTokens)
{
    if (!IsCurrentProfileEffective(timestampFileTimeUtc))
    {
        return {};
    }

    Prices offPeak{};
    if (model == L"deepseek-v4-flash")
    {
        offPeak = Prices{0.007, 0.22, 0.66};
    }
    else if (model == L"deepseek-v4-pro")
    {
        offPeak = Prices{0.022, 0.66, 1.98};
    }
    else
    {
        return {};
    }

    const double multiplier = IsPeak(timestampFileTimeUtc) ? 2.0 : 1.0;
    constexpr double TokensPerMillion = 1'000'000.0;
    DeepSeekCostEstimate estimate;
    estimate.available = true;
    estimate.costUsd =
        (static_cast<double>(cacheHitTokens) * offPeak.cacheHit * multiplier
         + static_cast<double>(cacheMissTokens) * offPeak.cacheMiss * multiplier
         + static_cast<double>(completionTokens) * offPeak.output * multiplier)
        / TokensPerMillion;
    estimate.pricingProfileId = std::string(CurrentProfileId);
    return estimate;
}
