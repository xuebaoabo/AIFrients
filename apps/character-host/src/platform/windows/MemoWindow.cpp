#include "platform/windows/MemoWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "diagnostics/LocalProductEvents.h"

#include <algorithm>
#include <Windowsx.h>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <stdexcept>
#include <utility>

namespace
{
constexpr int ListId = 200;
constexpr int InputId = 201;
constexpr int CloseId = 210;
constexpr int NewId = 211;
constexpr int DeleteId = 212;
constexpr int SaveId = 213;
constexpr int TodoId = 214;
constexpr UINT_PTR StatusTimerId = 302;
}

MemoWindow::~MemoWindow() { Destroy(); }

void MemoWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost)
{
    if (!window_)
    {
        WNDCLASSW type{};
        type.lpfnWndProc = Procedure;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = L"AIFriends.Memo.F1";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Memo window registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT,
                type.lpszClassName, service_.IsTodo() ? L"待办 · 小棉" : L"备忘录 · 小棉",
                WS_POPUP | WS_CLIPCHILDREN | WS_VSCROLL,
                0, 0, FloatingToolVisuals::MemoWidth, FloatingToolVisuals::MemoHeight,
                owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Memo window creation failed");
        try { CreateControls(); }
        catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
    }
    if (!IsVisible())
    {
        dpi_ = dpi;
        FloatingToolStyle::Place(window_, anchor, work, dpi,
            FloatingToolVisuals::MemoWidth, FloatingToolVisuals::MemoHeight, topmost);
        Layout();
    }
    RefreshList();
    RefreshActions();
    if (!service_.CanWrite()) SetStatus(service_.Error());
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, true);
    SetForegroundWindow(window_);
    SetFocus(input_);
    EnsureFocusVisible();
}

