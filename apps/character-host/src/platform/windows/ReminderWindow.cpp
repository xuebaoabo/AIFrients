#include "platform/windows/ReminderWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "diagnostics/LocalProductEvents.h"

#include <Windowsx.h>
#include <algorithm>
#include <stdexcept>

namespace V = FloatingToolVisuals;
namespace
{
constexpr int ListId = 400, InputId = 401, TimeId = 402, ButtonId = 410;
constexpr UINT_PTR RefreshTimer = 1, StatusTimer = 2;
std::wstring Text(HWND control)
{
    const int size = GetWindowTextLengthW(control);
    std::wstring text(static_cast<std::size_t>(size) + 1, L'\0');
    GetWindowTextW(control, text.data(), size + 1);
    text.resize(size);
    return text;
}
const wchar_t* Failure(ReminderOperationFailure failure)
{
    switch (failure)
    {
    case ReminderOperationFailure::ValidationFailed: return L"内容需为 1–120 字，且不含凭据或控制字符。";
    case ReminderOperationFailure::InvalidTime: return L"请选择时间，或填写 HH:mm。";
    case ReminderOperationFailure::PastTime: return L"这个时间已过去，请重新选择。";
    case ReminderOperationFailure::TargetUnavailable: return L"这条提醒已变更，请重新选择。";
    case ReminderOperationFailure::CapacityReached: return L"提醒已满 32 条，请先取消一些。";
    case ReminderOperationFailure::StoreSaveFailed: return L"提醒未能保存，请稍后重试。";
    default: return L"操作未完成，请稍后重试。";
    }
}
}

ReminderWindow::~ReminderWindow() { Destroy(); }

void ReminderWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost)
{
    if (!window_)
    {
        dpi_ = dpi;
        WNDCLASSW type{};
        type.lpfnWndProc = Procedure;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = L"AIFriends.Reminder.F4";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Reminder window registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, type.lpszClassName, L"提醒 · 小棉",
                WS_POPUP | WS_CLIPCHILDREN, 0, 0, V::ReminderWidth, V::ReminderHeight,
                owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Reminder window creation failed");
        try { CreateControls(); }
        catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
    }
    if (!IsVisible())
    {
        dpi_ = dpi;
        FloatingToolStyle::Place(window_, anchor, work, dpi_, V::ReminderWidth, V::ReminderHeight, topmost);
        Layout();
    }
    Refresh();
    if (service_.GetLastLoadStatus() == StoreLoadStatus::Error)
        SetStatus(L"提醒数据暂时无法读取。", true);
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, true);
    SetTimer(window_, RefreshTimer, 1000, nullptr);
    SetForegroundWindow(window_);
    SetFocus(input_);
}

void ReminderWindow::CreateControls()
{
    V::PrepareMemoArt();
    inputBrush_ = CreateSolidBrush(V::InputColor);
    if (!inputBrush_) throw std::runtime_error("Reminder brush unavailable");
    auto control = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id)
    {
        const HWND child = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!child) throw std::runtime_error("Reminder control unavailable");
        return child;
    };
    list_ = control(L"LISTBOX", L"待提醒事项", LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, ListId);
    input_ = control(L"EDIT", L"", ES_AUTOHSCROLL, InputId);
    time_ = control(L"EDIT", L"", ES_AUTOHSCROLL, TimeId);
    for (const HWND child : {list_, input_, time_})
        if (!SetWindowSubclass(child, ControlProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
            throw std::runtime_error("Reminder input routing unavailable");
    SendMessageW(input_, EM_SETLIMITTEXT, MaximumReminderTextCharacters * 2 + 1, 0);
    SendMessageW(time_, EM_SETLIMITTEXT, 6, 0);
    SendMessageW(input_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"提醒内容"));
    SendMessageW(time_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"HH:mm"));
    for (const HWND child : {input_, time_})
        SendMessageW(child, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    constexpr const wchar_t* labels[]{L"关闭", L"创建提醒", L"改期", L"取消提醒", L"10分钟后", L"30分钟后",
        L"1小时后", L"今天", L"明天", L"选择时间"};
    for (int i = 0; i < 10; ++i)
    {
        buttons_[i] = control(L"BUTTON", labels[i], BS_OWNERDRAW, ButtonId + i);
        V::StyleButton(buttons_[i]);
    }
    rail_.Create(window_, list_, false);
}

