#pragma once

#include <cstdint>
#include <string>
#include <string_view>

struct DeepSeekCostEstimate final
{
    bool available = false;
    double costUsd = 0.0;
    std::string pricingProfileId;
};

class DeepSeekPricing final
{
public:
    static constexpr std::string_view CurrentProfileId =
        "deepseek-v4-2026-08-17";

    [[nodiscard]] static DeepSeekCostEstimate Estimate(
        std::wstring_view model,
        std::uint64_t timestampFileTimeUtc,
        std::uint64_t cacheHitTokens,
        std::uint64_t cacheMissTokens,
        std::uint64_t completionTokens);
};
