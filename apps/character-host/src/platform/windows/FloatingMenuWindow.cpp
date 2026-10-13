#include "platform/windows/FloatingMenuWindow.h"
#include "platform/windows/FloatingToolStyle.h"

#include <Windowsx.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <stdexcept>

namespace
{
constexpr const wchar_t* HomeLabels[]{L"备忘录", L"待办事项", L"提醒", L"项目空间", L"聊天", L"外语练习", L"专注", L"桌面便签", L"和小棉互动", L"更多与设置"};
constexpr const wchar_t* HomeDescriptions[]{L"查看和整理记录", L"完成与管理清单", L"查看与安排时间", L"汇总资料与进度", L"打开对话输入", L"朗读、练习与复习", L"开始专注计时", L"在桌面保留列表", L"心情、动作与陪伴", L"声音、外观与工具"};
constexpr FloatingMenuAction HomeActions[]{FloatingMenuAction::MemoPanel, FloatingMenuAction::TodoPanel,
    FloatingMenuAction::ReminderPanel, FloatingMenuAction::ProjectSpace, FloatingMenuAction::Chat,
    FloatingMenuAction::Practice, FloatingMenuAction::Focus, FloatingMenuAction::Daily,
    FloatingMenuAction::CharacterSettings, FloatingMenuAction::Tools};
constexpr const wchar_t* DailyNoteLabels[]{L"备忘便签",L"待办便签",L"提醒便签",L"返回"};
constexpr FloatingMenuAction DailyNoteActions[]{FloatingMenuAction::MemoNote,FloatingMenuAction::TodoNote,FloatingMenuAction::ReminderNote};
constexpr const wchar_t* ToolLabels[]{L"设置与隐私", L"形象资源与预览", L"角色表现", L"受限技能包", L"学习参考", L"结束当前互动", L"收起菜单", L"返回"};
constexpr FloatingMenuAction ToolActions[]{FloatingMenuAction::GeneralSettings, FloatingMenuAction::CharacterResources,
    FloatingMenuAction::StyleConfigured, FloatingMenuAction::RestrictedSkillPackages, FloatingMenuAction::AbilityReference,
    FloatingMenuAction::EndCompanionInteraction, FloatingMenuAction::EndIsolatedExperience};
constexpr const wchar_t* SettingsLabels[]{L"设置中心", L"AI 对话设置", L"声音设置", L"角色设置", L"隐私与权限", L"数据管理", L"返回"};
constexpr const wchar_t* IsolatedSettingsLabels[]{L"设置中心（正常模式）", L"AI 对话（正常模式）", L"声音（正常模式）", L"角色设置", L"隐私（正常模式）", L"数据（正常模式）", L"返回"};
constexpr FloatingMenuAction SettingsActions[]{FloatingMenuAction::GeneralSettings, FloatingMenuAction::ChatSettings,
    FloatingMenuAction::VoiceSettings, FloatingMenuAction::CharacterSettings, FloatingMenuAction::PrivacySettings,
    FloatingMenuAction::DataSettings};
constexpr const wchar_t* PresentationStyleLabels[]{L"安静", L"日常", L"活泼", L"仅本次", L"保存为默认", L"恢复已存默认", L"恢复原设置", L"返回"};
constexpr FloatingMenuAction PresentationStyleActions[]{FloatingMenuAction::StyleQuiet, FloatingMenuAction::StyleDaily, FloatingMenuAction::StyleLively, FloatingMenuAction::StyleOnlyThisSession, FloatingMenuAction::StyleSaveDefault, FloatingMenuAction::StyleRestoreSaved, FloatingMenuAction::StyleConfigured};
constexpr const wchar_t* InteractionLabels[]{L"摸摸头", L"打招呼", L"瞎溜达", L"更多小动作",
    L"状态与定时", L"外观设置", L"心情互动", L"返回"};
constexpr const wchar_t* SceneLabels[]{L"读书", L"喝茶", L"静坐陪伴", L"轻舞", L"摇扇", L"吃拉面", L"停止小动作"};
constexpr FloatingMenuAction SceneActions[]{FloatingMenuAction::SceneReading,
    FloatingMenuAction::SceneTea, FloatingMenuAction::SceneRest, FloatingMenuAction::SceneDance,
    FloatingMenuAction::SceneFan, FloatingMenuAction::SceneNoodles, FloatingMenuAction::StopScene};
constexpr const wchar_t* StateLabels[]{L"学习时间", L"工作时间", L"休息时间", L"恢复普通",
    L"恢复定时", L"定时设置", L"返回"};
constexpr FloatingMenuAction StateActions[]{FloatingMenuAction::StudyTime, FloatingMenuAction::WorkTime,
    FloatingMenuAction::RestTime, FloatingMenuAction::ResumeNormal, FloatingMenuAction::ResumeSchedule,
    FloatingMenuAction::ScheduleSettings};
constexpr const wchar_t* StateShortcuts[]{L"Ctrl+Alt+1", L"Ctrl+Alt+2", L"Ctrl+Alt+3",
    L"Ctrl+Alt+0", L"Ctrl+Alt+R", L"", L"Esc"};
constexpr int InteractionMenuWidth = 320;
constexpr const wchar_t* QInteractionLabels[]{L"摸摸头", L"打招呼", L"瞎溜达", L"桌面小场景",
    L"状态与定时", L"情绪组合", L"外观设置", L"心情互动", L"返回"};
constexpr const wchar_t* MomentLabels[]{L"给我打气", L"陪我缓缓", L"道声晚安", L"休息陪伴", L"结束互动", L"返回"};
constexpr FloatingMenuAction MomentActions[]{FloatingMenuAction::Encourage, FloatingMenuAction::Comfort, FloatingMenuAction::Goodnight, FloatingMenuAction::RestCompanion, FloatingMenuAction::CancelMoment};
constexpr int StateMenuHeight = 482;
constexpr int HomeMenuWidth = 400;
constexpr int HomeMenuHeight = 430;
constexpr int ProjectToolsMenuHeight = 508;

void PlaceArc(HWND window, const RECT& anchor, const RECT& work, UINT dpi, bool topmost) noexcept
{
    const int width = std::min(RuntimeUiTheme::Scale(HomeMenuWidth, dpi),
        static_cast<int>(work.right - work.left));
    const int height = std::min(RuntimeUiTheme::Scale(HomeMenuHeight, dpi),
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
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_COMPOSITED, type.lpszClassName, L"小棉",
                WS_POPUP | WS_CLIPCHILDREN | WS_VSCROLL, 0, 0, FloatingToolVisuals::ArcMenuWidth,
                FloatingToolVisuals::ArcMenuHeight, owner, nullptr,
                type.hInstance, this))
            throw std::runtime_error("Floating menu creation failed");
        for (int index = 0; index < static_cast<int>(buttons_.size()); ++index)
        {
            buttons_[index] = CreateWindowExW(0, L"BUTTON", index < 10 ? HomeLabels[index] : L"",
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
    anchor_ = anchor;
    work_ = work;
    topmost_ = topmost;
    dpi_ = dpi;
    ShowMode(experienceHub_ ? Mode::ExperienceHub : Mode::ArcSettings);
}

void FloatingMenuWindow::ShowTools() noexcept { ShowMode(Mode::Tools); }
void FloatingMenuWindow::ShowDailyNotes() noexcept { ShowMode(Mode::DailyNotes); }
void FloatingMenuWindow::ShowInteractions() noexcept { ShowMode(Mode::Interactions); }
void FloatingMenuWindow::ShowStates() noexcept { ShowMode(Mode::States); }
void FloatingMenuWindow::ShowExperienceHub() noexcept { if (experienceHub_) ShowMode(Mode::ExperienceHub); }
void FloatingMenuWindow::ShowMoments() noexcept { ShowMode(Mode::Moments); }
void FloatingMenuWindow::SetExperienceHub(bool enabled) noexcept { experienceHub_ = enabled; }
void FloatingMenuWindow::SetPresentationStyleStatus(std::wstring_view label, std::wstring_view notice, bool canSave) noexcept
{
    const auto length = std::min(label.size(), presentationStyleStatus_.size() - 1);
    std::copy_n(label.data(), length, presentationStyleStatus_.data());
    presentationStyleStatus_[length] = L'\0';
    const auto noteLength = std::min(notice.size(), presentationStyleNotice_.size() - 1);
    std::copy_n(notice.data(), noteLength, presentationStyleNotice_.data());
    presentationStyleNotice_[noteLength] = L'\0';
    presentationStyleCanSave_ = canSave;
    if (window_) RefreshButtons();
    if (IsVisible()) InvalidateRect(window_, nullptr, FALSE);
}

bool FloatingMenuWindow::IsHome() const noexcept
{
    return mode_ == Mode::ArcSettings || mode_ == Mode::ExperienceHub;
}

int FloatingMenuWindow::ButtonCount() const noexcept
{
    return IsHome() ? 10 : mode_ == Mode::DailyNotes ? 4 : mode_ == Mode::PresentationStyles ? 8
        : mode_ == Mode::Tools ? 8 : mode_ == Mode::Moments ? 6
        : mode_ == Mode::Interactions ? (emotionsSupported_ ? 9 : 8) : 7;
}

void FloatingMenuWindow::ShowMode(Mode mode, int focusIndex) noexcept
{
    if (!window_) return;
    mode_ = mode;
    scrollOffset_ = 0;
    RefreshButtons();
    if (IsHome()) PlaceArc(window_, anchor_, work_, dpi_, topmost_);
    else FloatingToolStyle::Place(window_, anchor_, work_, dpi_,
        mode_ == Mode::Tools ? FloatingToolVisuals::MenuWidth : InteractionMenuWidth,
        mode_ == Mode::DailyNotes ? 320 : mode_ == Mode::Tools ? ProjectToolsMenuHeight : mode_ == Mode::Settings ? 458 : mode_ == Mode::PresentationStyles ? 532 : mode_ == Mode::States ? StateMenuHeight
            : mode_ == Mode::Moments ? 430 : mode_ == Mode::Interactions ? (emotionsSupported_ ? 570 : 522) : 474, topmost_);
    Layout();
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false, RuntimeUiTheme::WindowRadius);
    SetForegroundWindow(window_);
    FocusButton(focusIndex);
}

void FloatingMenuWindow::SetInteractionAvailability(bool sceneSupported,
    bool wanderSupported, bool scheduled, bool emotionsSupported) noexcept
{
    sceneSupported_ = sceneSupported;
    wanderSupported_ = wanderSupported;
    scheduled_ = scheduled;
    emotionsSupported_ = emotionsSupported;
    RefreshButtons();
    if (IsVisible()) InvalidateRect(window_, nullptr, FALSE);
}

void FloatingMenuWindow::SetMomentActive(bool active) noexcept
{
    if (momentActive_ == active) return;
    momentActive_ = active;
    RefreshButtons();
}

void FloatingMenuWindow::SetCompanionStatus(std::wstring_view label, bool paused) noexcept
{
    const auto length = std::min(label.size(), companionStatus_.size() - 1);
    std::copy_n(label.begin(), length, companionStatus_.begin());
    companionStatus_[length] = L'\0';
    schedulePaused_ = paused;
    if (IsVisible()) InvalidateRect(window_, nullptr, FALSE);
}

void FloatingMenuWindow::SetCharacterResourceStatus(std::wstring_view label, bool persisted) noexcept
{
    const auto length = std::min(label.size(), resourceStatus_.size() - 1);
    std::copy_n(label.begin(), length, resourceStatus_.begin());
    resourceStatus_[length] = L'\0';
    resourcePersisted_ = persisted;
    if (IsVisible()) InvalidateRect(window_, nullptr, FALSE);
}

void FloatingMenuWindow::RefreshButtons() noexcept
{
    if (!window_ || !buttons_[0]) return;
    const auto* labels = IsHome() ? HomeLabels : mode_ == Mode::DailyNotes ? DailyNoteLabels : mode_ == Mode::Settings ? (experienceHub_ ? IsolatedSettingsLabels : SettingsLabels) : mode_ == Mode::PresentationStyles ? PresentationStyleLabels
        : mode_ == Mode::Tools ? ToolLabels : mode_ == Mode::Interactions
            ? (emotionsSupported_ ? QInteractionLabels : InteractionLabels)
        : mode_ == Mode::SceneActions ? SceneLabels : mode_ == Mode::Moments ? MomentLabels : StateLabels;
    const int count = ButtonCount();
    const HWND previousFocus = GetFocus();
    for (int index = 0; index < static_cast<int>(buttons_.size()); ++index)
    {
        const bool visible = index < count;
        const bool enabled = visible && (mode_ != Mode::Interactions
                || ((index != 2 || wanderSupported_) && (index != 3 || sceneSupported_)))
            && (mode_ != Mode::SceneActions || index == 6 || sceneSupported_)
            && (mode_ != Mode::States || index != 4 || scheduled_)
            && (mode_ != Mode::Moments || index != 4 || momentActive_)
            && (mode_ != Mode::Settings || !experienceHub_ || index == 3 || index == 6)
            && (mode_ != Mode::PresentationStyles || index != 4 || presentationStyleCanSave_);
        if (visible) SetWindowTextW(buttons_[index], labels[index]);
        if (visible && mode_ == Mode::Tools && index == 6 && experienceHub_)
            SetWindowTextW(buttons_[index], L"结束隔离体验");
        EnableWindow(buttons_[index], enabled);
        ShowWindow(buttons_[index], visible ? SW_SHOWNA : SW_HIDE);
    }
    if (previousFocus && IsChild(window_, previousFocus)
        && (!IsWindowEnabled(previousFocus) || !IsWindowVisible(previousFocus))) FocusButton(activeIndex_);
}

void FloatingMenuWindow::FocusButton(int index, int direction) noexcept
{
    const int count = ButtonCount();
    for (int offset = 0; offset < count; ++offset)
    {
        const int candidate = (index + offset * direction + count * count) % count;
        if (buttons_[candidate] && IsWindowVisible(buttons_[candidate]) && IsWindowEnabled(buttons_[candidate]))
        {
            activeIndex_ = candidate;
            SetFocus(buttons_[candidate]);
            EnsureFocusVisible(buttons_[candidate]);
            return;
        }
    }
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
    if (titleFont_) DeleteObject(titleFont_);
    if (hintFont_) DeleteObject(hintFont_);
    font_ = titleFont_ = hintFont_ = nullptr;
    fontDpi_ = shapeDpi_ = 0;
    shapeSize_ = {};
    buttons_ = {};
}
bool FloatingMenuWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void FloatingMenuWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void FloatingMenuWindow::SetTopmost(bool topmost) noexcept
{
    topmost_ = topmost;
    if (window_)
    {
        SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
            0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        shadow_.Update(window_, dpi_, false, RuntimeUiTheme::WindowRadius);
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
        const int count = ButtonCount();
        if (message.wParam == VK_HOME) FocusButton(0);
        else if (message.wParam == VK_END) FocusButton(count - 1, -1);
        else
        {
            const int direction = message.wParam == VK_UP || message.wParam == VK_LEFT ? -1 : 1;
            const int stride = IsHome() && (message.wParam == VK_UP || message.wParam == VK_DOWN) ? 2 : 1;
            FocusButton((current + direction * stride + count) % count, direction);
        }
        return true;
    }
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    {
        if (mode_ == Mode::DailyNotes) ShowMode(experienceHub_ ? Mode::ExperienceHub : Mode::ArcSettings, 7);
        else if (mode_ == Mode::Tools) ShowMode(experienceHub_ ? Mode::ExperienceHub : Mode::ArcSettings, 9);
        else if (mode_ == Mode::Settings) ShowMode(Mode::Tools, 0);
        else if (mode_ == Mode::PresentationStyles) ShowMode(Mode::Tools, 2);
        else if (mode_ == Mode::SceneActions) ShowMode(Mode::Interactions, 3);
        else if (mode_ == Mode::States) ShowMode(Mode::Interactions, 4);
        else if (mode_ == Mode::Moments) ShowMode(Mode::Interactions, emotionsSupported_ ? 7 : 6);
        else if (mode_ == Mode::Interactions) ShowMode(experienceHub_ ? Mode::ExperienceHub : Mode::ArcSettings, 8);
        else Hide();
        return true;
    }
    if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN)
    {
        if (std::find(buttons_.begin(), buttons_.end(), message.hwnd) != buttons_.end())
            SendMessageW(message.hwnd, BM_CLICK, 0, 0);
        return true;
    }
    const HWND previousFocus = GetFocus();
    const bool handled = IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
    if (message.message == WM_KEYDOWN || GetFocus() != previousFocus) EnsureFocusVisible(GetFocus());
    return handled;
}

