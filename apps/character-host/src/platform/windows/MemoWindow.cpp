#include "platform/windows/MemoWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "platform/windows/FloatingToolDialog.h"
#include "diagnostics/LocalProductEvents.h"
#include "productivity/ProductivityDraftStore.h"
#include "platform/windows/LocalAttachmentWindow.h"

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
constexpr int ReminderId = 219;
constexpr int PinId = 220;
constexpr int ShowCardId = 221;
constexpr int SortId = 222;
constexpr int BatchCompleteId = 223, BatchUndoId = 224;
constexpr int SearchId = 215, FilterId = 216;
constexpr int AttachmentsId = 225;
constexpr int BackId = 226;
constexpr UINT_PTR StatusTimerId = 302;
constexpr UINT_PTR DraftTimerId = 303;
}

MemoWindow::~MemoWindow() { Destroy(); }

void MemoWindow::ConfigureDraftStore(std::shared_ptr<ProductivityDraftStore> store) noexcept
{
    if (draftStore_ == store) return;
    draftStore_ = std::move(store);
    draftRestored_ = false;
    draftFlushFailed_ = false;
}

std::wstring_view MemoWindow::DraftSurface() const noexcept
{
    return service_.IsTodo() ? L"todo-panel" : L"memo-panel";
}

bool MemoWindow::RestoreStoredDraft() noexcept
{
    if (draftRestored_) return true;
    if (!draftStore_) { draftRestored_ = true; return true; }
    if (!input_) return false;
    try
    {
        const auto stored = draftStore_->GetSurface(DraftSurface());
        const auto kind = service_.IsTodo() ? ProductivityKind::Todo : ProductivityKind::Memo;
        if (stored.size() > 1 || (!stored.empty() && stored.front().key.kind != kind))
        {
            SetStatus(L"草稿存档无法恢复，原文件仍保留，请先检查存档。");
            return false;
        }
        // Configuration may also happen after a panel has been opened. Keep an
        // existing live edit; restoring is never a navigation or business save.
        if (!stored.empty() && !Dirty())
        {
            auto loadedId = stored.front().key.id;
            auto loadedText = stored.front().text;
            auto loadedOriginal = stored.front().original;
            updating_ = true;
            const bool restored = SetWindowTextW(input_, loadedText.c_str()) != FALSE;
            updating_ = false;
            if (!restored)
            {
                SetStatus(L"草稿未能恢复，原存档仍保留，请稍后重试。");
                return false;
            }
            editingId_.swap(loadedId);
            draft_.swap(loadedText);
            original_.swap(loadedOriginal);
            attachments_ = stored.front().attachments;
            originalAttachments_ = stored.front().originalAttachments;
            SendMessageW(input_, EM_SETSEL, 0, 0);
            SetStatus(service_.IsTodo()
                ? L"已恢复未保存的草稿，尚未写入待办。"
                : L"已恢复未保存的草稿，尚未写入备忘录。", true);
        }
        draftRestored_ = true;
        return true;
    }
    catch (...)
    {
        updating_ = false;
        SetStatus(L"草稿未能恢复，原存档仍保留，请稍后重试。");
        return false;
    }
}

bool MemoWindow::UpdateStoredDraft() noexcept
{
    if (!draftStore_) return !Dirty();
    if (!draftRestored_) return false;
    // A protected, unreadable archive must stay untouched. A clean editor has
    // no new draft to lose; unsaved input still prevents a successful exit.
    if (!draftStore_->IsWritable()) return !Dirty() && draftStore_->Flush();
    try
    {
        std::vector<ProductivityDraft> drafts;
        if (Dirty())
        {
            ProductivityDraft saved;
            saved.surface = DraftSurface();
            saved.key = {service_.IsTodo() ? ProductivityKind::Todo : ProductivityKind::Memo, editingId_};
            // Preserve the entire native editor body, including unfinished or
            // invalid input. Only an explicit business save validates its text.
            saved.text = draft_;
            saved.original = original_;
            saved.attachments = attachments_;
            saved.originalAttachments = originalAttachments_;
            drafts.push_back(std::move(saved));
        }
        return draftStore_->UpdateSurface(DraftSurface(), drafts);
    }
    catch (...) { return false; }
}

bool MemoWindow::CaptureEditorDraft() noexcept
{
    if (!input_) return true;
    try
    {
        const int length = GetWindowTextLengthW(input_);
        std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
        const int copied = GetWindowTextW(input_, text.data(), length + 1);
        if (copied != length) return false;
        text.resize(static_cast<std::size_t>(copied));
        draft_.swap(text);
        return true;
    }
    catch (...) { return false; }
}

bool MemoWindow::ClearStoredDraft() noexcept
{
    if (!draftStore_) return true;
    CompleteComposition();
    if (Dirty() && !FlushDraft()) return false;
    if (window_) KillTimer(window_, DraftTimerId);
    try
    {
        const auto previous = draftStore_->GetSurface(DraftSurface());
        if (!draftStore_->IsWritable())
            return !Dirty() && previous.empty() && draftStore_->Flush();
        if (draftStore_->UpdateSurface(DraftSurface(), {}) && draftStore_->Flush()) return true;
        // UpdateSurface keeps its candidate cache on IO failure. Put the
        // original surface back before returning to the unchanged live editor.
        static_cast<void>(draftStore_->UpdateSurface(DraftSurface(), previous));
    }
    catch (...) { }
    draftFlushFailed_ = true;
    SetStatus(L"草稿存档未能清除，未放弃当前输入，请稍后重试。");
    return false;
}

bool MemoWindow::FlushDraft() noexcept
{
    if (!draftStore_) return !Dirty();
    CompleteComposition();
    if (window_) KillTimer(window_, DraftTimerId);
    // An unopened panel owns no live editor yet. Its archived surface must not
    // be replaced by the default empty strings during shutdown.
    if (!draftRestored_ && !input_)
    {
        if (!Dirty()) return draftStore_->Flush();
        draftRestored_ = true; // A destroyed panel still owns its live draft.
    }
    if (!RestoreStoredDraft() || !CaptureEditorDraft() || !UpdateStoredDraft() || !draftStore_->Flush())
    {
        draftFlushFailed_ = true;
        SetStatus(L"草稿存档未能更新，当前输入仍保留，请稍后重试；暂时不能退出。");
        return false;
    }
    if (draftFlushFailed_)
    {
        draftFlushFailed_ = false;
        SetStatus(L"草稿存档已更新，可以继续编辑。", true);
    }
    return true;
}

void MemoWindow::ScheduleDraftFlush() noexcept
{
    if (!draftStore_ || !window_) return;
    if (!SetTimer(window_, DraftTimerId, 650, nullptr) && !imeComposing_
        && !FloatingToolStyle::ImeActive(input_))
        static_cast<void>(FlushDraft());
}

void MemoWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost)
{
    if (returning_ || batchActive_) return;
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
    static_cast<void>(RestoreStoredDraft());
    if (!IsVisible())
    {
        if (Dirty() || !editingId_.empty()) editorView_ = true;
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
    SetFocus(layout_.editorVisible ? input_ : search_);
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
        if (std::wstring_view(type) == L"BUTTON" && (style & BS_TYPEMASK) == BS_OWNERDRAW) FloatingToolVisuals::StyleButton(result);
        return result;
    };
    buttons_[0] = control(L"BUTTON", L"关闭", WS_TABSTOP | BS_OWNERDRAW, CloseId);
    buttons_[1] = control(L"BUTTON", L"新建", WS_TABSTOP | BS_OWNERDRAW, NewId);
    buttons_[2] = control(L"BUTTON", L"删除", WS_TABSTOP | BS_OWNERDRAW, DeleteId);
    list_ = control(L"LISTBOX", service_.IsTodo() ? L"待办（空格切换完成状态）" : L"已保存的备忘录", WS_TABSTOP
        | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, ListId);
    emptyState_ = control(L"STATIC", L"暂无备忘录", SS_OWNERDRAW, 204);
    mode_ = control(L"STATIC", L"", SS_OWNERDRAW, 202);
    input_ = control(L"EDIT", L"", WS_TABSTOP
        | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL, InputId);
    if (!SetWindowSubclass(input_, InputProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
        throw std::runtime_error("Memo IME routing unavailable");
    if (!SetWindowSubclass(list_, ListProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
        throw std::runtime_error("Memo list drawing routing unavailable");
    inputRail_.Create(window_, input_, true);
    listRail_.Create(window_, list_, false);
    // Stored LF line breaks can expand to CRLF in this editor. Keep one extra
    // character so an overflow stays visible instead of silently saving a truncated paste.
    SendMessageW(input_, EM_SETLIMITTEXT, MaximumMemoCharacters * 2 + 1, 0);
    SendMessageW(input_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    buttons_[3] = control(L"BUTTON", L"保存", WS_TABSTOP | BS_OWNERDRAW, SaveId);
    attachmentsButton_ = control(L"BUTTON", L"附件 (0)", WS_TABSTOP | BS_OWNERDRAW, AttachmentsId);
    backButton_ = control(L"BUTTON", L"返回列表", WS_TABSTOP | BS_OWNERDRAW, BackId);
    buttons_[4] = control(L"BUTTON", service_.IsTodo() ? L"标记完成" : L"复制为待办",
        WS_TABSTOP | BS_OWNERDRAW, TodoId);
    status_ = control(L"STATIC", L"", SS_OWNERDRAW, 203);
    search_ = control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, SearchId);
    if (!SetWindowSubclass(search_, InputProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
        throw std::runtime_error("Notebook search routing unavailable");
    SendMessageW(search_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"搜索内容…"));
    SendMessageW(search_, EM_SETLIMITTEXT, 128, 0);
    sortCombo_ = control(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, SortId);
    constexpr const wchar_t* sorts[]{L"最近修改", L"最早修改", L"最近创建", L"最早创建"};
    for (const auto* label : sorts)
        if (SendMessageW(sortCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label)) < 0)
            throw std::runtime_error("Notebook sort control population failed");
    if (SendMessageW(sortCombo_, CB_SETCURSEL, static_cast<WPARAM>(sort_), 0) == CB_ERR)
        throw std::runtime_error("Notebook sort control selection failed");
    constexpr const wchar_t* filters[]{L"全部", L"未完成", L"已完成"};
    for (int i = 0; i < 3; ++i)
    {
        filters_[i] = control(L"BUTTON", filters[i], WS_TABSTOP | BS_OWNERDRAW, FilterId + i);
        ShowWindow(filters_[i], service_.IsTodo() ? SW_SHOWNA : SW_HIDE);
    }
    buttons_[5] = control(L"BUTTON", L"设提醒", WS_TABSTOP | BS_OWNERDRAW, ReminderId);
    buttons_[6] = control(L"BUTTON", L"贴到桌面", WS_TABSTOP | BS_OWNERDRAW, PinId);
    buttons_[7] = control(L"BUTTON", L"查看卡片", WS_TABSTOP | BS_OWNERDRAW, ShowCardId);
    batchComplete_ = control(L"BUTTON", L"完成匹配项", WS_TABSTOP | BS_OWNERDRAW, BatchCompleteId);
    batchUndo_ = control(L"BUTTON", L"撤销批量", WS_TABSTOP | BS_OWNERDRAW, BatchUndoId);
    ShowWindow(batchComplete_, service_.IsTodo() ? SW_SHOWNA : SW_HIDE);
    ShowWindow(batchUndo_, service_.IsTodo() ? SW_SHOWNA : SW_HIDE);
    RuntimeUiTheme::StyleComboBox(sortCombo_);
    RuntimeUiTheme::SetButtonRole(buttons_[0], RuntimeUiTheme::ButtonRole::Quiet);
    RuntimeUiTheme::SetButtonRole(buttons_[1], RuntimeUiTheme::ButtonRole::Secondary);
    RuntimeUiTheme::SetButtonRole(buttons_[2], RuntimeUiTheme::ButtonRole::Danger);
    RuntimeUiTheme::SetButtonRole(buttons_[3], RuntimeUiTheme::ButtonRole::Primary);
    for (std::size_t i = 4; i < buttons_.size(); ++i)
        RuntimeUiTheme::SetButtonRole(buttons_[i], RuntimeUiTheme::ButtonRole::Secondary);
    for (const HWND child : filters_)
        RuntimeUiTheme::SetButtonRole(child, RuntimeUiTheme::ButtonRole::Segment);
    RuntimeUiTheme::SetButtonRole(batchComplete_, RuntimeUiTheme::ButtonRole::Secondary);
    RuntimeUiTheme::SetButtonRole(batchUndo_, RuntimeUiTheme::ButtonRole::Quiet);
    RuntimeUiTheme::SetButtonRole(attachmentsButton_, RuntimeUiTheme::ButtonRole::Secondary);
    RuntimeUiTheme::SetButtonRole(backButton_, RuntimeUiTheme::ButtonRole::Quiet);
    // Destroy may be followed by Show on the same object. Fill new controls
    // from the live editor before archive recovery chooses an older snapshot.
    updating_ = true;
    const bool restored = SetWindowTextW(input_, draft_.c_str()) != FALSE;
    updating_ = false;
    if (!restored) throw std::runtime_error("Memo draft editor restore failed");
    SetStatus({});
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
    if (returning_ || batchActive_) return;
    if (pressedTodo_ >= 0)
    {
        pressedTodo_ = -1;
        if (GetCapture() == list_) ReleaseCapture();
    }
    CompleteComposition();
    if (draftStore_) static_cast<void>(FlushDraft());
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
    if (draftStore_) static_cast<void>(FlushDraft());
    onCopyToTodo = {};
    onCreateReminder = {};
    onPinToDesktop = {};
    onShowCard = {};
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
    search_ = sortCombo_ = nullptr; filters_ = {}; visibleIds_.clear();
    buttons_ = {};
    batchComplete_ = batchUndo_ = attachmentsButton_ = backButton_ = nullptr;
    undoBatch_.clear();
    draftRestored_ = false;
}

void MemoWindow::DiscardForReset() noexcept
{
    if (returning_) return;
    // The confirmed full-data reset has already stopped the shared store.
    // Drop the live surface directly; this path must not try to archive it.
    draftStore_.reset();
    draftFlushFailed_ = false;
    service_.StopAndClear();
    undoBatch_.clear();
    batchActive_ = prompting_ = false;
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
    attachments_.clear(); originalAttachments_.clear();
    // Reset explicitly discards this surface even if it has never been shown.
    draftRestored_ = true;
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
    const int previousLines = statusLines_;
    KillTimer(window_, StatusTimerId);
    statusError_ = !information && !text.empty();
    statusLines_ = text.empty() ? 0 : statusError_ || text.size() > 28 ? 3 : 1;
    SetWindowTextW(status_, text.c_str());
    if (text.empty()) SetWindowTextW(status_, L"Ctrl+Enter 保存 · Ctrl+N 新建\nCtrl+F 搜索");
    ShowWindow(status_, SW_SHOWNA);
    if (!text.empty() && !statusError_) SetTimer(window_, StatusTimerId, text.size() > 25 ? 6500 : 3500, nullptr);
    if (previousLines != statusLines_) Layout();
    else InvalidateRect(status_, nullptr, FALSE);
}

void MemoWindow::Layout() noexcept
{
    if (!window_ || !input_ || !status_ || layingOut_) return;
    layingOut_ = true;
    RuntimeUiTheme::SetLayoutDpi(window_, dpi_);
    if (!font_ || fontDpi_ != dpi_)
    {
        const HFONT previous = font_;
        font_ = FloatingToolStyle::Font(dpi_, static_cast<int>(FloatingToolVisuals::BodyFontSize));
        for (const HWND child : {input_, search_, sortCombo_, list_, mode_, status_, emptyState_,
            batchComplete_, batchUndo_, attachmentsButton_, backButton_})
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        for (const HWND child : buttons_)
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        for (const HWND child : filters_)
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        if (previous) DeleteObject(previous);
        fontDpi_ = dpi_;
    }
    auto scale = [this](float value) { return static_cast<int>(std::lround(value * dpi_ / 96.0f)); };
    RECT client{};
    GetClientRect(window_, &client);
    const HWND focused = GetFocus();
    if (layout_.splitView && client.right * 96.0f / dpi_ < 660)
    {
        const bool browsing = focused == list_ || focused == search_ || focused == sortCombo_
            || focused == batchComplete_ || focused == batchUndo_
            || std::find(filters_.begin(), filters_.end(), focused) != filters_.end();
        const bool editing = focused == input_ || focused == attachmentsButton_
            || std::find(buttons_.begin() + 2, buttons_.end(), focused) != buttons_.end();
        if (browsing || editing) editorView_ = editing;
    }
    auto subtitle = std::move(layout_.subtitleText);
    // The native scrollbar owns only the body range. Recompute after its width
    // changes so a narrow viewport cannot leave the last editor actions unreachable.
    for (int pass = 0; pass < 3; ++pass)
    {
        const auto requested = FloatingToolVisuals::ArrangeMemo(client.right * 96.0f / dpi_,
            client.bottom * 96.0f / dpi_, expandedInput_, statusLines_, 0, service_.IsTodo(), editorView_);
        const RECT body = FloatingToolVisuals::Pixels(requested.body, dpi_);
        scrollMaximum_ = std::max(0, scale(requested.contentHeight) - static_cast<int>(client.bottom));
        scrollOffset_ = std::clamp(scrollOffset_, 0, scrollMaximum_);
        SCROLLINFO scroll{sizeof(SCROLLINFO)};
        scroll.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        scroll.nPage = static_cast<UINT>(std::max(1L, body.bottom - body.top));
        scroll.nMax = static_cast<int>(scroll.nPage) + scrollMaximum_ - 1;
        scroll.nPos = scrollOffset_;
        SetScrollInfo(window_, SB_VERT, &scroll, TRUE);
        RECT adjusted{};
        GetClientRect(window_, &adjusted);
        if (adjusted.right == client.right && adjusted.bottom == client.bottom) break;
        client = adjusted;
    }
    layout_ = FloatingToolVisuals::ArrangeMemo(client.right * 96.0f / dpi_,
        client.bottom * 96.0f / dpi_, expandedInput_, statusLines_, scrollOffset_ * 96.0f / dpi_, service_.IsTodo(), editorView_);
    layout_.subtitleText = std::move(subtitle);
    layout_.todoPage = service_.IsTodo();
    const int selected = service_.Find(editingId_);
    layout_.hasSelection = selected >= 0;
    layout_.selectedCompleted = selected >= 0 && service_.At(selected).completed;
    SetWindowTextW(backButton_, layout_.editorVisible ? L"返回列表" : L"当前内容");
    PlaceControl(buttons_[0], layout_.close, false);
    PlaceControl(buttons_[1], layout_.newButton, false);
    PlaceControl(buttons_[2], layout_.deleteButton);
    PlaceControl(list_, layout_.list);
    PlaceControl(emptyState_, layout_.list);
    SendMessageW(list_, LB_SETITEMHEIGHT, 0, RuntimeUiTheme::Scale(RuntimeUiTheme::ListRowHeight, dpi_));
    PlaceControl(mode_, layout_.mode);
    PlaceControl(search_, layout_.search);
    auto sortBounds = layout_.sort;
    sortBounds.bottom = sortBounds.top + 160;
    PlaceControl(sortCombo_, sortBounds);
    for (int i = 0; i < 3; ++i) PlaceControl(filters_[i], layout_.filters[i]);
    PlaceControl(batchComplete_, layout_.batchComplete);
    PlaceControl(batchUndo_, layout_.batchUndo);
    PlaceControl(input_, layout_.input);
    PlaceControl(buttons_[3], layout_.save, false);
    PlaceControl(attachmentsButton_, layout_.attachments);
    PlaceControl(backButton_, layout_.back, false);
    PlaceControl(buttons_[4], layout_.todo);
    PlaceControl(buttons_[5], layout_.reminder);
    PlaceControl(buttons_[6], layout_.pin);
    PlaceControl(buttons_[7], layout_.showCard);
    PlaceControl(status_, layout_.status, false);
    const RECT viewport = FloatingToolVisuals::Pixels(layout_.body, dpi_);
    inputRail_.Place(FloatingToolVisuals::Pixels(layout_.inputRail, dpi_), dpi_);
    listRail_.Place(FloatingToolVisuals::Pixels(layout_.listRail, dpi_), dpi_);
    inputRail_.ClipTo(layout_.editorVisible ? viewport : RECT{});
    listRail_.ClipTo(layout_.listVisible ? viewport : RECT{});
    RefreshVisibility();
    if (IsVisible() && focused && IsChild(window_, focused) && !IsWindowVisible(focused))
        SetFocus(layout_.editorVisible ? input_ : search_);
    FloatingToolVisuals::ShapeWindow(window_, dpi_, true);
    shadow_.Update(window_, dpi_, true);
    InvalidateRect(window_, nullptr, TRUE);
    layingOut_ = false;
}

void MemoWindow::RefreshVisibility() noexcept
{
    if (!window_) return;
    const auto visible = [](HWND child, bool show)
    {
        if (((GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) != 0) != show)
            ShowWindow(child, show ? SW_SHOWNA : SW_HIDE);
    };
    visible(list_, layout_.listVisible && !visibleIds_.empty());
    visible(emptyState_, layout_.listVisible && visibleIds_.empty());
    visible(search_, layout_.listVisible);
    visible(sortCombo_, layout_.listVisible);
    for (const HWND child : filters_) visible(child, layout_.listVisible && service_.IsTodo());
    visible(batchComplete_, layout_.listVisible && service_.IsTodo());
    visible(batchUndo_, layout_.listVisible && service_.IsTodo());
    for (const HWND child : {input_, mode_, attachmentsButton_, buttons_[3], buttons_[4], buttons_[5], buttons_[6], buttons_[7]})
        visible(child, layout_.editorVisible);
    visible(buttons_[2], layout_.editorVisible && !editingId_.empty());
    visible(backButton_, !layout_.splitView);
}

void MemoWindow::ShowEditor(bool editor) noexcept
{
    if (IsBusy()) return;
    if (imeComposing_ || FloatingToolStyle::ImeActive(input_) || FloatingToolStyle::ImeActive(search_))
    {
        SetStatus(L"请先完成当前输入，再切换列表与内容。", true);
        return;
    }
    // Pane navigation is presentation only. Keep the same native editor,
    // selection and draft; never implicitly save on Back.
    const bool changedPane = editorView_ != editor;
    editorView_ = editor;
    if (changedPane && !layout_.splitView)
    {
        scrollOffset_ = 0;
        Layout();
    }
    SetFocus(editor ? input_ : search_);
    EnsureFocusVisible();
}

void MemoWindow::PlaceControl(HWND child, D2D1_RECT_F bounds, bool body) noexcept
{
    if (!child) return;
    const RECT rectangle = FloatingToolVisuals::Pixels(bounds, dpi_);
    const LONG width = std::max(1L, rectangle.right - rectangle.left);
    const LONG height = std::max(1L, rectangle.bottom - rectangle.top);
    MoveWindow(child, rectangle.left, rectangle.top, width, height, FALSE);
    if (!body) { SetWindowRgn(child, nullptr, TRUE); return; }
    const RECT viewport = FloatingToolVisuals::Pixels(layout_.body, dpi_);
    // Retain each native control's full geometry and direct parent. Its visible
    // region alone is clipped, preserving editor selection, IME and command IDs.
    const LONG top = std::clamp(viewport.top - rectangle.top, 0L, height);
    const LONG bottom = std::clamp(viewport.bottom - rectangle.top, 0L, height);
    const HRGN region = CreateRectRgn(0, top, width, bottom);
    if (region && !SetWindowRgn(child, region, TRUE)) DeleteObject(region);
}

bool MemoWindow::IsBodyControl(HWND child) const noexcept
{
    return child == list_ || child == emptyState_ || child == input_ || child == mode_
        || child == search_ || child == sortCombo_ || child == attachmentsButton_ || child == buttons_[2]
        || child == batchComplete_ || child == batchUndo_
        || std::find(filters_.begin(), filters_.end(), child) != filters_.end()
        || std::find(buttons_.begin() + 4, buttons_.end(), child) != buttons_.end();
}

void MemoWindow::EnsureFocusVisible() noexcept
{
    const HWND focus = GetFocus();
    if (!scrollMaximum_ || !IsChild(window_, focus) || !IsBodyControl(focus)) return;
    const RECT viewport = FloatingToolVisuals::Pixels(layout_.body, dpi_);
    int offset = scrollOffset_;
    POINT caret{};
    if ((focus == input_ || focus == search_) && GetCaretPos(&caret))
    {
        MapWindowPoints(focus, window_, &caret, 1);
        const int lineHeight = RuntimeUiTheme::Scale(
            static_cast<int>(FloatingToolVisuals::BodyFontSize) + 6, dpi_);
        if (caret.y < viewport.top) offset += caret.y - viewport.top;
        else if (caret.y + lineHeight > viewport.bottom)
            offset += caret.y + lineHeight - viewport.bottom;
    }
    else
    {
        RECT focused{};
        GetWindowRect(focus, &focused);
        MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&focused), 2);
        const LONG height = std::max(1L, viewport.bottom - viewport.top);
        if (focused.top < viewport.top || focused.top >= viewport.bottom)
            offset += focused.top - viewport.top;
        else if (focused.bottom > viewport.bottom && focused.bottom - focused.top <= height)
            offset += focused.bottom - viewport.bottom;
    }
    offset = std::clamp(offset, 0, scrollMaximum_);
    if (offset != scrollOffset_) { scrollOffset_ = offset; Layout(); }
}

void MemoWindow::RefreshActions() noexcept
{
    if (!window_) return;
    conflictShown_ = HasConflict();
    SetWindowTextW(attachmentsButton_, (L"附件 (" + std::to_wstring(attachments_.size()) + L")").c_str());
    EnableWindow(attachmentsButton_, attachmentStore_ && !IsBusy());
    const bool writable = service_.CanWrite();
    EnableWindow(input_, writable && !returning_);
    EnableWindow(list_, !returning_);
    EnableWindow(sortCombo_, !returning_);
    EnableWindow(buttons_[1], writable && !returning_);
    EnableWindow(buttons_[2], writable && !editingId_.empty() && !IsBusy());
    EnableWindow(buttons_[3], writable && Dirty() && !IsBusy());
    std::size_t pendingVisible = 0;
    if (service_.IsTodo()) for (const auto& id : visibleIds_)
    {
        const int index = service_.Find(id);
        if (index >= 0 && !service_.At(index).completed) ++pendingVisible;
    }
    wchar_t batchLabel[64]{};
    swprintf_s(batchLabel, L"完成匹配项 (%zu)", pendingVisible);
    SetWindowTextW(batchComplete_, batchLabel);
    EnableWindow(batchComplete_, service_.IsTodo() && writable && !IsBusy() && !imeComposing_ && pendingVisible > 0);
    EnableWindow(batchUndo_, service_.IsTodo() && writable && !IsBusy() && !imeComposing_ && !undoBatch_.empty());
    ShowWindow(batchComplete_, service_.IsTodo() ? SW_SHOWNA : SW_HIDE);
    ShowWindow(batchUndo_, service_.IsTodo() ? SW_SHOWNA : SW_HIDE);
    const int selected = service_.Find(editingId_);
    layout_.hasSelection = selected >= 0;
    layout_.selectedCompleted = selected >= 0 && service_.At(selected).completed;
    EnableWindow(buttons_[4], writable && !IsBusy() && (service_.IsTodo()
        ? selected >= 0 : onCopyToTodo && IsValidNotebookEditorText(draft_)));
    EnableWindow(buttons_[5], writable && !IsBusy() && onCreateReminder && IsValidNotebookEditorText(draft_));
    EnableWindow(buttons_[6], writable && !IsBusy() && onPinToDesktop && IsValidNotebookEditorText(draft_));
    EnableWindow(buttons_[7], writable && !IsBusy() && onShowCard && selected >= 0
        && !conflictShown_ && IsValidNotebookEditorText(draft_));
    SetWindowTextW(buttons_[4], service_.IsTodo()
        ? layout_.selectedCompleted ? L"恢复待办" : L"标记完成"
        : L"复制为待办");
    const auto label = std::wstring(conflictShown_ ? L"编辑冲突 · 草稿保留" : editingId_.empty()
        ? service_.IsTodo() ? L"新建待办" : L"新建备忘录"
        : service_.IsTodo() && layout_.selectedCompleted ? L"当前待办 · 已完成" : L"当前记录")
        + (conflictShown_ ? L"" : Dirty() ? L" · 未保存" : editingId_.empty() ? L" · 草稿" : L" · 已保存")
        + L"\n" + std::to_wstring(NotebookEditorStorageLength(draft_)) + L" / 2000";
    SetWindowTextW(mode_, label.c_str());
    SetWindowTextW(buttons_[3], conflictShown_ ? L"另存为新记录" : editingId_.empty() ? service_.IsTodo() ? L"添加待办" : L"保存" : L"保存修改");
    SetWindowTextW(buttons_[1], conflictShown_ ? L"载入最新" : service_.IsTodo() ? L"新建待办" : L"新建备忘录");
    ShowWindow(buttons_[1], SW_SHOWNA);
    RefreshVisibility();
    InvalidateRect(buttons_[3], nullptr, FALSE);
    inputRail_.Refresh();
}

void MemoWindow::RestoreSelection() noexcept
{
    const auto found = std::find(visibleIds_.begin(), visibleIds_.end(), editingId_);
    SendMessageW(list_, LB_SETCURSEL, found == visibleIds_.end() ? -1 : found - visibleIds_.begin(), 0);
}

void MemoWindow::RefreshList()
{
    if (!list_) return;
    const LRESULT top = SendMessageW(list_, LB_GETTOPINDEX, 0, 0);
    wchar_t query[129]{}; GetWindowTextW(search_, query, 129);
    visibleIds_ = service_.View(query, service_.IsTodo() ? filter_ : NotebookFilter::All, sort_);
    const bool empty = visibleIds_.empty();
    SetWindowTextW(emptyState_, service_.CanWrite()
        ? *query ? L"没有找到匹配的内容\n试试其他关键词"
            : service_.IsTodo() ? filter_ == NotebookFilter::Completed ? L"还没有已完成的待办\n完成后会出现在这里"
                : L"当前没有待办\n点击“新建待办”记录下一件事" : L"还没有备忘录\n点击“新建备忘录”记录一个想法"
        : service_.IsTodo() ? L"待办暂时无法读取。\n原文件已保留，当前禁止写入。"
            : L"备忘录暂时无法读取。\n原文件已保留，当前禁止写入。" );
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    for (const auto& id : visibleIds_)
    {
        const auto item = service_.At(service_.Find(id));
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
    std::size_t completed = 0;
    for (std::size_t i = 0; i < service_.Count(); ++i) if (service_.At(i).completed) ++completed;
    layout_.subtitleText = service_.IsTodo()
        ? L"匹配 " + std::to_wstring(visibleIds_.size()) + L" · 未完成 "
            + std::to_wstring(service_.Count() - completed) + L" · 已完成 " + std::to_wstring(completed)
        : L"匹配 " + std::to_wstring(visibleIds_.size()) + L" / " + std::to_wstring(service_.Count()) + L" 条";
    for (int i = 0; i < 3; ++i) InvalidateRect(filters_[i], nullptr, FALSE);
    RefreshActions();
}

bool MemoWindow::HasConflict() const
{
    if (editingId_.empty() || !Dirty()) return false;
    const int current = service_.Find(editingId_);
    if (current < 0) return true;
    const auto latest = ToNotebookEditorText(service_.At(current).text);
    const auto& refs = *service_.At(current).attachments;
    return (latest != original_ || refs != originalAttachments_) && (latest != draft_ || refs != attachments_);
}

bool MemoWindow::ReloadLatest() noexcept
{
    try
    {
        const int current = service_.Find(editingId_);
        auto latestId = current < 0 ? std::wstring{} : editingId_;
        auto latestText = current < 0 ? std::wstring{} : ToNotebookEditorText(service_.At(current).text);
        auto latestOriginal = latestText;
        auto latestAttachments = current < 0 ? std::vector<LocalAttachment>{} : *service_.At(current).attachments;
        if (!ClearStoredDraft()) return false;
        updating_ = true;
        const bool loaded = !input_ || SetWindowTextW(input_, latestText.c_str()) != FALSE;
        updating_ = false;
        if (!loaded)
        {
            if (draftStore_) static_cast<void>(FlushDraft());
            return false;
        }
        editingId_.swap(latestId);
        draft_.swap(latestText);
        original_.swap(latestOriginal);
        attachments_ = std::move(latestAttachments); originalAttachments_ = attachments_;
        RefreshList(); RefreshActions(); SetStatus({});
        return true;
    }
    catch (...)
    {
        updating_ = false;
        SetStatus(L"最新内容未能载入，当前草稿仍保留，请稍后重试。");
        return false;
    }
}

bool MemoWindow::SaveDraft(bool saveConflictAsNew) noexcept
{
    if (saving_ || !Dirty()) return !Dirty();
    const bool conflict = HasConflict();
    if (conflict && !saveConflictAsNew)
    {
        SetStatus(L"原记录已在别处修改或删除，草稿仍保留。可另存为新记录，或载入最新并放弃草稿。");
        RefreshActions(); return false;
    }
    saving_ = true;
    RefreshActions();
    std::wstring savedId;
    const bool newItem = editingId_.empty() || conflict;
    const bool saved = service_.Save(newItem ? std::wstring_view{} : editingId_, draft_, &savedId, &attachments_);
    if (saved)
    {
        LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
            service_.IsTodo() ? ProductEventSource::Todo : ProductEventSource::Memo, ProductEventAction::Saved);
        if (newItem && service_.IsTodo())
        {
            editingId_.clear();
            draft_.clear();
            original_.clear();
            attachments_.clear(); originalAttachments_.clear();
            updating_ = true;
            SetWindowTextW(input_, L"");
            updating_ = false;
        }
        else { editingId_ = std::move(savedId); original_ = draft_; originalAttachments_ = attachments_; }
        if (newItem)
        {
            updating_ = true; SetWindowTextW(search_, L""); updating_ = false;
            if (service_.IsTodo()) filter_ = NotebookFilter::Pending;
        }
        RefreshList();
        SetStatus(newItem ? service_.IsTodo() ? L"待办已添加，可以继续输入下一件事" : L"备忘录已保存" : L"修改已保存", true);
        if (draftStore_) static_cast<void>(FlushDraft());
    }
    else SetStatus(service_.Error().empty()
        ? L"保存未完成，当前输入仍保留，请稍后重试。" : service_.Error());
    saving_ = false;
    RefreshActions();
    return saved;
}

bool MemoWindow::ProtectDraft() noexcept
{
    CompleteComposition();
    if (!Dirty()) return true;
    if (IsBusy()) return false;
    if (draftStore_ && !FlushDraft()) return false;
    // Navigation saves a valid draft directly; invalid/empty edits still ask
    // before discarding, and write failures keep the current editor intact.
    if (IsValidNotebookEditorText(draft_)) return SaveDraft();
    prompting_ = true;
    const int choice = FloatingToolDialog::Show(window_,
        service_.IsTodo()
            ? L"有尚未保存的待办内容。\n\n是：保存后继续\n否：放弃草稿\n取消：留在当前内容"
            : L"有尚未保存的备忘录内容。\n\n是：保存后继续\n否：放弃草稿\n取消：留在当前内容",
        L"保存修改？", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    prompting_ = false;
    if (choice == IDYES) return SaveDraft();
    if (choice != IDNO) return false;
    if (!ClearStoredDraft()) return false;
    draft_ = original_;
    attachments_ = originalAttachments_;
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
    if (draftStore_)
    {
        if (FlushDraft()) return true;
        if (window_)
        {
            ClampToWorkArea();
            ShowWindow(window_, SW_SHOW);
            shadow_.Update(window_, dpi_, true);
            SetForegroundWindow(window_);
            ShowEditor(true);
        }
        return false;
    }
    if (!Dirty()) return true;
    ClampToWorkArea();
    ShowWindow(window_, SW_SHOW);
    SetForegroundWindow(window_);
    ShowEditor(true);
    return ProtectDraft();
}

void MemoWindow::SelectMemo(std::wstring id)
{
    if (id == editingId_ && !id.empty()) { ShowEditor(true); return; }
    if (!ProtectDraft()) { RestoreSelection(); ShowEditor(true); return; }
    const int found = service_.Find(id);
    if (!id.empty() && found < 0) { RestoreSelection(); return; }
    editingId_ = std::move(id);
    draft_ = found < 0 ? L"" : ToNotebookEditorText(service_.At(found).text);
    original_ = draft_;
    attachments_ = found < 0 ? std::vector<LocalAttachment>{} : *service_.At(found).attachments;
    originalAttachments_ = attachments_;
    updating_ = true;
    SetWindowTextW(input_, draft_.c_str());
    SendMessageW(input_, EM_SETSEL, 0, 0);
    updating_ = false;
    RestoreSelection();
    RefreshActions();
    SetStatus({});
    if (draftStore_) static_cast<void>(FlushDraft());
    ShowEditor(true);
}

bool MemoWindow::OpenRecord(std::wstring_view id, std::wstring_view draft)
{
    if (returning_ || batchActive_ || !window_ || !ProtectDraft()) return false;
    const std::wstring target(id); SelectMemo(target);
    if (editingId_ != target) return false;
    if (!target.empty() && !Dirty())
    {
        if (service_.Find(target) < 0) return false;
        if (!ReloadLatest()) return false;
    }
    if (!draft.empty())
    {
        draft_ = ToNotebookEditorText(draft); updating_ = true; SetWindowTextW(input_, draft_.c_str()); updating_ = false;
        RefreshActions();
        if (draftStore_) static_cast<void>(FlushDraft());
    }
    SetFocus(input_); EnsureFocusVisible(); return true;
}

void MemoWindow::DeleteSelected() noexcept
{
    if (editingId_.empty() || IsBusy()) return;
    if (HasConflict())
    {
        SetStatus(L"原记录已在别处修改，草稿仍保留。请先另存或载入最新，再决定是否删除。");
        RefreshActions(); return;
    }
    const int selected = service_.Find(editingId_);
    if (selected < 0) { SetStatus(L"原记录已删除，当前草稿仍保留。"); return; }
    const auto confirmedText = ToNotebookEditorText(service_.At(selected).text);
    const auto confirmedAttachments = *service_.At(selected).attachments;
    if (!Dirty() && (confirmedText != original_ || confirmedAttachments != originalAttachments_))
    {
        if (ReloadLatest()) SetStatus(L"内容已在别处修改，请核对最新正文后再删除。");
        return;
    }
    const auto confirmedId = editingId_;
    prompting_ = true;
    const int choice = FloatingToolDialog::Show(window_,
        service_.IsTodo()
            ? L"删除这条待办？该条记录尚未保存的修改也会被丢弃。来源备忘录不受影响。此操作不可撤销。"
            : L"删除这条备忘录？该条记录尚未保存的修改也会被丢弃。已生成的待办不受影响。此操作不可撤销。",
        L"确认删除", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    prompting_ = false;
    if (choice != IDYES) return;
    const int current = service_.Find(confirmedId);
    if (editingId_ != confirmedId || current < 0 || (ToNotebookEditorText(service_.At(current).text) != confirmedText || *service_.At(current).attachments != confirmedAttachments))
    {
        SetStatus(L"确认期间原记录发生变化，未删除。草稿仍保留，请重新核对。");
        RefreshActions(); return;
    }
    if (!service_.Delete(editingId_)) { SetStatus(service_.Error()); return; }
    LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
        service_.IsTodo() ? ProductEventSource::Todo : ProductEventSource::Memo, ProductEventAction::Deleted);
    if (!ClearStoredDraft())
    {
        RefreshList(); RefreshActions();
        SetStatus(L"记录已删除，但草稿存档未能清除，原正文仍保留，请稍后重试。");
        return;
    }
    editingId_.clear();
    draft_.clear();
    original_.clear();
    attachments_.clear(); originalAttachments_.clear();
    updating_ = true;
    SetWindowTextW(input_, L"");
    updating_ = false;
    RefreshList();
    RefreshActions();
    SetStatus({});
    if (draftStore_) static_cast<void>(FlushDraft());
}

bool MemoWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if ((returning_ || batchActive_) && (message.message == WM_KEYDOWN || message.message == WM_CHAR)) return true;
    if (message.message == WM_KEYDOWN)
    {
        if (imeComposing_ || FloatingToolStyle::ImeActive(message.hwnd)) return false;
        if (sortCombo_ && (message.hwnd == sortCombo_ || IsChild(sortCombo_, message.hwnd))
            && (message.wParam == VK_RETURN || (message.wParam == VK_ESCAPE
                && SendMessageW(sortCombo_, CB_GETDROPPEDSTATE, 0, 0)))) return false;
        if (message.wParam == VK_ESCAPE) { Hide(); return true; }
        const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (control && message.wParam == 'F') { ShowEditor(false); SendMessageW(search_, EM_SETSEL, 0, -1); return true; }
        if (control && message.wParam == 'N') { SelectMemo({}); return true; }
        if (control && message.wParam == VK_RETURN) { static_cast<void>(SaveDraft(conflictShown_)); return true; }
        if (message.wParam == 'S' && (GetKeyState(VK_CONTROL) & 0x8000))
        {
            static_cast<void>(SaveDraft(conflictShown_));
            return true;
        }
        if (service_.IsTodo() && message.hwnd == list_ && message.wParam == VK_SPACE)
        {
            // One physical key press means one state change, including held keys.
            const auto selected = SendMessageW(list_, LB_GETCURSEL, 0, 0);
            if (!(message.lParam & (static_cast<LPARAM>(1) << 30)) && selected >= 0 && static_cast<std::size_t>(selected) < visibleIds_.size())
            {
                const auto id = visibleIds_[selected]; ToggleTodo(id);
            }
            return true;
        }
        // Plain Enter stays a newline inside the native multiline edit.
        if (message.hwnd == input_ && message.wParam == VK_RETURN) return false;
        if (message.wParam == VK_RETURN)
        {
            if (message.hwnd == list_) ShowEditor(true);
            else if ((message.hwnd == batchComplete_ || message.hwnd == batchUndo_)
                && !(message.lParam & (static_cast<LPARAM>(1) << 30)))
                SendMessageW(message.hwnd, BM_CLICK, 0, 0);
            else if (message.hwnd == backButton_ || message.hwnd == attachmentsButton_
                || std::find(buttons_.begin(), buttons_.end(), message.hwnd) != buttons_.end())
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
        SetStatus({});
    }
    else SetStatus(service_.Error());
    RefreshActions();
}

void MemoWindow::CompleteVisibleTodos() noexcept
{
    if (!service_.IsTodo() || !service_.CanWrite() || IsBusy()) return;
    if (imeComposing_ || FloatingToolStyle::ImeActive(input_) || FloatingToolStyle::ImeActive(search_))
    { SetStatus(L"请先完成当前输入，再批量完成待办。"); return; }
    try
    {
        // Freeze the displayed IDs and entire records before the nested dialog.
        // The service compares this snapshot after confirmation, then saves once.
        const auto expected = service_.PendingSnapshot(visibleIds_);
        if (expected.empty()) { RefreshList(); RefreshActions(); return; }
        wchar_t query[129]{}; GetWindowTextW(search_, query, 129);
        std::wstring confirmation = L"完成当前列表中显示的 " + std::to_wstring(expected.size())
            + L" 条未完成待办？\n";
        if (*query) confirmation += L"搜索：" + std::wstring(query) + L"\n";
        confirmation += L"编辑区未保存的内容会保留。完成后可撤销最近一次批量操作。";
        const HWND owner = window_;
        batchActive_ = prompting_ = true;
        RefreshActions();
        const int answer = FloatingToolDialog::Show(owner, confirmation.c_str(), L"批量完成待办",
            MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
        prompting_ = false;
        if (answer != IDYES || window_ != owner || !IsVisible() || returning_)
        { batchActive_ = false; RefreshActions(); return; }
        saving_ = true;
        std::vector<TodoItem> completed;
        const auto outcome = service_.SetCompletedBatch(expected, true, &completed);
        saving_ = batchActive_ = false;
        if (outcome == TodoBatchOutcome::Applied)
        {
            undoBatch_.swap(completed);
            LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
                ProductEventSource::Todo, ProductEventAction::Completed);
            RefreshList();
            SetStatus(L"已完成 " + std::to_wstring(undoBatch_.size()) + L" 条待办，可撤销这次批量操作。", true);
        }
        else
        {
            RefreshList();
            SetStatus(service_.Error());
        }
        RefreshActions();
    }
    catch (...)
    {
        prompting_ = saving_ = batchActive_ = false;
        SetStatus(L"批量操作结束，当前草稿仍保留。请核对列表中的状态后再操作。");
        RefreshActions();
    }
}

void MemoWindow::UndoCompletedBatch() noexcept
{
    if (!service_.IsTodo() || !service_.CanWrite() || IsBusy() || undoBatch_.empty()) return;
    if (imeComposing_ || FloatingToolStyle::ImeActive(input_) || FloatingToolStyle::ImeActive(search_))
    { SetStatus(L"请先完成当前输入，再撤销批量操作。"); return; }
    const auto count = undoBatch_.size();
    batchActive_ = saving_ = true;
    RefreshActions();
    const auto outcome = service_.SetCompletedBatch(undoBatch_, false);
    batchActive_ = saving_ = false;
    if (outcome == TodoBatchOutcome::Applied)
    {
        undoBatch_.clear();
        LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
            ProductEventSource::Todo, ProductEventAction::Restored);
        try { RefreshList(); SetStatus(L"已撤销批量完成，恢复 " + std::to_wstring(count) + L" 条待办。", true); }
        catch (...) { SetStatus(L"已撤销批量完成，请重新打开列表查看。", true); }
    }
    else
    {
        // A write failure is retryable. A changed target invalidates this undo;
        // never restore part of the batch or overwrite a later edit.
        if (outcome == TodoBatchOutcome::Conflict) undoBatch_.clear();
        try { RefreshList(); } catch (...) {}
        SetStatus(outcome == TodoBatchOutcome::Conflict
            ? L"本批待办已被修改、删除或改变状态，无法整批撤销。最新状态和编辑草稿仍保留。" : service_.Error());
    }
    RefreshActions();
}

void MemoWindow::CopyToTodo() noexcept
{
    if (service_.IsTodo() || IsBusy() || !onCopyToTodo || !service_.CanWrite()) return;
    CompleteComposition();
    if (HasConflict())
    {
        SetStatus(L"原备忘已在别处修改，草稿仍保留。请先另存或载入最新，再加入待办。");
        RefreshActions(); return;
    }
    const int current = service_.Find(editingId_);
    if (!Dirty() && current >= 0 && ToNotebookEditorText(service_.At(current).text) != original_
        && !ReloadLatest()) return;
    if (!IsValidNotebookEditorText(draft_))
    {
        SetStatus(L"正文未加入待办，当前输入仍保留，请检查内容后重试。");
        RefreshActions(); return;
    }
    if (attachments_ != originalAttachments_ && !SaveDraft()) return;
    saving_ = true;
    RefreshActions();
    try
    {
        std::wstring copiedText = ToNotebookStorageText(draft_);
        const int saved = service_.Find(editingId_);
        if (saved >= 0 && ToNotebookEditorText(service_.At(saved).text) == draft_)
            copiedText = service_.At(saved).text;
        auto result = onCopyToTodo(editingId_, copiedText);
        if (result.success && result.memoSaved)
            LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
                ProductEventSource::Todo, ProductEventAction::Copied);
        if (result.memoSaved)
        {
            editingId_.swap(result.memoId);
            original_ = draft_;
            originalAttachments_ = attachments_;
            RefreshList();
        }
        // Keep the current editor and its text visible on success and failure.
        SetStatus(std::move(result.message), result.success);
        if (result.memoSaved && draftStore_) static_cast<void>(FlushDraft());
    }
    catch (...) { SetStatus(L"转换未完成，输入仍保留，请重试。"); }
    saving_ = false;
    RefreshActions();
}

void MemoWindow::ShowAttachments()
{
    if (!attachmentStore_ || IsBusy()) return;
    CompleteComposition();
    if (!CaptureEditorDraft()) return;
    prompting_ = true;
    try
    {
        const bool changed = LocalAttachmentWindow::Show(window_, *attachmentStore_, attachments_, service_.CanWrite());
        prompting_ = false;
        if (changed) { ScheduleDraftFlush(); SetStatus(L"附件关联已更新，请保存条目；移除只解除关联，原文件和本地副本保留。", true); }
    }
    catch (...) { prompting_ = false; SetStatus(L"附件窗口未能打开，当前草稿仍保留。"); }
    RefreshActions();
}

void MemoWindow::ShowSelectedCard() noexcept
{
    if (!IsVisible() || IsBusy() || !onShowCard || editingId_.empty()) return;
    if (imeComposing_ || FloatingToolStyle::ImeActive(input_))
    {
        SetStatus(L"请先完成正在输入的内容，再查看卡片。");
        return;
    }
    try
    {
        const std::wstring id = editingId_;
        const int current = service_.Find(id);
        if (current < 0)
        {
            SetStatus(L"原记录已删除，当前正文仍保留，不能查看卡片。");
            RefreshActions(); return;
        }
        if (!service_.CanWrite())
        {
            SetStatus(service_.Error().empty()
                ? L"当前记录暂时无法写入，正文仍保留，不能查看卡片。" : service_.Error());
            RefreshActions(); return;
        }
        if (HasConflict())
        {
            SetStatus(L"原记录已在别处修改，草稿仍保留。请先另存或载入最新，再查看卡片。");
            RefreshActions(); return;
        }
        if (!Dirty() && ToNotebookEditorText(service_.At(current).text) != original_
            && !ReloadLatest()) return;
        if (!IsValidNotebookEditorText(draft_))
        {
            SetStatus(L"正文尚未保存，请确认内容有效且不超过 2000 字符，再查看卡片。");
            RefreshActions(); return;
        }
        if (Dirty() && !SaveDraft()) return;
        if (editingId_ != id || service_.Find(id) < 0)
        {
            SetStatus(L"当前记录已变化，正文仍保留，请重新选择后查看卡片。");
            RefreshActions(); return;
        }
        const auto showCard = onShowCard;
        returning_ = true;
        RefreshActions();
        bool accepted = false;
        try { accepted = showCard(id); }
        catch (...) { }
        returning_ = false;
        RefreshActions();
        if (accepted) Hide();
        else
        {
            SetStatus(L"卡片未打开，正文仍保留在这里，请稍后重试。");
            SetForegroundWindow(window_);
            SetFocus(input_); EnsureFocusVisible();
        }
    }
    catch (...)
    {
        returning_ = false;
        RefreshActions();
        SetStatus(L"卡片未打开，正文仍保留在这里，请稍后重试。");
    }
}

int MemoWindow::TodoCheckAt(LPARAM position) const noexcept
{
    if (!service_.IsTodo()) return -1;
    const auto& target = FloatingToolVisuals::RowMarkerHitArea;
    const float x = GET_X_LPARAM(position) * 96.0f / dpi_;
    if (x < target.left || x > target.right) return -1;
    const LRESULT hit = SendMessageW(list_, LB_ITEMFROMPOINT, 0, position);
    if (HIWORD(hit) || LOWORD(hit) >= visibleIds_.size()) return -1;
    RECT row{};
    if (SendMessageW(list_, LB_GETITEMRECT, LOWORD(hit), reinterpret_cast<LPARAM>(&row)) == LB_ERR) return -1;
    const float y = (GET_Y_LPARAM(position) - row.top) * 96.0f / dpi_;
    return y >= target.top && y <= target.bottom ? LOWORD(hit) : -1;
}

LRESULT CALLBACK MemoWindow::InputProcedure(HWND window, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData)
{
    auto* self = reinterpret_cast<MemoWindow*>(referenceData);
    if ((self->returning_ && window == self->input_) || self->batchActive_)
    {
        switch (message)
        {
        case WM_SETTEXT: case EM_REPLACESEL: case WM_CHAR: case WM_CUT:
        case WM_CLEAR: case WM_PASTE: case WM_UNDO:
        case WM_IME_STARTCOMPOSITION: case WM_IME_COMPOSITION:
            return 0;
        }
    }
    if (message == WM_IME_STARTCOMPOSITION) { self->imeComposing_ = true; self->RefreshActions(); }
    if (message == WM_IME_ENDCOMPOSITION) { self->imeComposing_ = false; self->RefreshActions(); }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, InputProcedure, subclassId);
    if (message == WM_MOUSEWHEEL)
    {
        if (window != self->input_) return DefSubclassProc(window, message, wParam, lParam);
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
        if (window == self->input_) FloatingToolVisuals::PaintInputPlaceholder(window, dc, self->dpi_, self->service_.IsTodo());
        else
        {
            const int state = SaveDC(dc); RECT r{}; GetClientRect(window, &r);
            FillRect(dc, &r, self->inputBrush_); SelectObject(dc, self->font_);
            SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RuntimeUiTheme::MutedText);
            DrawTextW(dc, L"搜索内容…", -1, &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
            RestoreDC(dc, state);
        }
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
        if (self->TodoCheckAt(lParam) == pressed && static_cast<std::size_t>(pressed) < self->visibleIds_.size())
        {
            const auto id = self->visibleIds_[pressed];
            self->ToggleTodo(id);
        }
        return 0;
    }
    if (message == WM_CAPTURECHANGED || message == WM_CANCELMODE) self->pressedTodo_ = -1;
    if (message == WM_CANCELMODE && GetCapture() == window) ReleaseCapture();
    if (message == WM_MOUSEWHEEL)
    {
        FloatingToolStyle::ScrollListWheel(window, wParam, self->listWheelRemainder_);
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
    if (item.itemID >= visibleIds_.size()) return;
    const int index = service_.Find(visibleIds_[item.itemID]);
    if (index < 0) return;
    const auto memo = service_.At(index);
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
    const auto& timestamp = sort_ == NotebookSort::RecentlyCreated || sort_ == NotebookSort::OldestCreated
        ? memo.createdAtUtc : memo.updatedAtUtc;
    if (sscanf_s(timestamp.c_str(), "%u-%u-%uT%u:%u:%uZ",
            &year, &month, &day, &hour, &minute, &second) == 6)
    {
        utc.wYear = static_cast<WORD>(year); utc.wMonth = static_cast<WORD>(month);
        utc.wDay = static_cast<WORD>(day); utc.wHour = static_cast<WORD>(hour);
        utc.wMinute = static_cast<WORD>(minute); utc.wSecond = static_cast<WORD>(second);
        if (SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
            swprintf_s(clock, L"%02u/%02u %02u:%02u", local.wMonth, local.wDay, local.wHour, local.wMinute);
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
    case WM_NCHITTEST:
        {
            POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(window_, &point);
            const auto close = FloatingToolVisuals::Pixels(layout_.close, dpi_);
            const auto create = FloatingToolVisuals::Pixels(layout_.newButton, dpi_);
            const auto back = FloatingToolVisuals::Pixels(layout_.back, dpi_);
            if (PtInRect(&close, point) || PtInRect(&create, point)
                || (!layout_.splitView && PtInRect(&back, point))) return HTCLIENT;
            if (point.y >= 0 && point.y < RuntimeUiTheme::Scale(RuntimeUiTheme::HeaderHeight, dpi_)) return HTCAPTION;
        }
        return HTCLIENT;
    case WM_WINDOWPOSCHANGED:
        shadow_.Update(window_, dpi_, true);
        break;
    case WM_TIMER:
        if (wParam == StatusTimerId && !statusError_) { SetStatus({}); return 0; }
        if (wParam == DraftTimerId)
        {
            // Autosave must not end an in-progress IME composition. Explicit
            // hide, navigation and exit still complete it before taking a copy.
            if (imeComposing_ || FloatingToolStyle::ImeActive(input_))
                SetTimer(window_, DraftTimerId, 650, nullptr);
            else static_cast<void>(FlushDraft());
            return 0;
        }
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
            RuntimeUiTheme::ListRowHeight, dpi_);
        return TRUE;
    case WM_DRAWITEM:
        if (wParam == ListId) DrawMemo(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        else if (wParam == CloseId)
            FloatingToolVisuals::PaintMemoButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), dpi_, layout_, FloatingToolVisuals::Button::Close);
        else if (reinterpret_cast<DRAWITEMSTRUCT*>(lParam)->CtlType == ODT_BUTTON)
        {
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            const bool active = wParam >= FilterId && wParam < FilterId + 3
                && static_cast<int>(filter_) == static_cast<int>(wParam - FilterId);
            RuntimeUiTheme::DrawButton(item, RuntimeUiTheme::GetButtonRole(item.hwndItem), active);
        }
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
            const bool input = reinterpret_cast<HWND>(lParam) == input_ || reinterpret_cast<HWND>(lParam) == search_;
            SetTextColor(dc, FloatingToolStyle::Ink);
            SetBkColor(dc, input ? FloatingToolStyle::Surface : FloatingToolStyle::Paper);
            return reinterpret_cast<LRESULT>(input ? inputBrush_ : paperBrush_);
        }
    case WM_COMMAND:
        if (updating_ || returning_ || batchActive_) return 0;
        if (LOWORD(wParam) == SortId && HIWORD(wParam) == CBN_SELCHANGE)
        {
            const LRESULT selected = SendMessageW(sortCombo_, CB_GETCURSEL, 0, 0);
            if (selected >= 0 && selected < 4)
            {
                sort_ = static_cast<NotebookSort>(selected);
                RefreshList();
            }
        }
        else if (LOWORD(wParam) == SearchId && HIWORD(wParam) == EN_CHANGE) RefreshList();
        else if (LOWORD(wParam) >= FilterId && LOWORD(wParam) < FilterId + 3 && HIWORD(wParam) == BN_CLICKED)
        {
            filter_ = static_cast<NotebookFilter>(LOWORD(wParam) - FilterId);
            RefreshList();
        }
        else if (LOWORD(wParam) == InputId && HIWORD(wParam) == EN_CHANGE)
        {
            const int length = GetWindowTextLengthW(input_);
            std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
            GetWindowTextW(input_, text.data(), length + 1);
            text.resize(length);
            draft_ = std::move(text);
            ScheduleDraftFlush();
            RefreshActions();
            if (NotebookEditorStorageLength(draft_) > MaximumMemoCharacters) SetStatus(L"正文超过 2000 字符，请缩短后保存。" );
        }
        else if (LOWORD(wParam) == InputId && HIWORD(wParam) == EN_MAXTEXT)
            SetStatus(L"输入达到长度上限；超长粘贴可能未完整插入，请核对原文。" );
        else if (LOWORD(wParam) == ListId && HIWORD(wParam) == LBN_SELCHANGE)
        {
            const LRESULT index = SendMessageW(list_, LB_GETCURSEL, 0, 0);
            if (index >= 0 && static_cast<std::size_t>(index) < visibleIds_.size())
                SelectMemo(visibleIds_[index]);
        }
        else if (HIWORD(wParam) == BN_CLICKED)
        {
            switch (LOWORD(wParam))
            {
            case CloseId: Hide(); break;
            case BackId: ShowEditor(!layout_.editorVisible); break;
            case NewId:
                if (conflictShown_ && HasConflict())
                {
                    prompting_ = true;
                    const int answer = FloatingToolDialog::Show(window_, L"放弃当前草稿并载入原记录的最新内容？", L"载入最新", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
                    prompting_ = false;
                    if (answer == IDYES && !ReloadLatest()) RefreshActions();
                }
                else SelectMemo({});
                break;
            case BatchCompleteId: CompleteVisibleTodos(); break;
            case BatchUndoId: UndoCompletedBatch(); break;
            case DeleteId: DeleteSelected(); break;
            case SaveId: static_cast<void>(SaveDraft(conflictShown_)); break;
            case AttachmentsId: ShowAttachments(); break;
            case TodoId:
                if (service_.IsTodo()) ToggleTodo(editingId_);
                else CopyToTodo();
                break;
            case ReminderId:
                CompleteComposition();
                if (onCreateReminder && IsValidNotebookEditorText(draft_))
                {
                    bool accepted = false;
                    try { accepted = onCreateReminder(draft_); }
                    catch (...) { }
                    if (accepted) Hide();
                    else
                    {
                        SetStatus(L"提醒草稿未接收，正文还在这里，可以稍后重试。");
                        SetForegroundWindow(window_);
                        SetFocus(input_); EnsureFocusVisible();
                    }
                }
                break;
            case PinId:
                CompleteComposition();
                if (onPinToDesktop && IsValidNotebookEditorText(draft_) && SaveDraft())
                {
                    const std::wstring id = editingId_.empty() && service_.Count() ? service_.At(0).id : editingId_;
                    if (!id.empty()) SetStatus(onPinToDesktop(id) ? L"已留在桌面，可以拖动便签的位置。" : L"桌面布局未能保存，请稍后再试。", true);
                }
                break;
            case ShowCardId: ShowSelectedCard(); break;
            }
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
