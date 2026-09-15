#include "platform/windows/ReminderTimePicker.h"
#include "platform/windows/FloatingToolStyle.h"

#include <algorithm>
#include <stdexcept>

namespace V = FloatingToolVisuals;
namespace
{
constexpr int HoursId = 500, MinutesId = 501, ConfirmId = 502;
}

ReminderTimePicker::~ReminderTimePicker() { Destroy(); }

void ReminderTimePicker::Show(HWND owner, HWND input, const RECT& anchor, UINT dpi)
{
    dpi_ = dpi;
    input_ = input;
    wheelRemainders_[0] = wheelRemainders_[1] = 0;
    if (!window_)
    {
        WNDCLASSW type{};
        type.lpfnWndProc = Procedure;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = L"AIFriends.ReminderTimePicker.F4";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Reminder clock registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, type.lpszClassName, L"选择时间",
                WS_POPUP | WS_CLIPCHILDREN, anchor.left, anchor.bottom, 0, 0,
                owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Reminder clock creation failed");
        try { CreateControls(); }
        catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
    }
    SYSTEMTIME now{}; GetLocalTime(&now);
    int hour = now.wHour, minute = now.wMinute;
    wchar_t value[16]{};
    if (GetWindowTextW(input_, value, 16) == 5 && value[2] == L':'
        && value[0] >= L'0' && value[0] <= L'2' && value[1] >= L'0' && value[1] <= L'9'
        && value[3] >= L'0' && value[3] <= L'5' && value[4] >= L'0' && value[4] <= L'9')
    {
        const int parsedHour = (value[0] - L'0') * 10 + value[1] - L'0';
        if (parsedHour < 24) { hour = parsedHour; minute = (value[3] - L'0') * 10 + value[4] - L'0'; }
    }

    RECT work{};
    MONITORINFO monitor{sizeof(monitor)};
    if (GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONULL), &monitor)) work = monitor.rcWork;
    else GetWindowRect(owner, &work);
    const int width = RuntimeUiTheme::Scale(V::ReminderTimePickerWidth, dpi_);
    const int height = RuntimeUiTheme::Scale(V::ReminderTimePickerHeight, dpi_);
    const int gap = RuntimeUiTheme::Scale(6, dpi_);
    const LONG x = std::clamp(anchor.left, work.left, std::max(work.left, work.right - width));
    LONG y = anchor.bottom + gap;
    if (y + height > work.bottom) y = anchor.top - height - gap;
    y = std::clamp(y, work.top, std::max(work.top, work.bottom - height));
    SetWindowPos(window_, GetWindowLongPtrW(owner, GWL_EXSTYLE) & WS_EX_TOPMOST ? HWND_TOPMOST : HWND_NOTOPMOST,
        x, y, width, height, SWP_NOACTIVATE);
    Layout();
    SendMessageW(hours_, LB_SETCURSEL, hour, 0);
    SendMessageW(minutes_, LB_SETCURSEL, minute, 0);
    SendMessageW(hours_, LB_SETTOPINDEX, std::clamp(hour - 2, 0, 19), 0);
    SendMessageW(minutes_, LB_SETTOPINDEX, std::clamp(minute - 2, 0, 55), 0);
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false, 14);
    SetForegroundWindow(window_);
    SetFocus(hours_);
}

