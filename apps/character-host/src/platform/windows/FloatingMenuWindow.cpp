#include "platform/windows/FloatingMenuWindow.h"
#include "platform/windows/FloatingToolStyle.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace
{
constexpr const wchar_t* ArcLabels[]{L"对话", L"日常", L"声音", L"外观", L"隐私", L"更多"};
constexpr const wchar_t* ToolLabels[]{L"备忘录", L"待办事项", L"专注模式", L"提醒", L"聊天", L"外语练习", L"打开设置中心"};
constexpr FloatingMenuAction ArcActions[]{FloatingMenuAction::ChatSettings,
    FloatingMenuAction::GeneralSettings, FloatingMenuAction::VoiceSettings,
    FloatingMenuAction::CharacterSettings, FloatingMenuAction::PrivacySettings,
    FloatingMenuAction::Tools};
constexpr FloatingMenuAction ToolActions[]{FloatingMenuAction::Memo, FloatingMenuAction::Todo,
    FloatingMenuAction::Focus, FloatingMenuAction::Reminder, FloatingMenuAction::Chat,
    FloatingMenuAction::Practice, FloatingMenuAction::More};

void PlaceArc(HWND window, const RECT& anchor, const RECT& work, UINT dpi, bool topmost) noexcept
{
    const int width = std::min(RuntimeUiTheme::Scale(FloatingToolVisuals::ArcMenuWidth, dpi),
        static_cast<int>(work.right - work.left));
    const int height = std::min(RuntimeUiTheme::Scale(FloatingToolVisuals::ArcMenuHeight, dpi),
        static_cast<int>(work.bottom - work.top));
    const int gap = RuntimeUiTheme::Scale(12, dpi);
    int x = static_cast<int>(anchor.right) + gap;
    if (x + width > work.right) x = static_cast<int>(anchor.left) - width - gap;
    x = std::clamp(x, static_cast<int>(work.left), static_cast<int>(work.right) - width);
    const int y = std::clamp(static_cast<int>(anchor.top) - RuntimeUiTheme::Scale(24, dpi),
        static_cast<int>(work.top), static_cast<int>(work.bottom) - height);
    SetWindowPos(window, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        x, y, width, height, SWP_NOACTIVATE);
}
}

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
                WS_POPUP | WS_CLIPCHILDREN, 0, 0, FloatingToolVisuals::ArcMenuWidth,
                FloatingToolVisuals::ArcMenuHeight, owner, nullptr,
                type.hInstance, this))
            throw std::runtime_error("Floating menu creation failed");
        for (int index = 0; index < 7; ++index)
        {
            buttons_[index] = CreateWindowExW(0, L"BUTTON", index < 6 ? ArcLabels[index] : L"",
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
    mode_ = Mode::ArcSettings;
    anchor_ = anchor;
    work_ = work;
    topmost_ = topmost;
    for (int index = 0; index < 6; ++index) SetWindowTextW(buttons_[index], ArcLabels[index]);
    ShowWindow(buttons_[6], SW_HIDE);
    dpi_ = dpi;
    PlaceArc(window_, anchor, work, dpi, topmost);
    Layout();
    ShowWindow(window_, SW_SHOW);
    shadow_.UpdateArc(window_, dpi_);
    SetForegroundWindow(window_);
    activeIndex_ = 1;
    SetFocus(buttons_[activeIndex_]);
}

void FloatingMenuWindow::ShowTools() noexcept
{
    if (!window_) return;
    mode_ = Mode::Tools;
    ShowWindow(buttons_[6], SW_SHOW);
    for (int index = 0; index < 7; ++index) SetWindowTextW(buttons_[index], ToolLabels[index]);
    FloatingToolStyle::Place(window_, anchor_, work_, dpi_,
        FloatingToolVisuals::MenuWidth, FloatingToolVisuals::MenuHeight, topmost_);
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
    if (window_)
    {
        SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
            0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (mode_ == Mode::ArcSettings) shadow_.UpdateArc(window_, dpi_);
    }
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
            || message.wParam == VK_LEFT || message.wParam == VK_RIGHT
            || message.wParam == VK_HOME || message.wParam == VK_END))
    {
        const auto focused = std::find(buttons_.begin(), buttons_.end(), GetFocus());
        const int current = focused == buttons_.end() ? 0 : static_cast<int>(focused - buttons_.begin());
        if (mode_ == Mode::ArcSettings)
        {
            if (message.wParam == VK_HOME) activeIndex_ = 1;
            else if (message.wParam == VK_END) activeIndex_ = 5;
            else activeIndex_ = (current + (message.wParam == VK_UP || message.wParam == VK_LEFT ? 5 : 1)) % 6;
        }
        else
        {
            if (message.wParam == VK_HOME) activeIndex_ = 0;
            else if (message.wParam == VK_END) activeIndex_ = 6;
            else activeIndex_ = (current + (message.wParam == VK_UP || message.wParam == VK_LEFT ? 6 : 1)) % 7;
        }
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
    font_ = FloatingToolStyle::Font(dpi_, mode_ == Mode::ArcSettings ? 12 : 14);
    RECT client{};
    GetClientRect(window_, &client);
    if (mode_ == Mode::ArcSettings)
    {
        const float unit = std::min(client.right / static_cast<float>(FloatingToolVisuals::ArcMenuWidth),
            client.bottom / static_cast<float>(FloatingToolVisuals::ArcMenuHeight));
        const float left = (client.right - FloatingToolVisuals::ArcMenuWidth * unit) / 2.0f;
        const float top = (client.bottom - FloatingToolVisuals::ArcMenuHeight * unit) / 2.0f;
        constexpr POINT centers[]{{48, 42}, {120, 98}, {182, 176},
            {183, 276}, {124, 364}, {48, 440}};
        HRGN region = CreateRectRgn(0, 0, 0, 0);
        for (int index = 0; index < 6; ++index)
        {
            const int diameter = std::max(1, static_cast<int>(std::lround((index == 1 ? 82 : 70) * unit)));
            const int x = static_cast<int>(std::lround(left + centers[index].x * unit - diameter / 2.0f));
            const int y = static_cast<int>(std::lround(top + centers[index].y * unit - diameter / 2.0f));
            MoveWindow(buttons_[index], x, y, diameter, diameter, TRUE);
            SendMessageW(buttons_[index], WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
            HRGN circle = CreateEllipticRgn(0, 0, diameter, diameter);
            if (circle && !SetWindowRgn(buttons_[index], circle, TRUE)) DeleteObject(circle);
            if (region)
            {
                const int halo = std::max(2, static_cast<int>(std::lround(4 * unit)));
                HRGN outline = CreateEllipticRgn(x - halo, y - halo, x + diameter + halo, y + diameter + halo);
                if (outline) { CombineRgn(region, region, outline, RGN_OR); DeleteObject(outline); }
            }
        }
        if (region && !SetWindowRgn(window_, region, TRUE)) DeleteObject(region);
        if (previous) DeleteObject(previous);
        InvalidateRect(window_, nullptr, TRUE);
        layingOut_ = false;
        return;
    }
    const int pad = RuntimeUiTheme::Scale(12, dpi_);
    const int top = RuntimeUiTheme::Scale(48, dpi_);
    const int rowHeight = RuntimeUiTheme::Scale(42, dpi_);
    const int gap = RuntimeUiTheme::Scale(4, dpi_);
    for (int index = 0; index < 7; ++index)
    {
        MoveWindow(buttons_[index], pad, top + index * (rowHeight + gap),
            std::max(1, static_cast<int>(client.right) - pad * 2), rowHeight, TRUE);
        SetWindowRgn(buttons_[index], nullptr, TRUE);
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
        if (mode_ == Mode::Tools) shadow_.Update(window_, dpi_, false, 12);
        else shadow_.UpdateArc(window_, dpi_);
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
            FloatingToolVisuals::PaintMenu(reinterpret_cast<HDC>(wParam), client, dpi_, mode_ == Mode::ArcSettings);
        }
        return 0;
    case WM_PAINT:
        {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window_, &paint);
            RECT client{};
            GetClientRect(window_, &client);
            FloatingToolVisuals::PaintMenu(dc, client, dpi_, mode_ == Mode::ArcSettings);
            EndPaint(window_, &paint);
        }
        return 0;
    case WM_DRAWITEM:
        FloatingToolVisuals::PaintMenuButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), dpi_,
            LOWORD(wParam) - 100, mode_ == Mode::ArcSettings);
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED
            && LOWORD(wParam) >= 100
            && LOWORD(wParam) <= (mode_ == Mode::ArcSettings ? 105 : 106))
        {
            const int id = LOWORD(wParam);
            activeIndex_ = id - 100;
            const FloatingMenuAction action = mode_ == Mode::ArcSettings
                ? ArcActions[id - 100] : ToolActions[id - 100];
            Hide(); // Hide before dispatch, so deactivation cannot close the new card.
            if (onAction) onAction(action);
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