void MemoWindow::CreateControls()
{
    FloatingToolVisuals::PrepareMemoArt();
    paperBrush_ = CreateSolidBrush(FloatingToolStyle::Paper);
    inputBrush_ = CreateSolidBrush(FloatingToolStyle::Surface);
    auto control = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id)
    {
        HWND result = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        if (!result) throw std::runtime_error("Memo control creation failed");
        if (std::wstring_view(type) == L"BUTTON") FloatingToolVisuals::StyleButton(result);
        return result;
    };
    buttons_[0] = control(L"BUTTON", L"×", WS_TABSTOP | BS_OWNERDRAW, CloseId);
    buttons_[1] = control(L"BUTTON", L"新建", WS_TABSTOP | BS_OWNERDRAW, NewId);
    buttons_[2] = control(L"BUTTON", L"删除", WS_TABSTOP | BS_OWNERDRAW, DeleteId);
    list_ = control(L"LISTBOX", service_.IsTodo() ? L"待办（空格切换完成状态）" : L"已保存的备忘录", WS_TABSTOP
        | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, ListId);
    emptyState_ = control(L"STATIC", L"还没有备忘录。\n在下面记下第一件小事吧。", SS_OWNERDRAW, 204);
    mode_ = control(L"STATIC", L"", SS_OWNERDRAW, 202);
    input_ = control(L"EDIT", L"", WS_TABSTOP
        | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL, InputId);
    if (!SetWindowSubclass(input_, InputProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
        throw std::runtime_error("Memo IME routing unavailable");
    if (!SetWindowSubclass(list_, ListProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
        throw std::runtime_error("Memo list drawing routing unavailable");
    inputRail_.Create(window_, input_, true);
    listRail_.Create(window_, list_, false);
    // One extra character makes a length overflow visible instead of silently saving a truncated paste.
    SendMessageW(input_, EM_SETLIMITTEXT, MaximumMemoCharacters + 1, 0);
    SendMessageW(input_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    buttons_[3] = control(L"BUTTON", L"保存", WS_TABSTOP | BS_OWNERDRAW, SaveId);
    buttons_[4] = control(L"BUTTON", service_.IsTodo() ? L"标记完成" : L"存成待办（保留备忘录）",
        WS_TABSTOP | BS_OWNERDRAW, TodoId);
    status_ = control(L"STATIC", L"", SS_OWNERDRAW, 203);
    SetStatus(L"小事也值得被记住。草稿仅在本次运行中保留。" );
}

void MemoWindow::CompleteComposition() noexcept
{
    // The two notebooks can share the thread's default input context. A hidden
    // page must not complete another page's (or the chat editor's) composition.
    if (!input_ || (!imeComposing_ && GetFocus() != input_)) return;
    const HIMC context = ImmGetContext(input_);
    if (context)
    {
        ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0);
        ImmReleaseContext(input_, context);
    }
}

void MemoWindow::Hide() noexcept
{
    if (pressedTodo_ >= 0)
    {
        pressedTodo_ = -1;
        if (GetCapture() == list_) ReleaseCapture();
    }
    CompleteComposition();
    if (window_) ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, true);
}
bool MemoWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void MemoWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void MemoWindow::SetTopmost(bool topmost) noexcept
{
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void MemoWindow::Destroy() noexcept
{
    onCopyToTodo = {};
    shadow_.Destroy();
    inputRail_.Destroy();
    listRail_.Destroy();
    if (window_) DestroyWindow(window_);
    if (font_) DeleteObject(font_);
    if (paperBrush_) DeleteObject(paperBrush_);
    if (inputBrush_) DeleteObject(inputBrush_);
    font_ = nullptr;
    paperBrush_ = inputBrush_ = nullptr;
    list_ = emptyState_ = input_ = status_ = mode_ = nullptr;
    buttons_ = {};
}

void MemoWindow::DiscardForReset() noexcept
{
    service_.StopAndClear();
    if (input_)
    {
        const HIMC context = ImmGetContext(input_);
        if (context)
        {
            ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            ImmReleaseContext(input_, context);
        }
    }
    imeComposing_ = false;
    editingId_.clear();
    draft_.clear();
    original_.clear();
    updating_ = true;
    if (input_) SetWindowTextW(input_, L"");
    if (list_) SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    updating_ = false;
    Hide();
    RefreshActions();
}

void MemoWindow::SetStatus(std::wstring text, bool information) noexcept
{
    if (!status_) return;
    KillTimer(window_, StatusTimerId);
    // Mode and subtitle already convey these hints; no permanent toolbar/status
    // rows are allocated for them in the reference notebook.
    if (text.starts_with(L"小事也值得") || text.starts_with(L"新建一条")
        || text.starts_with(L"正在编辑")) text.clear();
    statusError_ = !information && !text.empty() && text != L"已保存到本机。" && text != L"已删除。";
    statusLines_ = text.empty() ? 0 : statusError_ || text.size() > 25 ? 3 : 1;
    SetWindowTextW(status_, text.c_str());
    ShowWindow(status_, text.empty() ? SW_HIDE : SW_SHOWNA);
    if (!text.empty() && !statusError_) SetTimer(window_, StatusTimerId, text.size() > 25 ? 6500 : 3500, nullptr);
    Layout();
}

void MemoWindow::Layout() noexcept
{
    if (!window_ || !input_ || !status_ || layingOut_) return;
    layingOut_ = true;
    const HFONT previous = font_;
    font_ = FloatingToolStyle::Font(dpi_, static_cast<int>(FloatingToolVisuals::BodyFontSize));
    SendMessageW(input_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (previous) DeleteObject(previous);
    auto s = [this](float value) { return static_cast<int>(std::lround(value * dpi_ / 96.0f)); };
    RECT client{};
    GetClientRect(window_, &client);
    const float viewportHeight = client.bottom * 96.0f / dpi_;
    const auto requested = FloatingToolVisuals::ArrangeMemo(client.right * 96.0f / dpi_,
        viewportHeight, expandedInput_, statusLines_, 0);
    const int height = std::max(static_cast<int>(client.bottom), s(requested.contentHeight));
    scrollMaximum_ = std::max(0, height - static_cast<int>(client.bottom));
    scrollOffset_ = std::clamp(scrollOffset_, 0, scrollMaximum_);
    SCROLLINFO scroll{sizeof(SCROLLINFO)};
    scroll.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    scroll.nMax = height - 1;
    scroll.nPage = static_cast<UINT>(client.bottom);
    scroll.nPos = scrollOffset_;
    SetScrollInfo(window_, SB_VERT, &scroll, TRUE);
    GetClientRect(window_, &client);
    layout_ = FloatingToolVisuals::ArrangeMemo(client.right * 96.0f / dpi_,
        viewportHeight, expandedInput_, statusLines_, scrollOffset_ * 96.0f / dpi_);
    layout_.todoPage = service_.IsTodo();
    const int selected = service_.Find(editingId_);
    layout_.hasSelection = selected >= 0;
    layout_.selectedCompleted = selected >= 0 && service_.At(selected).completed;
    auto place = [this](HWND child, D2D1_RECT_F rectangle)
    {
        const RECT r = FloatingToolVisuals::Pixels(rectangle, dpi_);
        MoveWindow(child, r.left, r.top, std::max(1L, r.right - r.left),
            std::max(1L, r.bottom - r.top), TRUE);
    };
    place(buttons_[0], layout_.close);
    place(buttons_[1], layout_.newButton);
    place(buttons_[2], layout_.deleteButton);
    place(list_, layout_.list);
    place(emptyState_, layout_.list);
    SendMessageW(list_, LB_SETITEMHEIGHT, 0, s(FloatingToolVisuals::RowHeight));
    place(mode_, layout_.mode);
    place(input_, layout_.input);
    place(buttons_[3], layout_.save);
    place(buttons_[4], layout_.todo);
    place(status_, layout_.status);
    inputRail_.Place(FloatingToolVisuals::Pixels(layout_.inputRail, dpi_), dpi_);
    listRail_.Place(FloatingToolVisuals::Pixels(layout_.listRail, dpi_), dpi_);
    FloatingToolVisuals::ShapeWindow(window_, dpi_, true);
    shadow_.Update(window_, dpi_, true);
    InvalidateRect(window_, nullptr, TRUE);
    layingOut_ = false;
}

void MemoWindow::EnsureFocusVisible() noexcept
{
    const HWND focus = GetFocus();
    if (!scrollMaximum_ || !IsChild(window_, focus)) return;
    RECT focused{}, client{};
    GetWindowRect(focus, &focused);
    MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&focused), 2);
    GetClientRect(window_, &client);
    if (focused.top < 0) scrollOffset_ += focused.top;
    else if (focused.bottom > client.bottom) scrollOffset_ += focused.bottom - client.bottom;
    Layout();
}

void MemoWindow::RefreshActions() noexcept
{
    if (!window_) return;
    const bool writable = service_.CanWrite();
    EnableWindow(input_, writable);
    EnableWindow(buttons_[1], writable);
    EnableWindow(buttons_[2], writable && !editingId_.empty() && !IsBusy());
    EnableWindow(buttons_[3], writable && Dirty() && !IsBusy());
    const int selected = service_.Find(editingId_);
    layout_.hasSelection = selected >= 0;
    layout_.selectedCompleted = selected >= 0 && service_.At(selected).completed;
    EnableWindow(buttons_[4], writable && !IsBusy() && (service_.IsTodo()
        ? selected >= 0 : onCopyToTodo && IsValidMemoText(draft_)));
    SetWindowTextW(buttons_[4], service_.IsTodo()
        ? layout_.selectedCompleted ? L"恢复待办" : L"标记完成"
        : L"存成待办（保留备忘录）");
    const wchar_t* label = editingId_.empty()
        ? Dirty() ? L"未保存草稿" : L""
        : Dirty() ? L"编辑 · 未保存" : service_.IsTodo()
            ? layout_.selectedCompleted ? L"编辑已完成待办" : L"编辑待办"
            : L"编辑已有备忘录";
    SetWindowTextW(mode_, label);
    SetWindowTextW(buttons_[3], editingId_.empty() ? L"保存" : L"保存修改");
    ShowWindow(buttons_[1], editingId_.empty() && !Dirty() ? SW_HIDE : SW_SHOWNA);
    ShowWindow(buttons_[2], editingId_.empty() ? SW_HIDE : SW_SHOWNA);
    const bool expanded = SendMessageW(input_, EM_GETLINECOUNT, 0, 0) > 1
        || draft_.find_first_of(L"\r\n") != std::wstring::npos;
    if (expandedInput_ != expanded)
    {
        expandedInput_ = expanded;
        Layout();
    }
    inputRail_.Refresh();
}

void MemoWindow::RestoreSelection() noexcept
{
    SendMessageW(list_, LB_SETCURSEL, service_.Find(editingId_), 0);
}

void MemoWindow::RefreshList()
{
    if (!list_) return;
    const LRESULT top = SendMessageW(list_, LB_GETTOPINDEX, 0, 0);
    const bool empty = service_.Count() == 0;
    SetWindowTextW(emptyState_, service_.CanWrite()
        ? service_.IsTodo() ? L"还没有待办。\n在下面写下要做的第一件事吧。" : L"还没有备忘录。\n在下面记下第一件小事吧。"
        : service_.IsTodo() ? L"待办暂时无法读取。\n原文件已保留，当前禁止写入。"
            : L"备忘录暂时无法读取。\n原文件已保留，当前禁止写入。" );
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    for (std::size_t index = 0; index < service_.Count(); ++index)
    {
        const auto item = service_.At(index);
        // Native list text supplies completion state to accessibility clients;
        // the visible row still uses the original text via owner drawing.
        const std::wstring accessible = service_.IsTodo()
            ? (item.completed ? L"已完成：" : L"未完成：") + item.text : item.text;
        SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(accessible.c_str()));
    }
    RestoreSelection();
    SendMessageW(list_, LB_SETTOPINDEX, top, 0);
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    // WM_SETREDRAW(TRUE) restores WS_VISIBLE, so apply the empty state afterwards.
    ShowWindow(list_, empty ? SW_HIDE : SW_SHOWNA);
    ShowWindow(emptyState_, empty ? SW_SHOWNA : SW_HIDE);
    listRail_.Refresh();
    InvalidateRect(list_, nullptr, TRUE);
    InvalidateRect(window_, nullptr, TRUE);
}

bool MemoWindow::SaveDraft() noexcept
{
    if (saving_ || !Dirty()) return !Dirty();
    saving_ = true;
    RefreshActions();
    const bool saved = service_.Save(editingId_, draft_);
    if (saved)
    {
        LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
            service_.IsTodo() ? ProductEventSource::Todo : ProductEventSource::Memo, ProductEventAction::Saved);
        if (editingId_.empty())
        {
            draft_.clear();
            original_.clear();
            updating_ = true;
            SetWindowTextW(input_, L"");
            updating_ = false;
        }
        else original_ = draft_;
        RefreshList();
        SetStatus(L"已保存到本机。" );
    }
    else SetStatus(service_.Error());
    saving_ = false;
    RefreshActions();
    return saved;
}

