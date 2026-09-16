#include "platform/windows/FloatingMenuWindow.h"
#include "platform/windows/FloatingToolStyle.h"

#include <stdexcept>

FloatingMenuWindow::~FloatingMenuWindow() { Destroy(); }

void FloatingMenuWindow::Show(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost)
{
    if (!window_)
    {
        owner_ = owner;
        WNDCLASSW type{};
        type.lpfnWndProc = Procedure;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = L"AIFriends.FloatingMenu.F1";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Floating menu registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW, type.lpszClassName, L"小棉",
                WS_POPUP | WS_CLIPCHILDREN, 0, 0, FloatingToolVisuals::MenuWidth,
                FloatingToolVisuals::MenuHeight, owner, nullptr,
                type.hInstance, this))
            throw std::runtime_error("Floating menu creation failed");
        constexpr const wchar_t* labels[]{L"备忘录", L"待办",
            L"专注", L"提醒", L"聊天", L"外语练习", L"设置"};
        for (int index = 0; index < 7; ++index)
        {
            buttons_[index] = CreateWindowExW(0, L"BUTTON", labels[index],
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(100 + index)),
                type.hInstance, nullptr);
            if (!buttons_[index])
            {
                Destroy();
                throw std::runtime_error("Floating menu control creation failed");
            }
            try { FloatingToolVisuals::StyleButton(buttons_[index]); }
            catch (...) { Destroy(); throw; }
        }
        FloatingToolStyle::Decorate(window_);
    }
    dpi_ = dpi;
    FloatingToolStyle::Place(window_, anchor, work, dpi,
        FloatingToolVisuals::MenuWidth, FloatingToolVisuals::MenuHeight, topmost);
    Layout();
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false, 12);
    SetForegroundWindow(window_);
    activeIndex_ = 0;
    SetFocus(buttons_[activeIndex_]);
}

void FloatingMenuWindow::Hide() noexcept
{
    if (window_) ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false, 12);
}
void FloatingMenuWindow::Destroy() noexcept
{
    onAction = {};
    shadow_.Destroy();
    if (window_) DestroyWindow(window_);
    if (font_) DeleteObject(font_);
    font_ = nullptr;
    buttons_ = {};
}
bool FloatingMenuWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void FloatingMenuWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void FloatingMenuWindow::SetTopmost(bool topmost) noexcept
{
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

bool FloatingMenuWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible()) return false;
    const bool inside = message.hwnd == window_ || IsChild(window_, message.hwnd);
    if (!inside && (message.message == WM_LBUTTONDOWN || message.message == WM_NCLBUTTONDOWN
            || message.message == WM_MBUTTONDOWN || message.message == WM_RBUTTONDOWN))
    {
        // Owner right-click is handled once, on button-up, by CharacterWindow.
        if (message.hwnd != owner_ || message.message != WM_RBUTTONDOWN) Hide();
        return false;
    }
    if (!inside) return false;
    if (message.message == WM_KEYDOWN && (message.wParam == VK_UP || message.wParam == VK_DOWN
            || message.wParam == VK_HOME || message.wParam == VK_END))
    {
        const auto focused = std::find(buttons_.begin(), buttons_.end(), GetFocus());
        const int current = focused == buttons_.end() ? 0 : static_cast<int>(focused - buttons_.begin());
        activeIndex_ = message.wParam == VK_HOME ? 0 : message.wParam == VK_END ? 6
            : (current + (message.wParam == VK_DOWN ? 1 : 6)) % 7;
        SetFocus(buttons_[activeIndex_]);
        return true;
    }
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    {
        Hide();
        return true;
    }
    if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN)
    {
        if (std::find(buttons_.begin(), buttons_.end(), message.hwnd) != buttons_.end())
            SendMessageW(message.hwnd, BM_CLICK, 0, 0);
        return true;
    }
    return IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
}

void FloatingMenuWindow::Layout() noexcept
{
    if (!window_ || layingOut_) return;
    layingOut_ = true;
    HFONT previous = font_;
    font_ = FloatingToolStyle::Font(dpi_, 15);
    RECT client{};
    GetClientRect(window_, &client);
    const int pad = RuntimeUiTheme::Scale(8, dpi_);
    const int groupGap = RuntimeUiTheme::Scale(8, dpi_);
    const int step = std::max(1, (static_cast<int>(client.bottom) - 2 * pad - 2 * groupGap) / 7);
    for (int index = 0; index < 7; ++index)
    {
        MoveWindow(buttons_[index], pad, pad + index * step + (index >= 4 ? groupGap : 0) + (index >= 6 ? groupGap : 0),
            std::max(1, static_cast<int>(client.right) - pad * 2),
            std::max(1, step - RuntimeUiTheme::Scale(2, dpi_)), TRUE);
        SendMessageW(buttons_[index], WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    }
    if (previous) DeleteObject(previous);
    FloatingToolVisuals::ShapeWindow(window_, dpi_, false, 12);
    shadow_.Update(window_, dpi_, false, 12);
    InvalidateRect(window_, nullptr, TRUE);
    layingOut_ = false;
}

LRESULT CALLBACK FloatingMenuWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<FloatingMenuWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<FloatingMenuWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    const auto result = self->Handle(message, wParam, lParam);
    if (message == WM_NCDESTROY)
    {
        self->shadow_.Destroy();
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window_ = nullptr;
    }
    return result;
}

LRESULT FloatingMenuWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: Hide(); return 0;
    case WM_WINDOWPOSCHANGED:
        shadow_.Update(window_, dpi_, false, 12);
        break;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && reinterpret_cast<HWND>(lParam) != owner_) Hide();
        return 0;
    case WM_ACTIVATEAPP:
        if (!wParam) Hide();
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        {
            const auto& rect = *reinterpret_cast<RECT*>(lParam);
            SetWindowPos(window_, nullptr, rect.left, rect.top, rect.right - rect.left,
                rect.bottom - rect.top, SWP_NOACTIVATE | SWP_NOZORDER);
        }
        ClampToWorkArea(); Layout(); return 0;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE: ClampToWorkArea(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT:
        {
            RECT client{}; GetClientRect(window_, &client);
            FloatingToolVisuals::PaintMenu(reinterpret_cast<HDC>(wParam), client, dpi_);
        }
        return 0;
    case WM_PAINT:
        {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window_, &paint);
            RECT client{};
            GetClientRect(window_, &client);
            FloatingToolVisuals::PaintMenu(dc, client, dpi_);
            EndPaint(window_, &paint);
        }
        return 0;
    case WM_DRAWITEM:
        FloatingToolVisuals::PaintMenuButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), dpi_,
            LOWORD(wParam) - 100, LOWORD(wParam) - 100 == activeIndex_);
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED
            && LOWORD(wParam) >= 100 && LOWORD(wParam) <= 106)
        {
            const int id = LOWORD(wParam);
            activeIndex_ = id - 100;
            Hide(); // Hide before dispatch, so deactivation cannot close the new card.
            if (onAction) onAction(id == 100 ? FloatingMenuAction::Memo
                : id == 101 ? FloatingMenuAction::Todo
                : id == 102 ? FloatingMenuAction::Focus
                : id == 103 ? FloatingMenuAction::Reminder
                : id == 104 ? FloatingMenuAction::Chat
                : id == 105 ? FloatingMenuAction::Practice : FloatingMenuAction::More);
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
