#include "platform/windows/DesktopLifeWindow.h"
#include "character/DesktopLifeCatalog.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace
{
constexpr wchar_t WindowClass[] = L"AIFriends.DesktopLifeWindow";
constexpr DWORD WindowStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
constexpr DWORD ExtendedStyle = WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT;
constexpr int FirstButton = 100;
constexpr COLORREF Paper = RGB(250, 248, 242);
constexpr std::size_t PauseIndex = DesktopLifeActions.size();
constexpr std::size_t ChatIndex = PauseIndex + 1;
constexpr auto Actions = []
{
    std::array<std::string_view, DesktopLifeActions.size() + 2> actions{};
    for (std::size_t index = 0; index < DesktopLifeActions.size(); ++index)
        actions[index] = DesktopLifeActions[index].id;
    actions[PauseIndex] = "desktop.pause";
    actions[ChatIndex] = "desktop.chat";
    return actions;
}();
constexpr auto Labels = []
{
    std::array<const wchar_t*, DesktopLifeActions.size() + 2> labels{};
    for (std::size_t index = 0; index < DesktopLifeActions.size(); ++index)
        labels[index] = DesktopLifeActions[index].label.data();
    labels[PauseIndex] = L"暂停";
    labels[ChatIndex] = L"聊聊天";
    return labels;
}();
}

DesktopLifeWindow::~DesktopLifeWindow() { Destroy(); }

void DesktopLifeWindow::SetActionHandler(ActionHandler handler)
{
    onAction_ = std::move(handler);
}

void DesktopLifeWindow::Create()
{
    WNDCLASSW type{};
    type.lpfnWndProc = Procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = WindowClass;
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("Desktop life window registration failed");
    if (!CreateWindowExW(ExtendedStyle, WindowClass, L"桌面生活", WindowStyle,
            CW_USEDEFAULT, CW_USEDEFAULT, 400, 480, nullptr, nullptr, type.hInstance, this))
        throw std::runtime_error("Desktop life window creation failed");
    try
    {
        dpi_ = GetDpiForWindow(window_);
        paperBrush_ = CreateSolidBrush(Paper);
        if (!paperBrush_) throw std::runtime_error("Desktop life window brush creation failed");
        const auto control = [this](const wchar_t* kind, const wchar_t* text, DWORD style, int id)
        {
            HWND result = CreateWindowExW(0, kind, text, WS_CHILD | WS_VISIBLE | style,
                0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                GetModuleHandleW(nullptr), nullptr);
            if (!result) throw std::runtime_error("Desktop life control creation failed");
            return result;
        };
        introduction_ = control(L"STATIC", L"窗边书桌 · 一起度过这段时光", SS_LEFT, 90);
        buttons_.resize(Actions.size());
        for (std::size_t index = 0; index < buttons_.size(); ++index)
            buttons_[index] = control(L"BUTTON", Labels[index], WS_TABSTOP | BS_PUSHBUTTON,
                FirstButton + static_cast<int>(index));
        status_ = control(L"STATIC", L"", SS_LEFT, 91);
        UpdateFont();
        Refresh();
        ResizeToContents();
        Layout();
    }
    catch (...) { Destroy(); throw; }
}

