#include "platform/windows/ReminderWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "platform/windows/FloatingToolDialog.h"
#include "platform/windows/NotebookPageSource.h"
#include "diagnostics/LocalProductEvents.h"
#include "platform/windows/LocalAttachmentWindow.h"

#include <Windowsx.h>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace V = FloatingToolVisuals;
namespace
{
constexpr int ListId = 400, InputId = 401, TimeId = 402, ButtonId = 410;
constexpr int SearchId = 403, DateId = 404, NewId = 405;
constexpr int PinId = 406;
constexpr int ShowCardId = 407;
constexpr int FilterId = 420;
constexpr int AttachmentsId = 430;
constexpr std::size_t ReminderEditorTextLimit = MaximumMemoCharacters * 2 + 1;
constexpr const wchar_t* ActiveFilterProperty = L"AIFriends.Reminder.DateFilter.Active";
constexpr UINT_PTR RefreshTimer = 1, StatusTimer = 2, DraftTimer = 3;
constexpr const wchar_t* DraftSurface = L"reminder-panel";
std::wstring Text(HWND control)
{
    const int size = GetWindowTextLengthW(control);
    std::wstring text(static_cast<std::size_t>(size) + 1, L'\0');
    GetWindowTextW(control, text.data(), size + 1);
    text.resize(size);
    return text;
}
std::wstring ReminderBody(HWND control)
{
    auto text = Text(control);
    // Notes can contain paragraphs. Joining their lines keeps reminder details
    // usable while preserving the reminder store's single-line text contract.
    for (auto& ch : text) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
    return TrimReminderText(text);
}
std::uint64_t DraftReminderId(std::wstring_view text)
{
    std::uint64_t result = 0;
    for (const wchar_t character : text)
    {
        if (character < L'0' || character > L'9'
            || result > (std::numeric_limits<std::uint64_t>::max()
                - static_cast<unsigned>(character - L'0')) / 10)
            throw std::runtime_error("Invalid reminder draft identity");
        result = result * 10 + static_cast<unsigned>(character - L'0');
    }
    if (!text.empty() && !result) throw std::runtime_error("Invalid reminder draft identity");
    return result;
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
    case ReminderOperationFailure::EditConflict: return L"这条提醒已在别处修改，草稿仍保留。请选择“处理冲突”重新加载或另存为新提醒。";
    default: return L"操作未完成，请稍后重试。";
    }
}
}

ReminderWindow::~ReminderWindow() { Destroy(); }

void ReminderWindow::ConfigureDraftStore(std::shared_ptr<ProductivityDraftStore> store) noexcept
{
    if (draftStore_ == store) return;
    draftStore_ = std::move(store);
    draftRestored_ = false;
    draftRecoveryFailed_ = false;
}

void ReminderWindow::RestoreDraft()
{
    if (!draftStore_ || !input_ || (draftRestored_ && !draftRecoveryFailed_)) return;
    draftRestored_ = true;
    // Configuration normally precedes creation; never replace live input if it
    // is configured later while this window already owns an unsaved editor.
    try
    {
        if (EditorDirty() || EditorConflict())
        {
            if (!draftRecoveryFailed_) ScheduleDraft();
            return;
        }
        const auto drafts = draftStore_->GetSurface(DraftSurface);
        if (drafts.empty()) { draftRecoveryFailed_ = false; return; }
        const auto& draft = drafts.front();
        const auto id = DraftReminderId(draft.key.id);
        if (drafts.size() != 1 || draft.key.kind != ProductivityKind::Reminder
            || draft.text.size() > ReminderEditorTextLimit)
            throw std::runtime_error("Invalid reminder panel draft");
        auto original = draft.original;
        const auto previousText = Text(input_);
        const auto previousClock = Text(time_);
        SYSTEMTIME previousCalendar{};
        const auto previousDateStatus = SendMessageW(date_, DTM_GETSYSTEMTIME, 0,
            reinterpret_cast<LPARAM>(&previousCalendar));
        const bool wasUpdating = updating_;
        updating_ = true;
        try
        {
            if (!SetWindowTextW(input_, draft.text.c_str()) || Text(input_) != draft.text)
                throw std::runtime_error("Reminder panel draft was not accepted");
            if (draft.calendarYear && draft.calendarMonth && draft.calendarDay)
            {
                SYSTEMTIME calendar{};
                calendar.wYear = static_cast<WORD>(draft.calendarYear);
                calendar.wMonth = static_cast<WORD>(draft.calendarMonth);
                calendar.wDay = static_cast<WORD>(draft.calendarDay);
                SYSTEMTIME acceptedCalendar{};
                if (!SendMessageW(date_, DTM_SETSYSTEMTIME, GDT_VALID, reinterpret_cast<LPARAM>(&calendar))
                    || SendMessageW(date_, DTM_GETSYSTEMTIME, 0, reinterpret_cast<LPARAM>(&acceptedCalendar)) != GDT_VALID
                    || acceptedCalendar.wYear != calendar.wYear || acceptedCalendar.wMonth != calendar.wMonth
                    || acceptedCalendar.wDay != calendar.wDay)
                    throw std::runtime_error("Reminder panel draft date was not accepted");
            }
            else if (draft.due) SetCalendarTime(draft.due);
            if (!SetWindowTextW(time_, draft.clockText.c_str()) || Text(time_) != draft.clockText)
                throw std::runtime_error("Reminder panel draft time was not accepted");
        }
        catch (...)
        {
            SetWindowTextW(input_, previousText.c_str());
            SetWindowTextW(time_, previousClock.c_str());
            if (previousDateStatus == GDT_VALID)
                SendMessageW(date_, DTM_SETSYSTEMTIME, GDT_VALID, reinterpret_cast<LPARAM>(&previousCalendar));
            updating_ = wasUpdating;
            throw;
        }
        updating_ = wasUpdating;
        selectedId_ = id;
        originalText_ = std::move(original);
        originalDue_ = draft.originalDue;
        originalCreatedAt_ = draft.originalCreatedAt;
        attachments_ = draft.attachments; originalAttachments_ = draft.originalAttachments;
        absoluteDue_ = draft.due;
        choice_ = static_cast<ReminderTimeChoice>(draft.reminderChoice);
        preservingConflict_ = EditorConflict();
        draftRecoveryFailed_ = false;
        SetStatus(selectedId_ ? L"已恢复提醒修改草稿，保存前原提醒不会变更。"
            : L"已恢复提醒草稿。请先核对现有提醒；恢复不会创建或修改提醒。",
            preservingConflict_);
    }
    catch (...)
    {
        updating_ = false;
        draftRecoveryFailed_ = true;
        SetStatus(L"提醒草稿未能完整恢复，存档仍保留，请重试后再退出。", true);
    }
}

void ReminderWindow::ScheduleDraft() noexcept
{
    if (draftStore_ && window_ && !updating_ && !returning_)
        SetTimer(window_, DraftTimer, 650, nullptr);
}

bool ReminderWindow::ClearStoredDraft(bool keepDraftOnFailure) noexcept
{
    if (window_) KillTimer(window_, DraftTimer);
    if (!draftStore_) return true;
    try
    {
        // Capture pending input before an explicit discard so the rollback is
        // the current editor, including edits inside the debounce interval.
        // A failed recovery has no trusted live snapshot to replace its cache.
        if (keepDraftOnFailure && !draftRecoveryFailed_ && !FlushDraft()) return false;
        const auto previous = keepDraftOnFailure ? draftStore_->GetSurface(DraftSurface)
            : std::vector<ProductivityDraft>{};
        if (draftStore_->UpdateSurface(DraftSurface, {}))
        {
            draftRecoveryFailed_ = false;
            return true;
        }
        // UpdateSurface retains its candidate on IO failure. An unsuccessful
        // explicit discard must restore the previous cache as well as keep the
        // live editor. A completed business save instead keeps its clear queued.
        if (keepDraftOnFailure)
            static_cast<void>(draftStore_->UpdateSurface(DraftSurface, previous));
    }
    catch (...) { /* No caller may discard its editor after a failed clear. */ }
    return false;
}

