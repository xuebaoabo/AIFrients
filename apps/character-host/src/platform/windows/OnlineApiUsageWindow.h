#pragma once

#include "chat/DeepSeekBalanceClient.h"
#include "tuning/RuntimeTuningConfig.h"
#include "usage/OnlineApiUsage.h"

#include <Windows.h>
#include <CommCtrl.h>

#include <array>
#include <memory>
#include <string>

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
    void Paint(HDC deviceContext) noexcept;
    void RecreateFonts(unsigned int dpi) noexcept;
    void ConstrainSizingRect(WPARAM edge, RECT& rectangle) const noexcept;
    void DrawOwnerDrawButton(const DRAWITEMSTRUCT& item) noexcept;
    void PositionInitialWindow();
    void UpdateCurrentService() noexcept;
    void RefreshSnapshot() noexcept;
    void PopulateRecentCalls(
        const std::vector<OnlineApiUsageRecord>& records);
    void RefreshBalance();
    void ApplyBalanceResult(const DeepSeekBalanceResult& result);

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND providerValue_ = nullptr;
    HWND modelValue_ = nullptr;
    HWND onlineStatusValue_ = nullptr;
    HWND balanceStatusValue_ = nullptr;
    HWND balanceValues_ = nullptr;
    HWND balanceUsdValue_ = nullptr;
    HWND refreshBalanceButton_ = nullptr;
    HWND recentList_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr;
    HFONT controlFont_ = nullptr;
    HFONT sectionTitleFont_ = nullptr;
    HFONT smallFont_ = nullptr;
    HFONT iconFont_ = nullptr;
    std::array<RECT, 6> cardRectangles_{};
    std::array<RECT, 4> sourceRectangles_{};
    RECT recentHeaderRectangle_{};
    RECT layoutRectangle_{};
    HIMAGELIST rowHeightImageList_ = nullptr;
    unsigned int layoutDpi_ = USER_DEFAULT_SCREEN_DPI;
    OnlineApiUsageSummary todaySummary_{};
    OnlineApiUsageSummary monthSummary_{};
    std::array<std::uint64_t, 4> sourceCallCounts_{};
    std::array<std::uint64_t, 4> sourcePercentages_{};
    DialogueRuntimeConfig dialogue_;
    std::shared_ptr<BalanceAsyncState> balanceState_;
    bool windowClassRegistered_ = false;
};
