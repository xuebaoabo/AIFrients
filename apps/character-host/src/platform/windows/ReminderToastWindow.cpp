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
        const auto button = [this](const wchar_t* text, int id)
        {
            const auto child = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
            if (!child) throw std::runtime_error("Reminder toast action unavailable");
            V::StyleButton(child); SetPropW(child, L"AIFriends.PaperAction", reinterpret_cast<HANDLE>(1)); return child;
        };
        try
        {
            snooze_ = button(L"10 分钟后提醒", 600); dismiss_ = button(L"知道了", 601);
            tooltip_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, window_, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (tooltip_)
            {
                for (const auto child : {snooze_, dismiss_})
                {
                    TOOLINFOW tool{sizeof(tool)}; tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS; tool.hwnd = window_; tool.uId = reinterpret_cast<UINT_PTR>(child);
                    tool.lpszText = const_cast<wchar_t*>(child == snooze_ ? L"10 分钟后再次提醒" : L"知道了，收起提示");
                    SendMessageW(tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
                }
            }
        }
        catch (...) { Destroy(); throw; }
    }
    dpi_ = dpi;
    text_ = reminder.text;
    const auto now = GetCurrentReminderUtcFileTime();
    due_ = FormatReminderDue(reminder.dueAtFileTime, now);
    if (now > reminder.dueAtFileTime && now - reminder.dueAtFileTime > 5 * 600000000ULL)
    {
        due_ = L"补提醒 · 原定 " + due_;
    }
    SetWindowTextW(window_, (L"提醒：" + reminder.text + L" · " + due_).c_str());
    FloatingToolStyle::Place(window_, anchor, work, dpi_, V::ReminderToastWidth, V::ReminderToastHeight, topmost);
    Shape();
    Layout();
    EnableWindow(snooze_, static_cast<bool>(onSnooze));
    InvalidateRect(window_, nullptr, FALSE);
    ShowWindow(window_, SW_SHOWNOACTIVATE);
    UpdateWindow(window_);
    SetTimer(window_, 1, 60000, nullptr);
}
void ReminderToastWindow::Hide() noexcept
{
    if (window_) { KillTimer(window_, 1); ShowWindow(window_, SW_HIDE); }
}
void ReminderToastWindow::Destroy() noexcept
{
    if (window_) DestroyWindow(window_);
    window_ = nullptr; text_.clear(); due_.clear();
    snooze_ = dismiss_ = tooltip_ = nullptr; onSnooze = {};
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
    V::ShapeWindow(window_, dpi_, false, 8);
}
void ReminderToastWindow::Layout() noexcept
{
    if (!snooze_ || !dismiss_) return;
    RECT client{}; GetClientRect(window_, &client);
    const int size = RuntimeUiTheme::Scale(36, dpi_), gap = RuntimeUiTheme::Scale(12, dpi_);
    const int right = client.right - RuntimeUiTheme::Scale(20, dpi_), top = client.bottom - RuntimeUiTheme::Scale(52, dpi_);
    MoveWindow(snooze_, right - size * 2 - gap, top, size, size, TRUE);
    MoveWindow(dismiss_, right - size, top, size, size, TRUE);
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
    case WM_CLOSE: Hide(); return 0;
    case WM_TIMER:
        {
            POINT cursor{}; RECT bounds{}; GetCursorPos(&cursor); GetWindowRect(window_, &bounds);
            if (PtInRect(&bounds, cursor)) SetTimer(window_, 1, 5000, nullptr);
            else Hide();
        }
        return 0;
    case WM_SIZE: Shape(); Layout(); return 0;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE: ClampToWorkArea(); return 0;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        {
            const auto& r = *reinterpret_cast<RECT*>(lParam);
            SetWindowPos(window_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ClampToWorkArea(); Shape(); Layout(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: Paint(reinterpret_cast<HDC>(wParam)); return 0;
    case WM_PAINT:
        {
            PAINTSTRUCT paint{}; const HDC dc = BeginPaint(window_, &paint);
            Paint(dc); EndPaint(window_, &paint);
        }
        return 0;
    case WM_DRAWITEM:
        {
            RECT client{}; GetClientRect(window_, &client);
            V::ProductivityCardLayout letter; letter.width = client.right * 96.0f / dpi_; letter.height = client.bottom * 96.0f / dpi_;
            letter.kind = ProductivityKind::Reminder; letter.desktop = true;
            V::PaintProductivityButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), dpi_, letter,
                wParam == 600 ? V::ProductivityButtonRole::Primary : V::ProductivityButtonRole::Secondary);
        }
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(wParam) != BN_CLICKED) return 0;
        if (LOWORD(wParam) == 601) { Hide(); return 0; }
        if (LOWORD(wParam) == 600 && onSnooze)
        {
            try { if (onSnooze(text_)) { Hide(); return 0; } }
            catch (...) {}
            due_ = L"稍后提醒未能保存，请重试";
            SetTimer(window_, 1, 60000, nullptr); InvalidateRect(window_, nullptr, FALSE);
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
