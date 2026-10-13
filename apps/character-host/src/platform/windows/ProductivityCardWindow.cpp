#include "platform/windows/ProductivityCardWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "platform/windows/NotebookPageSource.h"
#include "reminder/ReminderSchedule.h"
#include "platform/windows/LocalAttachmentWindow.h"
#include <Windowsx.h>
#include <algorithm>
#include <stdexcept>

namespace V = FloatingToolVisuals;
namespace
{
constexpr int BodyId = 700, Primary = 701, Secondary = 702, Manage = 703, Close = 704, Fold = 705, Previous = 706, Next = 707, More = 708;
constexpr int Tab = 710, Auxiliary = 720, Preset = 730;
constexpr int Attachments = 740, Topmost = 741, CompleteCheck = 742;
constexpr std::size_t EditorTextCapacity = MaximumMemoCharacters * 2 + 1;
const wchar_t* Panel(ProductivityKind kind)
{
    return kind == ProductivityKind::Memo ? L"打开备忘录面板" : kind == ProductivityKind::Todo ? L"打开待办面板" : L"打开提醒面板";
}
}

void ProductivityCardWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost,
    ProductivityKind kind, bool browse, bool activate)
{
    if (!window_)
    {
        WNDCLASSW type{}; type.lpfnWndProc = Procedure; type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW); type.lpszClassName = desktop_ ? L"AIFriends.DesktopCard" : L"AIFriends.ProductivityCard";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) throw std::runtime_error("Productivity card registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT | (desktop_ && desktopTopmost_ ? WS_EX_TOPMOST : 0), type.lpszClassName, L"小棉的便签",
            WS_POPUP | WS_CLIPCHILDREN | WS_VSCROLL | (desktop_ ? WS_THICKFRAME : 0), 0, 0, 336, 384, desktop_ ? nullptr : owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Productivity card creation failed");
        try { CreateControls(); } catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
    }
    dpi_ = dpi;
    if (!IsVisible()) FloatingToolStyle::Place(window_, anchor, work, dpi, desktop_ ? 280 : 336, compact_ ? 64 : desktop_ ? 248 : 384, desktop_ ? desktopTopmost_ : topmost);
    if (!desktop_) ChooseKind(kind, browse);
    else if (draftRestorePending_)
    {
        for (const auto& draft : drafts_) if (draft.active) { Restore(draft); break; }
        draftRestorePending_ = false;
    }
    Layout();
    ShowWindow(window_, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
    SetTimer(window_, 1, 1000, nullptr);
    if (activate) { SetForegroundWindow(window_); SetFocus(capture_ ? body_ : primary_); EnsureFocusVisible(); }
}