bool ReminderWindow::FlushDraft() noexcept
{
    if (window_) KillTimer(window_, DraftTimer);
    if (!draftStore_) return true;
    try
    {
        if (draftRecoveryFailed_)
        {
            SetStatus(L"提醒草稿未能完整恢复，存档仍保留，请重试后再退出。", true);
            return false;
        }
        if (!input_ || !draftRestored_)
        {
            if (draftStore_->Flush()) return true;
        }
        else
        {
            std::vector<ProductivityDraft> drafts;
            if (EditorDirty() || EditorConflict())
            {
                ProductivityDraft draft;
                draft.key = {ProductivityKind::Reminder,
                    selectedId_ ? std::to_wstring(selectedId_) : std::wstring{}};
                draft.text = Text(input_);
                draft.original = originalText_;
                draft.attachments = attachments_; draft.originalAttachments = originalAttachments_;
                draft.due = absoluteDue_;
                draft.originalDue = originalDue_;
                draft.originalCreatedAt = originalCreatedAt_;
                draft.reminderChoice = static_cast<int>(choice_);
                draft.minutes = choice_ == ReminderTimeChoice::TenMinutes ? 10
                    : choice_ == ReminderTimeChoice::ThirtyMinutes ? 30
                    : choice_ == ReminderTimeChoice::OneHour ? 60 : 0;
                draft.clockText = Text(time_);
                SYSTEMTIME calendar{};
                if (SendMessageW(date_, DTM_GETSYSTEMTIME, 0, reinterpret_cast<LPARAM>(&calendar)) == GDT_VALID)
                {
                    draft.calendarYear = calendar.wYear;
                    draft.calendarMonth = calendar.wMonth;
                    draft.calendarDay = calendar.wDay;
                }
                drafts.push_back(std::move(draft));
            }
            if (draftStore_->UpdateSurface(DraftSurface, drafts)) return true;
        }
    }
    catch (...) { /* Retain the editor and the last cache for a later retry. */ }
    SetStatus(L"提醒草稿未能保存，内容仍保留，请重试后再退出。", true);
    return false;
}

void ReminderWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost)
{
    if (returning_) return;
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
                WS_POPUP | WS_CLIPCHILDREN | WS_VSCROLL, 0, 0, V::ReminderWidth, V::ReminderHeight,
                owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Reminder window creation failed");
        try { CreateControls(); }
        catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
    }
    RestoreDraft();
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
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_DATE_CLASSES};
    if (!InitCommonControlsEx(&common)) throw std::runtime_error("Reminder calendar unavailable");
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
    input_ = control(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL, InputId);
    time_ = control(L"EDIT", L"", ES_AUTOHSCROLL, TimeId);
    search_ = control(L"EDIT", L"", ES_AUTOHSCROLL, SearchId);
    date_ = control(DATETIMEPICK_CLASSW, L"提醒日期", DTS_SHORTDATEFORMAT, DateId);
    SetWindowLongPtrW(date_, GWL_STYLE, GetWindowLongPtrW(date_, GWL_STYLE) & ~WS_BORDER);
    SetWindowLongPtrW(date_, GWL_EXSTYLE, GetWindowLongPtrW(date_, GWL_EXSTYLE) & ~(WS_EX_CLIENTEDGE | WS_EX_STATICEDGE));
    SetWindowPos(date_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    SendMessageW(date_, DTM_SETFORMATW, 0, reinterpret_cast<LPARAM>(L"yyyy'年'M'月'd'日'"));
    newButton_ = control(L"BUTTON", L"新建提醒", BS_OWNERDRAW, NewId);
    attachmentsButton_ = control(L"BUTTON", L"附件 (0)", BS_PUSHBUTTON, AttachmentsId);
    V::StyleButton(newButton_);
    pin_ = control(L"BUTTON", L"留在桌面", BS_OWNERDRAW, PinId); V::StyleButton(pin_);
    constexpr const wchar_t* filterLabels[]{L"全部", L"今天", L"明天"};
    for (int i = 0; i < 3; ++i)
    {
        dateFilters_[i] = control(L"BUTTON", filterLabels[i], BS_OWNERDRAW, FilterId + i);
        V::StyleButton(dateFilters_[i]);
    }
    for (const HWND child : {list_, input_, time_, search_, date_})
        if (!SetWindowSubclass(child, ControlProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
            throw std::runtime_error("Reminder input routing unavailable");
    SendMessageW(input_, EM_SETLIMITTEXT, ReminderEditorTextLimit, 0);
    SendMessageW(time_, EM_SETLIMITTEXT, 8, 0);
    SendMessageW(search_, EM_SETLIMITTEXT, 128, 0);
    SendMessageW(search_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"搜索提醒…"));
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
    showCard_ = control(L"BUTTON", L"查看卡片", BS_OWNERDRAW, ShowCardId);
    V::StyleButton(showCard_);
    RuntimeUiTheme::SetButtonRole(newButton_, RuntimeUiTheme::ButtonRole::Secondary);
    RuntimeUiTheme::SetButtonRole(pin_, RuntimeUiTheme::ButtonRole::Secondary);
    RuntimeUiTheme::SetButtonRole(showCard_, RuntimeUiTheme::ButtonRole::Secondary);
    RuntimeUiTheme::SetButtonRole(buttons_[0], RuntimeUiTheme::ButtonRole::Quiet);
    RuntimeUiTheme::SetButtonRole(buttons_[1], RuntimeUiTheme::ButtonRole::Primary);
    RuntimeUiTheme::SetButtonRole(buttons_[2], RuntimeUiTheme::ButtonRole::Primary);
    RuntimeUiTheme::SetButtonRole(buttons_[3], RuntimeUiTheme::ButtonRole::Danger);
    for (std::size_t i = 4; i < 9; ++i)
        RuntimeUiTheme::SetButtonRole(buttons_[i], RuntimeUiTheme::ButtonRole::Segment);
    RuntimeUiTheme::SetButtonRole(buttons_[9], RuntimeUiTheme::ButtonRole::Secondary);
    for (const HWND child : dateFilters_)
        RuntimeUiTheme::SetButtonRole(child, RuntimeUiTheme::ButtonRole::Segment);
    rail_.Create(window_, list_, false);
    ResetEditor();
}

void ReminderWindow::Hide() noexcept
{
    if (returning_) return;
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
        if (!FlushDraft()) return;
        KillTimer(window_, RefreshTimer);
        ShowWindow(window_, SW_HIDE);
    }
    shadow_.Update(window_, dpi_, true);
}
void ReminderWindow::Destroy() noexcept
{
    static_cast<void>(FlushDraft());
    timePicker_.Destroy();
    shadow_.Destroy(); rail_.Destroy();
    if (window_) DestroyWindow(window_);
    if (font_) DeleteObject(font_);
    if (inputBrush_) DeleteObject(inputBrush_);
    font_ = nullptr; inputBrush_ = nullptr;
    window_ = list_ = input_ = time_ = nullptr; buttons_ = {};
    items_.clear(); selectedId_ = 0; choice_ = ReminderTimeChoice::None;
    snapshot_.clear(); originalText_.clear(); absoluteDue_ = originalDue_ = originalCreatedAt_ = 0;
    date_ = search_ = newButton_ = nullptr; scrollOffset_ = scrollMaximum_ = 0;
    pin_ = showCard_ = attachmentsButton_ = nullptr;
    attachments_.clear(); originalAttachments_.clear(); onPinToDesktop = {}; onShowCard = {};
    dateFilters_ = {}; dateFilter_ = ReminderListDateFilter::All;
    listWheelRemainder_ = 0;
    status_.clear(); composing_ = false; preservingConflict_ = false; returning_ = false;
    draftRestored_ = draftRecoveryFailed_ = false;
}
bool ReminderWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
bool ReminderWindow::ConfirmExit() noexcept
{
    try
    {
        if (IsBusy()) return false;
        if (!window_) return FlushDraft();
        // Complete only this editor's composition before reading its draft.
        if (GetFocus() == input_ || GetFocus() == time_)
        {
            const HIMC context = ImmGetContext(GetFocus());
            if (context) { ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0); ImmReleaseContext(GetFocus(), context); }
        }
        if (draftStore_)
        {
            if (FlushDraft()) return true;
            ClampToWorkArea(); ShowWindow(window_, SW_SHOW); SetForegroundWindow(window_);
            SetFocus(input_); EnsureFocusVisible();
            return false;
        }
        if (!EditorDirty() && !EditorConflict()) return true;
        ClampToWorkArea(); ShowWindow(window_, SW_SHOW); SetForegroundWindow(window_);
        SetFocus(input_); EnsureFocusVisible();
        return ProtectEditor();
    }
    catch (...) { SetStatus(L"草稿未保存，请保留输入后重试。", true); return false; }
}

