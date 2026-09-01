#pragma once

#include "usage/OnlineApiUsage.h"

#include <Windows.h>

#include <filesystem>
#include <memory>
#include <mutex>

class OnlineApiUsageStore;

class OnlineApiUsageService final
{
public:
    static constexpr UINT RecordsChangedMessage = WM_APP + 0x170;

    [[nodiscard]] static OnlineApiUsageService& Instance() noexcept;

    void Configure(std::filesystem::path storePath);
    void SetNotificationWindow(HWND windowHandle) noexcept;
    void Submit(OnlineApiUsageRecord record) noexcept;
    [[nodiscard]] OnlineApiUsageSnapshot CreateSnapshot() const;

private:
    OnlineApiUsageService() = default;

    mutable std::mutex mutex_;
    std::shared_ptr<OnlineApiUsageStore> store_;
    HWND notificationWindow_ = nullptr;
};
