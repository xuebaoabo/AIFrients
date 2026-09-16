#include "platform/windows/FocusWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "diagnostics/LocalProductEvents.h"

#include <CommCtrl.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <stdexcept>

namespace
{
constexpr int PrimaryId = 310, EndId = 311, CompactId = 312, CloseId = 313;
constexpr UINT_PTR RefreshTimerId = 314;

RECT WorkAreaAt(POINT point) noexcept
{
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &monitor))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &monitor.rcWork, 0);
    return monitor.rcWork;
}

SIZE FocusSize(const RECT& work, UINT dpi, bool compact) noexcept
{
    const int workWidth = std::max(1, static_cast<int>(work.right - work.left));
    const int workHeight = std::max(1, static_cast<int>(work.bottom - work.top));
    if (compact)
    {
        const int size = std::min({RuntimeUiTheme::Scale(FloatingToolVisuals::FocusOrbSize, dpi), workWidth, workHeight});
        return {size, size};
    }
    const int width = std::min(RuntimeUiTheme::Scale(FloatingToolVisuals::FocusWidth, dpi), workWidth);
    const int heightDip = static_cast<float>(width) * 96.0f / static_cast<float>(dpi) < FloatingToolVisuals::FocusWideMinimum
        ? FloatingToolVisuals::FocusNarrowHeight : FloatingToolVisuals::FocusHeight;
    return {width, std::min(RuntimeUiTheme::Scale(heightDip, dpi), workHeight)};
}
}

FocusWindow::~FocusWindow() { Destroy(); }

void FocusWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost)
{
    if (!window_)
    {
        WNDCLASSW type{};
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"AIFriends.Focus.F3";
        type.lpfnWndProc = Procedure;
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Focus window registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT,
            type.lpszClassName, L"专注 · 小棉", WS_POPUP | WS_CLIPCHILDREN,
            0, 0, FloatingToolVisuals::FocusWidth, FloatingToolVisuals::FocusHeight,
            owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Focus window creation failed");
        try { CreateControls(); }
        catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
    }
    if (!positioned_)
    {
        dpi_ = dpi ? dpi : 96;
        const auto size = FocusSize(work, dpi_, false);
        const int gap = RuntimeUiTheme::Scale(12, dpi_);
        LONG x = anchor.right + gap;
        if (x + size.cx > work.right) x = anchor.left - size.cx - gap;
        PlaceAt({x, anchor.top + RuntimeUiTheme::Scale(24, dpi_)}, work);
        positioned_ = true;
    }
    else
    {
        // A moved tool keeps its own monitor and position when reopened.
        if (const UINT currentDpi = GetDpiForWindow(window_)) dpi_ = currentDpi;
        ClampToWorkArea();
    }
    SetTopmost(topmost);
    SetCompact(false); // The menu always returns to the visible timer controls.
    Layout();
    Tick();
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false, layout_.radius);
    SetForegroundWindow(window_);
    SetFocus(buttons_[0]);
}

void FocusWindow::CreateControls()
{
    FloatingToolVisuals::PrepareFocusArt();
    constexpr const wchar_t* labels[]{L"开始25分钟专注", L"结束本次专注", L"收成圆球（继续计时）", L"隐藏（继续计时）"};
    for (int i = 0; i < 4; ++i)
    {
        buttons_[i] = CreateWindowExW(0, L"BUTTON", labels[i],
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0,
            window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(PrimaryId + i)),
            GetModuleHandleW(nullptr), nullptr);
        if (!buttons_[i]) throw std::runtime_error("Focus control creation failed");
        FloatingToolVisuals::StyleButton(buttons_[i]);
    }
    // Tooltips are supplemental; an unavailable tooltip never disables the timer.
    tooltip_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
        CW_USEDEFAULT, CW_USEDEFAULT, window_, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (tooltip_)
    {
        SetWindowPos(tooltip_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        const HWND targets[]{window_, buttons_[2], buttons_[3]};
        constexpr const wchar_t* hints[]{L"拖动头像、文字或空白处移动专注条。", L"收成圆球，计时继续。", L"隐藏，计时继续；从专注菜单重新打开。"};
        for (int i = 0; i < 3; ++i)
        {
            TOOLINFOW tool{sizeof(TOOLINFOW)};
            tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
            tool.hwnd = window_;
            tool.uId = reinterpret_cast<UINT_PTR>(targets[i]);
            tool.lpszText = const_cast<wchar_t*>(hints[i]);
            SendMessageW(tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
        }
    }
    if (!SetTimer(window_, RefreshTimerId, 250, nullptr))
        throw std::runtime_error("Focus refresh timer unavailable");
}

void FocusWindow::Hide() noexcept
{
    CancelPointer();
    if (tooltip_) SendMessageW(tooltip_, TTM_POP, 0, 0);
    if (window_) ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false, layout_.radius);
}