void DesktopLifeWindow::Show()
{
    if (!window_) Create();
    Refresh();
    ShowWindow(window_, IsIconic(window_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(window_);
    for (const auto button : buttons_)
        if (IsWindowVisible(button) && IsWindowEnabled(button)) { SetFocus(button); break; }
}

void DesktopLifeWindow::Hide() noexcept
{
    if (window_) ShowWindow(window_, SW_HIDE);
}

void DesktopLifeWindow::Destroy() noexcept
{
    if (window_) DestroyWindow(window_);
    if (font_) DeleteObject(font_);
    if (paperBrush_) DeleteObject(paperBrush_);
    window_ = introduction_ = status_ = nullptr;
    font_ = nullptr;
    paperBrush_ = nullptr;
    buttons_.clear();
}

bool DesktopLifeWindow::IsVisible() const noexcept
{
    return window_ && IsWindowVisible(window_);
}

bool DesktopLifeWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    {
        Hide();
        return true;
    }
    MSG dialogMessage = message;
    return IsDialogMessageW(window_, &dialogMessage) != FALSE;
}

void DesktopLifeWindow::SetState(std::wstring status, bool paused,
    std::vector<std::string> availableActionIds, std::wstring_view sceneId)
{
    const bool sceneChanged = sceneId_ != sceneId;
    if (statusText_ == status && paused_ == paused && availableActions_ == availableActionIds
        && !sceneChanged) return;
    statusText_ = std::move(status);
    paused_ = paused;
    availableActions_ = std::move(availableActionIds);
    sceneId_ = sceneId;
    Refresh();
    if (sceneChanged)
    {
        ResizeToContents();
        Layout();
    }
}

std::size_t DesktopLifeWindow::SceneActionCount() const noexcept
{
    return static_cast<std::size_t>(std::count_if(DesktopLifeActions.begin(), DesktopLifeActions.end(),
        [this](const auto& action) { return action.sceneId == sceneId_; }));
}

bool DesktopLifeWindow::IsActionVisible(std::size_t index) const noexcept
{
    return index >= DesktopLifeActions.size() || DesktopLifeActions[index].sceneId == sceneId_;
}

void DesktopLifeWindow::Refresh() noexcept
{
    if (!status_) return;
    const HWND previousFocus = GetFocus();
    const bool restoreFocus = previousFocus && IsChild(window_, previousFocus);
    SetWindowTextW(introduction_, sceneId_ == L"cartoon_xiaomian_sofa_v1"
        ? L"卡通小棉·沙发生活 · 选择亮起的动作互动"
        : sceneId_ == L"realistic_xiaomian_sofa_v3"
        ? L"小棉面对面 · 选择亮起的动作互动"
        : sceneId_ == L"realistic_sofa_close_v2"
        ? L"近景沙发 · 手动播放面对面固定问候"
        : sceneId_ == L"realistic_sofa_v1" ? L"沙发时光 · 面对镜头陪伴你"
        : L"窗边书桌 · 一起度过这段时光");
    SetWindowTextW(status_, statusText_.c_str());
    for (std::size_t index = 0; index < buttons_.size(); ++index)
    {
        const bool visible = IsActionVisible(index);
        const bool enabled = visible && (index >= DesktopLifeActions.size()
            || std::find(availableActions_.begin(), availableActions_.end(), Actions[index]) != availableActions_.end());
        EnableWindow(buttons_[index], enabled);
        ShowWindow(buttons_[index], visible ? SW_SHOWNA : SW_HIDE);
    }
    SetWindowTextW(buttons_[PauseIndex], paused_ ? L"继续" : L"暂停");
    if (restoreFocus && (!IsWindowVisible(previousFocus) || !IsWindowEnabled(previousFocus)))
        for (const auto button : buttons_)
            if (IsWindowVisible(button) && IsWindowEnabled(button)) { SetFocus(button); break; }
}

void DesktopLifeWindow::UpdateFont()
{
    const auto replacement = CreateFontW(-MulDiv(11, dpi_, 72), 0, 0, 0, FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    if (!replacement) throw std::runtime_error("Desktop life font creation failed");
    SendMessageW(introduction_, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
    SendMessageW(status_, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
    for (const auto button : buttons_)
        SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
    if (font_) DeleteObject(font_);
    font_ = replacement;
}

void DesktopLifeWindow::Layout() noexcept
{
    if (!status_) return;
    const auto scale = [this](int value) { return MulDiv(value, dpi_, 96); };
    RECT client{};
    GetClientRect(window_, &client);
    const int margin = scale(18), gap = scale(10), width = client.right - 2 * margin;
    const int columnWidth = (width - gap) / 2;
    MoveWindow(introduction_, margin, scale(18), width, scale(32), TRUE);
    const int actionRows = static_cast<int>((SceneActionCount() + 1) / 2);
    std::size_t visibleIndex = 0;
    for (std::size_t index = 0; index < buttons_.size(); ++index)
    {
        if (!IsActionVisible(index)) continue;
        const int row = index < DesktopLifeActions.size() ? static_cast<int>(visibleIndex / 2) : actionRows;
        const int column = index < DesktopLifeActions.size() ? static_cast<int>(visibleIndex % 2)
            : static_cast<int>(index - PauseIndex);
        MoveWindow(buttons_[index], margin + column * (columnWidth + gap), scale(60 + row * 46),
            columnWidth, scale(36), TRUE);
        ++visibleIndex;
    }
    const int statusTop = scale(72 + (actionRows + 1) * 46);
    MoveWindow(status_, margin, statusTop, width,
        std::max(scale(40), static_cast<int>(client.bottom) - statusTop - margin), TRUE);
}

void DesktopLifeWindow::ResizeToContents() noexcept
{
    if (!window_) return;
    const int rows = static_cast<int>((SceneActionCount() + 1) / 2) + 1;
    RECT rectangle{0, 0, MulDiv(360, dpi_, 96), MulDiv(140 + rows * 46, dpi_, 96)};
    if (!AdjustWindowRectExForDpi(&rectangle, WindowStyle, FALSE, ExtendedStyle, dpi_)) return;
    SetWindowPos(window_, nullptr, 0, 0, rectangle.right - rectangle.left,
        rectangle.bottom - rectangle.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

LRESULT CALLBACK DesktopLifeWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<DesktopLifeWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<DesktopLifeWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    LRESULT result = 0;
    try { result = self->Handle(message, wParam, lParam); }
    catch (...)
    {
        OutputDebugStringW(L"Desktop life interaction failed.\n");
        if (self->status_) SetWindowTextW(self->status_, L"操作未完成，请稍后再试。");
    }
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window_ = nullptr;
    }
    return result;
}

LRESULT DesktopLifeWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: Hide(); return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_DPICHANGED:
    {
        dpi_ = HIWORD(wParam);
        UpdateFont();
        const RECT& rectangle = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window_, nullptr, rectangle.left, rectangle.top, rectangle.right - rectangle.left,
            rectangle.bottom - rectangle.top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        return 0;
    }
    case WM_ERASEBKGND:
    {
        if (!paperBrush_) return 0;
        RECT client{}; GetClientRect(window_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, paperBrush_);
        return 1;
    }
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wParam), RGB(66, 56, 49));
        SetBkColor(reinterpret_cast<HDC>(wParam), Paper);
        return reinterpret_cast<LRESULT>(paperBrush_);
    case WM_COMMAND:
    {
        const int index = LOWORD(wParam) - FirstButton;
        if (HIWORD(wParam) == BN_CLICKED && index >= 0 && index < static_cast<int>(Actions.size())
            && static_cast<std::size_t>(index) < buttons_.size() && IsActionVisible(index)
            && lParam == reinterpret_cast<LPARAM>(buttons_[index])
            && IsWindowEnabled(buttons_[index]) && onAction_)
            onAction_(static_cast<std::size_t>(index) == PauseIndex && paused_ ? "desktop.resume" : Actions[index]);
        return 0;
    }
    default: return DefWindowProcW(window_, message, wParam, lParam);
    }
}
