#include "platform/windows/RestCompanionWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include <windowsx.h>
#include <algorithm>
#include <stdexcept>

namespace { constexpr int Width = 420, Height = 410; }
RestCompanionWindow::~RestCompanionWindow() { Destroy(); }
void RestCompanionWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost)
{
    dpi_ = dpi ? dpi : 96;
    if (!window_)
    {
        WNDCLASSW type{}; type.lpfnWndProc = Procedure; type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW); type.lpszClassName = L"AIFriends.RestCompanion.F1";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) throw std::runtime_error("Rest companion registration failed.");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, type.lpszClassName,
            L"小棉 · 休息陪伴", WS_POPUP | WS_CLIPCHILDREN, 0, 0, Width, Height, owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Rest companion window unavailable.");
        try { CreateControls(); } catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
    }
    FloatingToolStyle::Place(window_, anchor, work, dpi_, Width, Height, topmost);
    Layout(); displayKey_.clear(); ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false, RuntimeUiTheme::WindowRadius);
    SetForegroundWindow(window_); SetFocus(buttons_[0]);
}
void RestCompanionWindow::CreateControls()
{
    auto make = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id)
    {
        HWND child = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
            window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!child) throw std::runtime_error("Rest companion control unavailable."); return child;
    };
    labels_[0] = make(L"STATIC", L"休息陪伴", SS_LEFT, 710);
    labels_[1] = make(L"STATIC", L"准备休息", SS_LEFT, 711);
    labels_[2] = make(L"STATIC", L"选择一段时间，让小棉安静陪着你。", SS_LEFT, 712);
    labels_[3] = make(L"STATIC", L"全程无声音 · 关闭卡片即结束", SS_LEFT, 713);
    mode_ = make(L"BUTTON", L"连续陪伴", WS_TABSTOP | BS_OWNERDRAW, 714);
    FloatingToolVisuals::StyleButton(mode_);
    rounds_ = make(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 715);
    for (const auto* label : {L"2 轮", L"4 轮"}) SendMessageW(rounds_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    SendMessageW(rounds_, CB_SETCURSEL, 0, 0);
    ShowWindow(rounds_, SW_HIDE);
    duration_ = make(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 700);
    for (const auto* label : {L"1 分 30 秒", L"3 分钟", L"5 分钟"}) SendMessageW(duration_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    SendMessageW(duration_, CB_SETCURSEL, 1, 0);
    following_ = make(L"BUTTON", L"角色跟随休息", WS_TABSTOP | BS_AUTOCHECKBOX, 701);
    SendMessageW(following_, BM_SETCHECK, BST_CHECKED, 0);
    constexpr const wchar_t* names[]{L"开始休息", L"跳过这一步", L"结束休息", L"返回专注"};
    for (int i = 0; i < 4; ++i) { buttons_[i] = make(L"BUTTON", names[i], WS_TABSTOP | BS_OWNERDRAW, 702 + i); FloatingToolVisuals::StyleButton(buttons_[i]); }
}
void RestCompanionWindow::Layout() noexcept
{
    if (!window_ || layingOut_) return; layingOut_ = true;
    if (font_) DeleteObject(font_); font_ = FloatingToolStyle::Font(dpi_, 14);
    const auto scale = [this](int x) { return RuntimeUiTheme::Scale(x, dpi_); };
    const auto place = [&](HWND h, int x, int y, int w, int height) { SetWindowPos(h, nullptr, scale(x), scale(y), scale(w), scale(height), SWP_NOZORDER | SWP_NOACTIVATE); SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE); };
    place(labels_[0], 26, 25, 238, 30); place(mode_, 274, 23, 120, 34);
    place(labels_[1], 26, 67, 368, 28);
    place(labels_[2], 26, 107, 368, 76); place(labels_[3], 26, 194, 368, 24);
    if (flowMode_)
    { place(rounds_, 26, 230, 94, 150); place(duration_, 132, 230, 112, 150); place(following_, 258, 230, 140, 28); }
    else { place(duration_, 26, 230, 164, 150); place(following_, 208, 230, 190, 28); }
    ShowWindow(rounds_, flowMode_ ? SW_SHOWNA : SW_HIDE);
    place(buttons_[0], 26, 280, 176, 40); place(buttons_[1], 218, 280, 176, 40);
    place(buttons_[2], 26, 336, 176, 40); place(buttons_[3], 218, 336, 176, 40);
    layingOut_ = false;
}
void RestCompanionWindow::Refresh(const RestCompanionController::Snapshot& s, bool canStart) noexcept
{
    if (!window_) return;
    flowLocked_ = false; EnableWindow(mode_, TRUE);
    SetWindowTextW(mode_, L"连续陪伴"); SetWindowTextW(labels_[0], L"休息陪伴");
    SetWindowTextW(labels_[3], L"全程无声音 · 关闭卡片即结束");
    SetWindowTextW(buttons_[3], L"返回专注");
    using State = RestCompanionController::State;
    const bool active = s.state == State::Running || s.state == State::Paused;
    const auto key = std::to_wstring(static_cast<int>(s.state)) + L":" + std::to_wstring(s.phase) + L":"
        + std::to_wstring(s.totalSeconds) + L":" + std::to_wstring(s.skipped) + (canStart ? L"y" : L"n");
    if (key == displayKey_) return; displayKey_ = key;
    std::wstring status;
    if (active)
    {
        status = s.state == State::Paused ? L"已暂停 · " : L"";
        status += std::to_wstring(s.phase + 1) + L" / 3 · " + std::wstring(RestCompanionController::Phases[s.phase].label);
        status += L" · 剩余 " + std::to_wstring(s.totalSeconds / 60) + L":";
        if (s.totalSeconds % 60 < 10) status += L"0"; status += std::to_wstring(s.totalSeconds % 60);
    }
    else status = s.state == State::Finished ? (s.naturalFinish ? L"休息已完成" : L"休息已结束（包含跳过）")
        : s.state == State::Cancelled ? L"休息陪伴已结束" : L"准备休息";
    SetWindowTextW(labels_[1], status.c_str());
    const auto text = active ? RestCompanionController::Phases[s.phase].text
        : !canStart ? L"请先结束当前聊天或动作；专注运行时，可返回专注暂停后再休息。"
        : s.state == State::Finished ? L"按自己的节奏继续。可返回现有专注窗口，计时由你决定。"
        : L"选择一段时间，让小棉安静陪着你。";
    SetWindowTextW(labels_[2], std::wstring(text).c_str());
    SetWindowTextW(buttons_[0], s.state == State::Running ? L"暂停休息" : s.state == State::Paused ? L"继续休息" : s.state == State::Ready ? L"开始休息" : L"再休息一会儿");
    SetWindowTextW(buttons_[2], active ? L"结束休息" : L"关闭卡片");
    EnableWindow(buttons_[0], active || canStart); EnableWindow(buttons_[1], active); EnableWindow(buttons_[2], TRUE);
    EnableWindow(duration_, !active);
    if (IsVisible()) InvalidateRect(window_, nullptr, FALSE);
}
void RestCompanionWindow::RefreshFlow(const FocusRestFlowController::Snapshot& s, bool canStart, bool canRest) noexcept
{
    if (!window_) return;
    using Stage = FocusRestFlowController::Stage;
    const bool active = s.stage == Stage::Focus || s.stage == Stage::ReadyRest || s.stage == Stage::Rest || s.stage == Stage::ReadyFocus;
    flowLocked_ = active; EnableWindow(mode_, !active); EnableWindow(rounds_, !active); EnableWindow(duration_, !active);
    SetWindowTextW(mode_, L"单次休息"); SetWindowTextW(labels_[0], L"连续专注与休息");
    const auto key = L"flow:" + std::to_wstring(static_cast<int>(s.stage)) + L":" + std::to_wstring(s.round)
        + L":" + std::to_wstring(s.seconds) + L":" + std::to_wstring(s.completedFocus) + L":" + std::to_wstring(s.earlyFocus)
        + L":" + std::to_wstring(s.completedRest) + L":" + std::to_wstring(s.shortenedRest)
        + (s.paused ? L"p" : L"r") + (canStart ? L"y" : L"n") + (canRest ? L"y" : L"n");
    if (key == displayKey_) return; displayKey_ = key;
    std::wstring status = active ? L"第 " + std::to_wstring(s.round) + L" / " + std::to_wstring(s.rounds) + L" 轮 · " : L"";
    status += s.stage == Stage::Focus ? (s.paused ? L"专注已暂停" : L"专注进行中")
        : s.stage == Stage::Rest ? (s.paused ? L"休息已暂停" : L"休息进行中")
        : s.stage == Stage::ReadyRest ? L"准备本轮休息" : s.stage == Stage::ReadyFocus ? L"准备下一轮专注"
        : s.stage == Stage::Finished ? (s.earlyFocus || s.shortenedRest ? L"本组已结束（有提前或跳过）" : L"本组已自然完成")
        : s.stage == Stage::Stopped ? L"连续陪伴已结束" : s.stage == Stage::Interrupted ? L"连续陪伴已中断" : L"每轮 25 分钟专注 + 所选休息";
    if (s.stage == Stage::Focus || s.stage == Stage::Rest)
    { status += L" · " + std::to_wstring(s.seconds / 60) + L":"; if (s.seconds % 60 < 10) status += L"0"; status += std::to_wstring(s.seconds % 60); }
    SetWindowTextW(labels_[1], status.c_str());
    std::wstring detail = L"自然完成：专注 " + std::to_wstring(s.completedFocus) + L" / 休息 " + std::to_wstring(s.completedRest)
        + L"。\r\n提前专注 " + std::to_wstring(s.earlyFocus) + L" / 跳过休息 " + std::to_wstring(s.shortenedRest) + L"，不计自然完成。\r\n";
    detail += s.stage == Stage::Interrupted ? L"计时已由其他操作接管，本组不续跑。"
        : L"下一阶段由你开始；关闭本卡会结束本流程计时。";
    SetWindowTextW(labels_[2], detail.c_str()); SetWindowTextW(labels_[3], L"无声音 · 不保存学习记录 · 各阶段手动开始");
    const auto primary = s.stage == Stage::Focus ? (s.paused ? L"继续专注" : L"暂停专注")
        : s.stage == Stage::Rest ? (s.paused ? L"继续休息" : L"暂停休息")
        : s.stage == Stage::ReadyRest ? L"开始本轮休息" : s.stage == Stage::ReadyFocus ? L"开始下一轮专注"
        : s.stage == Stage::Idle ? L"开始连续陪伴" : L"再来一组";
    SetWindowTextW(buttons_[0], primary);
    SetWindowTextW(buttons_[1], s.stage == Stage::Focus ? L"提前结束本轮专注" : L"跳过这一步");
    SetWindowTextW(buttons_[2], active ? L"结束连续陪伴" : L"关闭卡片"); SetWindowTextW(buttons_[3], L"查看专注窗口");
    EnableWindow(buttons_[0], s.stage == Stage::Focus || (s.stage == Stage::Rest && (!s.paused || canRest))
        || (s.stage == Stage::ReadyRest ? canRest : canStart));
    EnableWindow(buttons_[1], s.stage == Stage::Focus || s.stage == Stage::Rest); EnableWindow(buttons_[2], TRUE);
    if (IsVisible()) InvalidateRect(window_, nullptr, FALSE);
}
int RestCompanionWindow::SelectedRounds() const noexcept { return SendMessageW(rounds_, CB_GETCURSEL, 0, 0) == 1 ? 4 : 2; }
void RestCompanionWindow::Hide() noexcept { if (window_) ShowWindow(window_, SW_HIDE); shadow_.Update(window_, dpi_, false, 12); }
void RestCompanionWindow::Destroy() noexcept
{ onAction = {}; shadow_.Destroy(); if (window_) DestroyWindow(window_); window_ = nullptr; labels_ = {}; buttons_ = {}; duration_ = following_ = mode_ = rounds_ = nullptr; flowMode_ = flowLocked_ = false; if (font_) DeleteObject(font_); font_ = nullptr; }
void RestCompanionWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void RestCompanionWindow::SetTopmost(bool topmost) noexcept { if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0,0,0,0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }
bool RestCompanionWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
int RestCompanionWindow::SelectedSeconds() const noexcept { const auto index = SendMessageW(duration_, CB_GETCURSEL, 0, 0); return index == 0 ? 90 : index == 2 ? 300 : 180; }
bool RestCompanionWindow::CharacterFollowing() const noexcept { return SendMessageW(following_, BM_GETCHECK, 0, 0) == BST_CHECKED; }
bool RestCompanionWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE && !FloatingToolStyle::ImeActive(message.hwnd))
    { if (onAction) onAction(Action::End); Hide(); return true; }
    return IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
}
void RestCompanionWindow::Paint(HDC dc, const RECT& bounds) noexcept { FloatingToolVisuals::PaintMenu(dc, bounds, dpi_); }
LRESULT CALLBACK RestCompanionWindow::Procedure(HWND h, UINT m, WPARAM w, LPARAM l)
{
    auto* self = reinterpret_cast<RestCompanionWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE) { self = static_cast<RestCompanionWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams); self->window_ = h; SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self)); }
    return self ? self->Handle(m,w,l) : DefWindowProcW(h,m,w,l);
}
LRESULT RestCompanionWindow::Handle(UINT m, WPARAM w, LPARAM l)
{
    switch (m)
    {
    case WM_CLOSE: if (onAction) onAction(Action::End); Hide(); return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_DPICHANGED: dpi_ = HIWORD(w); Layout(); ClampToWorkArea(); return 0;
    case WM_WINDOWPOSCHANGED: shadow_.Update(window_, dpi_, false, RuntimeUiTheme::WindowRadius); break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT p{}; HDC dc = BeginPaint(window_, &p); RECT r{}; GetClientRect(window_, &r); Paint(dc,r); EndPaint(window_, &p); return 0; }
    case WM_DRAWITEM: FloatingToolVisuals::PaintUtilityButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l), dpi_); return TRUE;
    case WM_CTLCOLORSTATIC: { HDC dc = reinterpret_cast<HDC>(w); SetDCBrushColor(dc, FloatingToolStyle::Paper); SetBkColor(dc, FloatingToolStyle::Paper); SetTextColor(dc, FloatingToolStyle::Ink); return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH)); }
    case WM_COMMAND:
        if (HIWORD(w) == BN_CLICKED && onAction)
        {
            const int id = LOWORD(w);
            if (id == 714 && !flowLocked_) { flowMode_ = !flowMode_; displayKey_.clear(); Layout(); onAction(Action::Mode); }
            else if (id == 701) onAction(Action::Following);
            else if (id >= 702 && id <= 705) onAction(static_cast<Action>(id - 702));
        }
        return 0;
    }
    return DefWindowProcW(window_,m,w,l);
}