void FocusWindow::Destroy() noexcept
{
    onSessionChanged = {};
    CancelPointer();
    session_.End(); // A destroyed timer owner must never leave a quiet session active.
    if (window_) KillTimer(window_, RefreshTimerId);
    if (tooltip_) DestroyWindow(tooltip_);
    tooltip_ = nullptr;
    shadow_.Destroy();
    if (window_) DestroyWindow(window_);
    window_ = nullptr;
    buttons_ = {};
    displayedSeconds_ = -1;
    compact_ = positioned_ = restoreOrbCenter_ = false;
}

bool FocusWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }

void FocusWindow::SetTopmost(bool topmost) noexcept
{
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void FocusWindow::ClampToWorkArea() noexcept
{
    if (!window_) return;
    RECT bounds{}; GetWindowRect(window_, &bounds);
    PlaceAt({bounds.left, bounds.top}, FloatingToolStyle::WorkArea(window_));
}

void FocusWindow::PlaceAt(POINT topLeft, const RECT& work) noexcept
{
    if (!window_ || work.right <= work.left || work.bottom <= work.top) return;
    const auto size = FocusSize(work, dpi_, compact_);
    SetWindowPos(window_, nullptr, std::clamp(topLeft.x, work.left, work.right - size.cx),
        std::clamp(topLeft.y, work.top, work.bottom - size.cy), size.cx, size.cy,
        SWP_NOACTIVATE | SWP_NOZORDER);
}

void FocusWindow::SetCompact(bool compact) noexcept
{
    if (!window_ || compact_ == compact) return;
    CancelPointer();
    RECT bounds{}; GetWindowRect(window_, &bounds);
    const float unit = static_cast<float>(dpi_) / 96.0f;
    const auto visualAnchor = compact_ ? D2D1_POINT_2F{layout_.width / 2.0f, layout_.height / 2.0f}
        : D2D1_POINT_2F{(layout_.avatar.left + layout_.avatar.right) / 2.0f,
            (layout_.avatar.top + layout_.avatar.bottom) / 2.0f};
    POINT anchor{bounds.left + static_cast<LONG>(std::lround(visualAnchor.x * unit)),
        bounds.top + static_cast<LONG>(std::lround(visualAnchor.y * unit))};
    // Expanding near an edge may clamp the much wider bar. Remember the orb's
    // center so a round trip returns there, until the user drags the bar itself.
    if (compact && restoreOrbCenter_) anchor = orbCenter_;
    else if (!compact)
    {
        orbCenter_ = anchor;
        restoreOrbCenter_ = true;
    }
    const auto work = WorkAreaAt(anchor);
    compact_ = compact;
    const auto size = FocusSize(work, dpi_, compact_);
    const auto expanded = FloatingToolVisuals::ArrangeFocus(static_cast<float>(size.cx) / unit, static_cast<float>(size.cy) / unit);
    const POINT offset = compact_ ? POINT{size.cx / 2, size.cy / 2}
        : POINT{static_cast<LONG>(std::lround((expanded.avatar.left + expanded.avatar.right) * .5f * unit)),
            static_cast<LONG>(std::lround((expanded.avatar.top + expanded.avatar.bottom) * .5f * unit))};
    PlaceAt({anchor.x - offset.x, anchor.y - offset.y}, work);
    Layout();
    displayedSeconds_ = -1;
    Refresh();
    UpdateTooltip();
    if (IsVisible()) SetFocus(compact_ ? window_ : buttons_[0]);
}

void FocusWindow::UpdateTooltip() noexcept
{
    if (!tooltip_) return;
    SendMessageW(tooltip_, TTM_POP, 0, 0);
    TOOLINFOW tool{sizeof(TOOLINFOW)};
    tool.uFlags = TTF_IDISHWND;
    tool.hwnd = window_;
    tool.uId = reinterpret_cast<UINT_PTR>(window_);
    tool.lpszText = const_cast<wchar_t*>(compact_
        ? L"单击展开；拖动移动；右键或 Esc 隐藏，计时继续。"
        : L"拖动头像、文字或空白处移动专注条。");
    SendMessageW(tooltip_, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tool));
}

