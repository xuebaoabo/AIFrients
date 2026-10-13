#pragma once

#include "reminder/ReminderItem.h"
#include <Windows.h>
#include <functional>

class ReminderToastWindow final
{
public:
    ~ReminderToastWindow() { Destroy(); }
    ReminderToastWindow() = default;
    ReminderToastWindow(const ReminderToastWindow&) = delete;
    ReminderToastWindow& operator=(const ReminderToastWindow&) = delete;
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost, const ReminderItem& reminder);
    void Hide() noexcept;
    void Destroy() noexcept;
    void SetTopmost(bool topmost) noexcept;
    void ClampToWorkArea() noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    std::function<bool(std::wstring_view)> onSnooze;
private:
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void Shape() noexcept;
    void Paint(HDC dc) noexcept;
    void Layout() noexcept;
    HWND window_ = nullptr;
    HWND snooze_ = nullptr, dismiss_ = nullptr, tooltip_ = nullptr;
    UINT dpi_ = 96;
    std::wstring text_, due_;
};