bool MemoWindow::ProtectDraft() noexcept
{
    CompleteComposition();
    if (!Dirty()) return true;
    if (IsBusy()) return false;
    prompting_ = true;
    const int choice = MessageBoxW(window_,
        service_.IsTodo()
            ? L"有尚未保存的待办内容。\n\n是：保存后继续\n否：放弃草稿\n取消：留在当前内容"
            : L"有尚未保存的备忘录内容。\n\n是：保存后继续\n否：放弃草稿\n取消：留在当前内容",
        L"保留这段小事吗？", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    prompting_ = false;
    if (choice == IDYES) return SaveDraft();
    if (choice != IDNO) return false;
    draft_ = original_;
    updating_ = true;
    SetWindowTextW(input_, draft_.c_str());
    updating_ = false;
    RefreshActions();
    return true;
}

bool MemoWindow::ConfirmExit() noexcept
{
    if (IsBusy()) return false;
    CompleteComposition();
    if (!Dirty()) return true;
    ClampToWorkArea();
    ShowWindow(window_, SW_SHOW);
    SetForegroundWindow(window_);
    SetFocus(input_);
    return ProtectDraft();
}

void MemoWindow::SelectMemo(std::wstring id)
{
    if (id == editingId_ && !id.empty()) return;
    if (!ProtectDraft()) { RestoreSelection(); return; }
    const int found = service_.Find(id);
    if (!id.empty() && found < 0) { RestoreSelection(); return; }
    editingId_ = std::move(id);
    draft_ = found < 0 ? L"" : service_.At(found).text;
    original_ = draft_;
    updating_ = true;
    SetWindowTextW(input_, draft_.c_str());
    SendMessageW(input_, EM_SETSEL, 0, 0);
    updating_ = false;
    RestoreSelection();
    RefreshActions();
    SetStatus(editingId_.empty() ? service_.IsTodo() ? L"新建一条待办。" : L"新建一条备忘录。"
        : L"正在编辑原记录；保存修改不会新增一条。" );
    SetFocus(input_);
}

void MemoWindow::DeleteSelected() noexcept
{
    if (editingId_.empty() || IsBusy()) return;
    prompting_ = true;
    const int choice = MessageBoxW(window_,
        service_.IsTodo()
            ? L"删除这条待办？该条记录尚未保存的修改也会被丢弃。来源备忘录不受影响。此操作不可撤销。"
            : L"删除这条备忘录？该条记录尚未保存的修改也会被丢弃。已生成的待办不受影响。此操作不可撤销。",
        L"确认删除", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    prompting_ = false;
    if (choice != IDYES) return;
    if (!service_.Delete(editingId_)) { SetStatus(service_.Error()); return; }
    LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
        service_.IsTodo() ? ProductEventSource::Todo : ProductEventSource::Memo, ProductEventAction::Deleted);
    editingId_.clear();
    draft_.clear();
    original_.clear();
    updating_ = true;
    SetWindowTextW(input_, L"");
    updating_ = false;
    RefreshList();
    RefreshActions();
    SetStatus(L"已删除。" );
}

bool MemoWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN)
    {
        if (imeComposing_ || FloatingToolStyle::ImeActive(input_)) return false;
        if (message.wParam == VK_ESCAPE) { Hide(); return true; }
        if (message.wParam == 'S' && (GetKeyState(VK_CONTROL) & 0x8000))
        {
            static_cast<void>(SaveDraft());
            return true;
        }
        if (service_.IsTodo() && message.hwnd == list_ && message.wParam == VK_SPACE)
        {
            // One physical key press means one state change, including held keys.
            if (!(message.lParam & (static_cast<LPARAM>(1) << 30))) ToggleTodo(editingId_);
            return true;
        }
        // Plain Enter stays a newline inside the native multiline edit.
        if (message.hwnd == input_ && message.wParam == VK_RETURN) return false;
        if (message.wParam == VK_RETURN)
        {
            if (message.hwnd == list_) SetFocus(input_);
            else if (std::find(buttons_.begin(), buttons_.end(), message.hwnd) != buttons_.end())
                SendMessageW(message.hwnd, BM_CLICK, 0, 0);
            return true;
        }
    }
    const bool handled = IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
    if (handled && message.message == WM_KEYDOWN && message.wParam == VK_TAB) EnsureFocusVisible();
    return handled;
}