void FocusWindow::BeginPointer() noexcept
{
    POINT cursor{}; RECT bounds{};
    if (!GetCursorPos(&cursor) || !GetWindowRect(window_, &bounds)) return;
    if (!compact_)
    {
        // Disabled native buttons can pass a mouse hit to their parent. Their
        // visible surface still belongs to the controls, never to the drag area.
        for (HWND button : buttons_)
        {
            RECT control{};
            if (GetWindowRect(button, &control) && PtInRect(&control, cursor)) return;
        }
    }
    pressScreen_ = cursor;
    const float unit = static_cast<float>(dpi_) / 96.0f;
    grabOffsetDip_ = {static_cast<float>(cursor.x - bounds.left) / unit, static_cast<float>(cursor.y - bounds.top) / unit};
    pointerDown_ = true;
    dragging_ = false;
    SetFocus(window_);
    SetCapture(window_);
    if (tooltip_) SendMessageW(tooltip_, TTM_POP, 0, 0);
}

void FocusWindow::MovePointer() noexcept
{
    if (!pointerDown_ || GetCapture() != window_) return;
    POINT cursor{};
    if (!GetCursorPos(&cursor)) return;
    if (!dragging_ && std::abs(cursor.x - pressScreen_.x) < GetSystemMetrics(SM_CXDRAG)
        && std::abs(cursor.y - pressScreen_.y) < GetSystemMetrics(SM_CYDRAG)) return;
    dragging_ = true; // Once dragged, returning to the press point is still not a click.
    restoreOrbCenter_ = false;
    const auto work = WorkAreaAt(cursor);
    const auto size = FocusSize(work, dpi_, compact_);
    const float unit = static_cast<float>(dpi_) / 96.0f;
    const LONG grabX = std::clamp(static_cast<LONG>(std::lround(grabOffsetDip_.x * unit)), 0L, size.cx - 1);
    const LONG grabY = std::clamp(static_cast<LONG>(std::lround(grabOffsetDip_.y * unit)), 0L, size.cy - 1);
    PlaceAt({cursor.x - grabX, cursor.y - grabY}, work);
    positioned_ = true;
}

void FocusWindow::EndPointer() noexcept
{
    if (!pointerDown_) return;
    // Account for a release after a delayed/coalesced move message, too.
    MovePointer();
    POINT cursor{};
    const bool expand = pointerDown_ && compact_ && !dragging_ && GetCursorPos(&cursor) && WindowFromPoint(cursor) == window_;
    CancelPointer();
    if (expand) SetCompact(false);
}

void FocusWindow::CancelPointer() noexcept
{
    pointerDown_ = dragging_ = false;
    if (window_ && GetCapture() == window_) ReleaseCapture();
}