void FloatingMenuWindow::Layout() noexcept
{
    if (!window_ || layingOut_) return;
    layingOut_ = true;
    const bool redrawPaused = IsWindowVisible(window_) != FALSE;
    // Keep the displayed frame while child positions and their clip regions change.
    // Pausing a hidden menu would make WM_SETREDRAW(TRUE) show it unexpectedly.
    if (redrawPaused) SendMessageW(window_, WM_SETREDRAW, FALSE, 0);
    if (!font_ || fontDpi_ != dpi_)
    {
        const auto next = FloatingToolStyle::Font(dpi_, 15);
        const auto nextTitle = FloatingToolStyle::Font(dpi_, 20, FW_SEMIBOLD);
        const auto nextHint = FloatingToolStyle::Font(dpi_, 12);
        if (next && nextTitle && nextHint)
        {
            const auto previous = font_;
            font_ = next; fontDpi_ = dpi_;
            // Hidden rows must release the old font as well.
            for (const auto button : buttons_)
                if (button) SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
            if (previous) DeleteObject(previous);
            if (titleFont_) DeleteObject(titleFont_);
            if (hintFont_) DeleteObject(hintFont_);
            titleFont_ = nextTitle; hintFont_ = nextHint;
        }
        else
        {
            if (next) DeleteObject(next);
            if (nextTitle) DeleteObject(nextTitle);
            if (nextHint) DeleteObject(nextHint);
        }
    }
    RECT client{};
    GetClientRect(window_, &client);
    const int pad = RuntimeUiTheme::Scale(16, dpi_);
    const int top = RuntimeUiTheme::Scale(92, dpi_);
    const int gap = RuntimeUiTheme::Scale(6, dpi_);
    const int count = ButtonCount();
    const int columns = IsHome() ? 2 : 1;
    const int rows = (count + columns - 1) / columns;
    const int rowHeight = RuntimeUiTheme::Scale(IsHome() ? 58 : 44, dpi_);
    bodyViewport_ = {0, RuntimeUiTheme::Scale(92, dpi_), client.right,
        std::max(RuntimeUiTheme::Scale(92, dpi_) + 1, static_cast<int>(client.bottom) - pad)};
    const int contentHeight = top - bodyViewport_.top + rows * rowHeight + gap * (rows - 1);
    const int viewportHeight = bodyViewport_.bottom - bodyViewport_.top;
    scrollMaximum_ = std::max(0, contentHeight - viewportHeight);
    scrollOffset_ = std::clamp(scrollOffset_, 0, scrollMaximum_);
    SCROLLINFO scroll{sizeof(SCROLLINFO)};
    scroll.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    scroll.nMax = std::max(0, contentHeight - 1);
    scroll.nPage = static_cast<UINT>(viewportHeight);
    scroll.nPos = scrollOffset_;
    SetScrollInfo(window_, SB_VERT, &scroll, FALSE);
    // A newly shown scrollbar changes client width, but never the row height.
    GetClientRect(window_, &client);
    bodyViewport_.right = client.right;
    const int width = std::max(1, (static_cast<int>(client.right) - pad * 2 - gap * (columns - 1)) / columns);
    std::array<int, 12> rowTops{};
    std::array<int, 12> rowLefts{};
    constexpr UINT moveFlags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOCOPYBITS;
    HDWP batch = BeginDeferWindowPos(count);
    for (int index = 0; index < count; ++index)
    {
        rowTops[index] = top + index / columns * (rowHeight + gap) - scrollOffset_;
        rowLefts[index] = pad + index % columns * (width + gap);
        if (batch) batch = DeferWindowPos(batch, buttons_[index], nullptr,
            rowLefts[index], rowTops[index], width, rowHeight, moveFlags);
    }
    const bool moved = batch && EndDeferWindowPos(batch);
    if (!moved)
        for (int index = 0; index < count; ++index)
            SetWindowPos(buttons_[index], nullptr, rowLefts[index], rowTops[index], width, rowHeight, moveFlags);
    for (int index = 0; index < count; ++index)
    {
        HRGN visible = CreateRectRgn(0,
            std::clamp(static_cast<int>(bodyViewport_.top) - rowTops[index], 0, rowHeight), width,
            std::clamp(static_cast<int>(bodyViewport_.bottom) - rowTops[index], 0, rowHeight));
        if (visible && !SetWindowRgn(buttons_[index], visible, FALSE)) DeleteObject(visible);
    }
    RECT outer{}; GetWindowRect(window_, &outer);
    const SIZE size{outer.right - outer.left, outer.bottom - outer.top};
    const bool shapeChanged = shapeDpi_ != dpi_ || shapeSize_.cx != size.cx || shapeSize_.cy != size.cy;
    if (shapeChanged)
    {
        FloatingToolVisuals::ShapeWindow(window_, dpi_, false, RuntimeUiTheme::WindowRadius);
        shapeDpi_ = dpi_; shapeSize_ = size;
    }
    if (redrawPaused) SendMessageW(window_, WM_SETREDRAW, TRUE, 0);
    // WM_SETREDRAW temporarily clears WS_VISIBLE. Never refresh the separate
    // shadow while paused, or scrolling would hide it and cause another flash.
    if (shapeChanged) shadow_.Update(window_, dpi_, false, RuntimeUiTheme::WindowRadius);
    layingOut_ = false;
    // The composited menu presents its background and all clipped rows together.
    // No intermediate row geometry, font replacement or shadow refresh is painted.
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_NOERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

void FloatingMenuWindow::EnsureFocusVisible(HWND control) noexcept
{
    if (!window_ || layingOut_ || !control || !IsChild(window_, control)
        || !IsWindowVisible(control) || !IsWindowEnabled(control)) return;
    RECT bounds{}; GetWindowRect(control, &bounds);
    MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&bounds), 2);
    int next = scrollOffset_;
    if (bounds.top < bodyViewport_.top) next += bounds.top - bodyViewport_.top;
    else if (bounds.bottom > bodyViewport_.bottom) next += bounds.bottom - bodyViewport_.bottom;
    next = std::clamp(next, 0, scrollMaximum_);
    if (next != scrollOffset_) { scrollOffset_ = next; Layout(); }
}