void MemoWindow::ToggleTodo(std::wstring_view id) noexcept
{
    if (!service_.IsTodo() || !service_.CanWrite() || IsBusy()) return;
    CompleteComposition();
    const int index = service_.Find(id);
    if (index < 0) return;
    const bool completed = !service_.At(index).completed;
    saving_ = true;
    RefreshActions();
    const bool saved = service_.SetCompleted(id, completed);
    saving_ = false;
    if (saved)
    {
        // Only completion metadata changed. Never reload or save the text draft.
        LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction, ProductEventSource::Todo,
            completed ? ProductEventAction::Completed : ProductEventAction::Restored);
        RefreshList();
        SetStatus(completed ? L"已完成。" : L"已恢复为未完成。", true);
    }
    else SetStatus(service_.Error());
    RefreshActions();
}

void MemoWindow::CopyToTodo() noexcept
{
    if (service_.IsTodo() || IsBusy() || !onCopyToTodo || !service_.CanWrite()) return;
    CompleteComposition();
    saving_ = true;
    RefreshActions();
    try
    {
        auto result = onCopyToTodo(editingId_, draft_);
        if (result.success && result.memoSaved)
            LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
                ProductEventSource::Todo, ProductEventAction::Copied);
        if (result.memoSaved)
        {
            editingId_.swap(result.memoId);
            original_ = draft_;
            RefreshList();
        }
        // Keep the current editor and its text visible on success and failure.
        SetStatus(std::move(result.message), result.success);
    }
    catch (...) { SetStatus(L"转换未完成，输入仍保留，请重试。"); }
    saving_ = false;
    RefreshActions();
}