void FocusWindow::Layout() noexcept
{
    if (!window_ || !buttons_[0] || layingOut_) return;
    layingOut_ = true;
    RECT client{}; GetClientRect(window_, &client);
    const float unit = static_cast<float>(dpi_) / 96.0f;
    layout_ = FloatingToolVisuals::ArrangeFocus(static_cast<float>(client.right) / unit, static_cast<float>(client.bottom) / unit);
    if (compact_) layout_.radius = std::min(layout_.width, layout_.height) / 2.0f;
    const D2D1_RECT_F positions[]{layout_.primary, layout_.end, layout_.compact, layout_.close};
    for (int i = 0; i < 4; ++i)
    {
        if (!buttons_[i]) continue;
        if (!compact_)
        {
            const auto r = FloatingToolVisuals::Pixels(positions[i], dpi_);
            MoveWindow(buttons_[i], r.left, r.top, std::max(1L, r.right - r.left), std::max(1L, r.bottom - r.top), TRUE);
        }
        ShowWindow(buttons_[i], compact_ ? SW_HIDE : SW_SHOWNA);
    }
    FloatingToolVisuals::ShapeWindow(window_, dpi_, false, layout_.radius);
    shadow_.Update(window_, dpi_, false, layout_.radius);
    InvalidateRect(window_, nullptr, FALSE);
    layingOut_ = false;
}

void FocusWindow::Refresh() noexcept
{
    if (!window_ || !buttons_[0]) return;
    const auto state = session_.State();
    const int seconds = session_.RemainingSeconds();
    if (seconds == displayedSeconds_ && state == displayedState_) return;
    displayedSeconds_ = seconds;
    displayedState_ = state;
    SetWindowTextW(buttons_[0], state == FocusSessionState::Running ? L"暂停专注"
        : state == FocusSessionState::Paused ? L"继续专注" : L"开始25分钟专注");
    wchar_t caption[96]{};
    swprintf_s(caption, L"%ls · %ls %02d:%02d%ls", compact_ ? L"专注圆球" : L"专注 · 小棉",
        state == FocusSessionState::Running ? L"专注中" : state == FocusSessionState::Paused ? L"已暂停"
        : state == FocusSessionState::Completed ? L"已完成" : L"准备好", seconds / 60, seconds % 60,
        compact_ ? L" · 单击展开" : L"");
    SetWindowTextW(window_, caption);
    EnableWindow(buttons_[1], session_.IsActive());
    InvalidateRect(window_, nullptr, FALSE);
    if (!compact_) for (HWND button : buttons_) InvalidateRect(button, nullptr, FALSE);
}

void FocusWindow::Tick() noexcept
{
    if (session_.Update() && onSessionChanged) onSessionChanged(true);
    Refresh();
}

void FocusWindow::PrimaryAction() noexcept
{
    // Resolve an expiry first: a late pause click cannot leave an expired timer paused.
    if (session_.Update())
    {
        if (onSessionChanged) onSessionChanged(true);
        Refresh();
        return;
    }
    const auto state = session_.State();
    if (state == FocusSessionState::Running) session_.Pause();
    else if (state == FocusSessionState::Paused) session_.Resume();
    else session_.Start();
    const auto expected = state == FocusSessionState::Running ? FocusSessionState::Paused : FocusSessionState::Running;
    if (session_.State() == expected)
        LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction, ProductEventSource::Focus,
            state == FocusSessionState::Running ? ProductEventAction::Paused
                : state == FocusSessionState::Paused ? ProductEventAction::Resumed : ProductEventAction::Started);
    const bool completed = session_.Update();
    if (onSessionChanged) onSessionChanged(completed);
    Refresh();
}

bool FocusWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN)
    {
        if (message.wParam == VK_ESCAPE) { Hide(); return true; }
        if (message.wParam == VK_RETURN || message.wParam == VK_SPACE)
        {
            // Holding a key must not repeatedly pause/resume or start another round.
            if (!(message.lParam & (static_cast<LPARAM>(1) << 30)))
            {
                if (compact_) SetCompact(false);
                else if (std::find(buttons_.begin(), buttons_.end(), message.hwnd) != buttons_.end())
                    SendMessageW(message.hwnd, BM_CLICK, 0, 0);
            }
            return true;
        }
        if (compact_ && message.wParam == VK_TAB) return true;
    }
    if (message.message == WM_KEYUP && (message.wParam == VK_SPACE || message.wParam == VK_RETURN)) return true;
    return IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
}