void ReminderWindow::Hide() noexcept
{
    timePicker_.Hide();
    if (window_)
    {
        if (GetFocus() == input_ || GetFocus() == time_)
        {
            const HIMC context = ImmGetContext(GetFocus());
            if (context)
            {
                ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0);
                ImmReleaseContext(GetFocus(), context);
            }
        }
        KillTimer(window_, RefreshTimer);
        ShowWindow(window_, SW_HIDE);
    }
    shadow_.Update(window_, dpi_, true);
}
void ReminderWindow::Destroy() noexcept
{
    timePicker_.Destroy();
    shadow_.Destroy(); rail_.Destroy();
    if (window_) DestroyWindow(window_);
    if (font_) DeleteObject(font_);
    if (inputBrush_) DeleteObject(inputBrush_);
    font_ = nullptr; inputBrush_ = nullptr;
    window_ = list_ = input_ = time_ = nullptr; buttons_ = {};
    items_.clear(); selectedId_ = 0; choice_ = ReminderTimeChoice::None;
    listWheelRemainder_ = 0;
    status_.clear(); composing_ = false;
}
bool ReminderWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void ReminderWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void ReminderWindow::SetTopmost(bool topmost) noexcept
{
    timePicker_.Hide();
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
}

void ReminderWindow::Layout() noexcept
{
    if (!time_ || !buttons_.back() || layingOut_) return;
    layingOut_ = true;
    timePicker_.Hide();
    RECT client{}; GetClientRect(window_, &client);
    layout_ = V::ArrangeReminder(client.right * 96.0f / dpi_, client.bottom * 96.0f / dpi_);
    const auto previous = font_;
    font_ = FloatingToolStyle::Font(dpi_, 15);
    for (const HWND child : {input_, time_, list_}) SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (previous) DeleteObject(previous);
    auto place = [this](HWND child, D2D1_RECT_F bounds)
    {
        const auto r = V::Pixels(bounds, dpi_);
        MoveWindow(child, r.left, r.top, std::max(1L, r.right - r.left), std::max(1L, r.bottom - r.top), TRUE);
    };
    place(list_, layout_.list); place(input_, layout_.input); place(time_, layout_.timeInput);
    place(buttons_[0], layout_.close); place(buttons_[1], layout_.create);
    place(buttons_[2], layout_.reschedule); place(buttons_[3], layout_.cancel);
    for (int i = 0; i < 5; ++i) place(buttons_[i + 4], layout_.presets[i]);
    place(buttons_[9], layout_.dropdown);
    SendMessageW(list_, LB_SETITEMHEIGHT, 0, RuntimeUiTheme::Scale(static_cast<int>(V::ReminderRowHeight), dpi_));
    rail_.Place(V::Pixels(layout_.listRail, dpi_), dpi_);
    RefreshActions();
    V::ShapeWindow(window_, dpi_, true);
    shadow_.Update(window_, dpi_, true);
    InvalidateRect(window_, nullptr, TRUE);
    layingOut_ = false;
}

void ReminderWindow::Refresh() noexcept
{
    if (!list_) return;
    try
    {
        auto snapshot = service_.GetPendingSnapshot();
        const bool changed = snapshot.size() != items_.size() || !std::equal(snapshot.begin(), snapshot.end(), items_.begin(),
            [](const ReminderItem& a, const ReminderItem& b) { return a.id == b.id && a.text == b.text && a.dueAtFileTime == b.dueAtFileTime; });
        if (changed)
        {
            const auto top = SendMessageW(list_, LB_GETTOPINDEX, 0, 0);
            items_ = std::move(snapshot);
            updating_ = true;
            SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
            SendMessageW(list_, LB_RESETCONTENT, 0, 0);
            int selected = -1;
            for (std::size_t i = 0; i < items_.size(); ++i)
            {
                SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(items_[i].text.c_str()));
                if (items_[i].id == selectedId_) selected = static_cast<int>(i);
            }
            SendMessageW(list_, LB_SETCURSEL, selected, 0);
            SendMessageW(list_, LB_SETTOPINDEX, top, 0);
            if (selected < 0) selectedId_ = 0;
            SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
            updating_ = false;
        }
        InvalidateRect(list_, nullptr, FALSE);
        rail_.Refresh(); RefreshActions();
    }
    catch (...) { updating_ = false; SetStatus(L"提醒列表暂时无法读取。", true); }
}