int MemoWindow::TodoCheckAt(LPARAM position) const noexcept
{
    if (!service_.IsTodo()) return -1;
    const auto& target = FloatingToolVisuals::RowMarkerHitArea;
    const float x = GET_X_LPARAM(position) * 96.0f / dpi_;
    if (x < target.left || x > target.right) return -1;
    const LRESULT hit = SendMessageW(list_, LB_ITEMFROMPOINT, 0, position);
    if (HIWORD(hit) || LOWORD(hit) >= service_.Count()) return -1;
    RECT row{};
    if (SendMessageW(list_, LB_GETITEMRECT, LOWORD(hit), reinterpret_cast<LPARAM>(&row)) == LB_ERR) return -1;
    const float y = (GET_Y_LPARAM(position) - row.top) * 96.0f / dpi_;
    return y >= target.top && y <= target.bottom ? LOWORD(hit) : -1;
}

LRESULT CALLBACK MemoWindow::InputProcedure(HWND window, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData)
{
    auto* self = reinterpret_cast<MemoWindow*>(referenceData);
    if (message == WM_IME_STARTCOMPOSITION) self->imeComposing_ = true;
    if (message == WM_IME_ENDCOMPOSITION) self->imeComposing_ = false;
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, InputProcedure, subclassId);
    if (message == WM_MOUSEWHEEL)
    {
        SendMessageW(window, EM_LINESCROLL, 0, -GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * 3);
        self->inputRail_.Refresh();
        return 0;
    }
    const auto result = DefSubclassProc(window, message, wParam, lParam);
    if ((message == WM_PAINT || message == WM_PRINTCLIENT) && GetWindowTextLengthW(window) == 0 && !self->imeComposing_)
    {
        const bool focused = GetFocus() == window;
        if (focused && message == WM_PAINT) HideCaret(window);
        HDC dc = message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : GetDC(window);
        FloatingToolVisuals::PaintInputPlaceholder(window, dc, self->dpi_, self->service_.IsTodo());
        if (message != WM_PRINTCLIENT) ReleaseDC(window, dc);
        if (focused && message == WM_PAINT) ShowCaret(window);
    }
    if (message == WM_KEYUP || message == WM_LBUTTONUP || message == WM_IME_ENDCOMPOSITION)
        self->inputRail_.Refresh();
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS)
        InvalidateRect(self->window_, nullptr, FALSE);
    return result;
}

