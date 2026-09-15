#pragma once

#include "platform/windows/FloatingToolVisuals.h"
#include "platform/windows/ReminderTimePicker.h"
#include "reminder/ReminderSchedule.h"
#include "reminder/ReminderService.h"

#include <CommCtrl.h>
#include <array>

class ReminderWindow final
{
public:
    explicit ReminderWindow(ReminderService& service) noexcept : service_(service) {}
    ~ReminderWindow();
    ReminderWindow(const ReminderWindow&) = delete;
    ReminderWindow& operator=(const ReminderWindow&) = delete;
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    void Hide() noexcept;
    void Destroy() noexcept;
    void Refresh() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool GetBounds(RECT& bounds) const noexcept { return window_ && GetWindowRect(window_, &bounds); }
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;

private:
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK ControlProcedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Layout() noexcept;
    void SelectReminder();
    void RefreshActions() noexcept;
    void SetStatus(std::wstring_view status, bool error = false) noexcept;
    void ChooseTime();
    void Execute(FloatingToolVisuals::ReminderButton action);
    void Paint(HDC dc) noexcept;
    void DrawRow(const DRAWITEMSTRUCT& item) noexcept;

    ReminderService& service_;
    HWND window_ = nullptr, list_ = nullptr, input_ = nullptr, time_ = nullptr;
    std::array<HWND, 10> buttons_{};
    HFONT font_ = nullptr;
    HBRUSH inputBrush_ = nullptr;
    UINT dpi_ = 96;
    int listWheelRemainder_ = 0;
    FloatingToolVisuals::ReminderLayout layout_;
    FloatingToolVisuals::Shadow shadow_;
    FloatingToolVisuals::ScrollRail rail_;
    ReminderTimePicker timePicker_;
    std::vector<ReminderItem> items_;
    std::uint64_t selectedId_ = 0;
    ReminderTimeChoice choice_ = ReminderTimeChoice::None;
    std::wstring status_;
    bool error_ = false, updating_ = false, layingOut_ = false, composing_ = false;
};