void ProductivityCardWindow::CreateControls()
{
    auto button = [this](const wchar_t* text, int id)
    {
        const HWND child = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0,
            window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!child) throw std::runtime_error("Productivity action unavailable");
        V::StyleButton(child); SetPropW(child, L"AIFriends.PaperAction", reinterpret_cast<HANDLE>(1)); return child;
    };
    body_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(BodyId)), GetModuleHandleW(nullptr), nullptr);
    if (!body_ || !SetWindowSubclass(body_, BodyProcedure, 1, reinterpret_cast<DWORD_PTR>(this))) throw std::runtime_error("Productivity editor unavailable");
    SendMessageW(body_, EM_SETLIMITTEXT, EditorTextCapacity, 0);
    close_ = button(L"关闭", Close); fold_ = button(L"收起", Fold); previous_ = button(L"上一项", Previous); next_ = button(L"下一项", Next);
    primary_ = button(L"记下来", Primary); secondary_ = button(L"翻翻便签", Secondary); manage_ = button(Panel(key_.kind), Manage);
    more_ = button(L"背面的小事", More);
    constexpr const wchar_t* tabs[]{L"记一下", L"一起做", L"提醒我"};
    constexpr const wchar_t* presets[]{L"10 分钟后", L"30 分钟后", L"1 小时后"};
    for (int i = 0; i < 3; ++i)
    {
        tabs_[i] = button(tabs[i], Tab + i); presets_[i] = button(presets[i], Preset + i); auxiliary_[i] = button(L"", Auxiliary + i);
    }
    attachmentsButton_ = CreateWindowExW(0, L"BUTTON", L"附件 (0)", WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(Attachments)), GetModuleHandleW(nullptr), nullptr);
    topmostButton_ = CreateWindowExW(0, L"BUTTON", L"置顶", WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(Topmost)), GetModuleHandleW(nullptr), nullptr);
    completeCheck_ = CreateWindowExW(0, L"BUTTON", L"完成", WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(CompleteCheck)), GetModuleHandleW(nullptr), nullptr);
    if (!attachmentsButton_ || !topmostButton_ || !completeCheck_) throw std::runtime_error("Desktop attachment controls unavailable");
    rail_.Create(window_, body_, true);
    tooltip_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, window_, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!tooltip_) throw std::runtime_error("Floating action hint unavailable");
    SendMessageW(tooltip_, TTM_SETMAXTIPWIDTH, 0, 240);
    for (const HWND child : {close_, fold_, previous_, next_, primary_, secondary_, manage_, more_, tabs_[0], tabs_[1], tabs_[2],
        auxiliary_[0], auxiliary_[1], auxiliary_[2], presets_[0], presets_[1], presets_[2]})
    {
        TOOLINFOW tool{sizeof(tool)}; tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        tool.hwnd = window_; tool.uId = reinterpret_cast<UINT_PTR>(child); tool.lpszText = LPSTR_TEXTCALLBACKW;
        SendMessageW(tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
}

bool ProductivityCardWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void ProductivityCardWindow::Hide() noexcept
{
    if (window_)
    {
        Stash();
        if (!FlushDraft()) return;
        KillTimer(window_, 1); KillTimer(window_, 2); KillTimer(window_, 3); ShowWindow(window_, SW_HIDE);
    }
}
void ProductivityCardWindow::Destroy() noexcept
{
    if (body_) static_cast<void>(FlushDraft());
    draftRestorePending_ = std::any_of(drafts_.begin(), drafts_.end(), [](const auto& draft) { return draft.active; });
    onPin = {}; onUnpin = {}; onManage = {}; onRemind = {}; onFeedback = {}; onMoved = {};
    shadow_.Destroy(); rail_.Destroy();
    if (window_) DestroyWindow(window_);
    if (font_) DeleteObject(font_); if (bodyBrush_) DeleteObject(bodyBrush_);
    window_ = body_ = tooltip_ = nullptr; font_ = nullptr; bodyBrush_ = nullptr;
    attachmentsButton_ = topmostButton_ = completeCheck_ = nullptr;
    tabs_ = {}; auxiliary_ = {}; presets_ = {}; close_ = fold_ = previous_ = next_ = primary_ = secondary_ = manage_ = more_ = nullptr;
}
void ProductivityCardWindow::SetTopmost(bool value) noexcept
{
    if (window_ && !desktop_) SetWindowPos(window_, value ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
void ProductivityCardWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }

void ProductivityCardWindow::ApplyDesktopPlacement(int width, int height, bool topmost)
{
    if (!desktop_) return;
    expandedWidth_ = std::clamp(width, 280, 4096); expandedHeight_ = std::clamp(height, 248, 4096);
    desktopTopmost_ = topmost;
    if (window_)
    {
        SetWindowPos(window_, nullptr, 0, 0,
            RuntimeUiTheme::Scale(expandedWidth_, dpi_), RuntimeUiTheme::Scale(compact_ ? 64 : expandedHeight_, dpi_),
            SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
        Layout();
        SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void ProductivityCardWindow::DesktopPlacementChanged()
{
    if (!desktop_ || !window_) return;
    RECT bounds{}; GetWindowRect(window_, &bounds);
    expandedWidth_ = std::clamp(MulDiv(bounds.right - bounds.left, 96, dpi_), 280, 4096);
    if (!compact_) expandedHeight_ = std::clamp(MulDiv(bounds.bottom - bounds.top, 96, dpi_), 248, 4096);
    if (onMoved) onMoved(bounds, dpi_, compact_);
}

std::wstring ProductivityCardWindow::Text() const
{
    const int length = GetWindowTextLengthW(body_); std::wstring value(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(body_, value.data(), length + 1); value.resize(length); return value;
}
std::uint64_t ProductivityCardWindow::Due() const
{
    return minutes_ > 0 ? GetCurrentReminderUtcFileTime() + static_cast<std::uint64_t>(minutes_) * 600000000ULL : absoluteDue_;
}
bool ProductivityCardWindow::Dirty() const
{
    return capture_ && (Text() != original_ || (key_.kind == ProductivityKind::Reminder
        && (key_.id.empty() ? minutes_ != 30 || absoluteDue_ != 0 : minutes_ > 0 || absoluteDue_ != originalDue_)));
}
void ProductivityCardWindow::ConfigureDraftStore(std::shared_ptr<ProductivityDraftStore> store, std::wstring surface)
{
    draftStore_ = std::move(store); draftSurface_ = std::move(surface);
    drafts_ = {}; draftRestorePending_ = false;
    if (!draftStore_) return;
    for (const auto& saved : draftStore_->GetSurface(draftSurface_))
    {
        const auto index = static_cast<std::size_t>(saved.key.kind);
        if (index >= drafts_.size()) continue;
        drafts_[index] = {true, saved.key, saved.text, saved.original, saved.due, saved.originalDue,
            saved.minutes, saved.originalCreatedAt};
        draftRestorePending_ = true;
    }
}

void ProductivityCardWindow::ScheduleDraftSave() noexcept
{
    if (draftStore_ && window_ && !updating_) SetTimer(window_, 3, 650, nullptr);
}

bool ProductivityCardWindow::FlushDraft() noexcept
{
    if (!draftStore_) return true;
    try
    {
        if (composing_) return false;
        if (!draftRestorePending_) Stash(false);
        std::vector<ProductivityDraft> saved;
        for (const auto& draft : drafts_) if (draft.active)
            saved.push_back({draftSurface_, draft.key, draft.text, draft.original, draft.due,
                draft.originalDue, draft.originalCreatedAt, draft.minutes, 0});
        const bool persisted = draftStore_->UpdateSurface(draftSurface_, saved);
        if (!persisted && body_) SetMessage(L"草稿尚未保存到磁盘，内容仍在，请稍后重试。", true);
        return persisted;
    }
    catch (...) { if (body_) SetMessage(L"草稿尚未保存到磁盘，内容仍在，请稍后重试。", true); return false; }
}

void ProductivityCardWindow::Stash(bool finishComposition)
{
    if (!body_ || !capture_) return;
    if (finishComposition && composing_ && GetFocus() == body_)
    {
        const HIMC context = ImmGetContext(body_);
        if (context) { ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0); ImmReleaseContext(body_, context); }
    }
    drafts_[static_cast<int>(key_.kind)] = {Dirty() || HasConflict(), key_, Text(), original_, absoluteDue_, originalDue_, minutes_, originalCreatedAt_};
}
void ProductivityCardWindow::Restore(const Draft& draft)
{
    const auto previous = Text();
    updating_ = true;
    bool accepted = false;
    try { accepted = SetWindowTextW(body_, draft.text.c_str()) != FALSE && Text() == draft.text; }
    catch (...) { SetWindowTextW(body_, previous.c_str()); updating_ = false; draftRestorePending_ = true; throw; }
    if (!accepted)
    {
        SetWindowTextW(body_, previous.c_str()); updating_ = false;
        draftRestorePending_ = true;
        throw std::runtime_error("Productivity draft was not restored completely");
    }
    updating_ = false;
    moreExpanded_ = false; key_ = draft.key; original_ = draft.original; absoluteDue_ = draft.due; originalDue_ = draft.originalDue; minutes_ = draft.minutes; originalCreatedAt_ = draft.originalCreatedAt;
    capture_ = true; record_ = key_.id.empty() ? std::nullopt : service_.Find(key_);
    message_ = key_.kind == ProductivityKind::Reminder ? L"已恢复提醒草稿。请先核对现有提醒；恢复不会创建或修改提醒。" : L"已恢复草稿。请先核对现有记录，恢复不会自动保存。"; error_ = false; Layout();
}
bool ProductivityCardWindow::Capture(ProductivityKind kind, std::wstring_view text, std::uint64_t due)
{
    if (!body_ || text.size() > EditorTextCapacity
        || text.find(L'\0') != std::wstring_view::npos) return false;
    const auto candidate = ToNotebookEditorText(text);
    if (candidate.size() > EditorTextCapacity) return false;
    Stash();
    const auto previousText = Text();
    bool accepted = false;
    updating_ = true;
    try
    {
        accepted = SetWindowTextW(body_, candidate.c_str()) != FALSE;
        updating_ = false;
        accepted = accepted && Text() == candidate;
    }
    catch (...)
    {
        updating_ = true; SetWindowTextW(body_, previousText.c_str()); updating_ = false;
        throw;
    }
    if (!accepted)
    {
        updating_ = true; SetWindowTextW(body_, previousText.c_str()); updating_ = false;
        SetMessage(L"正文暂未能完整接收，请核对当前内容后重试。", true);
        return false;
    }
    // Only a complete editor round trip may replace the previous draft metadata.
    moreExpanded_ = false; key_ = {kind, {}}; record_.reset(); capture_ = true; original_.clear(); originalDue_ = 0;
    absoluteDue_ = due; minutes_ = due ? 0 : 30; originalCreatedAt_ = 0;
    message_.clear(); error_ = false; Layout(); SetFocus(body_); EnsureFocusVisible();
    ScheduleDraftSave();
    return true;
}
void ProductivityCardWindow::ShowRecord(const ProductivityRecord& record)
{
    Stash(); moreExpanded_ = false; key_ = record.key; record_ = record; capture_ = false;
    original_ = key_.kind == ProductivityKind::Reminder ? record.text : ToNotebookEditorText(record.text);
    absoluteDue_ = originalDue_ = record.due; minutes_ = 0; originalCreatedAt_ = record.createdAt;
    updating_ = true; SetWindowTextW(body_, original_.c_str()); updating_ = false;
    message_.clear(); error_ = false; Layout();
}
bool ProductivityCardWindow::OpenRecord(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost, const ProductivityKey& key)
{
    if (IsBusy() || composing_ || key.id.empty()) return false;
    const auto target = key;
    const int index = static_cast<int>(target.kind);
    if (index < 0 || index >= static_cast<int>(drafts_.size())) return false;
    // A cached draft of another page must not be replaced by direct navigation.
    const auto& cached = drafts_[index];
    if (cached.active && (!capture_ || key_.kind != target.kind || cached.key != key_
        || cached.text != Text() || cached.original != original_
        || cached.due != absoluteDue_ || cached.originalDue != originalDue_
        || cached.minutes != minutes_)) return false;
    if (!service_.Find(target) || !ProtectDraft()) return false;
    // Draft protection can write or show a confirmation; re-read this exact ID.
    const auto record = service_.Find(target);
    if (!record) return false;
    Show(owner, anchor, work, dpi, topmost, target.kind, false, false);
    ShowRecord(*record);
    SetForegroundWindow(window_); SetFocus(primary_); EnsureFocusVisible();
    return IsVisible() && key_ == target;
}

void ProductivityCardWindow::ChooseKind(ProductivityKind kind, bool browse)
{
    if (!draftRestorePending_ && key_.kind == kind && HasDraft()) return;
    if (draftRestorePending_) { capture_ = false; draftRestorePending_ = false; }
    else
    {
        Stash();
        if (draftStore_) static_cast<void>(FlushDraft());
    }
    const auto draft = drafts_[static_cast<int>(kind)];
    if (draft.active) { Restore(draft); return; }
    capture_ = false;
    key_.kind = kind;
    if (browse)
    {
        const auto records = BrowseRecords();
        if (!records.empty()) { ShowRecord(records.front()); return; }
    }
    Capture(kind);
}
std::vector<ProductivityRecord> ProductivityCardWindow::BrowseRecords() const
{
    auto records = service_.Records(key_.kind);
    if (key_.kind == ProductivityKind::Todo) std::erase_if(records, [](const auto& item) { return item.completed; });
    return records;
}
void ProductivityCardWindow::Browse(int direction)
{
    if (!ProtectDraft()) return;
    const auto records = BrowseRecords();
    if (records.empty())
    {
        Capture(key_.kind);
        SetMessage(key_.kind == ProductivityKind::Todo ? L"眼前的事都完成啦，可以歇一会儿。" : L"还没有记录，想记点什么？"); return;
    }
    const auto found = std::find_if(records.begin(), records.end(), [this](const auto& item) { return item.key == key_; });
    const int count = static_cast<int>(records.size());
    const int current = found == records.end() ? direction > 0 ? -1 : 0 : static_cast<int>(found - records.begin());
    ShowRecord(records[(current + direction + count) % count]);
}
void ProductivityCardWindow::Edit()
{
    if (!record_) return;
    if (capture_) { SetFocus(body_); EnsureFocusVisible(); return; }
    const auto latest = service_.Find(key_);
    if (!latest) { Refresh(); return; }
    record_ = latest;
    moreExpanded_ = false; capture_ = true;
    original_ = key_.kind == ProductivityKind::Reminder ? record_->text : ToNotebookEditorText(record_->text);
    absoluteDue_ = originalDue_ = record_->due; minutes_ = 0; originalCreatedAt_ = record_->createdAt;
    updating_ = true; SetWindowTextW(body_, original_.c_str()); updating_ = false;
    message_.clear(); error_ = false; if (compact_) SetCompact(false); Layout();
    SetFocus(body_); SendMessageW(body_, EM_SETSEL, 0, -1); EnsureFocusVisible();
}
bool ProductivityCardWindow::CancelEdit()
{
    if (draftStore_)
    {
        Stash();
        std::vector<ProductivityDraft> current, remaining;
        for (const auto& draft : drafts_) if (draft.active)
        {
            ProductivityDraft saved{draftSurface_, draft.key, draft.text, draft.original, draft.due,
                draft.originalDue, draft.originalCreatedAt, draft.minutes, 0};
            current.push_back(saved);
            if (draft.key.kind != key_.kind) remaining.push_back(std::move(saved));
        }
        if (!draftStore_->UpdateSurface(draftSurface_, remaining))
        {
            // UpdateSurface keeps pending changes on IO failure. Restore the
            // retained editor snapshot as pending so retry cannot discard it.
            static_cast<void>(draftStore_->UpdateSurface(draftSurface_, current));
            SetMessage(L"放弃草稿尚未保存，内容仍保留，请稍后重试。", true);
            return false;
        }
    }
    drafts_[static_cast<int>(key_.kind)].active = false;
    capture_ = false;
    const auto record = service_.Find(key_);
    if (record) ShowRecord(*record);
    else { Capture(key_.kind); drafts_[static_cast<int>(key_.kind)].active = false; }
    return true;
}

bool ProductivityCardWindow::HasConflict() const
{
    if (!capture_ || key_.id.empty()) return false;
    if (key_.kind != ProductivityKind::Reminder && !Dirty()) return false;
    const auto current = service_.Find(key_);
    if (!current) return true;
    if (key_.kind == ProductivityKind::Reminder) return !originalCreatedAt_ || current->createdAt != originalCreatedAt_
        || current->text != original_ || current->due != originalDue_;
    const auto latest = ToNotebookEditorText(current->text);
    return latest != original_ && latest != Text();
}

bool ProductivityCardWindow::SaveDraft(bool saveConflictAsNew)
{
    if (!capture_ || saving_) return !Dirty();
    if (key_.kind != ProductivityKind::Reminder && !key_.id.empty() && !Dirty())
    {
        if (const auto current = service_.Find(key_)) ShowRecord(*current);
        return true;
    }
    const bool conflict = HasConflict();
    if (key_.kind != ProductivityKind::Reminder && conflict && !saveConflictAsNew)
    {
        SetMessage(L"原记录已在别处修改或删除，草稿仍保留。可另存为新卡片，或放弃修改载入最新。", true);
        return false;
    }
    saving_ = true; Actions();
    const auto target = key_.kind == ProductivityKind::Reminder
        ? saveConflictAsNew ? ProductivityKey{key_.kind, {}} : key_
        : conflict || (!key_.id.empty() && !service_.Find(key_)) ? ProductivityKey{key_.kind, {}} : key_;
    const auto result = key_.kind == ProductivityKind::Reminder && !target.id.empty()
        ? service_.SaveReminderIfUnchanged(target, original_, originalDue_, Text(), Due(), originalCreatedAt_)
        : service_.Save(target, Text(), key_.kind == ProductivityKind::Reminder ? Due() : 0);
    saving_ = false;
    if (!result.success) { SetMessage(result.message, true); Actions(); return false; }
    drafts_[static_cast<int>(key_.kind)].active = false;
    capture_ = false;
    const bool draftUpdated = FlushDraft();
    if (const auto record = service_.Find(result.key)) ShowRecord(*record);
    // Business identity changes independently of desktop layout persistence.
    // Future edits must use the new surface even if re-pinning the key fails.
    if (desktop_ && draftStore_)
        draftSurface_ = L"desktop:" + std::to_wstring(static_cast<int>(result.key.kind)) + L":" + result.key.id;
    SetMessage(draftUpdated ? result.message : result.message + L" 正文已保存，草稿存档尚未更新，请稍后重试。", !draftUpdated);
    if (onFeedback) onFeedback(key_.kind, false, result.message);
    Actions(); return true;
}

bool ProductivityCardWindow::ProtectDraft()
{
    if (!Dirty() && !HasConflict()) return true;
    if (IsBusy()) return false;
    if (key_.kind == ProductivityKind::Reminder && HasConflict()) return ResolveReminderConflict();
    if (key_.kind != ProductivityKind::Reminder && IsValidNotebookEditorText(Text())) return SaveDraft();
    prompting_ = true;
    const int answer = MessageBoxW(window_, L"这张卡片还有未保存的内容。\n\n是：保存后继续\n否：放弃修改\n取消：继续编辑", L"保存这张卡片？", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    prompting_ = false;
    if (answer == IDYES) return SaveDraft();
    if (answer != IDNO) return false;
    return CancelEdit();
}

bool ProductivityCardWindow::ResolveReminderConflict()
{
    if (IsBusy()) return false;
    prompting_ = true;
    const int answer = MessageBoxW(window_, L"原提醒已在别处修改、送达或取消。当前草稿和原时间都保留着。\n\n是：放弃草稿，重新载入当前记录\n否：把草稿另存为新提醒\n取消：保留草稿，继续编辑", L"处理提醒编辑冲突", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    prompting_ = false;
    if (answer == IDYES) return CancelEdit();
    if (answer == IDNO) return SaveDraft(true);
    return false;
}

bool ProductivityCardWindow::ConfirmCurrentDraft()
{
    if (IsBusy()) return false;
    return ProtectDraft();
}

bool ProductivityCardWindow::ConfirmExit()
{
    if (IsBusy()) return false;
    if (composing_ || (body_ && GetFocus() == body_))
    {
        const HIMC context = ImmGetContext(body_);
        if (context) { ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0); ImmReleaseContext(body_, context); }
    }
    Stash();
    if (draftStore_) return FlushDraft();
    for (int i = 0; i < 3; ++i)
    {
        const auto draft = drafts_[i]; if (!draft.active) continue;
        if (desktop_ && compact_) SetCompact(false);
        Restore(draft); ClampToWorkArea(); ShowWindow(window_, SW_SHOW); SetForegroundWindow(window_); SetFocus(body_);
        if (!ProtectDraft()) return false;
        drafts_[i].active = false;
    }
    return true;
}

void ProductivityCardWindow::SetMessage(std::wstring text, bool error)
{
    message_ = std::move(text); error_ = error; Actions(); InvalidateRect(window_, nullptr, FALSE);
}
void ProductivityCardWindow::Refresh()
{
    if (!window_) return;
    if (!capture_ && !key_.id.empty())
    {
        const auto record = service_.Find(key_);
        if (record && (!record_ || record->text != record_->text || record->completed != record_->completed || record->due != record_->due || record->attachments != record_->attachments)) ShowRecord(*record);
        else if (!record && service_.CanWrite(key_.kind))
        {
            record_.reset(); SetMessage(key_.kind == ProductivityKind::Reminder ? L"这条提醒已送达或被取消。" : L"这张卡片已在面板里删除。", true);
        }
    }
    Actions(); rail_.Refresh();
}

void ProductivityCardWindow::Actions()
{
    if (!body_ || !primary_) return;
    const bool conflict = HasConflict();
    if (conflict && !conflictShown_ && message_.empty())
    {
        message_ = key_.kind == ProductivityKind::Reminder
            ? L"原提醒已在别处修改、送达或取消，草稿和原时间仍保留。请选择处理编辑冲突。"
            : L"原记录已在别处修改或删除，草稿仍保留。可另存为新卡片，或放弃修改载入最新。";
        error_ = true;
    }
    conflictShown_ = conflict;
    const bool writable = service_.CanWrite(key_.kind) && !IsBusy();
    SendMessageW(body_, EM_SETREADONLY, !capture_, 0);
    SendMessageW(body_, EM_SETLIMITTEXT, EditorTextCapacity, 0);
    const auto text = Text();
    const auto notebookCharacters = key_.kind == ProductivityKind::Reminder
        ? 0 : NotebookEditorStorageLength(text);
    std::wstring reminderText;
    std::size_t reminderCharacters = 0;
    if (key_.kind == ProductivityKind::Reminder)
    {
        reminderText = text;
        for (auto& ch : reminderText) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
        reminderText = TrimReminderText(reminderText);
        reminderCharacters = CountReminderTextCharacters(reminderText);
    }
    const bool valid = key_.kind == ProductivityKind::Reminder
        ? IsSafeReminderText(reminderText) && Due() > GetCurrentReminderUtcFileTime()
        : IsValidNotebookEditorText(text);
    EnableWindow(primary_, writable && (capture_ ? valid : record_.has_value()));
    EnableWindow(body_, !capture_ || service_.CanWrite(key_.kind));
    EnableWindow(secondary_, !IsBusy());
    for (int i = 0; i < 3; ++i)
    {
        ShowWindow(tabs_[i], !desktop_ && !compact_ ? SW_SHOWNA : SW_HIDE);
        ShowWindow(presets_[i], !compact_ && !(desktop_ && moreExpanded_) && capture_ && key_.kind == ProductivityKind::Reminder ? SW_SHOWNA : SW_HIDE);
        ShowWindow(auxiliary_[i], !compact_ && moreExpanded_ ? SW_SHOWNA : SW_HIDE);
        EnableWindow(auxiliary_[i], writable);
        InvalidateRect(tabs_[i], nullptr, FALSE); InvalidateRect(presets_[i], nullptr, FALSE);
    }
    for (const auto child : {body_, primary_, secondary_}) ShowWindow(child, compact_ ? SW_HIDE : SW_SHOWNA);
    ShowWindow(secondary_, !compact_ && (!desktop_ || capture_ || moreExpanded_) ? SW_SHOWNA : SW_HIDE);
    ShowWindow(manage_, !compact_ && (!desktop_ || moreExpanded_) ? SW_SHOWNA : SW_HIDE);
    ShowWindow(more_, compact_ ? SW_HIDE : SW_SHOWNA);
    SetWindowTextW(more_, moreExpanded_ ? L"收起更多操作" : L"更多操作");
    ShowWindow(fold_, desktop_ ? SW_SHOWNA : SW_HIDE);
    const bool canTurnPage = !desktop_ && !compact_ && !capture_ && BrowseRecords().size() > 1;
    ShowWindow(previous_, canTurnPage ? SW_SHOWNA : SW_HIDE);
    ShowWindow(next_, canTurnPage ? SW_SHOWNA : SW_HIDE);
    const wchar_t* primary = capture_ ? key_.kind == ProductivityKind::Memo ? L"帮我记下来" : key_.kind == ProductivityKind::Todo ? L"记成待办" : L"到时叫我"
        : key_.kind == ProductivityKind::Todo ? record_ && record_->completed ? L"恢复待办" : L"我做完了" : key_.kind == ProductivityKind::Memo ? desktop_ ? L"改一下" : L"再记一条" : L"延后 10 分钟";
    const wchar_t* secondary = capture_ ? key_.id.empty() && !desktop_ ? L"看看之前的" : L"放弃修改" : desktop_ ? key_.kind == ProductivityKind::Memo ? L"设个提醒" : L"改一下" : key_.kind == ProductivityKind::Memo ? L"留在桌面" : L"换一件";
    if (key_.kind != ProductivityKind::Reminder)
    {
        if (capture_ && !key_.id.empty() && !service_.Find(key_)) primary = L"另存为新卡片";
        if (conflictShown_ && service_.Find(key_)) primary = L"另存为新卡片";
    }
    else if (conflictShown_) secondary = L"处理编辑冲突";
    const bool check = desktop_ && key_.kind == ProductivityKind::Todo && !capture_;
    ShowWindow(primary_, !compact_ && !check ? SW_SHOWNA : SW_HIDE);
    ShowWindow(completeCheck_, check && !compact_ ? SW_SHOWNA : SW_HIDE);
    EnableWindow(completeCheck_, writable && record_.has_value());
    SendMessageW(completeCheck_, BM_SETCHECK, record_ && record_->completed ? BST_CHECKED : BST_UNCHECKED, 0);
    if (desktop_ && key_.kind != ProductivityKind::Reminder)
    {
        if (capture_ && !conflictShown_ && !key_.id.empty() && service_.Find(key_)) primary = L"保存";
        else if (!capture_ && key_.kind == ProductivityKind::Memo) primary = L"编辑";
    }
    if (desktop_ && capture_ && !conflictShown_) secondary = L"取消";
    SetWindowTextW(primary_, primary);
    ShowWindow(topmostButton_, desktop_ ? SW_SHOWNA : SW_HIDE);
    SendMessageW(topmostButton_, BM_SETCHECK, desktopTopmost_ ? BST_CHECKED : BST_UNCHECKED, 0);
    ShowWindow(attachmentsButton_, !compact_ && !capture_ && (!desktop_ || (moreExpanded_ && record_ && !record_->attachments.empty())) ? SW_SHOWNA : SW_HIDE);
    SetWindowTextW(attachmentsButton_, (L"附件 (" + std::to_wstring(record_ ? record_->attachments.size() : 0) + L")").c_str());
    EnableWindow(attachmentsButton_, attachmentStore_ && record_ && !IsBusy());
    SetWindowTextW(secondary_, secondary); SetWindowTextW(manage_, Panel(key_.kind));
    SetWindowTextW(fold_, compact_ ? L"展开" : L"收起");
    constexpr const wchar_t* empty[]{L"", L"", L""}; const wchar_t* labels[3]{empty[0], empty[1], empty[2]};
    if (capture_)
    {
        if (key_.kind == ProductivityKind::Reminder) { labels[0] = L"明天 9 点"; labels[1] = L"自定义时间"; labels[2] = L"保存到桌面"; }
        else { labels[0] = key_.kind == ProductivityKind::Todo ? L"添加并贴桌面" : L"记下并贴桌面"; labels[1] = L"清空内容"; }
    }
    else if (desktop_)
    {
        labels[0] = key_.kind == ProductivityKind::Memo ? L"加入待办" : key_.kind == ProductivityKind::Reminder ? L"取消提醒" : L"设个提醒";
        labels[1] = L"从桌面收起";
    }
    else if (key_.kind == ProductivityKind::Memo) { labels[0] = L"改一下"; labels[1] = L"加入待办"; labels[2] = L"设个提醒"; }
    else if (key_.kind == ProductivityKind::Todo) { labels[0] = L"新加一件"; labels[1] = L"留在桌面"; labels[2] = L"设个提醒"; }
    else { labels[0] = L"改一下"; labels[1] = L"留在桌面"; labels[2] = L"取消提醒"; }
    for (int i = 0; i < 3; ++i) { SetWindowTextW(auxiliary_[i], labels[i]); ShowWindow(auxiliary_[i], !compact_ && moreExpanded_ && *labels[i] ? SW_SHOWNA : SW_HIDE); }
    layout_.reverse = moreExpanded_; layout_.kind = key_.kind; layout_.capture = capture_; layout_.completed = record_ && record_->completed; layout_.error = error_;
    layout_.compactText = text.substr(0, text.find_first_of(L"\r\n"));
    layout_.saying = !message_.empty() ? message_ : capture_ ? key_.kind == ProductivityKind::Memo ? L"想到什么了？写在这里，我帮你记着。"
        : key_.kind == ProductivityKind::Todo ? L"先挑一件要做的事，剩下的慢慢来。" : L"把事情交给我，到时来叫你。"
        : key_.kind == ProductivityKind::Memo ? L"这是我们记下的小事，想做点什么？" : key_.kind == ProductivityKind::Todo ? layout_.completed ? L"又完成一件，给自己一个小小的鼓励。" : L"先做眼前这件，我在这里陪着你。" : L"已经安排好了，你可以安心做别的事。";
    if (capture_) layout_.metaText = key_.kind == ProductivityKind::Reminder ? minutes_ > 0 ? L"保存后 " + std::to_wstring(minutes_) + L" 分钟提醒" : FormatReminderDue(Due(), GetCurrentReminderUtcFileTime())
        : notebookCharacters > MaximumMemoCharacters
            ? std::to_wstring(notebookCharacters) + L" / 2000 · 已超限，原稿保留，请精简"
            : notebookCharacters > 1800 ? L"纸条快写满啦 · " + std::to_wstring(notebookCharacters) + L" / 2000" : L"这张纸条，留给刚想到的小事";
    else if (key_.kind == ProductivityKind::Reminder && record_) layout_.metaText = FormatReminderDue(record_->due, GetCurrentReminderUtcFileTime());
    else
    {
        const auto records = BrowseRecords();
        const auto found = std::find_if(records.begin(), records.end(), [this](const auto& item) { return item.key == key_; });
        layout_.metaText = key_.kind == ProductivityKind::Todo ? L"还有 " + std::to_wstring(records.size()) + L" 件未完成" : L"第 " + std::to_wstring(found == records.end() ? 0 : found - records.begin() + 1) + L" / " + std::to_wstring(records.size()) + L" 张便签";
    }
    if (capture_ && key_.kind == ProductivityKind::Reminder)
        layout_.metaText = std::to_wstring(reminderCharacters) + L" / 120 字 · "
            + (reminderCharacters > MaximumReminderTextCharacters ? L"已超限，正文完整保留" : layout_.metaText);
    if (desktop_ && key_.kind != ProductivityKind::Reminder && notebookCharacters <= 1800)
        layout_.metaText = capture_ ? L"Ctrl+Enter 保存" : layout_.completed ? L"已完成" : L"双击正文编辑";
    if (desktop_) V::ShapeWindow(window_, dpi_, true); else V::ShapeProductivityComponents(window_, dpi_, layout_);
    InvalidateRect(window_, nullptr, FALSE);
    SetWindowTextW(window_, (L"小棉 · " + layout_.compactText).c_str());
}

void ProductivityCardWindow::Layout()
{
    if (!manage_ || layingOut_) return; layingOut_ = true;
    RECT client{}; GetClientRect(window_, &client);
    auto requested = V::ArrangeProductivityCard(client.right * 96.0f / dpi_, client.bottom * 96.0f / dpi_, desktop_, compact_, capture_ && key_.kind == ProductivityKind::Reminder);
    const int height = RuntimeUiTheme::Scale(static_cast<int>(requested.contentHeight), dpi_);
    scrollMaximum_ = std::max(0, height - static_cast<int>(client.bottom)); scrollOffset_ = std::clamp(scrollOffset_, 0, scrollMaximum_);
    SCROLLINFO scroll{sizeof(SCROLLINFO)}; scroll.fMask = SIF_RANGE | SIF_PAGE | SIF_POS; scroll.nMax = height - 1; scroll.nPage = client.bottom; scroll.nPos = scrollOffset_;
    SetScrollInfo(window_, SB_VERT, &scroll, TRUE); GetClientRect(window_, &client);
    layout_ = V::ArrangeProductivityCard(client.right * 96.0f / dpi_, client.bottom * 96.0f / dpi_, desktop_, compact_, capture_ && key_.kind == ProductivityKind::Reminder, scrollOffset_ * 96.0f / dpi_);
    if (desktop_ && !compact_)
    {
        if (moreExpanded_) layout_.body.bottom -= 38;
        if (capture_ && key_.kind == ProductivityKind::Reminder && !moreExpanded_) layout_.body.bottom -= 38;
        if (moreExpanded_) layout_.secondary = {104, layout_.primary.top, 140, layout_.primary.bottom};
    }
    auto place = [this](HWND child, D2D1_RECT_F bounds)
    {
        const auto r = V::Pixels(bounds, dpi_); MoveWindow(child, r.left, r.top, std::max(1L, r.right - r.left), std::max(1L, r.bottom - r.top), TRUE);
    };
    place(body_, layout_.body); place(close_, layout_.close); place(fold_, layout_.fold); place(previous_, layout_.previous); place(next_, layout_.next);
    place(primary_, layout_.primary); place(secondary_, layout_.secondary); place(manage_, layout_.manage); place(more_, layout_.more);
    for (int i = 0; i < 3; ++i) { place(tabs_[i], layout_.tabs[i]); place(auxiliary_[i], layout_.auxiliary[i]); place(presets_[i], layout_.presets[i]); }
    place(completeCheck_, layout_.primary);
    place(topmostButton_, {layout_.width - 134, 10, layout_.width - 70, 34});
    place(attachmentsButton_, desktop_ ? D2D1::RectF(166, layout_.primary.top - 38, layout_.width - 14, layout_.primary.top - 10) : D2D1::RectF(62, 100, 166, 122));
    if (font_) DeleteObject(font_);
    font_ = FloatingToolStyle::Font(dpi_, 16);
    SendMessageW(attachmentsButton_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SendMessageW(topmostButton_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SendMessageW(completeCheck_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE); SendMessageW(body_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (bodyBrush_) DeleteObject(bodyBrush_);
    const COLORREF paper = V::ProductivityPaperColor(key_.kind);
    bodyBrush_ = CreateSolidBrush(paper);
    rail_.Place(V::Pixels(desktop_ ? D2D1::RectF(layout_.body.right + 3, layout_.body.top, layout_.body.right + 9, layout_.body.bottom)
        : D2D1::RectF(layout_.paper.right - 9, layout_.paper.top + 8, layout_.paper.right - 3, layout_.paper.bottom - 8), dpi_), dpi_);
    Actions();
    if (desktop_) V::ShapeWindow(window_, dpi_, true); else V::ShapeProductivityComponents(window_, dpi_, layout_);
    layingOut_ = false;
}

void ProductivityCardWindow::SetCompact(bool compact)
{
    if (!desktop_ || compact == compact_) return;
    if (!window_) { compact_ = compact; return; }
    if (!compact_) DesktopPlacementChanged();
    compact_ = compact; RECT r{}; GetWindowRect(window_, &r);
    SetWindowPos(window_, nullptr, 0, 0, r.right - r.left, RuntimeUiTheme::Scale(compact ? 64 : expandedHeight_, dpi_), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    Layout(); ClampToWorkArea();
    DesktopPlacementChanged();
}

void ProductivityCardWindow::Execute(int action)
{
    if (IsBusy()) return;
    if (action == Close)
    {
        if (desktop_) { if (!ProtectDraft()) return; if (onUnpin && !onUnpin(key_)) return; }
        Hide(); return;
    }
    if (action == More)
    {
        moreExpanded_ = !moreExpanded_; Layout();
        SetFocus(moreExpanded_ ? auxiliary_[0] : capture_ ? body_ : more_); EnsureFocusVisible(); return;
    }
    if ((action >= Auxiliary && action < Auxiliary + 3) || action == Manage)
    {
        moreExpanded_ = false; Layout();
    }
    if (action == Fold) { SetCompact(!compact_); return; }
    if (action >= Tab && action < Tab + 3) { ChooseKind(static_cast<ProductivityKind>(action - Tab), action != Tab); return; }
    if (action == Previous || action == Next) { Browse(action == Previous ? -1 : 1); return; }
    if (action >= Preset && action < Preset + 3) { minutes_ = action == Preset ? 10 : action == Preset + 1 ? 30 : 60; absoluteDue_ = 0; Actions(); ScheduleDraftSave(); return; }
    if (action == Manage)
    {
        if (capture_ && Dirty() && Text().empty() && key_.kind != ProductivityKind::Reminder) { SetMessage(L"正文还是空的，先写一点，或放弃这次修改吧。", true); return; }
        // Commit notebook drafts before handing off; the receiving panel then
        // checks its own baseline and retains any concurrent draft.
        if (capture_ && key_.kind != ProductivityKind::Reminder && (!key_.id.empty() || Dirty()) && !SaveDraft()) return;
        Stash();
        const auto timeDraft = capture_ && key_.kind == ProductivityKind::Reminder
            ? std::optional<ReminderEditorDraft>{ReminderEditorDraft{absoluteDue_, minutes_, original_, originalDue_, originalCreatedAt_}} : std::nullopt;
        if (onManage && onManage(key_, capture_ ? Text() : std::wstring{}, timeDraft))
        {
            drafts_[static_cast<int>(key_.kind)].active = false; capture_ = false;
            static_cast<void>(FlushDraft());
            if (!desktop_) Hide();
            else
            {
                if (const auto saved = service_.Find(key_)) ShowRecord(*saved);
                Refresh();
            }
        }
        else if (timeDraft) SetMessage(L"暂时不能交给面板，当前内容和时间都保留着。先处理面板中的草稿，或检查原提醒后再试。", true);
        return;
    }
    if (capture_)
    {
        if (action == Primary) { static_cast<void>(SaveDraft(key_.kind != ProductivityKind::Reminder && conflictShown_)); return; }
        if (action == Secondary)
        {
            if (key_.kind == ProductivityKind::Reminder && HasConflict()) static_cast<void>(ResolveReminderConflict());
            else if (key_.id.empty() && !desktop_) Browse(1);
            else static_cast<void>(CancelEdit());
            return;
        }
        if (action == Auxiliary || action == Auxiliary + 2)
        {
            if (key_.kind == ProductivityKind::Reminder && action == Auxiliary) { minutes_ = 0; absoluteDue_ = ResolveReminderTime(ReminderTimeChoice::Tomorrow, L"09:00", GetCurrentReminderUtcFileTime()); Actions(); ScheduleDraftSave(); return; }
            if (SaveDraft() && onPin && onPin(key_)) SetMessage(L"留在桌面啦，拖到你喜欢的地方就好。");
        }
        else if (action == Auxiliary + 1)
        {
            if (key_.kind == ProductivityKind::Reminder) Execute(Manage);
            else { SetWindowTextW(body_, L""); Actions(); }
        }
        return;
    }
    if (!record_) return;
    auto pin = [this] { if (onPin && onPin(key_)) SetMessage(L"留在桌面啦，拖到你喜欢的地方就好。"); };
    auto remind = [this]
    {
        // The receiving companion can be this same window. Keep an independent
        // readonly source before its callback changes key_/record_/editor state.
        const auto sourceSnapshot = *record_;
        const auto sourceText = Text();
        if (!onRemind) { static_cast<void>(Capture(ProductivityKind::Reminder, sourceText)); return; }
        bool accepted = false;
        try { accepted = onRemind(sourceText); }
        catch (...) { /* Restore the source below, preserving the receiving draft. */ }
        if (!accepted)
        {
            // ShowRecord first stashes any reminder draft, including its time
            // choice and CAS baseline, before bringing back the source record.
            ShowRecord(sourceSnapshot);
            SetMessage(L"提醒草稿暂未接收，来源内容保留；请先处理已有提醒草稿，再试一次。", true);
            ShowWindow(window_, SW_SHOW); SetForegroundWindow(window_);
            SetFocus(IsWindowEnabled(primary_) ? primary_ : body_); EnsureFocusVisible();
        }
    };
    if (action == Primary)
    {
        if (key_.kind == ProductivityKind::Todo)
        {
            const auto result = service_.Complete(key_, !record_->completed);
            if (result.success)
            {
                if (const auto record = service_.Find(key_)) ShowRecord(*record);
                if (record_ && record_->completed) { celebrationStart_ = GetTickCount64(); SetTimer(window_, 2, 30, nullptr); }
                if (onFeedback) onFeedback(key_.kind, record_ && record_->completed, result.message);
            }
            SetMessage(result.message, !result.success);
        }
        else if (key_.kind == ProductivityKind::Memo) { if (desktop_) Edit(); else Capture(key_.kind); }
        else
        {
            const auto result = service_.SaveReminderIfUnchanged(key_, record_->text, record_->due,
                record_->text, GetCurrentReminderUtcFileTime() + 10 * 600000000ULL);
            if (result.success) { Refresh(); if (onFeedback) onFeedback(key_.kind, false, result.message); }
            SetMessage(result.success ? L"好，10 分钟后再叫你。" : result.message, !result.success);
        }
    }
    else if (action == Secondary)
    {
        if (desktop_) { if (key_.kind != ProductivityKind::Memo) Edit(); else remind(); }
        else if (key_.kind == ProductivityKind::Memo) pin(); else Browse(1);
    }
    else if (desktop_)
    {
        if (action == Auxiliary)
        {
            if (key_.kind == ProductivityKind::Memo) { const auto result = service_.CopyToTodo(key_); SetMessage(result.message, !result.success); }
            else if (key_.kind == ProductivityKind::Reminder)
            {
                const auto result = service_.CancelReminderIfUnchanged(key_, record_->text, record_->due);
                SetMessage(result.message, !result.success);
                if (result.success && onFeedback) onFeedback(key_.kind, false, result.message);
            }
            else remind();
        }
        else if (action == Auxiliary + 1) Execute(Close);
    }
    else if (key_.kind == ProductivityKind::Memo)
    {
        if (action == Auxiliary) Edit();
        else if (action == Auxiliary + 1) { const auto result = service_.CopyToTodo(key_); SetMessage(result.message, !result.success); }
        else if (action == Auxiliary + 2) remind();
    }
    else if (key_.kind == ProductivityKind::Todo)
    {
        if (action == Auxiliary) Capture(key_.kind);
        else if (action == Auxiliary + 1) pin();
        else if (action == Auxiliary + 2) remind();
    }
    else
    {
        if (action == Auxiliary) Edit(); else if (action == Auxiliary + 1) pin();
        else if (action == Auxiliary + 2)
        {
            const auto result = service_.CancelReminderIfUnchanged(key_, record_->text, record_->due);
            if (result.success) { Browse(1); if (onFeedback) onFeedback(ProductivityKind::Reminder, false, result.message); }
            SetMessage(result.message, !result.success);
        }
    }
}

void ProductivityCardWindow::EnsureFocusVisible()
{
    if (!scrollMaximum_ || !IsChild(window_, GetFocus())) return;
    RECT r{}, client{}; GetWindowRect(GetFocus(), &r); MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&r), 2); GetClientRect(window_, &client);
    if (r.top < 0) scrollOffset_ += r.top; else if (r.bottom > client.bottom) scrollOffset_ += r.bottom - client.bottom;
    Layout();
}
bool ProductivityCardWindow::PreTranslateMessage(const MSG& message)
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN)
    {
        if (composing_ || FloatingToolStyle::ImeActive(message.hwnd)) return false;
        if (message.wParam == VK_ESCAPE) { if (moreExpanded_) { moreExpanded_ = false; Layout(); SetFocus(more_); return true; } if (desktop_) { if (capture_) { if (key_.kind == ProductivityKind::Reminder && HasConflict()) static_cast<void>(ResolveReminderConflict()); else static_cast<void>(CancelEdit()); } else SetCompact(true); } else Execute(Close); return true; }
        const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (control && message.wParam == 'E') { Edit(); return true; }
        if (control && (message.wParam == 'S' || message.wParam == VK_RETURN)) { static_cast<void>(SaveDraft(key_.kind != ProductivityKind::Reminder && conflictShown_)); return true; }
        if (control && (message.wParam == VK_LEFT || message.wParam == VK_RIGHT)) { Browse(message.wParam == VK_LEFT ? -1 : 1); return true; }
        if (message.wParam == VK_RETURN)
        {
            if (capture_ && message.hwnd == body_ && key_.kind != ProductivityKind::Reminder) return false;
            const HWND target = message.hwnd == body_ ? primary_ : message.hwnd;
            SendMessageW(target, BM_CLICK, 0, 0); return true;
        }
    }
    const bool handled = IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
    if (handled && message.message == WM_KEYDOWN && message.wParam == VK_TAB) EnsureFocusVisible();
    return handled;
}
void ProductivityCardWindow::Paint(HDC dc)
{
    RECT r{}; GetClientRect(window_, &r); V::PaintProductivityCard(dc, r, dpi_, layout_);
}
LRESULT CALLBACK ProductivityCardWindow::BodyProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto* self = reinterpret_cast<ProductivityCardWindow*>(data);
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, BodyProcedure, id);
    if (message == WM_IME_STARTCOMPOSITION) self->composing_ = true;
    if (message == WM_IME_ENDCOMPOSITION) { self->composing_ = false; self->ScheduleDraftSave(); }
    if (message == WM_LBUTTONDBLCLK && !self->capture_) { self->Edit(); return 0; }
    if (message == WM_MOUSEWHEEL) { SendMessageW(window, EM_LINESCROLL, 0, -GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * 3); self->rail_.Refresh(); return 0; }
    const auto result = DefSubclassProc(window, message, wParam, lParam);
    if ((message == WM_PAINT || message == WM_PRINTCLIENT) && !GetWindowTextLengthW(window) && !self->composing_)
    {
        HDC dc = message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : GetDC(window);
        const int state = SaveDC(dc); RECT r{}; GetClientRect(window, &r);
        FillRect(dc, &r, self->bodyBrush_); SelectObject(dc, self->font_); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, V::ProductivityWritingColor(self->key_.kind));
        DrawTextW(dc, self->key_.kind == ProductivityKind::Memo ? L"随手记下一个想法…" : self->key_.kind == ProductivityKind::Todo ? L"接下来想做什么？" : L"到时提醒我什么事？", -1, &r, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
        RestoreDC(dc, state); if (message != WM_PRINTCLIENT) ReleaseDC(window, dc);
    }
    if ((message == WM_PAINT || message == WM_PRINTCLIENT) && !self->capture_ && self->record_ && self->record_->completed && SendMessageW(window, EM_GETFIRSTVISIBLELINE, 0, 0) == 0)
    {
        HDC dc = message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : GetDC(window);
        const int state = SaveDC(dc); SelectObject(dc, self->font_);
        TEXTMETRICW metric{}; GetTextMetricsW(dc, &metric);
        RECT format{}; SendMessageW(window, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&format));
        const auto text = self->Text(); const auto title = text.substr(0, text.find_first_of(L"\r\n"));
        SIZE size{}; GetTextExtentPoint32W(dc, title.c_str(), static_cast<int>(title.size()), &size);
        const int y = format.top + metric.tmHeight / 2;
        const int right = std::min(static_cast<int>(format.right), static_cast<int>(format.left) + static_cast<int>(size.cx) + 3);
        const HPEN pen = CreatePen(PS_SOLID, std::max(1, RuntimeUiTheme::Scale(1, self->dpi_)), V::ProductivityWritingColor(self->key_.kind, true));
        SelectObject(dc, pen);
        const POINT points[]{{format.left, y}, {(format.left + right) / 2, y + 1}, {right, y}}; Polyline(dc, points, 3);
        RestoreDC(dc, state); DeleteObject(pen);
        if (message != WM_PRINTCLIENT) ReleaseDC(window, dc);
    }
    return result;
}
LRESULT CALLBACK ProductivityCardWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<ProductivityCardWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) { self = static_cast<ProductivityCardWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams); self->window_ = window; SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self)); }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    LRESULT result = 0;
    try { result = self->Handle(message, wParam, lParam); }
    catch (...) { self->SetMessage(L"刚才的操作没完成，内容还在，请再试一次。", true); }
    if (message == WM_NCDESTROY) { SetWindowLongPtrW(window, GWLP_USERDATA, 0); self->window_ = nullptr; }
    return result;
}
LRESULT ProductivityCardWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_NCCALCSIZE: if (desktop_) return 0; break;
    case WM_CLOSE: Execute(Close); return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_NCHITTEST:
        {
            POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; ScreenToClient(window_, &p);
            if (desktop_ && !compact_)
            {
                RECT client{}; GetClientRect(window_, &client);
                const int edge = RuntimeUiTheme::Scale(8, dpi_);
                const bool left = p.x < edge, right = p.x >= client.right - edge;
                const bool top = p.y < edge, bottom = p.y >= client.bottom - edge;
                if (top && left) return HTTOPLEFT; if (top && right) return HTTOPRIGHT;
                if (bottom && left) return HTBOTTOMLEFT; if (bottom && right) return HTBOTTOMRIGHT;
                if (left) return HTLEFT; if (right) return HTRIGHT;
                if (top) return HTTOP; if (bottom) return HTBOTTOM;
            }
            const auto close = V::Pixels(layout_.close, dpi_), fold = V::Pixels(layout_.fold, dpi_);
            if (PtInRect(&close, p) || (desktop_ && PtInRect(&fold, p))) return HTCLIENT;
            if (p.y >= 0 && p.y < RuntimeUiTheme::Scale(desktop_ ? 48 : 66, dpi_)) return HTCAPTION;
        }
        return HTCLIENT;
    case WM_EXITSIZEMOVE:
        { ClampToWorkArea(); DesktopPlacementChanged(); }
        return 0;
    case WM_GETMINMAXINFO:
        if (desktop_)
        {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize = {RuntimeUiTheme::Scale(280, dpi_), RuntimeUiTheme::Scale(compact_ ? 64 : 248, dpi_)};
            info->ptMaxTrackSize = {RuntimeUiTheme::Scale(4096, dpi_), RuntimeUiTheme::Scale(4096, dpi_)};
            return 0;
        }
        break;
    case WM_WINDOWPOSCHANGED: break;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE: ClampToWorkArea(); DesktopPlacementChanged(); return 0;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        { const auto& r = *reinterpret_cast<RECT*>(lParam); SetWindowPos(window_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE); }
        ClampToWorkArea(); Layout(); return 0;
    case WM_VSCROLL:
        {
            SCROLLINFO scroll{sizeof(SCROLLINFO)}; scroll.fMask = SIF_ALL; GetScrollInfo(window_, SB_VERT, &scroll);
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
    case WM_LBUTTONDOWN: swipeStart_ = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; swiping_ = !desktop_ && !capture_; return 0;
    case WM_LBUTTONUP:
        if (swiping_) { swiping_ = false; const int distance = GET_X_LPARAM(lParam) - swipeStart_.x; if (std::abs(distance) > RuntimeUiTheme::Scale(60, dpi_)) Browse(distance < 0 ? 1 : -1); }
        return 0;
    case WM_TIMER:
        if (wParam == 1) Refresh();
        else if (wParam == 3) { KillTimer(window_, 3); if (!composing_) static_cast<void>(FlushDraft()); else ScheduleDraftSave(); }
        else if (wParam == 2)
        {
            layout_.celebration = std::min(1.0f, (GetTickCount64() - celebrationStart_) / 900.0f);
            InvalidateRect(window_, nullptr, FALSE); if (layout_.celebration >= 1) KillTimer(window_, 2);
        }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: Paint(reinterpret_cast<HDC>(wParam)); return 0;
    case WM_PAINT: { PAINTSTRUCT paint{}; HDC dc = BeginPaint(window_, &paint); Paint(dc); EndPaint(window_, &paint); } return 0;
    case WM_DRAWITEM:
        {
            auto role = V::ProductivityButtonRole::Secondary;
            if (wParam == Primary) role = V::ProductivityButtonRole::Primary;
            else if (wParam == Close) role = V::ProductivityButtonRole::Close;
            else if (wParam == Fold) role = V::ProductivityButtonRole::Fold;
            else if (wParam == Previous || wParam == Next) role = V::ProductivityButtonRole::Page;
            else if (wParam == More) role = V::ProductivityButtonRole::More;
            else if (wParam == Manage) role = V::ProductivityButtonRole::Manage;
            else if (wParam >= Tab && wParam < Tab + 3) role = V::ProductivityButtonRole::Bookmark;
            else if (wParam >= Preset && wParam < Preset + 3) role = V::ProductivityButtonRole::Preset;
            else if (wParam >= Auxiliary && wParam < Auxiliary + 3) role = V::ProductivityButtonRole::BackAction;
            V::PaintProductivityButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), dpi_, layout_, role,
                (wParam >= Tab && wParam < Tab + 3 && static_cast<int>(key_.kind) == static_cast<int>(wParam - Tab))
                || (wParam >= Preset && wParam < Preset + 3 && minutes_ == (wParam == Preset ? 10 : wParam == Preset + 1 ? 30 : 60)));
        }
        return TRUE;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(wParam), V::ProductivityWritingColor(key_.kind, record_ && record_->completed && !capture_));
        SetBkColor(reinterpret_cast<HDC>(wParam), V::ProductivityPaperColor(key_.kind));
        SetBkMode(reinterpret_cast<HDC>(wParam), OPAQUE); return reinterpret_cast<LRESULT>(bodyBrush_);
    case WM_NOTIFY:
        if (reinterpret_cast<NMHDR*>(lParam)->code == TTN_GETDISPINFOW)
        {
            auto& hint = *reinterpret_cast<NMTTDISPINFOW*>(lParam);
            const HWND target = reinterpret_cast<HWND>(hint.hdr.idFrom);
            const int length = GetWindowTextLengthW(target); tooltipText_.assign(static_cast<std::size_t>(length) + 1, L'\0');
            GetWindowTextW(target, tooltipText_.data(), length + 1); tooltipText_.resize(length);
            hint.lpszText = tooltipText_.data(); return 0;
        }
        break;
    case WM_COMMAND:
        if (updating_) return 0;
        if (LOWORD(wParam) == BodyId && HIWORD(wParam) == EN_CHANGE) { message_.clear(); error_ = false; Actions(); ScheduleDraftSave(); }
        else if (LOWORD(wParam) == BodyId && HIWORD(wParam) == EN_MAXTEXT) SetMessage(L"内容太长了，粘贴可能不完整，请核对一下。", true);
        else if (HIWORD(wParam) == BN_CLICKED && LOWORD(wParam) == Attachments)
        {
            const auto latest = service_.Find(key_);
            if (attachmentStore_ && latest && !IsBusy())
            {
                prompting_ = true;
                try { auto refs = latest->attachments; static_cast<void>(LocalAttachmentWindow::Show(window_, *attachmentStore_, refs, false)); }
                catch (...) { SetMessage(L"附件窗口未能打开，条目仍保留。", true); }
                prompting_ = false; Actions();
            }
        }
        else if (HIWORD(wParam) == BN_CLICKED && LOWORD(wParam) == CompleteCheck && desktop_ && key_.kind == ProductivityKind::Todo && !capture_) Execute(Primary);
        else if (HIWORD(wParam) == BN_CLICKED && LOWORD(wParam) == Topmost && desktop_)
        {
            desktopTopmost_ = SendMessageW(topmostButton_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            SetWindowPos(window_, desktopTopmost_ ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            DesktopPlacementChanged();
        }
        else if (HIWORD(wParam) == BN_CLICKED) Execute(LOWORD(wParam));
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