LRESULT CALLBACK MemoWindow::ListProcedure(HWND window, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData)
{
    auto* self = reinterpret_cast<MemoWindow*>(referenceData);
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, ListProcedure, subclassId);
    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK)
    {
        const int index = self->TodoCheckAt(lParam);
        if (index >= 0)
        {
            if (!self->service_.CanWrite() || self->IsBusy()) return 0;
            self->CompleteComposition();
            self->pressedTodo_ = index;
            SetFocus(window);
            SetCapture(window);
            return 0;
        }
    }
    if (message == WM_LBUTTONUP && self->pressedTodo_ >= 0)
    {
        const int pressed = self->pressedTodo_;
        self->pressedTodo_ = -1;
        if (GetCapture() == window) ReleaseCapture();
        if (self->TodoCheckAt(lParam) == pressed && static_cast<std::size_t>(pressed) < self->service_.Count())
            self->ToggleTodo(self->service_.At(pressed).id);
        return 0;
    }
    if (message == WM_CAPTURECHANGED || message == WM_CANCELMODE) self->pressedTodo_ = -1;
    if (message == WM_CANCELMODE && GetCapture() == window) ReleaseCapture();
    if (message == WM_MOUSEWHEEL)
    {
        const int top = static_cast<int>(SendMessageW(window, LB_GETTOPINDEX, 0, 0));
        const int count = static_cast<int>(SendMessageW(window, LB_GETCOUNT, 0, 0));
        RECT client{}; GetClientRect(window, &client);
        const int row = std::max(1, static_cast<int>(SendMessageW(window, LB_GETITEMHEIGHT, 0, 0)));
        const int page = std::max(1, static_cast<int>(client.bottom) / row);
        const int next = std::clamp(top - GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * 3,
            0, std::max(0, count - page));
        SendMessageW(window, LB_SETTOPINDEX, next, 0);
        self->listRail_.Refresh();
        return 0;
    }
    const auto result = DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_PAINT || message == WM_PRINTCLIENT)
    {
        RECT rest{}; GetClientRect(window, &rest);
        const int top = static_cast<int>(SendMessageW(window, LB_GETTOPINDEX, 0, 0));
        const int count = static_cast<int>(SendMessageW(window, LB_GETCOUNT, 0, 0));
        const int row = static_cast<int>(SendMessageW(window, LB_GETITEMHEIGHT, 0, 0));
        rest.top = std::clamp((count - top) * std::max(1, row), 0, static_cast<int>(rest.bottom));
        if (rest.top < rest.bottom)
        {
            HDC dc = message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : GetDC(window);
            FloatingToolVisuals::PaintPaperControl(window, dc, rest, self->dpi_, self->layout_);
            if (message != WM_PRINTCLIENT) ReleaseDC(window, dc);
        }
    }
    if (message == WM_KEYUP || message == WM_LBUTTONUP) self->listRail_.Refresh();
    return result;
}

