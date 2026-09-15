#pragma once

#include "platform/windows/FloatingToolVisuals.h"

// A local clock editor. Selection stays in the popup until confirmed; it never
// creates or reschedules reminders itself.
class ReminderTimePicker final
{
public:
    ReminderTimePicker() = default;
    ~ReminderTimePicker();
    ReminderTimePicker(const ReminderTimePicker&) = delete;
    ReminderTimePicker& operator=(const ReminderTimePicker&) = delete;
    void Show(HWND owner, HWND input, const RECT& anchor, UINT dpi);
    void Hide(bool restoreFocus = false) noexcept;
    void Destroy() noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;

private:
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK ColumnProcedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Layout() noexcept;
    void Apply() noexcept;
    void Paint(HDC dc) noexcept;

    HWND window_ = nullptr, input_ = nullptr, hours_ = nullptr, minutes_ = nullptr, confirm_ = nullptr;
    UINT dpi_ = 96;
    HFONT font_ = nullptr;
    HBRUSH brush_ = nullptr;
    int wheelRemainders_[2]{};
    FloatingToolVisuals::Shadow shadow_;
};