void ReminderWindow::RefreshActions() noexcept
{
    const auto state = service_.GetLastLoadStatus();
    const bool writable = state == StoreLoadStatus::Loaded || state == StoreLoadStatus::Missing;
    EnableWindow(buttons_[1], writable);
    EnableWindow(buttons_[2], writable && selectedId_ != 0);
    EnableWindow(buttons_[3], writable && selectedId_ != 0);
    ShowWindow(buttons_[2], selectedId_ ? SW_SHOWNA : SW_HIDE);
    ShowWindow(buttons_[3], selectedId_ ? SW_SHOWNA : SW_HIDE);
    auto create = layout_.create;
    if (!selectedId_) create.right = layout_.cancel.right;
    const auto bounds = V::Pixels(create, dpi_);
    RECT current{};
    GetClientRect(buttons_[1], &current);
    if (current.right != bounds.right - bounds.left || current.bottom != bounds.bottom - bounds.top)
        SetWindowPos(buttons_[1], nullptr, 0, 0, std::max(1L, bounds.right - bounds.left),
            std::max(1L, bounds.bottom - bounds.top), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    for (int i = 4; i < 9; ++i) InvalidateRect(buttons_[i], nullptr, FALSE);
}

void ReminderWindow::SetStatus(std::wstring_view status, bool error) noexcept
{
    status_ = status; error_ = error;
    if (!window_) return;
    KillTimer(window_, StatusTimer);
    if (!status.empty() && !error) SetTimer(window_, StatusTimer, 3500, nullptr);
    const auto rect = V::Pixels(layout_.footer, dpi_);
    InvalidateRect(window_, &rect, FALSE);
}

void ReminderWindow::SelectReminder()
{
    const auto index = SendMessageW(list_, LB_GETCURSEL, 0, 0);
    if (index < 0 || static_cast<std::size_t>(index) >= items_.size()) return;
    selectedId_ = items_[index].id;
    updating_ = true;
    SetWindowTextW(input_, items_[index].text.c_str());
    SetWindowTextW(time_, L"");
    updating_ = false;
    choice_ = ReminderTimeChoice::None;
    SetStatus({}); RefreshActions();
}

void ReminderWindow::ChooseTime()
{
    if (timePicker_.IsVisible()) { timePicker_.Hide(true); return; }
    auto anchor = V::Pixels(layout_.timeFrame, dpi_);
    MapWindowPoints(window_, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
    timePicker_.Show(window_, time_, anchor, dpi_);
}

void ReminderWindow::Execute(V::ReminderButton action)
{
    if (action == V::ReminderButton::Cancel && !selectedId_) return;
    auto due = std::uint64_t{};
    if (action != V::ReminderButton::Cancel)
    {
        due = ResolveReminderTime(choice_, Text(time_), GetCurrentReminderUtcFileTime());
        if (!due) { SetStatus(Failure(ReminderOperationFailure::InvalidTime), true); return; }
    }
    if (action == V::ReminderButton::Reschedule)
    {
        const auto found = std::find_if(items_.begin(), items_.end(), [this](const ReminderItem& item) { return item.id == selectedId_; });
        if (found != items_.end() && TrimReminderText(Text(input_)) != found->text)
        {
            SetStatus(L"改期只调整时间；新内容请创建提醒。", true);
            return;
        }
    }
    const auto result = action == V::ReminderButton::Create ? service_.CreateDirect(Text(input_), due)
        : action == V::ReminderButton::Reschedule ? service_.RescheduleDirect(selectedId_, due)
        : service_.CancelDirect(selectedId_);
    if (!result.success) { SetStatus(Failure(result.failure), true); Refresh(); return; }
    LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction, ProductEventSource::Reminder,
        action == V::ReminderButton::Create ? ProductEventAction::Created
            : action == V::ReminderButton::Reschedule ? ProductEventAction::Rescheduled : ProductEventAction::Cancelled);
    selectedId_ = 0; choice_ = ReminderTimeChoice::None;
    updating_ = true;
    SetWindowTextW(input_, L""); SetWindowTextW(time_, L"");
    updating_ = false;
    Refresh();
    SetStatus({});
    SetFocus(input_);
}

bool ReminderWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (timePicker_.PreTranslateMessage(message)) return true;
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.hwnd == time_ && ((message.message == WM_KEYDOWN && message.wParam == VK_F4)
        || (message.message == WM_SYSKEYDOWN && message.wParam == VK_DOWN)))
    {
        try { ChooseTime(); }
        catch (...) { SetStatus(L"时间选择暂时无法打开。", true); }
        return true;
    }
    if (message.message == WM_KEYDOWN)
    {
        if (composing_ || FloatingToolStyle::ImeActive(message.hwnd)) return false;
        if (message.wParam == VK_ESCAPE) { Hide(); return true; }
        if (message.wParam == VK_RETURN)
        {
            const auto found = std::find(buttons_.begin(), buttons_.end(), message.hwnd);
            SendMessageW(found == buttons_.end() ? buttons_[1] : *found, BM_CLICK, 0, 0);
            return true;
        }
    }
    return IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
}