void MemoWindow::DrawMemo(const DRAWITEMSTRUCT& item) noexcept
{
    if (item.itemID >= service_.Count()) return;
    const auto memo = service_.At(item.itemID);
    const std::wstring_view body(memo.text);
    const auto split = body.find_first_of(L"\r\n");
    const auto title = body.substr(0, split);
    auto summary = split == std::wstring_view::npos ? std::wstring_view{} : body.substr(split);
    const auto first = summary.find_first_not_of(L"\r\n \t");
    summary = first == std::wstring_view::npos ? std::wstring_view{} : summary.substr(first);
    wchar_t clock[16]{};
    // Stored timestamps stay UTC. Only the card's display is converted to local HH:mm.
    SYSTEMTIME utc{}, local{};
    unsigned year, month, day, hour, minute, second;
    if (sscanf_s(memo.updatedAtUtc.c_str(), "%u-%u-%uT%u:%u:%uZ",
            &year, &month, &day, &hour, &minute, &second) == 6)
    {
        utc.wYear = static_cast<WORD>(year); utc.wMonth = static_cast<WORD>(month);
        utc.wDay = static_cast<WORD>(day); utc.wHour = static_cast<WORD>(hour);
        utc.wMinute = static_cast<WORD>(minute); utc.wSecond = static_cast<WORD>(second);
        if (SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
            swprintf_s(clock, L"%02u:%02u", local.wHour, local.wMinute);
    }
    FloatingToolVisuals::PaintMemoRow(item, dpi_, layout_, title, summary, clock, memo.completed);
}

void MemoWindow::Paint() noexcept
{
    PAINTSTRUCT paint{};
    HDC dc = BeginPaint(window_, &paint);
    RECT client{};
    GetClientRect(window_, &client);
    FloatingToolVisuals::PaintMemo(dc, client, dpi_, layout_, GetFocus() == input_);
    EndPaint(window_, &paint);
}

LRESULT CALLBACK MemoWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<MemoWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<MemoWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    LRESULT result = 0;
    try { result = self->Handle(message, wParam, lParam); }
    catch (...)
    {
        self->SetStatus(self->service_.IsTodo() ? L"待办操作未完成，请保留输入后重试。"
            : L"备忘录操作未完成，请保留输入后重试。");
    }
    if (message == WM_NCDESTROY)
    {
        self->shadow_.Destroy();
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window_ = nullptr;
    }
    return result;
}

