#pragma once

#include "chat/DeepSeekBalanceClient.h"
#include "tuning/RuntimeTuningConfig.h"
#include "usage/OnlineApiUsage.h"

#include <Windows.h>

#include <memory>

class OnlineApiUsageWindow final
{
public:
    OnlineApiUsageWindow() = default;
    ~OnlineApiUsageWindow();

    OnlineApiUsageWindow(const OnlineApiUsageWindow&) = delete;
    OnlineApiUsageWindow& operator=(const OnlineApiUsageWindow&) = delete;

    void Create(HINSTANCE instance, const DialogueRuntimeConfig& dialogue);
    void Destroy() noexcept;
    void Show() noexcept;
    void Hide() noexcept;
    void SetDialogue(const DialogueRuntimeConfig& dialogue) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;

private:
    struct BalanceAsyncState;

    static constexpr UINT BalanceCompletedMessage = WM_APP + 0x171;

    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void LayoutControls(int width, int height) noexcept;
    void PositionInitialWindow();
    void UpdateCurrentService() noexcept;
    void RefreshSnapshot() noexcept;
    void PopulateRecentCalls(
        const std::vector<OnlineApiUsageRecord>& records);
    void RefreshBalance();
    void ApplyBalanceResult(const DeepSeekBalanceResult& result);

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND currentGroup_ = nullptr;
    HWND providerValue_ = nullptr;
    HWND modelValue_ = nullptr;
    HWND onlineStatusValue_ = nullptr;
    HWND balanceGroup_ = nullptr;
    HWND balanceStatusValue_ = nullptr;
    HWND balanceValues_ = nullptr;
    HWND refreshBalanceButton_ = nullptr;
    HWND todayGroup_ = nullptr;
    HWND todayValues_ = nullptr;
    HWND monthGroup_ = nullptr;
    HWND monthValues_ = nullptr;
    HWND sourcesGroup_ = nullptr;
    HWND sourcesValues_ = nullptr;
    HWND recentLabel_ = nullptr;
    HWND recentList_ = nullptr;
    HFONT controlFont_ = nullptr;
    DialogueRuntimeConfig dialogue_;
    std::shared_ptr<BalanceAsyncState> balanceState_;
    bool windowClassRegistered_ = false;
};