bool ReminderWindow::Prefill(std::wstring_view text)
{
    if (returning_) return false;
    try
    {
        if (!input_ || !IsWindow(input_))
        {
            SetStatus(L"提醒编辑器暂时不可用，内容草稿未接收，请重新打开面板。", true);
            return false;
        }
        if (text.size() > ReminderEditorTextLimit || text.find(L'\0') != std::wstring_view::npos)
        {
            SetStatus(L"内容无法完整带入，草稿未接收，请保留来源内容后重试。", true);
            return false;
        }
        const auto editorText = ToNotebookEditorText(text);
        if (editorText.size() > ReminderEditorTextLimit)
        {
            SetStatus(L"内容无法完整带入，草稿未接收，请保留来源内容后重试。", true);
            return false;
        }
        auto body = editorText;
        for (auto& ch : body) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
        body = TrimReminderText(body);
        const auto characters = CountReminderTextCharacters(body);
        const bool tooLong = characters > MaximumReminderTextCharacters;
        const std::wstring acceptedStatus = tooLong
            ? L"完整内容草稿已带入（" + std::to_wstring(characters) + L" 字），请精简至 120 字以内再创建提醒。"
            : L"完整内容草稿已带入，选好时间后再创建提醒。";
        if (!ProtectEditor()) return false;
        // ProtectEditor may save the previous draft by explicit user choice.
        // Keep that resulting editor state until the entire incoming body is accepted.
        const auto previousText = Text(input_);
        const bool wasUpdating = updating_;
        updating_ = true;
        bool accepted = false;
        try
        {
            accepted = SetWindowTextW(input_, editorText.c_str()) != FALSE;
            if (accepted) accepted = Text(input_) == editorText;
        }
        catch (...)
        {
            SetWindowTextW(input_, previousText.c_str());
            updating_ = wasUpdating;
            throw;
        }
        if (!accepted)
        {
            SetWindowTextW(input_, previousText.c_str());
            updating_ = wasUpdating;
            SetStatus(L"内容未能完整带入，草稿未接收，请保留来源内容后重试。", true);
            return false;
        }
        updating_ = wasUpdating;
        ResetEditor(false);
        ClearListFilters();
        Refresh();
        SetStatus(acceptedStatus, tooLong);
        ScheduleDraft();
        SetFocus(input_); EnsureFocusVisible(); return true;
    }
    catch (...)
    {
        SetStatus(L"内容草稿未能接收，请保留来源内容后重试。", true);
        return false;
    }
}
void ReminderWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void ReminderWindow::SetTopmost(bool topmost) noexcept
{
    timePicker_.Hide();
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
}

void ReminderWindow::Layout() noexcept
{
    if (!time_ || !buttons_.back() || layingOut_ || returning_) return;
    layingOut_ = true;
    timePicker_.Hide();
    RuntimeUiTheme::SetLayoutDpi(window_, dpi_);
    RECT client{};
    GetClientRect(window_, &client);
    for (int pass = 0; pass < 3; ++pass)
    {
        const auto requested = V::ArrangeReminder(client.right * 96.0f / dpi_, client.bottom * 96.0f / dpi_);
        const RECT body = V::Pixels(requested.body, dpi_);
        const int height = RuntimeUiTheme::Scale(static_cast<int>(requested.contentHeight), dpi_);
        scrollMaximum_ = std::max(0, height - static_cast<int>(client.bottom));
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
    layout_ = V::ArrangeReminder(client.right * 96.0f / dpi_, client.bottom * 96.0f / dpi_, scrollOffset_ * 96.0f / dpi_);
    const float footerLeft = layout_.newButton.left, footerRight = layout_.create.right;
    const float slot = (footerRight - footerLeft - 24.0f) / 4.0f;
    auto attachmentBounds = layout_.newButton;
    layout_.newButton.right = footerLeft + slot;
    attachmentBounds.left = footerLeft + slot + 8; attachmentBounds.right = attachmentBounds.left + slot;
    layout_.cancel.left = attachmentBounds.right + 8; layout_.cancel.right = layout_.cancel.left + slot;
    layout_.create.left = layout_.cancel.right + 8; layout_.reschedule = layout_.create;
    PlaceControl(attachmentsButton_, attachmentBounds, false);
    if (!font_ || fontDpi_ != dpi_)
    {
        const auto previous = font_;
        font_ = FloatingToolStyle::Font(dpi_, static_cast<int>(V::BodyFontSize));
        for (const HWND child : {input_, time_, list_, search_, date_, newButton_, pin_, showCard_, attachmentsButton_})
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        for (const HWND child : buttons_)
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        for (const HWND child : dateFilters_)
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        if (previous) DeleteObject(previous);
        fontDpi_ = dpi_;
    }
    PlaceControl(list_, layout_.list);
    PlaceControl(input_, layout_.input);
    PlaceControl(time_, layout_.timeInput);
    PlaceControl(search_, layout_.search);
    PlaceControl(date_, layout_.date);
    PlaceControl(newButton_, layout_.newButton, false);
    for (int i = 0; i < 3; ++i) PlaceControl(dateFilters_[i], layout_.listFilters[i]);
    PlaceControl(pin_, layout_.pin);
    PlaceControl(showCard_, layout_.showCard);
    PlaceControl(buttons_[0], layout_.close, false);
    PlaceControl(buttons_[1], layout_.create, false);
    PlaceControl(buttons_[2], layout_.reschedule, false);
    PlaceControl(buttons_[3], layout_.cancel, false);
    for (int i = 0; i < 5; ++i) PlaceControl(buttons_[i + 4], layout_.presets[i]);
    PlaceControl(buttons_[9], layout_.dropdown);
    SendMessageW(list_, LB_SETITEMHEIGHT, 0, RuntimeUiTheme::Scale(RuntimeUiTheme::ListRowHeight, dpi_));
    rail_.Place(V::Pixels(layout_.listRail, dpi_), dpi_);
    rail_.ClipTo(V::Pixels(layout_.body, dpi_));
    RefreshActions();
    V::ShapeWindow(window_, dpi_, true);
    shadow_.Update(window_, dpi_, true);
    InvalidateRect(window_, nullptr, TRUE);
    layingOut_ = false;
}

void ReminderWindow::PlaceControl(HWND child, D2D1_RECT_F bounds, bool body) noexcept
{
    if (!child) return;
    const RECT rectangle = V::Pixels(bounds, dpi_);
    const LONG width = std::max(1L, rectangle.right - rectangle.left);
    const LONG height = std::max(1L, rectangle.bottom - rectangle.top);
    MoveWindow(child, rectangle.left, rectangle.top, width, height, FALSE);
    if (!body) { SetWindowRgn(child, nullptr, TRUE); return; }
    const RECT viewport = V::Pixels(layout_.body, dpi_);
    // Clip drawing and hit testing without changing the native editor's parent,
    // full client geometry, composition state or command routing.
    const LONG top = std::clamp(viewport.top - rectangle.top, 0L, height);
    const LONG bottom = std::clamp(viewport.bottom - rectangle.top, 0L, height);
    const HRGN region = CreateRectRgn(0, top, width, bottom);
    if (region && !SetWindowRgn(child, region, TRUE)) DeleteObject(region);
}

bool ReminderWindow::IsBodyControl(HWND child) const noexcept
{
    return child == list_ || child == input_ || child == time_ || child == date_
        || child == search_ || child == pin_ || child == showCard_
        || std::find(dateFilters_.begin(), dateFilters_.end(), child) != dateFilters_.end()
        || std::find(buttons_.begin() + 4, buttons_.end(), child) != buttons_.end();
}
void ReminderWindow::Refresh() noexcept
{
    if (!list_ || returning_) return;
    try
    {
        snapshot_ = service_.GetPendingSnapshot();
        const auto selectedItem = std::find_if(snapshot_.begin(), snapshot_.end(),
            [this](const auto& item) { return item.id == selectedId_; });
        const bool dirty = EditorDirty();
        if (selectedItem != snapshot_.end()
            && (selectedItem->text != originalText_ || selectedItem->dueAtFileTime != originalDue_
                || selectedItem->createdAtFileTime != originalCreatedAt_ || selectedItem->attachments != originalAttachments_)
            && (dirty || composing_ || prompting_)) preservingConflict_ = true;
        if (selectedItem != snapshot_.end() && !preservingConflict_ && !composing_ && !prompting_ && !dirty
            && (selectedItem->text != originalText_ || selectedItem->dueAtFileTime != originalDue_
                || selectedItem->createdAtFileTime != originalCreatedAt_ || selectedItem->attachments != originalAttachments_))
            LoadEditor(*selectedItem);
        if (selectedId_ && selectedItem == snapshot_.end())
        {
            preservingConflict_ = true;
            // Preserve identity, time and baseline until explicit recovery.
            SetStatus(L"原提醒已送达或取消，草稿仍保留。请选择“处理冲突”重新开始或另存为新提醒。", true);
        }
        else if (selectedItem != snapshot_.end()
            && (selectedItem->text != originalText_ || selectedItem->dueAtFileTime != originalDue_
                || selectedItem->createdAtFileTime != originalCreatedAt_ || selectedItem->attachments != originalAttachments_))
            SetStatus(Failure(ReminderOperationFailure::EditConflict), true);
        const auto query = Text(search_);
        const auto now = GetCurrentReminderUtcFileTime();
        DYNAMIC_TIME_ZONE_INFORMATION timezone{};
        const bool hasTimezone = GetDynamicTimeZoneInformation(&timezone) != TIME_ZONE_ID_INVALID;
        std::vector<ReminderItem> snapshot;
        for (const auto& item : snapshot_)
        {
            if ((dateFilter_ == ReminderListDateFilter::All || hasTimezone)
                && MatchesReminderListDate(item.dueAtFileTime, dateFilter_, now, timezone)
                && MatchesNotebookQuery(item.text, query)) snapshot.push_back(item);
        }
        const bool changed = snapshot.size() != items_.size() || !std::equal(snapshot.begin(), snapshot.end(), items_.begin(),
            [](const ReminderItem& a, const ReminderItem& b) { return a.id == b.id && a.text == b.text
                && a.dueAtFileTime == b.dueAtFileTime && a.createdAtFileTime == b.createdAtFileTime; });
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
            SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
            updating_ = false;
        }
        const auto selection = std::find_if(items_.begin(), items_.end(), [this](const auto& item) { return item.id == selectedId_; });
        SendMessageW(list_, LB_SETCURSEL, selection == items_.end() ? -1 : selection - items_.begin(), 0);
        InvalidateRect(list_, nullptr, FALSE);
        rail_.Refresh(); RefreshActions();
    }
    catch (...) { updating_ = false; SetStatus(L"提醒列表暂时无法读取。", true); }
}