LRESULT MemoWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: Hide(); return 0;
    case WM_WINDOWPOSCHANGED:
        shadow_.Update(window_, dpi_, true);
        break;
    case WM_TIMER:
        if (wParam == StatusTimerId && !statusError_) { SetStatus({}); return 0; }
        break;
    case WM_SIZE: Layout(); return 0;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE: ClampToWorkArea(); return 0;
    case WM_VSCROLL:
        {
            SCROLLINFO scroll{sizeof(SCROLLINFO)};
            scroll.fMask = SIF_ALL;
            GetScrollInfo(window_, SB_VERT, &scroll);
            const int step = RuntimeUiTheme::Scale(24, dpi_);
            switch (LOWORD(wParam))
            {
            case SB_LINEUP: scrollOffset_ -= step; break;
            case SB_LINEDOWN: scrollOffset_ += step; break;
            case SB_PAGEUP: scrollOffset_ -= static_cast<int>(scroll.nPage); break;
            case SB_PAGEDOWN: scrollOffset_ += static_cast<int>(scroll.nPage); break;
            case SB_THUMBTRACK: scrollOffset_ = scroll.nTrackPos; break;
            case SB_TOP: scrollOffset_ = 0; break;
            case SB_BOTTOM: scrollOffset_ = scrollMaximum_; break;
            }
            Layout();
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (scrollMaximum_)
        {
            scrollOffset_ -= static_cast<short>(HIWORD(wParam))
                * RuntimeUiTheme::Scale(48, dpi_) / WHEEL_DELTA;
            Layout();
            return 0;
        }
        break;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        {
            const auto& rect = *reinterpret_cast<RECT*>(lParam);
            SetWindowPos(window_, nullptr, rect.left, rect.top, rect.right - rect.left,
                rect.bottom - rect.top, SWP_NOACTIVATE | SWP_NOZORDER);
        }
        ClampToWorkArea(); Layout(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT:
        {
            RECT client{}; GetClientRect(window_, &client);
            FloatingToolVisuals::PaintMemo(reinterpret_cast<HDC>(wParam), client, dpi_, layout_, GetFocus() == input_);
        }
        return 0;
    case WM_PAINT: Paint(); return 0;
    case WM_MEASUREITEM:
        reinterpret_cast<MEASUREITEMSTRUCT*>(lParam)->itemHeight = RuntimeUiTheme::Scale(
            static_cast<int>(FloatingToolVisuals::RowHeight), dpi_);
        return TRUE;
    case WM_DRAWITEM:
        if (wParam == ListId) DrawMemo(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        else if (wParam >= CloseId && wParam <= TodoId)
            FloatingToolVisuals::PaintMemoButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), dpi_, layout_,
                static_cast<FloatingToolVisuals::Button>(wParam - CloseId));
        else
        {
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            wchar_t text[256]{};
            GetWindowTextW(item.hwndItem, text, 256);
            const auto label = wParam == 204 ? FloatingToolVisuals::Label::Empty
                : wParam == 203 ? FloatingToolVisuals::Label::Status : FloatingToolVisuals::Label::Mode;
            FloatingToolVisuals::PaintLabel(item, dpi_, layout_, label, text, statusError_);
        }
        return TRUE;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            const bool input = reinterpret_cast<HWND>(lParam) == input_;
            SetTextColor(dc, FloatingToolStyle::Ink);
            SetBkColor(dc, input ? FloatingToolStyle::Surface : FloatingToolStyle::Paper);
            return reinterpret_cast<LRESULT>(input ? inputBrush_ : paperBrush_);
        }
    case WM_COMMAND:
        if (updating_) return 0;
        if (LOWORD(wParam) == InputId && HIWORD(wParam) == EN_CHANGE)
        {
            const int length = GetWindowTextLengthW(input_);
            std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
            GetWindowTextW(input_, text.data(), length + 1);
            text.resize(length);
            draft_ = std::move(text);
            RefreshActions();
            if (draft_.size() > MaximumMemoCharacters) SetStatus(L"正文超过 2000 字符，请缩短后保存。" );
        }
        else if (LOWORD(wParam) == InputId && HIWORD(wParam) == EN_MAXTEXT)
            SetStatus(L"输入达到长度上限；超长粘贴可能未完整插入，请核对原文。" );
        else if (LOWORD(wParam) == ListId && HIWORD(wParam) == LBN_SELCHANGE)
        {
            const LRESULT index = SendMessageW(list_, LB_GETCURSEL, 0, 0);
            if (index >= 0 && static_cast<std::size_t>(index) < service_.Count())
                SelectMemo(service_.At(index).id);
        }
        else if (HIWORD(wParam) == BN_CLICKED)
        {
            switch (LOWORD(wParam))
            {
            case CloseId: Hide(); break;
            case NewId: SelectMemo({}); break;
            case DeleteId: DeleteSelected(); break;
            case SaveId: static_cast<void>(SaveDraft()); break;
            case TodoId:
                if (service_.IsTodo()) ToggleTodo(editingId_);
                else CopyToTodo();
                break;
            }
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