void FloatingMenuWindow::Paint(HDC dc, const RECT& bounds) noexcept
{
    FloatingToolVisuals::PaintMenu(dc, bounds, dpi_, false);
    const int saved = SaveDC(dc);
    if (!saved) return;
    const auto scale = [this](int value) { return RuntimeUiTheme::Scale(value, dpi_); };
    RECT title{scale(20), scale(16), bounds.right - scale(20), scale(47)};
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RuntimeUiTheme::Text);
    if (titleFont_) SelectObject(dc, titleFont_);
    const wchar_t* caption = mode_ == Mode::DailyNotes ? L"桌面便签" : mode_ == Mode::Settings ? L"设置与隐私" : mode_ == Mode::PresentationStyles ? L"角色表现" : mode_ == Mode::ExperienceHub ? L"小棉 · 隔离体验" : mode_ == Mode::ArcSettings ? L"小棉"
        : mode_ == Mode::Tools ? L"更多与设置" : mode_ == Mode::Interactions ? L"和小棉互动"
        : mode_ == Mode::SceneActions ? L"小棉的小动作" : mode_ == Mode::Moments ? L"心情互动" : L"状态与定时";
    DrawTextW(dc, caption, -1, &title, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (font_) SelectObject(dc, font_);
    SetTextColor(dc, RuntimeUiTheme::MutedText);
    RECT subtitle{title.left, scale(50), title.right, scale(82)};
    wchar_t status[192]{};
    const wchar_t* description = mode_ == Mode::DailyNotes ? L"把一类记录留在桌面，随时查看" : mode_ == Mode::Settings ? (experienceHub_ ? L"隔离仅开放角色 · 其余需正常模式" : L"选择要调整的内容 · Esc 返回") : mode_ == Mode::ExperienceHub ? L"隔离体验 · 本地资料 · 选择要做的事" : mode_ == Mode::ArcSettings ? L"选择要做的事 · Esc 收起"
        : mode_ == Mode::Interactions ? L"表情、动作与此刻的心情"
        : mode_ == Mode::SceneActions ? L"选一个动作 · Esc 返回"
        : mode_ == Mode::Moments ? L"一句暖心话 · 表情回应 · 自动结束" : L"选择现在的陪伴节奏";
    if (mode_ == Mode::Tools)
    {
        swprintf_s(status, L"%s%s%s", resourceStatus_.data(), resourceStatus_[0] ? L" · " : L"", resourcePersisted_ ? L"外观已保存" : L"选择工具或调整设置");
        description = status;
    }
    if (mode_ == Mode::PresentationStyles)
    {
        swprintf_s(status, L"%s", presentationStyleStatus_.data());
        description = status;
    }
    if (mode_ == Mode::States)
    {
        swprintf_s(status, L"%s · %s", companionStatus_.data(), scheduled_ ? schedulePaused_ ? L"定时已暂停" : L"定时运行中" : L"定时未开启");
        description = status;
    }
    if (mode_ == Mode::PresentationStyles)
    {
        subtitle.bottom = scale(67);
        DrawTextW(dc, description, -1, &subtitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        RECT note{title.left, scale(70), title.right, scale(88)};
        const wchar_t* explanation = presentationStyleNotice_[0] ? presentationStyleNotice_.data() : L"选择先应用本次，保存才改变默认。";
        DrawTextW(dc, explanation, -1, &note, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    else
    DrawTextW(dc, description, -1, &subtitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    RestoreDC(dc, saved);
}

void FloatingMenuWindow::PaintInteractionButton(const DRAWITEMSTRUCT& item) noexcept
{
    const int saved = SaveDC(item.hDC);
    if (!saved) return;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
    RECT frame = item.rcItem;
    SetDCBrushColor(item.hDC, RuntimeUiTheme::Background);
    FillRect(item.hDC, &frame, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    InflateRect(&frame, -1, -1);
    const COLORREF fill = disabled ? RuntimeUiTheme::SurfaceDisabled
        : (item.itemState & ODS_SELECTED) ? RuntimeUiTheme::AccentTint
        : hover || focused ? RuntimeUiTheme::SurfaceRaised : RuntimeUiTheme::Surface;
    SetDCBrushColor(item.hDC, fill);
    SetDCPenColor(item.hDC, focused ? RuntimeUiTheme::Focus : RuntimeUiTheme::Border);
    SelectObject(item.hDC, GetStockObject(DC_BRUSH));
    SelectObject(item.hDC, GetStockObject(DC_PEN));
    const int radius = RuntimeUiTheme::Scale(10, dpi_);
    RoundRect(item.hDC, frame.left, frame.top, frame.right, frame.bottom, radius, radius);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, disabled ? RuntimeUiTheme::DisabledText : RuntimeUiTheme::Text);
    if (font_) SelectObject(item.hDC, font_);
    RECT text = frame;
    InflateRect(&text, -RuntimeUiTheme::Scale(12, dpi_), 0);
    wchar_t label[64]{};
    GetWindowTextW(item.hwndItem, label, static_cast<int>(std::size(label)));
    const int index = static_cast<int>(item.CtlID) - 100;
    if (IsHome())
    {
        text.top = frame.top + RuntimeUiTheme::Scale(7, dpi_);
        text.bottom = text.top + RuntimeUiTheme::Scale(22, dpi_);
        DrawTextW(item.hDC, label, -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        text.top = text.bottom + RuntimeUiTheme::Scale(1, dpi_);
        text.bottom = frame.bottom - RuntimeUiTheme::Scale(6, dpi_);
        if (hintFont_) SelectObject(item.hDC, hintFont_);
        SetTextColor(item.hDC, disabled ? RuntimeUiTheme::DisabledText : RuntimeUiTheme::MutedText);
        DrawTextW(item.hDC, HomeDescriptions[index], -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        RestoreDC(item.hDC, saved);
        return;
    }
    const int iconX = frame.left + RuntimeUiTheme::Scale(22, dpi_);
    const int iconY = (frame.top + frame.bottom) / 2;
    const int iconSize = RuntimeUiTheme::Scale(6, dpi_);
    SetDCPenColor(item.hDC, disabled ? RuntimeUiTheme::DisabledText : RuntimeUiTheme::Focus);
    SelectObject(item.hDC, GetStockObject(NULL_BRUSH));
    RoundRect(item.hDC, iconX - iconSize, iconY - iconSize, iconX + iconSize + 1, iconY + iconSize + 1, RuntimeUiTheme::Scale(4, dpi_), RuntimeUiTheme::Scale(4, dpi_));
    MoveToEx(item.hDC, iconX - iconSize + 2, iconY + (index % 3 - 1) * RuntimeUiTheme::Scale(2, dpi_), nullptr);
    LineTo(item.hDC, iconX + iconSize - 1, iconY);
    text.left = frame.left + RuntimeUiTheme::Scale(44, dpi_);
    const wchar_t* shortcut = mode_ == Mode::States ? StateShortcuts[index]
        : mode_ == Mode::Interactions && index == 0 ? L"Ctrl+Alt+4"
        : mode_ == Mode::Interactions && index == 1 ? L"Ctrl+Alt+5"
        : mode_ == Mode::Interactions && index == ButtonCount() - 1 ? L"Esc" : L"";
    if (*shortcut)
    {
        const int shortcutWidth = RuntimeUiTheme::Scale(index == ButtonCount() - 1 ? 38 : 104, dpi_);
        RECT key = text;
        key.left = std::max(key.left, key.right - shortcutWidth);
        SetTextColor(item.hDC, disabled ? RuntimeUiTheme::DisabledText : RuntimeUiTheme::MutedText);
        DrawTextW(item.hDC, shortcut, -1, &key, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        text.right = key.left - RuntimeUiTheme::Scale(8, dpi_);
        SetTextColor(item.hDC, disabled ? RuntimeUiTheme::DisabledText : RuntimeUiTheme::Text);
    }
    DrawTextW(item.hDC, label, -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    RestoreDC(item.hDC, saved);
}

void FloatingMenuWindow::ActivateButton(int index) noexcept
{
    if (index < 0 || index >= ButtonCount()
        || !IsWindowEnabled(buttons_[index])) return;
    activeIndex_ = index;
    if (mode_ == Mode::DailyNotes && index == 3) { ShowMode(experienceHub_ ? Mode::ExperienceHub : Mode::ArcSettings, 7); return; }
    if (IsHome() && index == 8) { ShowInteractions(); return; }
    if (IsHome() && index == 9) { ShowTools(); return; }
    if (mode_ == Mode::Tools)
    {
        if (index == 0) { ShowMode(Mode::Settings); return; }
        if (index == 2) { ShowMode(Mode::PresentationStyles); return; }
        if (index == 6 && !experienceHub_) { Hide(); return; }
        if (index == 7) { ShowMode(experienceHub_ ? Mode::ExperienceHub : Mode::ArcSettings, 9); return; }
    }
    if (mode_ == Mode::Settings && index == 6) { ShowMode(Mode::Tools, 0); return; }
    if (mode_ == Mode::PresentationStyles)
    {
        if (index == 7) { ShowMode(Mode::Tools, 2); return; }
        if (onAction) onAction(PresentationStyleActions[index]);
        return;
    }
    if (mode_ == Mode::Interactions)
    {
        if (index == 3) { ShowMode(Mode::SceneActions); return; }
        if (index == 4) { ShowStates(); return; }
        if (index == (emotionsSupported_ ? 7 : 6)) { ShowMode(Mode::Moments); return; }
        if (index == ButtonCount() - 1) { ShowMode(experienceHub_ ? Mode::ExperienceHub : Mode::ArcSettings, 8); return; }
        if (emotionsSupported_ && index == 5)
        {
            Hide();
            if (onAction) onAction(FloatingMenuAction::Emotions);
            return;
        }
    }
    if (mode_ == Mode::Moments && index == 5) { ShowMode(Mode::Interactions, emotionsSupported_ ? 7 : 6); return; }
    if (mode_ == Mode::States && index == 6) { ShowMode(Mode::Interactions, 4); return; }
    const FloatingMenuAction action = IsHome() ? HomeActions[index] : mode_ == Mode::DailyNotes ? DailyNoteActions[index]
        : mode_ == Mode::Tools ? ToolActions[index]
        : mode_ == Mode::Settings ? SettingsActions[index]
        : mode_ == Mode::SceneActions ? SceneActions[index]
        : mode_ == Mode::States ? StateActions[index]
        : mode_ == Mode::Moments ? MomentActions[index]
        : index == 0 ? FloatingMenuAction::Pat : index == 1 ? FloatingMenuAction::Wave
        : index == 2 ? FloatingMenuAction::Wander : FloatingMenuAction::CharacterSettings;
    if(action==FloatingMenuAction::Daily){ShowDailyNotes();return;}
    Hide(); // Hide before dispatch, so deactivation cannot close the new card.
    if (onAction) onAction(action);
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
        if (!layingOut_) shadow_.Update(window_, dpi_, false, RuntimeUiTheme::WindowRadius);
        break;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && reinterpret_cast<HWND>(lParam) != owner_) Hide();
        return 0;
    case WM_ACTIVATEAPP:
        if (!wParam) Hide();
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_VSCROLL:
    {
        SCROLLINFO scroll{sizeof(SCROLLINFO)};
        scroll.fMask = SIF_TRACKPOS; GetScrollInfo(window_, SB_VERT, &scroll);
        const int previous = scrollOffset_;
        const int line = RuntimeUiTheme::Scale(50, dpi_);
        const int page = std::max(line, static_cast<int>(bodyViewport_.bottom - bodyViewport_.top) - line);
        switch (LOWORD(wParam))
        {
        case SB_LINEUP: scrollOffset_ -= line; break;
        case SB_LINEDOWN: scrollOffset_ += line; break;
        case SB_PAGEUP: scrollOffset_ -= page; break;
        case SB_PAGEDOWN: scrollOffset_ += page; break;
        case SB_TOP: scrollOffset_ = 0; break;
        case SB_BOTTOM: scrollOffset_ = scrollMaximum_; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: scrollOffset_ = scroll.nTrackPos; break;
        default: return 0;
        }
        scrollOffset_ = std::clamp(scrollOffset_, 0, scrollMaximum_);
        if (scrollOffset_ != previous) Layout();
        return 0;
    }
    case WM_MOUSEWHEEL:
    {
        const int previous = scrollOffset_;
        scrollOffset_ = std::clamp(scrollOffset_ - GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA
            * RuntimeUiTheme::Scale(50, dpi_), 0, scrollMaximum_);
        if (scrollOffset_ != previous) Layout();
        return 0;
    }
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
            Paint(reinterpret_cast<HDC>(wParam), client);
        }
        return 0;
    case WM_PAINT:
        {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window_, &paint);
            RECT client{};
            GetClientRect(window_, &client);
            // D2D background and GDI heading share one completed bitmap.
            // Painting either directly can briefly expose a heading-free surface.
            HDC buffer = CreateCompatibleDC(dc);
            HBITMAP bitmap = buffer ? CreateCompatibleBitmap(dc, client.right, client.bottom) : nullptr;
            if (bitmap)
            {
                const auto previous = SelectObject(buffer, bitmap);
                Paint(buffer, client);
                BitBlt(dc, 0, 0, client.right, client.bottom, buffer, 0, 0, SRCCOPY);
                SelectObject(buffer, previous);
                DeleteObject(bitmap);
            }
            else Paint(dc, client);
            if (buffer) DeleteDC(buffer);
            EndPaint(window_, &paint);
        }
        return 0;
    case WM_DRAWITEM:
        RuntimeUiTheme::PaintBufferedButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam),
            [this](const DRAWITEMSTRUCT& item) { PaintInteractionButton(item); });
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED
            && LOWORD(wParam) >= 100
            && LOWORD(wParam) < 100 + ButtonCount())
        {
            ActivateButton(LOWORD(wParam) - 100);
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