void ReminderTimePicker::CreateControls()
{
    brush_ = CreateSolidBrush(RGB(250, 251, 246));
    if (!brush_) throw std::runtime_error("Reminder clock surface unavailable");
    auto create = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id)
    {
        const auto child = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!child) throw std::runtime_error("Reminder clock control unavailable");
        return child;
    };
    constexpr DWORD listStyle = LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT;
    hours_ = create(L"LISTBOX", L"小时", listStyle, HoursId);
    minutes_ = create(L"LISTBOX", L"分钟", listStyle, MinutesId);
    for (const HWND column : {hours_, minutes_})
        if (!SetWindowSubclass(column, ColumnProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
            throw std::runtime_error("Reminder clock scrolling unavailable");
    confirm_ = create(L"BUTTON", L"确定", BS_OWNERDRAW, ConfirmId);
    V::StyleButton(confirm_);
    for (int i = 0; i < 60; ++i)
    {
        wchar_t text[4]{}; swprintf_s(text, L"%02d", i);
        if (i < 24) SendMessageW(hours_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
        SendMessageW(minutes_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
    }
}

void ReminderTimePicker::Layout() noexcept
{
    if (!confirm_) return;
    const auto previous = font_;
    font_ = FloatingToolStyle::Font(dpi_, 15);
    for (const HWND child : {hours_, minutes_, confirm_}) SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (previous) DeleteObject(previous);
    auto place = [this](HWND child, D2D1_RECT_F bounds)
    {
        const auto r = V::Pixels(bounds, dpi_);
        MoveWindow(child, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
    };
    place(hours_, {16, 32, 88, 172});
    place(minutes_, {108, 32, 180, 172});
    place(confirm_, {14, 186, 182, 218});
    for (const auto list : {hours_, minutes_})
        SendMessageW(list, LB_SETITEMHEIGHT, 0, RuntimeUiTheme::Scale(V::ReminderTimePickerRowHeight, dpi_));
    V::ShapeWindow(window_, dpi_, false, 14);
    InvalidateRect(window_, nullptr, TRUE);
}

bool ReminderTimePicker::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }

void ReminderTimePicker::Hide(bool restoreFocus) noexcept
{
    if (!IsVisible()) return;
    const auto owner = GetWindow(window_, GW_OWNER);
    ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false, 14);
    if (restoreFocus && IsWindowVisible(owner)) { SetForegroundWindow(owner); SetFocus(input_); }
}

void ReminderTimePicker::Destroy() noexcept
{
    shadow_.Destroy();
    if (window_) DestroyWindow(window_);
    if (font_) DeleteObject(font_);
    if (brush_) DeleteObject(brush_);
    window_ = input_ = hours_ = minutes_ = confirm_ = nullptr;
    font_ = nullptr; brush_ = nullptr;
}

void ReminderTimePicker::Apply() noexcept
{
    const auto hour = SendMessageW(hours_, LB_GETCURSEL, 0, 0);
    const auto minute = SendMessageW(minutes_, LB_GETCURSEL, 0, 0);
    if (hour < 0 || minute < 0 || !IsWindow(input_)) return;
    wchar_t clock[8]{}; swprintf_s(clock, L"%02d:%02d", static_cast<int>(hour), static_cast<int>(minute));
    SetWindowTextW(input_, clock);
    Hide(true);
}

bool ReminderTimePicker::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN)
    {
        if (message.wParam == VK_ESCAPE) { Hide(true); return true; }
        if (message.wParam == VK_RETURN) { Apply(); return true; }
        if (message.wParam == VK_LEFT || message.wParam == VK_RIGHT)
        {
            SetFocus(message.wParam == VK_LEFT ? hours_ : minutes_);
            return true;
        }
    }
    return IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
}

void ReminderTimePicker::Paint(HDC dc) noexcept
{
    RECT r{}; GetClientRect(window_, &r);
    V::PaintReminderTimePicker(dc, r, dpi_);
}

LRESULT CALLBACK ReminderTimePicker::ColumnProcedure(HWND window, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto* self = reinterpret_cast<ReminderTimePicker*>(data);
    if (message == WM_MOUSEWHEEL)
    {
        FloatingToolStyle::ScrollListWheel(window, wParam, self->wheelRemainders_[window == self->minutes_ ? 1 : 0]);
        return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, ColumnProcedure, id);
    return DefSubclassProc(window, message, wParam, lParam);
}

LRESULT CALLBACK ReminderTimePicker::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<ReminderTimePicker*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<ReminderTimePicker*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    const auto result = self->Handle(message, wParam, lParam);
    if (message == WM_NCDESTROY) { SetWindowLongPtrW(window, GWLP_USERDATA, 0); self->window_ = nullptr; }
    return result;
}

LRESULT ReminderTimePicker::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: Hide(true); return 0;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) Hide();
        return 0;
    case WM_CANCELMODE:
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE: Hide(); return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_WINDOWPOSCHANGED: shadow_.Update(window_, dpi_, false, 14); break;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: Paint(reinterpret_cast<HDC>(wParam)); return 0;
    case WM_PAINT:
        {
            PAINTSTRUCT paint{}; const auto dc = BeginPaint(window_, &paint);
            Paint(dc); EndPaint(window_, &paint);
        }
        return 0;
    case WM_MEASUREITEM:
        reinterpret_cast<MEASUREITEMSTRUCT*>(lParam)->itemHeight = RuntimeUiTheme::Scale(V::ReminderTimePickerRowHeight, dpi_);
        return TRUE;
    case WM_DRAWITEM:
        {
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (wParam == ConfirmId) V::PaintReminderTimePickerConfirm(item, dpi_);
            else if ((wParam == HoursId || wParam == MinutesId) && item.itemID != static_cast<UINT>(-1))
                V::PaintReminderTimePickerItem(item, dpi_, static_cast<int>(item.itemID));
        }
        return TRUE;
    case WM_CTLCOLORLISTBOX:
        SetBkColor(reinterpret_cast<HDC>(wParam), RGB(250, 251, 246));
        return reinterpret_cast<LRESULT>(brush_);
    case WM_COMMAND:
        if (LOWORD(wParam) == ConfirmId && HIWORD(wParam) == BN_CLICKED) Apply();
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