LRESULT CALLBACK FocusWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<FocusWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<FocusWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    const auto result = self->Handle(message, wParam, lParam);
    if (message == WM_NCDESTROY)
    {
        self->CancelPointer();
        self->session_.End();
        self->shadow_.Destroy();
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window_ = nullptr;
        self->tooltip_ = nullptr;
        self->buttons_ = {};
        self->compact_ = self->positioned_ = self->restoreOrbCenter_ = false;
        self->displayedSeconds_ = -1;
    }
    return result;
}

LRESULT FocusWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: Hide(); return 0;
    case WM_TIMER: if (wParam == RefreshTimerId) { Tick(); return 0; } break;
    case WM_SIZE: Layout(); return 0;
    case WM_WINDOWPOSCHANGED: shadow_.Update(window_, dpi_, false, layout_.radius); break;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE: ClampToWorkArea(); return 0;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam) ? HIWORD(wParam) : 96;
        if (pointerDown_ && dragging_) MovePointer();
        else
        {
            const auto& r = *reinterpret_cast<RECT*>(lParam);
            const POINT center{r.left + (r.right - r.left) / 2, r.top + (r.bottom - r.top) / 2};
            PlaceAt({r.left, r.top}, WorkAreaAt(center));
        }
        Layout(); return 0;
    case WM_LBUTTONDOWN: BeginPointer(); return 0;
    case WM_MOUSEMOVE:
        if (pointerDown_)
        {
            if (wParam & MK_LBUTTON) MovePointer();
            else CancelPointer();
        }
        return 0;
    case WM_LBUTTONUP: EndPointer(); return 0;
    case WM_RBUTTONUP: if (compact_) Hide(); return 0;
    case WM_CANCELMODE: CancelPointer(); return 0;
    case WM_CAPTURECHANGED: pointerDown_ = dragging_ = false; return 0;
    case WM_ACTIVATE: if (LOWORD(wParam) == WA_INACTIVE) CancelPointer(); break;
    case WM_SETCURSOR:
        if (reinterpret_cast<HWND>(wParam) == window_ && LOWORD(lParam) == HTCLIENT)
        {
            SetCursor(LoadCursorW(nullptr, compact_ && !dragging_ ? IDC_HAND : IDC_SIZEALL));
            return TRUE;
        }
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS: InvalidateRect(window_, nullptr, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
        {
            PAINTSTRUCT paint{}; HDC dc = BeginPaint(window_, &paint);
            RECT r{}; GetClientRect(window_, &r);
            if (compact_) FloatingToolVisuals::PaintFocusOrb(dc, r, dpi_, session_.State(),
                session_.RemainingSeconds(), GetFocus() == window_);
            else FloatingToolVisuals::PaintFocus(dc, r, dpi_, layout_, session_.State(), session_.RemainingSeconds());
            EndPaint(window_, &paint);
        }
        return 0;
    case WM_DRAWITEM:
        if (wParam >= PrimaryId && wParam <= CloseId)
            FloatingToolVisuals::PaintFocusButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), dpi_,
                layout_, session_.State(), static_cast<FloatingToolVisuals::FocusButton>(wParam - PrimaryId));
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(wParam) != BN_CLICKED) break;
        if (LOWORD(wParam) == PrimaryId) PrimaryAction();
        else if (LOWORD(wParam) == EndId && session_.IsActive())
        {
            const bool completed = session_.Update();
            if (!completed)
            {
                session_.End();
                LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
                    ProductEventSource::Focus, ProductEventAction::Ended);
            }
            if (onSessionChanged) onSessionChanged(completed);
            Refresh();
            Hide();
        }
        else if (LOWORD(wParam) == CompactId) SetCompact(true);
        else if (LOWORD(wParam) == CloseId) Hide();
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