void ReminderWindow::Paint(HDC dc) noexcept
{
    RECT r{}; GetClientRect(window_, &r);
    V::PaintReminder(dc, r, dpi_, layout_, status_, error_, GetFocus() == input_, GetFocus() == time_);
}
void ReminderWindow::DrawRow(const DRAWITEMSTRUCT& item) noexcept
{
    if (item.itemID >= items_.size()) return;
    try
    {
        const auto& reminder = items_[item.itemID];
        const auto now = GetCurrentReminderUtcFileTime();
        auto due = FormatReminderDue(reminder.dueAtFileTime, now);
        if (reminder.dueAtFileTime > now && reminder.dueAtFileTime - now <= 60 * 600000000ULL)
            due = std::to_wstring((reminder.dueAtFileTime - now + 599999999) / 600000000) + L"分钟后";
        V::PaintReminderRow(item, dpi_, layout_, reminder.text, due);
    }
    catch (...) {}
}

LRESULT CALLBACK ReminderWindow::ControlProcedure(HWND window, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto* self = reinterpret_cast<ReminderWindow*>(data);
    if (window == self->list_ && message == WM_MOUSEWHEEL)
    {
        FloatingToolStyle::ScrollListWheel(window, wParam, self->listWheelRemainder_);
        self->rail_.Refresh();
        return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, ControlProcedure, id);
    if (message == WM_IME_STARTCOMPOSITION) self->composing_ = true;
    if (message == WM_IME_ENDCOMPOSITION) self->composing_ = false;
    if ((window == self->input_ || window == self->time_) && (message == WM_SETFOCUS || message == WM_KILLFOCUS))
    {
        const auto r = V::Pixels(window == self->input_ ? self->layout_.inputFrame : self->layout_.timeFrame, self->dpi_);
        InvalidateRect(self->window_, &r, FALSE);
    }
    const auto result = DefSubclassProc(window, message, wParam, lParam);
    if (window != self->list_ && (message == WM_PAINT || message == WM_PRINTCLIENT)
        && GetWindowTextLengthW(window) == 0 && !self->composing_)
    {
        const bool focused = GetFocus() == window;
        if (focused && message == WM_PAINT) HideCaret(window);
        const HDC dc = message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : GetDC(window);
        const int saved = SaveDC(dc);
        RECT r{}; GetClientRect(window, &r);
        FillRect(dc, &r, self->inputBrush_);
        SelectObject(dc, self->font_);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(105, 119, 107));
        DrawTextW(dc, window == self->time_ ? L"HH:mm" : L"提醒内容", -1, &r,
            DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        if (saved) RestoreDC(dc, saved);
        if (message != WM_PRINTCLIENT) ReleaseDC(window, dc);
        if (focused && message == WM_PAINT) ShowCaret(window);
    }
    if (window == self->list_)
    {
        if (message == WM_PAINT || message == WM_PRINTCLIENT)
        {
            RECT r{}; GetClientRect(window, &r);
            const auto top = SendMessageW(window, LB_GETTOPINDEX, 0, 0);
            const auto count = SendMessageW(window, LB_GETCOUNT, 0, 0);
            const auto row = SendMessageW(window, LB_GETITEMHEIGHT, 0, 0);
            r.top = static_cast<LONG>(std::clamp((count - top) * row, LRESULT{0}, static_cast<LRESULT>(r.bottom)));
            if (r.top < r.bottom)
            {
                HDC dc = message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : GetDC(window);
                V::PaintReminderPaper(window, dc, r, self->dpi_, self->layout_);
                if (count == 0)
                {
                    const int saved = SaveDC(dc);
                    SelectObject(dc, self->font_);
                    SetBkMode(dc, TRANSPARENT);
                    SetTextColor(dc, RGB(105, 119, 107));
                    DrawTextW(dc, self->service_.GetLastLoadStatus() == StoreLoadStatus::Error
                        ? L"提醒暂不可用" : L"暂无提醒", -1, &r,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                    if (saved) RestoreDC(dc, saved);
                }
                if (message != WM_PRINTCLIENT) ReleaseDC(window, dc);
            }
        }
        if (message == WM_MOUSEWHEEL || message == WM_KEYUP || message == WM_LBUTTONUP) self->rail_.Refresh();
    }
    return result;
}

LRESULT CALLBACK ReminderWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<ReminderWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<ReminderWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    LRESULT result = 0;
    try { result = self->Handle(message, wParam, lParam); }
    catch (...) { self->SetStatus(L"操作未完成，请稍后重试。", true); }
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window_ = nullptr;
    }
    return result;
}

