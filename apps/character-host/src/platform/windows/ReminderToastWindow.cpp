#include "platform/windows/ReminderToastWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "reminder/ReminderSchedule.h"

#include <Windowsx.h>
#include <stdexcept>

namespace V = FloatingToolVisuals;

void ReminderToastWindow::Show(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost, const ReminderItem& reminder)
{
    V::PrepareReminderToastArt();
    if (!window_)
    {
        WNDCLASSW type{};
        type.lpfnWndProc = Procedure;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = L"AIFriends.ReminderToast.F4";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Reminder toast registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, type.lpszClassName, L"提醒",
                WS_POPUP, 0, 0, V::ReminderToastWidth, V::ReminderToastHeight,
                owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Reminder toast creation failed");
        FloatingToolStyle::Decorate(window_);
    }
    dpi_ = dpi;
    text_ = reminder.text;
    due_ = FormatReminderDue(reminder.dueAtFileTime, GetCurrentReminderUtcFileTime());
    SetWindowTextW(window_, (L"提醒：" + reminder.text + L" · " + due_).c_str());
    FloatingToolStyle::Place(window_, anchor, work, dpi_, V::ReminderToastWidth, V::ReminderToastHeight, topmost);
    Shape();
    InvalidateRect(window_, nullptr, FALSE);
    ShowWindow(window_, SW_SHOWNOACTIVATE);
    UpdateWindow(window_);
    SetTimer(window_, 1, 15000, nullptr);
}
void ReminderToastWindow::Hide() noexcept
{
    if (window_) { KillTimer(window_, 1); ShowWindow(window_, SW_HIDE); }
}
void ReminderToastWindow::Destroy() noexcept
{
    if (window_) DestroyWindow(window_);
    window_ = nullptr; text_.clear(); due_.clear();
}
bool ReminderToastWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void ReminderToastWindow::SetTopmost(bool topmost) noexcept
{
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
}
void ReminderToastWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void ReminderToastWindow::Shape() noexcept
{
    V::ShapeWindow(window_, dpi_, false, 16);
}
void ReminderToastWindow::Paint(HDC dc) noexcept
{
    RECT r{}; GetClientRect(window_, &r);
    V::PaintReminderToast(dc, r, dpi_, text_, due_);
}
LRESULT CALLBACK ReminderToastWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<ReminderToastWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<ReminderToastWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    const auto result = self->Handle(message, wParam, lParam);
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window_ = nullptr;
    }
    return result;
}
LRESULT ReminderToastWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_CLOSE:
    case WM_TIMER: Hide(); return 0;
    case WM_SIZE: Shape(); return 0;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE: ClampToWorkArea(); return 0;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        {
            const auto& r = *reinterpret_cast<RECT*>(lParam);
            SetWindowPos(window_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ClampToWorkArea(); Shape(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: Paint(reinterpret_cast<HDC>(wParam)); return 0;
    case WM_PAINT:
        {
            PAINTSTRUCT paint{}; const HDC dc = BeginPaint(window_, &paint);
            Paint(dc); EndPaint(window_, &paint);
        }
        return 0;
    case WM_LBUTTONUP:
        {
            RECT r{}; GetClientRect(window_, &r);
            const int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
            if (x >= r.right - RuntimeUiTheme::Scale(50, dpi_) && y < RuntimeUiTheme::Scale(60, dpi_)) Hide();
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