void ReminderWindow::RefreshActions() noexcept
{
    // A receiving callback may pump messages. Keep every source control locked
    // until it has accepted or rejected the exact selected record.
    for (const HWND child : {list_, input_, time_, date_, search_, newButton_, pin_, showCard_})
        EnableWindow(child, !returning_);
    for (const HWND child : dateFilters_) EnableWindow(child, !returning_);
    for (const HWND child : buttons_) EnableWindow(child, !returning_);
    if (returning_) return;
    const auto state = service_.GetLastLoadStatus();
    const bool writable = state == StoreLoadStatus::Loaded || state == StoreLoadStatus::Missing;
    const bool canCommit = writable && !draftRecoveryFailed_;
    SetWindowTextW(attachmentsButton_, (L"附件 (" + std::to_wstring(attachments_.size()) + L")").c_str());
    EnableWindow(attachmentsButton_, attachmentStore_ && !IsBusy());
    const auto now = GetCurrentReminderUtcFileTime();
    const auto due = ChosenDue();
    const auto body = ReminderBody(input_);
    const bool valid = IsSafeReminderText(body) && due > now;
    const bool conflict = EditorConflict();
    SetWindowTextW(newButton_, conflict ? L"处理冲突" : L"新建提醒");
    EnableWindow(input_, writable); EnableWindow(time_, writable); EnableWindow(date_, writable);
    EnableWindow(buttons_[1], canCommit && !selectedId_ && valid);
    EnableWindow(buttons_[2], canCommit && selectedId_ != 0 && valid && EditorDirty());
    EnableWindow(buttons_[3], canCommit && selectedId_ != 0);
    EnableWindow(pin_, canCommit && !IsBusy() && selectedId_ != 0 && !conflict && static_cast<bool>(onPinToDesktop));
    EnableWindow(showCard_, canCommit && !IsBusy() && selectedId_ != 0 && !conflict && static_cast<bool>(onShowCard));
    ShowWindow(buttons_[2], selectedId_ ? SW_SHOWNA : SW_HIDE);
    ShowWindow(buttons_[1], selectedId_ ? SW_HIDE : SW_SHOWNA);
    ShowWindow(buttons_[3], selectedId_ ? SW_SHOWNA : SW_HIDE);
    const auto bounds = V::Pixels(layout_.create, dpi_);
    RECT current{};
    GetClientRect(buttons_[1], &current);
    if (current.right != bounds.right - bounds.left || current.bottom != bounds.bottom - bounds.top)
        SetWindowPos(buttons_[1], nullptr, 0, 0, std::max(1L, bounds.right - bounds.left),
            std::max(1L, bounds.bottom - bounds.top), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    for (int i = 4; i < 9; ++i) InvalidateRect(buttons_[i], nullptr, FALSE);
    for (int i = 0; i < 3; ++i)
    {
        if (static_cast<int>(dateFilter_) == i)
            SetPropW(dateFilters_[i], ActiveFilterProperty, reinterpret_cast<HANDLE>(INT_PTR{1}));
        else RemovePropW(dateFilters_[i], ActiveFilterProperty);
        InvalidateRect(dateFilters_[i], nullptr, FALSE);
    }
    layout_.hasSelection = selectedId_ != 0;
    layout_.modeText = std::wstring(selectedId_ ? L"编辑提醒" : L"新建提醒") + L" · " + std::to_wstring(CountReminderTextCharacters(body)) + L" / 120";
    layout_.subtitleText = std::to_wstring(snapshot_.size()) + L" 条待提醒 · 当前显示 " + std::to_wstring(items_.size()) + L" 条";
    const bool editorInSnapshot = selectedId_ && std::any_of(snapshot_.begin(), snapshot_.end(),
        [this](const auto& item) { return item.id == selectedId_; });
    const bool editorVisible = selectedId_ && std::any_of(items_.begin(), items_.end(),
        [this](const auto& item) { return item.id == selectedId_; });
    constexpr const wchar_t* filterHints[]{L"全部提醒 · 日期按本机时区", L"今天的待提醒 · 本机日期", L"明天的待提醒 · 本机日期"};
    layout_.listHintText = editorInSnapshot && !editorVisible
        ? L"编辑项已隐藏，草稿保留" : filterHints[static_cast<int>(dateFilter_)];
    layout_.previewText = due ? due > now ? L"提醒时间：" + FormatReminderDue(due, now)
        : L"这个时间已过去，请调整日期或时间" : L"选择日期并填写时间，或使用快捷时间";
    const int minutes = choice_ == ReminderTimeChoice::TenMinutes ? 10 : choice_ == ReminderTimeChoice::ThirtyMinutes ? 30 : choice_ == ReminderTimeChoice::OneHour ? 60 : 0;
    if (minutes)
    {
        layout_.previewText = L"保存后 " + std::to_wstring(minutes) + L" 分钟提醒 · " + FormatReminderDue(due, now);
        if (GetFocus() != time_ && GetFocus() != date_) SetCalendarTime(due);
    }
    if (CountReminderTextCharacters(body) > MaximumReminderTextCharacters) layout_.previewText = L"内容超过 120 字，请精简后保存";
    const auto preview = V::Pixels(layout_.preview, dpi_);
    InvalidateRect(window_, &preview, FALSE);
    const auto subtitle = V::Pixels(layout_.subtitle, dpi_);
    InvalidateRect(window_, &subtitle, FALSE);
    const auto mode = V::Pixels(layout_.mode, dpi_);
    InvalidateRect(window_, &mode, FALSE);
    const auto listHint = V::Pixels(layout_.listHint, dpi_);
    InvalidateRect(window_, &listHint, FALSE);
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
    const auto id = items_[index].id;
    if (id == selectedId_) return;
    if (!ProtectEditor()) { Refresh(); return; }
    const auto found = std::find_if(snapshot_.begin(), snapshot_.end(), [id](const auto& item) { return item.id == id; });
    if (found == snapshot_.end()) return;
    LoadEditor(*found);
    Refresh(); SetStatus({});
    SetFocus(input_); EnsureFocusVisible();
}

bool ReminderWindow::CanAcceptEditorDraft() const
{
    return !IsBusy() && !composing_ && !draftRecoveryFailed_
        && (!input_ || (!EditorDirty() && !EditorConflict()));
}

bool ReminderWindow::OpenRecord(std::uint64_t id, std::wstring_view draft,
    const std::optional<ReminderEditorDraft>& timeDraft)
{
    if (returning_) return false;
    if (timeDraft)
    {
        // A transfer must not silently save or replace this editor's own draft.
        if (!input_ || !CanAcceptEditorDraft())
        {
            SetStatus(L"面板还有未处理的草稿。两边的内容和时间都保留着，请先保存或放弃这里的草稿，再重新打开卡片。", true);
            return false;
        }
        const auto state = service_.GetLastLoadStatus();
        if ((state != StoreLoadStatus::Loaded && state != StoreLoadStatus::Missing)
            || (timeDraft->minutes != 0 && timeDraft->minutes != 10 && timeDraft->minutes != 30 && timeDraft->minutes != 60))
            return false;
        const auto pending = service_.GetPendingSnapshot();
        const auto found = std::find_if(pending.begin(), pending.end(), [id](const auto& item) { return item.id == id; });
        if (id)
        {
            if (found == pending.end() || ToNotebookEditorText(found->text) != ToNotebookEditorText(timeDraft->originalText)
                || found->dueAtFileTime != timeDraft->originalDue
                || (timeDraft->originalCreatedAt && found->createdAtFileTime != timeDraft->originalCreatedAt))
            {
                SetStatus(L"原提醒已修改、送达或取消。卡片草稿仍保留，请先确认最新记录。", true);
                return false;
            }
            LoadEditor(*found);
        }
        else ResetEditor();
        updating_ = true; SetWindowTextW(input_, std::wstring(draft).c_str()); updating_ = false;
        absoluteDue_ = timeDraft->absoluteDue;
        choice_ = timeDraft->minutes == 10 ? ReminderTimeChoice::TenMinutes
            : timeDraft->minutes == 30 ? ReminderTimeChoice::ThirtyMinutes
            : timeDraft->minutes == 60 ? ReminderTimeChoice::OneHour : ReminderTimeChoice::None;
        SetCalendarTime(ChosenDue());
        ClearListFilters();
        Refresh();
        ScheduleDraft();
        SetStatus(id ? L"内容和时间草稿已带入，保存修改后才会更新提醒。" : L"内容和时间草稿已带入，点击创建后才会安排提醒。");
        SetFocus(input_); EnsureFocusVisible(); return true;
    }
    if (!id)
    {
        if (!draft.empty()) return Prefill(draft);
        if (!ProtectEditor()) return false;
        ResetEditor(); ClearListFilters(); Refresh(); SetStatus({}); SetFocus(input_); return true;
    }
    // Validate the target before navigation can save this editor's draft.
    const auto pending = service_.GetPendingSnapshot();
    if (std::none_of(pending.begin(), pending.end(), [id](const auto& item) { return item.id == id; })) return false;
    if (!ProtectEditor()) return false;
    Refresh();
    const auto found = std::find_if(snapshot_.begin(), snapshot_.end(), [id](const auto& item) { return item.id == id; });
    if (found == snapshot_.end()) return false;
    LoadEditor(*found);
    if (!draft.empty()) { updating_ = true; SetWindowTextW(input_, std::wstring(draft).c_str()); updating_ = false; }
    if (!draft.empty()) ScheduleDraft();
    ClearListFilters();
    Refresh(); SetStatus({}); SetFocus(input_); EnsureFocusVisible(); return true;
}

void ReminderWindow::ClearListFilters() noexcept
{
    dateFilter_ = ReminderListDateFilter::All;
    const bool wasUpdating = updating_; updating_ = true;
    SetWindowTextW(search_, L"");
    updating_ = wasUpdating;
}

void ReminderWindow::SetCalendarTime(std::uint64_t due)
{
    const FILETIME file{static_cast<DWORD>(due), static_cast<DWORD>(due >> 32)};
    SYSTEMTIME utc{}, local{};
    if (!FileTimeToSystemTime(&file, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) return;
    wchar_t clock[8]{}; swprintf_s(clock, L"%02u:%02u", local.wHour, local.wMinute);
    const bool wasUpdating = updating_; updating_ = true;
    SendMessageW(date_, DTM_SETSYSTEMTIME, GDT_VALID, reinterpret_cast<LPARAM>(&local));
    SetWindowTextW(time_, clock);
    updating_ = wasUpdating;
}

void ReminderWindow::LoadEditor(const ReminderItem& item)
{
    preservingConflict_ = false;
    selectedId_ = item.id; originalText_ = item.text;
    originalDue_ = absoluteDue_ = item.dueAtFileTime;
    originalCreatedAt_ = item.createdAtFileTime;
    attachments_ = originalAttachments_ = item.attachments;
    updating_ = true;
    SetWindowTextW(input_, item.text.c_str());
    SetCalendarTime(item.dueAtFileTime);
    updating_ = false;
    choice_ = ReminderTimeChoice::None;
}

std::uint64_t ReminderWindow::ChosenDue() const
{
    if (choice_ == ReminderTimeChoice::TenMinutes || choice_ == ReminderTimeChoice::ThirtyMinutes || choice_ == ReminderTimeChoice::OneHour)
        return ResolveReminderTime(choice_, {}, GetCurrentReminderUtcFileTime());
    if (absoluteDue_) return absoluteDue_;
    SYSTEMTIME date{};
    if (SendMessageW(date_, DTM_GETSYSTEMTIME, 0, reinterpret_cast<LPARAM>(&date)) != GDT_VALID) return 0;
    return ResolveReminderTimeOnDate(date.wYear, date.wMonth, date.wDay, Text(time_));
}

bool ReminderWindow::EditorDirty() const
{
    if (attachments_ != originalAttachments_) return true;
    if (!selectedId_) return !Text(input_).empty()
        || choice_ != ReminderTimeChoice::ThirtyMinutes || absoluteDue_ != 0;
    if (Text(input_) != originalText_ || ChosenDue() != originalDue_) return true;
    // A differently formatted or incomplete clock is still editor input, even
    // when parsing it happens to produce the stored reminder's minute.
    const FILETIME file{static_cast<DWORD>(originalDue_), static_cast<DWORD>(originalDue_ >> 32)};
    SYSTEMTIME utc{}, local{}, calendar{};
    if (!FileTimeToSystemTime(&file, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)
        || SendMessageW(date_, DTM_GETSYSTEMTIME, 0, reinterpret_cast<LPARAM>(&calendar)) != GDT_VALID) return true;
    wchar_t clock[8]{}; swprintf_s(clock, L"%02u:%02u", local.wHour, local.wMinute);
    return Text(time_) != clock || calendar.wYear != local.wYear
        || calendar.wMonth != local.wMonth || calendar.wDay != local.wDay;
}

bool ReminderWindow::EditorConflict() const
{
    if (!selectedId_) return false;
    const auto pending = service_.GetPendingSnapshot();
    const auto latest = std::find_if(pending.begin(), pending.end(),
        [this](const auto& item) { return item.id == selectedId_; });
    return latest == pending.end() || latest->text != originalText_
        || latest->dueAtFileTime != originalDue_
        || latest->createdAtFileTime != originalCreatedAt_ || latest->attachments != originalAttachments_;
}

bool ReminderWindow::ResolveEditorConflict()
{
    if (prompting_ || composing_) return false;
    if (!EditorConflict()) return true;
    preservingConflict_ = true;
    prompting_ = true;
    const int answer = FloatingToolDialog::Show(window_,
        L"原提醒已在别处修改、送达或取消。当前草稿尚未保存。\n\n"
        L"是：放弃草稿，重新加载最新提醒（原提醒已删除时进入新建）\n"
        L"否：保留原提醒，将当前草稿另存为新提醒\n"
        L"取消：继续编辑，保留草稿和原始版本",
        L"处理提醒冲突", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    prompting_ = false;
    if (answer == IDYES)
    {
        if (!ClearStoredDraft(true))
        {
            SetStatus(L"草稿放弃决定未能保存，内容仍保留，请重试。", true);
            return false;
        }
        const auto pending = service_.GetPendingSnapshot();
        const auto latest = std::find_if(pending.begin(), pending.end(),
            [this](const auto& item) { return item.id == selectedId_; });
        if (latest != pending.end()) LoadEditor(*latest);
        else ResetEditor();
        Refresh();
        SetStatus(latest != pending.end() ? L"已放弃草稿并重新加载最新提醒。" : L"已放弃草稿，可以创建新提醒。");
        return true;
    }
    if (answer != IDNO) return false;
    const auto body = ReminderBody(input_);
    const auto due = ChosenDue();
    const auto result = service_.CreateDirect(body, due, &attachments_);
    if (!result.success)
    {
        Refresh(); SetStatus(Failure(result.failure), true);
        return false;
    }
    LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
        ProductEventSource::Reminder, ProductEventAction::Created);
    const auto pending = service_.GetPendingSnapshot();
    const auto created = std::find_if(pending.begin(), pending.end(),
        [&result](const auto& item) { return item.id == *result.reminderId; });
    if (created != pending.end()) LoadEditor(*created);
    else ResetEditor();
    const bool draftCleared = ClearStoredDraft();
    Refresh(); SetStatus(L"草稿已另存为新提醒，原提醒未被修改。");
    if (!draftCleared)
        SetStatus(L"新提醒已创建，但草稿存档未能清除，请重试保存草稿后再退出。", true);
    return true;
}

void ReminderWindow::ResetEditor(bool clearInput)
{
    preservingConflict_ = false;
    selectedId_ = absoluteDue_ = originalDue_ = originalCreatedAt_ = 0; originalText_.clear();
    attachments_.clear(); originalAttachments_.clear();
    choice_ = ReminderTimeChoice::ThirtyMinutes;
    updating_ = true;
    if (clearInput) SetWindowTextW(input_, L"");
    updating_ = false;
    SetCalendarTime(ChosenDue());
}

bool ReminderWindow::ProtectEditor()
{
    if (prompting_) return false;
    if (draftRecoveryFailed_)
    {
        prompting_ = true;
        const int answer = FloatingToolDialog::Show(window_,
            L"提醒草稿存档未能完整恢复，存档仍保留。\n\n是：明确放弃这个面板的存档草稿后继续\n否或取消：保留存档和当前输入",
            L"处理提醒草稿", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
        prompting_ = false;
        if (answer != IDYES) return false;
        if (ClearStoredDraft(true)) return true;
        SetStatus(L"草稿放弃决定未能保存，内容仍保留，请重试。", true);
        return false;
    }
    if (EditorConflict()) return ResolveEditorConflict();
    if (!EditorDirty()) return true;
    const bool valid = IsSafeReminderText(ReminderBody(input_)) && ChosenDue() > GetCurrentReminderUtcFileTime();
    // Existing records save valid edits when navigating. A new alert requires
    // an explicit create/save decision, including when the application exits.
    if (selectedId_ && valid)
    {
        return Execute(V::ReminderButton::Reschedule);
    }
    prompting_ = true;
    const int answer = FloatingToolDialog::Show(window_, valid
        ? L"这条新提醒还没有创建。\n\n是：创建提醒后继续\n否：放弃草稿\n取消：继续编辑"
        : L"当前草稿的内容或时间还不完整。\n\n是：放弃修改后继续\n否或取消：继续编辑",
        valid ? L"创建这条提醒？" : L"保留当前草稿？", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    prompting_ = false;
    if ((!valid && answer == IDYES) || (valid && answer == IDNO))
    {
        if (ClearStoredDraft(true)) return true;
        SetStatus(L"草稿放弃决定未能保存，内容仍保留，请重试。", true);
        return false;
    }
    if (!valid) return false;
    if (answer != IDYES) return false;
    return Execute(V::ReminderButton::Create);
}

void ReminderWindow::NewReminder()
{
    // Keep the recovered item open; a later ordinary New may clear it.
    if (!draftRecoveryFailed_ && EditorConflict())
    {
        static_cast<void>(ResolveEditorConflict());
        SetFocus(input_); EnsureFocusVisible();
        return;
    }
    if (!ProtectEditor()) return;
    ResetEditor();
    updating_ = true; SetWindowTextW(search_, L""); updating_ = false;
    Refresh(); SetStatus({}); SetFocus(input_); EnsureFocusVisible();
}

void ReminderWindow::EnsureFocusVisible() noexcept
{
    const HWND focus = GetFocus();
    if (!scrollMaximum_ || !IsChild(window_, focus) || !IsBodyControl(focus)) return;
    const RECT viewport = FloatingToolVisuals::Pixels(layout_.body, dpi_);
    int offset = scrollOffset_;
    POINT caret{};
    if ((focus == input_ || focus == time_ || focus == search_) && GetCaretPos(&caret))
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

void ReminderWindow::ShowAttachments()
{
    if (!attachmentStore_ || IsBusy()) return;
    if (composing_) { SetStatus(L"请先完成输入，再编辑附件。", true); return; }
    const auto state = service_.GetLastLoadStatus();
    prompting_ = true;
    try
    {
        const bool changed = LocalAttachmentWindow::Show(window_, *attachmentStore_, attachments_,
            state == StoreLoadStatus::Loaded || state == StoreLoadStatus::Missing);
        prompting_ = false;
        if (changed) { ScheduleDraft(); SetStatus(L"附件关联已更新，请保存提醒；移除只解除关联，文件仍保留。"); }
    }
    catch (...) { prompting_ = false; SetStatus(L"附件窗口未能打开，草稿仍保留。", true); }
    RefreshActions();
}

void ReminderWindow::ChooseTime()
{
    if (timePicker_.IsVisible()) { timePicker_.Hide(true); return; }
    auto anchor = V::Pixels(layout_.timeFrame, dpi_);
    MapWindowPoints(window_, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
    timePicker_.Show(window_, time_, anchor, dpi_);
}

void ReminderWindow::ShowSelectedCard()
{
    if (!IsVisible() || IsBusy() || draftRecoveryFailed_ || !selectedId_ || !onShowCard) return;
    if (composing_ || FloatingToolStyle::ImeActive(input_) || FloatingToolStyle::ImeActive(time_))
    {
        SetStatus(L"请先完成当前输入，内容和时间仍保留，再查看卡片。", true);
        SetFocus(input_); EnsureFocusVisible();
        return;
    }
    // This action never resolves a conflict by discarding or creating a record.
    if (EditorConflict())
    {
        preservingConflict_ = true;
        SetStatus(Failure(ReminderOperationFailure::EditConflict), true);
        SetFocus(input_); EnsureFocusVisible();
        return;
    }
    // Reschedule is the existing same-ID/CAS save. An unchanged stored record
    // is a readonly return and must not be revalidated as a new future alert.
    if (EditorDirty() && !Execute(V::ReminderButton::Reschedule))
    {
        SetFocus(input_); EnsureFocusVisible();
        return;
    }
    const auto id = selectedId_;
    const auto callback = onShowCard;
    timePicker_.Hide();
    returning_ = true;
    RefreshActions();
    bool accepted = false;
    try { accepted = callback(id); }
    catch (...) { /* A receiving failure leaves this saved editor available. */ }
    returning_ = false;
    RefreshActions();
    if (accepted) Hide();
    else
    {
        SetStatus(L"卡片暂时未能打开，面板内容和时间仍保留，可以再试一次。", true);
        SetForegroundWindow(window_); SetFocus(showCard_); EnsureFocusVisible();
    }
}

bool ReminderWindow::Execute(V::ReminderButton action)
{
    if (returning_ || draftRecoveryFailed_) return false;
    if (action == V::ReminderButton::Cancel && !selectedId_) return false;
    if (action == V::ReminderButton::Create && selectedId_) return false;
    if (action == V::ReminderButton::Reschedule && !selectedId_) return false;
    if (selectedId_ && EditorConflict())
    {
        preservingConflict_ = true;
        Refresh(); SetStatus(Failure(ReminderOperationFailure::EditConflict), true);
        return false;
    }
    auto due = std::uint64_t{};
    if (action != V::ReminderButton::Cancel)
    {
        due = ChosenDue();
        if (!due) { SetStatus(Failure(ReminderOperationFailure::InvalidTime), true); return false; }
    }
    const auto result = action == V::ReminderButton::Create ? service_.CreateDirect(ReminderBody(input_), due, &attachments_)
        : action == V::ReminderButton::Reschedule ? service_.UpdateDirectIfUnchanged(selectedId_,
            ReminderBody(input_), due, originalText_, originalDue_, &attachments_, &originalAttachments_)
        : service_.CancelDirectIfUnchanged(selectedId_, originalText_, originalDue_, &originalAttachments_);
    if (!result.success)
    {
        if (result.failure == ReminderOperationFailure::EditConflict
            || result.failure == ReminderOperationFailure::TargetUnavailable) preservingConflict_ = true;
        Refresh(); SetStatus(Failure(result.failure), true); return false;
    }
    LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction, ProductEventSource::Reminder,
        action == V::ReminderButton::Create ? ProductEventAction::Created
            : action == V::ReminderButton::Reschedule ? ProductEventAction::Rescheduled : ProductEventAction::Cancelled);
    if (action == V::ReminderButton::Reschedule)
    {
        const auto pending = service_.GetPendingSnapshot();
        const auto saved = std::find_if(pending.begin(), pending.end(),
            [this](const auto& item) { return item.id == selectedId_; });
        if (saved != pending.end()) LoadEditor(*saved);
        else ResetEditor();
    }
    else ResetEditor();
    const bool draftCleared = ClearStoredDraft();
    Refresh();
    SetStatus(action == V::ReminderButton::Cancel ? L"提醒已取消" : action == V::ReminderButton::Create
        ? L"提醒已创建，可以继续添加下一条" : L"提醒内容和时间已更新");
    SetFocus(input_);
    if (!draftCleared)
        SetStatus(L"提醒操作已完成，但草稿存档未能清除，请重试保存草稿后再退出。", true);
    return true;
}

bool ReminderWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (returning_ && (message.hwnd == window_ || IsChild(window_, message.hwnd)))
        return (message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST)
            || (message.message >= WM_MOUSEFIRST && message.message <= WM_MOUSELAST);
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
        const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (control && message.wParam == 'F') { SetFocus(search_); SendMessageW(search_, EM_SETSEL, 0, -1); EnsureFocusVisible(); return true; }
        if (control && message.wParam == 'N') { NewReminder(); return true; }
        if (control && message.wParam == 'S') { SendMessageW(buttons_[selectedId_ ? 2 : 1], BM_CLICK, 0, 0); return true; }
        if (message.wParam == VK_RETURN)
        {
            const auto filter = std::find(dateFilters_.begin(), dateFilters_.end(), message.hwnd);
            if (filter != dateFilters_.end() || message.hwnd == newButton_ || message.hwnd == pin_
                || message.hwnd == showCard_)
            {
                SendMessageW(message.hwnd, BM_CLICK, 0, 0);
                return true;
            }
            const auto found = std::find(buttons_.begin(), buttons_.end(), message.hwnd);
            if (message.hwnd == search_ || message.hwnd == list_) { SetFocus(input_); EnsureFocusVisible(); return true; }
            if (message.hwnd == date_) return false;
            SendMessageW(found == buttons_.end() ? buttons_[selectedId_ ? 2 : 1] : *found, BM_CLICK, 0, 0);
            return true;
        }
    }
    const bool handled = IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
    if (handled && message.message == WM_KEYDOWN && message.wParam == VK_TAB) EnsureFocusVisible();
    return handled;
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
            due += L" · " + std::to_wstring((reminder.dueAtFileTime - now + 599999999) / 600000000) + L" 分钟后";
        else if (reminder.dueAtFileTime <= now) due += L" · 即将提醒";
        V::PaintReminderRow(item, dpi_, layout_, reminder.text, due);
    }
    catch (...) {}
}

LRESULT CALLBACK ReminderWindow::ControlProcedure(HWND window, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto* self = reinterpret_cast<ReminderWindow*>(data);
    if (self->returning_)
    {
        const bool inputMessage = (message >= WM_KEYFIRST && message <= WM_KEYLAST)
            || (message >= WM_MOUSEFIRST && message <= WM_MOUSELAST)
            || message == WM_IME_STARTCOMPOSITION || message == WM_IME_ENDCOMPOSITION
            || message == WM_IME_COMPOSITION;
        const bool editMutation = message == WM_SETTEXT || message == WM_CUT
            || message == WM_PASTE || message == WM_CLEAR || message == WM_UNDO
            || message == EM_REPLACESEL;
        if (inputMessage || editMutation
            || (window == self->date_ && message == DTM_SETSYSTEMTIME)
            || (window == self->list_ && message == LB_SETCURSEL)) return 0;
    }
    if (window == self->date_)
    {
        if (message == WM_ERASEBKGND) return 1;
        if (message == WM_LBUTTONDOWN)
        {
            SetFocus(window);
            RECT bounds{}; GetClientRect(window, &bounds);
            // Route through the control's native arrow hit area. Simulating F4
            // here can re-enter this mouse handler inside the date control.
            return DefSubclassProc(window, message, wParam, MAKELPARAM(bounds.right - 8, bounds.bottom / 2));
        }
        if (message == WM_PAINT || message == WM_PRINTCLIENT)
        {
            PAINTSTRUCT paint{}; RECT bounds{}; GetClientRect(window, &bounds);
            SYSTEMTIME date{}; SendMessageW(window, DTM_GETSYSTEMTIME, 0, reinterpret_cast<LPARAM>(&date));
            HDC dc = message == WM_PAINT ? BeginPaint(window, &paint) : reinterpret_cast<HDC>(wParam);
            V::PaintReminderDate(dc, bounds, self->dpi_, date, GetFocus() == window);
            if (message == WM_PAINT) EndPaint(window, &paint);
            return 0;
        }
        if (message == WM_SETFOCUS || message == WM_KILLFOCUS) InvalidateRect(window, nullptr, FALSE);
    }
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
    if ((window == self->input_ || window == self->time_ || window == self->search_) && (message == WM_PAINT || message == WM_PRINTCLIENT)
        && GetWindowTextLengthW(window) == 0 && !self->composing_)
    {
        const bool focused = GetFocus() == window;
        if (focused && message == WM_PAINT) HideCaret(window);
        const HDC dc = message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : GetDC(window);
        const int saved = SaveDC(dc);
        RECT r{}; GetClientRect(window, &r);
        FillRect(dc, &r, self->inputBrush_);
        SelectObject(dc, self->font_);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RuntimeUiTheme::MutedText);
        DrawTextW(dc, window == self->time_ ? L"HH:mm" : window == self->search_ ? L"搜索提醒…" : L"想在什么时候提醒什么事？", -1, &r,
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
                    SetTextColor(dc, RuntimeUiTheme::MutedText);
                    const wchar_t* emptyText = !Text(self->search_).empty() ? L"没有匹配的提醒"
                        : self->dateFilter_ == ReminderListDateFilter::Today ? L"今天没有待提醒"
                        : self->dateFilter_ == ReminderListDateFilter::Tomorrow ? L"明天没有待提醒" : L"还没有提醒";
                    DrawTextW(dc, self->service_.GetLastLoadStatus() == StoreLoadStatus::Error
                        ? L"提醒暂不可用" : emptyText, -1, &r,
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
    if (returning_ && (message == WM_COMMAND || message == WM_NOTIFY
        || message == WM_TIMER || message == WM_CLOSE || message == WM_VSCROLL
        || message == WM_MOUSEWHEEL)) return 0;
    switch (message)
    {
    case WM_CLOSE: Hide(); return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_VSCROLL:
        {
            SCROLLINFO scroll{sizeof(SCROLLINFO)}; scroll.fMask = SIF_ALL;
            GetScrollInfo(window_, SB_VERT, &scroll);
            switch (LOWORD(wParam))
            {
            case SB_LINEUP: scrollOffset_ -= RuntimeUiTheme::Scale(24, dpi_); break;
            case SB_LINEDOWN: scrollOffset_ += RuntimeUiTheme::Scale(24, dpi_); break;
            case SB_PAGEUP: scrollOffset_ -= scroll.nPage; break;
            case SB_PAGEDOWN: scrollOffset_ += scroll.nPage; break;
            case SB_THUMBTRACK: scrollOffset_ = scroll.nTrackPos; break;
            case SB_TOP: scrollOffset_ = 0; break;
            case SB_BOTTOM: scrollOffset_ = scrollMaximum_; break;
            }
            Layout();
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (scrollMaximum_) { scrollOffset_ -= GET_WHEEL_DELTA_WPARAM(wParam) * RuntimeUiTheme::Scale(48, dpi_) / WHEEL_DELTA; Layout(); return 0; }
        break;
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
            if (p.y >= 0 && p.y < RuntimeUiTheme::Scale(RuntimeUiTheme::HeaderHeight, dpi_)) return HTCAPTION;
        }
        return HTCLIENT;
    case WM_TIMER:
        if (wParam == RefreshTimer) Refresh();
        else if (wParam == StatusTimer) SetStatus({});
        else if (wParam == DraftTimer)
        {
            KillTimer(window_, DraftTimer);
            if (composing_ || FloatingToolStyle::ImeActive(input_) || FloatingToolStyle::ImeActive(time_))
                ScheduleDraft();
            else if (FlushDraft() && !error_ && (EditorDirty() || EditorConflict()))
                SetStatus(selectedId_ ? L"提醒修改草稿已保存，原提醒尚未变更。"
                    : L"提醒草稿已保存，尚未创建提醒。");
        }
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
        reinterpret_cast<MEASUREITEMSTRUCT*>(lParam)->itemHeight = RuntimeUiTheme::Scale(RuntimeUiTheme::ListRowHeight, dpi_);
        return TRUE;
    case WM_DRAWITEM:
        if (wParam == ListId) DrawRow(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        else if (wParam == ButtonId || wParam == ButtonId + 9)
            V::PaintReminderButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), dpi_, layout_,
                static_cast<V::ReminderButton>(wParam - ButtonId), false);
        else if (reinterpret_cast<DRAWITEMSTRUCT*>(lParam)->CtlType == ODT_BUTTON)
        {
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            const bool filterActive = wParam >= FilterId && wParam < FilterId + 3
                && static_cast<int>(dateFilter_) == static_cast<int>(wParam - FilterId);
            const bool presetActive = wParam >= ButtonId + 4 && wParam <= ButtonId + 8
                && static_cast<int>(choice_) == static_cast<int>(wParam - ButtonId - 3);
            RuntimeUiTheme::DrawButton(item, RuntimeUiTheme::GetButtonRole(item.hwndItem), filterActive || presetActive);
        }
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
            if (LOWORD(wParam) == SearchId) { Refresh(); return 0; }
            if (LOWORD(wParam) == TimeId)
            {
                choice_ = ReminderTimeChoice::None; absoluteDue_ = 0;
            }
            SetStatus({}); RefreshActions();
            ScheduleDraft();
        }
        else if (HIWORD(wParam) == EN_MAXTEXT) SetStatus(L"输入过长，请核对并缩短内容。", true);
        else if (LOWORD(wParam) == ListId && HIWORD(wParam) == LBN_SELCHANGE) SelectReminder();
        else if (LOWORD(wParam) == NewId && HIWORD(wParam) == BN_CLICKED) NewReminder();
        else if (LOWORD(wParam) == AttachmentsId && HIWORD(wParam) == BN_CLICKED) ShowAttachments();
        else if (LOWORD(wParam) == ShowCardId && HIWORD(wParam) == BN_CLICKED) ShowSelectedCard();
        else if (LOWORD(wParam) >= FilterId && LOWORD(wParam) < FilterId + 3 && HIWORD(wParam) == BN_CLICKED)
        {
            // Filtering only changes the list view. Never navigate or save the editor.
            dateFilter_ = static_cast<ReminderListDateFilter>(LOWORD(wParam) - FilterId);
            Refresh();
        }
        else if (LOWORD(wParam) == PinId && HIWORD(wParam) == BN_CLICKED && onPinToDesktop && selectedId_)
        {
            if (IsBusy() || draftRecoveryFailed_) return 0;
            if (EditorConflict()) { Refresh(); return 0; }
            const bool pinned = onPinToDesktop(selectedId_);
            SetStatus(pinned ? L"已留在桌面，到时仍会正常提醒。" : L"未能留在桌面，请确认提醒仍有效，或稍后再试。", !pinned);
        }
        else if (HIWORD(wParam) == BN_CLICKED && LOWORD(wParam) >= ButtonId && LOWORD(wParam) < ButtonId + 10)
        {
            const int index = LOWORD(wParam) - ButtonId;
            if (index == 0) Hide();
            else if (index <= 3) Execute(static_cast<V::ReminderButton>(index));
            else if (index == 9) ChooseTime();
            else
            {
                choice_ = static_cast<ReminderTimeChoice>(index - 3);
                absoluteDue_ = 0;
                if (index <= 6)
                {
                    SetCalendarTime(ChosenDue());
                }
                else
                {
                    auto clock = Text(time_); if (clock.empty()) clock = L"09:00";
                    SetCalendarTime(ResolveReminderTime(choice_, clock, GetCurrentReminderUtcFileTime()));
                    SetFocus(time_); EnsureFocusVisible();
                }
                SetStatus({}); RefreshActions();
                ScheduleDraft();
            }
        }
        return 0;
    case WM_NOTIFY:
        if (!updating_ && reinterpret_cast<NMHDR*>(lParam)->idFrom == DateId
            && reinterpret_cast<NMHDR*>(lParam)->code == DTN_DATETIMECHANGE)
        {
            choice_ = ReminderTimeChoice::None; absoluteDue_ = 0; SetStatus({}); RefreshActions();
            ScheduleDraft();
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
