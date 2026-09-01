#pragma once

#include <string>
#include <vector>

enum class DeepSeekBalanceQueryStatus
{
    Success,
    MissingCredential,
    HttpError,
    NetworkError,
    InvalidResponse
};

struct DeepSeekBalanceInfo final
{
    std::wstring currency;
    std::wstring totalBalance;
    std::wstring grantedBalance;
    std::wstring toppedUpBalance;
};

struct DeepSeekBalanceResult final
{
    DeepSeekBalanceQueryStatus status = DeepSeekBalanceQueryStatus::NetworkError;
    bool isAvailable = false;
    int httpStatus = 0;
    std::vector<DeepSeekBalanceInfo> balances;
};

class DeepSeekBalanceClient final
{
public:
    [[nodiscard]] static DeepSeekBalanceResult Query() noexcept;
};