LRESULT ReminderWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: Hide(); return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_WINDOWPOSCHANGED:
        if ((reinterpret_cast<WINDOWPOS*>(lParam)->flags & (SWP_NOMOVE | SWP_NOSIZE)) != (SWP_NOMOVE | SWP_NOSIZE))
            timePicker_.Hide();
        shadow_.Update(window_, dpi_, true);
        break;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE: ClampToWorkArea(); return 0;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        {
            const auto& r = *reinterpret_cast<RECT*>(lParam);
            SetWindowPos(window_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ClampToWorkArea(); Layout(); return 0;
    case WM_NCHITTEST:
        {
            POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(window_, &p);
            const auto close = V::Pixels(layout_.close, dpi_);
            if (PtInRect(&close, p)) return HTCLIENT;
            if (p.y < RuntimeUiTheme::Scale(60, dpi_)) return HTCAPTION;
        }
        return HTCLIENT;
    case WM_TIMER:
        if (wParam == RefreshTimer) Refresh();
        else if (wParam == StatusTimer) SetStatus({});
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: Paint(reinterpret_cast<HDC>(wParam)); return 0;
    case WM_PAINT:
        {
            PAINTSTRUCT paint{}; HDC dc = BeginPaint(window_, &paint);
            Paint(dc); EndPaint(window_, &paint);
        }
        return 0;
    case WM_MEASUREITEM:
        reinterpret_cast<MEASUREITEMSTRUCT*>(lParam)->itemHeight = RuntimeUiTheme::Scale(static_cast<int>(V::ReminderRowHeight), dpi_);
        return TRUE;
    case WM_DRAWITEM:
        if (wParam == ListId) DrawRow(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        else if (wParam >= ButtonId && wParam < ButtonId + 10)
            V::PaintReminderButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), dpi_, layout_,
                static_cast<V::ReminderButton>(wParam - ButtonId),
                wParam >= ButtonId + 4 && wParam <= ButtonId + 8
                    && static_cast<int>(choice_) == static_cast<int>(wParam - ButtonId - 3));
        return TRUE;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORLISTBOX:
        SetTextColor(reinterpret_cast<HDC>(wParam), V::InkColor);
        SetBkColor(reinterpret_cast<HDC>(wParam), V::InputColor);
        return reinterpret_cast<LRESULT>(inputBrush_);
    case WM_COMMAND:
        if (updating_) return 0;
        if (HIWORD(wParam) == EN_CHANGE)
        {
            if (LOWORD(wParam) == TimeId && !Text(time_).empty())
            {
                if (choice_ != ReminderTimeChoice::Tomorrow) choice_ = ReminderTimeChoice::Today;
                RefreshActions();
            }
            SetStatus({});
        }
        else if (HIWORD(wParam) == EN_MAXTEXT) SetStatus(L"输入过长，请核对并缩短内容。", true);
        else if (LOWORD(wParam) == ListId && HIWORD(wParam) == LBN_SELCHANGE) SelectReminder();
        else if (HIWORD(wParam) == BN_CLICKED && LOWORD(wParam) >= ButtonId && LOWORD(wParam) < ButtonId + 10)
        {
            const int index = LOWORD(wParam) - ButtonId;
            if (index == 0) Hide();
            else if (index <= 3) Execute(static_cast<V::ReminderButton>(index));
            else if (index == 9) ChooseTime();
            else
            {
                choice_ = static_cast<ReminderTimeChoice>(index - 3);
                if (index <= 6)
                {
                    updating_ = true; SetWindowTextW(time_, L""); updating_ = false;
                }
                else SetFocus(time_);
                SetStatus({}); RefreshActions();
            }
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
