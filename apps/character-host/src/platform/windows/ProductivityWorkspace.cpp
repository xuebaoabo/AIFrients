#include "platform/windows/ProductivityWorkspace.h"
#include "platform/windows/FloatingToolStyle.h"
#include "platform/windows/NotebookPageSource.h"
#include <algorithm>

namespace
{
std::wstring DesktopDraftSurface(const ProductivityKey& key)
{
    return L"desktop:" + std::to_wstring(static_cast<int>(key.kind)) + L":" + key.id;
}
}

void ProductivityWorkspace::Initialize(const AIFriendsAppDataLayout& layout)
{
    if (initialized_) return;
    initialized_ = true; path_ = layout.desktopCardsPath;
    memos_.Initialize(layout.memosPath); todos_.Initialize(layout.todosPath);
    draftStore_ = std::make_shared<ProductivityDraftStore>();
    draftStore_->Initialize(layout.dataDirectory / L"productivity_drafts.json");
    attachmentStore_ = std::make_shared<LocalAttachmentStore>();
    attachmentStore_->Initialize(layout.dataDirectory / L"attachments");
    try { placements_ = DesktopCardStore::Load(path_); }
    catch (...) { writable_ = false; placements_.clear(); }
    if (writable_)
    {
        std::vector<DesktopCardPlacement> grouped;
        for (auto row : placements_)
        {
            const auto existing = std::find_if(grouped.begin(), grouped.end(), [&](const auto& item) { return item.key.kind == row.key.kind; });
            const bool wasSummary = row.key.id == DesktopSummaryId;
            row.key = DesktopSummaryKey(row.key.kind);
            if (existing == grouped.end()) grouped.push_back(row);
            else if (wasSummary) *existing = row;
        }
        if (grouped != placements_ && !Commit(grouped)) { writable_ = false; placements_ = std::move(grouped); }
    }
    Bind(companion_);
}

void ProductivityWorkspace::Bind(ProductivityCardWindow& window, std::wstring surface)
{
    window.ConfigureDraftStore(draftStore_, std::move(surface));
    window.ConfigureAttachmentStore(attachmentStore_);
    auto* source = &window;
    window.onPin = [this, source](const auto& key)
    {
        if (Pin(key)) return true;
        source->SetMessage(!writable_ ? L"桌面布局暂时无法读取，原文件保留。" : L"桌面便签没能保存，请稍后再试。", true);
        return false;
    };
    window.onUnpin = [this, source](const auto& key)
    {
        if (Unpin(key)) return true;
        source->SetMessage(L"收起操作没能保存，这张卡片仍然保留。", true); return false;
    };
    window.onManage = [this](const auto& key, std::wstring_view draft, const auto& timeDraft)
    {
        return onManage && onManage(key, draft, timeDraft);
    };
    window.onRemind = [this](std::wstring_view text) { return RequestReminder(text); };
    window.onFeedback = [this](auto kind, bool completed, std::wstring_view text)
    {
        if (onFeedback) onFeedback(kind, completed, text);
        Refresh();
    };
    window.onMoved = [this, source](const RECT& bounds, UINT dpi, bool compact) { Moved(source->Key(), bounds, dpi, compact, *source); };
}

void ProductivityWorkspace::Restore(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost)
{
    owner_ = owner; anchor_ = anchor; work_ = work; dpi_ = dpi; topmost_ = topmost;
    if (!initialized_ || restored_) return;
    restored_ = true;
    const auto placements = placements_;
    for (const auto& placement : placements) CreateSummary(placement);
    static_cast<void>(SeparateDesktopCards());
    // A draft remains recoverable even if its original record or layout entry
    // disappeared. Reopen an editor without creating a record or pinning it.
    if (draftStore_) for (const auto& draft : draftStore_->GetAll())
    {
        if (!draft.surface.starts_with(L"desktop:") || std::any_of(cards_.begin(), cards_.end(),
            [&](const auto& card) { return card.key == draft.key; })) continue;
        CreatePinned({draft.key, anchor.left, anchor.top, dpi, false});
    }
}

void ProductivityWorkspace::Open(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost, ProductivityKind kind, bool browse, bool activate)
{
    Restore(owner, anchor, work, dpi, topmost);
    if (!activate && companion_.HasDraft())
        companion_.Show(owner, anchor, work, dpi, topmost, companion_.Key().kind, false, false);
    else companion_.Show(owner, anchor, work, dpi, topmost, kind, browse, activate);
    if (!writable_) companion_.SetMessage(L"便签和待办可以照常使用；桌面布局暂时无法保存。", true);
}

bool ProductivityWorkspace::OpenRecord(const ProductivityKey& key)
{
    if (!initialized_ || !restored_ || IsBusy()) return false;
    return companion_.OpenRecord(owner_, anchor_, work_, dpi_, topmost_, key);
}

bool ProductivityWorkspace::Commit(std::vector<DesktopCardPlacement> candidate)
{
    if (!writable_ || !DesktopCardStore::Save(path_, candidate)) return false;
    placements_.swap(candidate); return true;
}

bool ProductivityWorkspace::Pin(const ProductivityKey& key)
{
    if (!initialized_ || !restored_ || (key.id != DesktopSummaryId && !service_.Find(key))) return false;
    const auto groupKey = DesktopSummaryKey(key.kind);
    const auto existing = std::find_if(placements_.begin(), placements_.end(), [&](const auto& row) { return row.key == groupKey; });
    if (existing != placements_.end())
    {
        if (auto* window = DesktopSummary(key.kind))
        {
            window->SetCompact(false); window->Refresh(); ShowWindow(window->Hwnd(), SW_SHOWNOACTIVATE);
            SetWindowPos(window->Hwnd(), window->DesktopTopmost() ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        else CreateSummary(*existing);
        return true;
    }
    const int width = RuntimeUiTheme::Scale(360, dpi_), height = RuntimeUiTheme::Scale(420, dpi_);
    const int stagger = static_cast<int>(placements_.size()) * RuntimeUiTheme::Scale(36, dpi_);
    DesktopCardPlacement placement{groupKey,
        std::clamp(static_cast<int>(anchor_.right) + RuntimeUiTheme::Scale(14, dpi_), static_cast<int>(work_.left), std::max(static_cast<int>(work_.left), static_cast<int>(work_.right) - width)),
        std::clamp(static_cast<int>(anchor_.top) + stagger, static_cast<int>(work_.top), std::max(static_cast<int>(work_.top), static_cast<int>(work_.bottom) - height)), dpi_, false, 360, 420, true};
    auto candidate = placements_; candidate.push_back(placement);
    if (!Commit(std::move(candidate))) return false;
    CreateSummary(placement); static_cast<void>(SeparateDesktopCards()); return true;
}

ProductivitySummaryWindow* ProductivityWorkspace::DesktopSummary(ProductivityKind kind) const noexcept
{
    for (const auto& summary : summaries_) if (!summary.removed && summary.kind == kind) return summary.window.get();
    return nullptr;
}

bool ProductivityWorkspace::ShowDesktopCards()
{
    if (!initialized_ || !restored_ || IsBusy()) return false;
    bool success = true;
    for (const auto kind : {ProductivityKind::Memo, ProductivityKind::Todo, ProductivityKind::Reminder})
        if (!Pin(DesktopSummaryKey(kind))) success = false;
    static_cast<void>(SeparateDesktopCards());
    return success;
}

bool ProductivityWorkspace::OpenDaily(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost)
{
    Restore(owner, anchor, work, dpi, topmost);
    return ShowDesktopCards();
}

bool ProductivityWorkspace::OpenNote(HWND owner,const RECT& anchor,const RECT& work,UINT dpi,bool topmost,ProductivityKind kind)
{
    Restore(owner,anchor,work,dpi,topmost);
    return Pin(DesktopSummaryKey(kind));
}

bool ProductivityWorkspace::SeparateDesktopCards()
{
    std::vector<ProductivitySummaryWindow*> windows;
    for (const auto kind : {ProductivityKind::Memo, ProductivityKind::Todo, ProductivityKind::Reminder})
        if (auto* window = DesktopSummary(kind)) windows.push_back(window);
    bool overlap = false;
    for (std::size_t i = 0; i < windows.size(); ++i) for (std::size_t j = i + 1; j < windows.size(); ++j)
    {
        RECT a{}, b{}, intersection{}; GetWindowRect(windows[i]->Hwnd(), &a); GetWindowRect(windows[j]->Hwnd(), &b);
        if (IntersectRect(&intersection, &a, &b)) overlap = true;
    }
    if (!overlap) return true;
    const int count = static_cast<int>(windows.size());
    const int gap = RuntimeUiTheme::Scale(16, dpi_);
    const int availableWidth = work_.right - work_.left, availableHeight = work_.bottom - work_.top;
    int rowWidth = gap * (count - 1), rowHeight = 0;
    for (auto* window : windows)
    {
        const auto size = window->DesktopSize(); rowWidth += RuntimeUiTheme::Scale(size.x, dpi_);
        rowHeight = std::max(rowHeight, RuntimeUiTheme::Scale(window->IsCompact() ? 64 : size.y, dpi_));
    }
    const bool singleRow = rowWidth <= availableWidth && rowHeight <= availableHeight;
    int columns = 0, rows = 0, cellWidth = 0, cellHeight = 0;
    if (singleRow) { columns = count; rows = 1; cellWidth = availableWidth; cellHeight = availableHeight; }
    for (int candidate = count; !singleRow && candidate >= 1; --candidate)
    {
        const int rowCount = (count + candidate - 1) / candidate;
        const int width = (availableWidth - gap * (candidate - 1)) / candidate;
        const int height = (availableHeight - gap * (rowCount - 1)) / rowCount;
        if (width >= RuntimeUiTheme::Scale(280, dpi_) && height >= RuntimeUiTheme::Scale(248, dpi_))
        { columns = candidate; rows = rowCount; cellWidth = width; cellHeight = height; break; }
    }
    // Keep the three independent titles reachable on exceptionally small work
    // areas, without creating a shared stack or overlapping the windows.
    const bool fold = columns == 0;
    if (fold) { columns = 1; rows = count; cellWidth = availableWidth; cellHeight = RuntimeUiTheme::Scale(64, dpi_); }
    auto candidate = placements_;
    int width = 0, height = 0;
    for (auto* window : windows)
    {
        const auto row = std::find_if(candidate.begin(), candidate.end(), [&](const auto& item) { return item.key == DesktopSummaryKey(window->Kind()); });
        if (row == candidate.end()) return false;
        row->width = std::min(row->width, std::max(280, MulDiv(cellWidth, 96, dpi_)));
        if (!fold) row->height = std::min(row->height, std::max(248, MulDiv(cellHeight, 96, dpi_)));
        row->compact = fold || window->IsCompact(); row->dpi = dpi_;
        width = std::max(width, RuntimeUiTheme::Scale(row->width, dpi_));
        height = std::max(height, RuntimeUiTheme::Scale(row->compact ? 64 : row->height, dpi_));
    }
    RECT first{}; GetWindowRect(windows.front()->Hwnd(), &first);
    const int totalWidth = singleRow ? rowWidth : width * columns + gap * (columns - 1);
    const int x = std::clamp(static_cast<int>(first.left), static_cast<int>(work_.left), std::max(static_cast<int>(work_.left), static_cast<int>(work_.right) - totalWidth));
    const int y = std::clamp(static_cast<int>(first.top), static_cast<int>(work_.top), std::max(static_cast<int>(work_.top), static_cast<int>(work_.bottom) - height * rows - gap * (rows - 1)));
    int rowOffset = 0;
    for (int index = 0; index < count; ++index)
    {
        const auto row = std::find_if(candidate.begin(), candidate.end(), [&](const auto& item) { return item.key == DesktopSummaryKey(windows[index]->Kind()); });
        row->x = x + (singleRow ? rowOffset : index % columns * (width + gap)); row->y = y + index / columns * (height + gap);
        rowOffset += RuntimeUiTheme::Scale(row->width, dpi_) + gap;
    }
    const bool saved = Commit(candidate);
    for (auto* window : windows)
    {
        const auto row = std::find_if(candidate.begin(), candidate.end(), [&](const auto& item) { return item.key == DesktopSummaryKey(window->Kind()); });
        window->Show(*row, work_, dpi_);
        if (!saved) window->SetMessage(L"位置未能保存，原布局文件保留。");
    }
    return saved;
}
void ProductivityWorkspace::CreateSummary(const DesktopCardPlacement& placement)
{
    if (DesktopSummary(placement.key.kind)) return;
    auto window = std::make_unique<ProductivitySummaryWindow>(service_, placement.key.kind);
    auto* source = window.get(); const auto kind = placement.key.kind;
    window->onClose = [this, source, kind] { if (Unpin(DesktopSummaryKey(kind))) return true; source->SetMessage(L"便签布局未能保存，请稍后重试。"); return false; };
    window->onCreate = [this, kind] { Open(owner_, anchor_, work_, dpi_, topmost_, kind); };
    window->onEdit = [this](const auto& key) { return OpenRecord(key); };
    window->onFeedback = [this](auto kind, bool completed, std::wstring_view text) { if (onFeedback) onFeedback(kind, completed, text); Refresh(); };
    window->onMoved = [this, source, kind](const RECT& r, UINT dpi, bool compact) { SummaryMoved(kind, r, dpi, compact, *source); };
    window->Show(placement, work_, dpi_);
    if (!writable_) window->SetMessage(L"桌面布局未能保存，原文件保留。");
    summaries_.push_back({kind, std::move(window), false});
}

void ProductivityWorkspace::SummaryMoved(ProductivityKind kind, const RECT& bounds, UINT dpi, bool compact, ProductivitySummaryWindow& window)
{
    auto candidate = placements_;
    const auto row = std::find_if(candidate.begin(), candidate.end(), [&](const auto& item) { return item.key == DesktopSummaryKey(kind); });
    if (row == candidate.end()) return;
    row->x = bounds.left; row->y = bounds.top; row->dpi = dpi; row->compact = compact;
    const auto size = window.DesktopSize(); row->width = size.x; row->height = size.y; row->topmost = window.DesktopTopmost();
    if (!Commit(std::move(candidate))) window.SetMessage(L"位置未能保存，下次启动可能回到原处。");
}
void ProductivityWorkspace::CreatePinned(const DesktopCardPlacement& placement)
{
    const auto record = service_.Find(placement.key);
    const auto surface = DesktopDraftSurface(placement.key);
    if (!record && (!draftStore_ || draftStore_->GetSurface(surface).empty())) return;
    auto window = std::make_unique<ProductivityCardWindow>(service_, true);
    Bind(*window, surface); window->SetCompact(placement.compact);
    const RECT anchor{placement.x, placement.y, placement.x, placement.y};
    window->Show(nullptr, anchor, work_, dpi_, false, placement.key.kind, false, false);
    if (!window->HasDraft() && record) window->ShowRecord(*record);
    if (window->HasDraft()) window->SetMessage(placement.key.kind == ProductivityKind::Reminder
        ? L"已恢复提醒草稿。请先核对现有提醒；恢复不会创建或修改提醒。" : L"已恢复草稿。原记录若已变更，请先核对。");
    RECT bounds{}; GetWindowRect(window->Hwnd(), &bounds);
    window->ApplyDesktopPlacement(placement.width, placement.height, placement.topmost);
    GetWindowRect(window->Hwnd(), &bounds);
    const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    SetWindowPos(window->Hwnd(), nullptr, placement.x, placement.y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    // Only clamp restored real positions. Isolated test work areas deliberately
    // sit off-screen and must not be moved to the user's desktop.
    if (work_.right > 0 && work_.bottom > 0) window->ClampToWorkArea();
    // Persist any position recovered after a monitor or work-area change.
    GetWindowRect(window->Hwnd(), &bounds);
    Moved(placement.key, bounds, dpi_, placement.compact, *window);
    cards_.push_back({placement.key, std::move(window), false});
}

bool ProductivityWorkspace::Unpin(const ProductivityKey& key)
{
    if (key.id != DesktopSummaryId)
    {
        for (auto& card : cards_) if (card.key == key) { card.removed = true; card.window->Hide(); }
        return true;
    }
    auto candidate = placements_;
    auto placementKey = key;
    for (const auto& card : cards_) if (card.window->Key() == key && !card.removed) { placementKey = card.key; break; }
    if (std::erase_if(candidate, [&placementKey](const auto& row) { return row.key == placementKey; }) == 0) return true;
    if (!Commit(std::move(candidate))) return false;
    for (auto& summary : summaries_) if (summary.kind == key.kind && !summary.removed) { summary.removed = true; summary.window->Hide(); }
    for (auto& card : cards_) if (card.key == placementKey) { card.removed = true; card.window->Hide(); }
    return true;
}

void ProductivityWorkspace::Moved(const ProductivityKey& key, const RECT& bounds, UINT dpi, bool compact, ProductivityCardWindow& window)
{
    auto candidate = placements_;
    const auto row = std::find_if(candidate.begin(), candidate.end(), [&key](const auto& item) { return item.key == key; });
    if (row == candidate.end()) return;
    row->x = bounds.left; row->y = bounds.top; row->dpi = dpi; row->compact = compact;
    const auto size = window.DesktopSize();
    row->width = std::clamp(MulDiv(bounds.right - bounds.left, 96, dpi), 280, 4096);
    row->height = compact ? size.y : std::clamp(MulDiv(bounds.bottom - bounds.top, 96, dpi), 248, 4096);
    row->topmost = window.DesktopTopmost();
    if (!Commit(std::move(candidate))) window.SetMessage(L"位置没能保存，下次启动可能回到原处。", true);
}

bool ProductivityWorkspace::RequestReminder(std::wstring_view text)
{
    if (IsBusy() || text.size() > MaximumMemoCharacters * 2 + 1
        || text.find(L'\0') != std::wstring_view::npos) return false;
    // Copy before Show can replace the source record in the same companion.
    const std::wstring source(text);
    const auto editorText = ToNotebookEditorText(source);
    if (editorText.size() > MaximumMemoCharacters * 2 + 1) return false;
    companion_.Show(owner_, anchor_, work_, dpi_, topmost_, ProductivityKind::Reminder);
    if (companion_.HasDraft() && !companion_.ConfirmCurrentDraft()) return false;
    if (!companion_.Capture(ProductivityKind::Reminder, source)) return false;
    std::wstring reminderText(editorText);
    for (auto& ch : reminderText) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
    reminderText = TrimReminderText(reminderText);
    const auto characters = CountReminderTextCharacters(reminderText);
    companion_.SetMessage(characters > MaximumReminderTextCharacters
        ? L"完整正文已放入草稿，尚未创建提醒；请精简至 120 字内，再选时间保存。"
        : !IsSafeReminderText(reminderText)
            ? L"完整正文已放入草稿，尚未创建提醒；请调整为有效的 1–120 字，再选时间保存。"
            : L"完整正文已放入提醒草稿，尚未创建；选好时间并保存后才会提醒。",
        !IsSafeReminderText(reminderText));
    return true;
}

ProductivityResult ProductivityWorkspace::HandleIntent(const ProductivityIntent& intent)
{
    if (intent.action == ProductivityIntentAction::Save)
    {
        const auto result = service_.Save({intent.kind, {}}, intent.text, intent.due);
        if (!companion_.HasDraft())
        {
            if (result.success) { if (const auto record = service_.Find(result.key)) companion_.ShowRecord(*record); }
            else companion_.Capture(intent.kind, intent.text, intent.due);
        }
        companion_.SetMessage(companion_.HasDraft() && result.success ? L"新记录已经保存，这里的草稿也保留着。" : result.message, !result.success);
        if (result.success && onFeedback) onFeedback(intent.kind, false, result.message);
        Refresh(); return result;
    }
    if (intent.action == ProductivityIntentAction::Complete)
    {
        std::vector<ProductivityRecord> matching;
        for (const auto& record : service_.Records(ProductivityKind::Todo))
            if (!record.completed && !intent.text.empty() && MatchesNotebookQuery(record.text, intent.text)) matching.push_back(record);
        if (matching.size() != 1)
        {
            const std::wstring message = matching.empty() ? L"没找到这件待办，你可以在卡片里翻一翻。" : L"有几件相似的待办，选好卡片后点“我做完了”吧。";
            companion_.SetMessage(message); return {false, {ProductivityKind::Todo, {}}, message};
        }
        const auto result = service_.Complete(matching.front().key, true);
        if (result.success && !companion_.HasDraft()) if (const auto record = service_.Find(result.key)) companion_.ShowRecord(*record);
        companion_.SetMessage(result.message, !result.success);
        if (result.success && onFeedback) onFeedback(intent.kind, true, result.message);
        Refresh(); return result;
    }
    if (intent.action == ProductivityIntentAction::Capture && !companion_.HasDraft()) companion_.Capture(intent.kind, intent.text, intent.due);
    return {true, {intent.kind, {}}, intent.action == ProductivityIntentAction::Capture ? L"写在这张卡片上吧，我在这里。" : L"我们一张一张看，先看眼前这件。"};
}

void ProductivityWorkspace::ObserveReminder(const ReminderOperationResult& result)
{
    if (!result.success) return;
    if (result.reminderId)
    {
        const auto record = service_.Find({ProductivityKind::Reminder, std::to_wstring(*result.reminderId)});
        if (!record) { Refresh(); return; }
        if (!companion_.HasDraft()) companion_.ShowRecord(*record);
        companion_.SetMessage(companion_.HasDraft() ? L"另一条提醒已安排好，当前输入仍是草稿。" : L"已经安排好了，到时我会来叫你。");
    }
    else if (result.operation == ReminderOperation::List && result.pendingSnapshot.empty())
        companion_.SetMessage(L"现在还没有待提醒的事，需要我到时叫你吗？");
    Refresh();
}

void ProductivityWorkspace::Refresh()
{
    if (refreshing_) return; refreshing_ = true;
    try
    {
        companion_.Refresh();
        for (auto& summary : summaries_) if (!summary.removed) summary.window->Refresh();
        // Preserve pre-migration record drafts in their existing editors until
        // the user saves or dismisses them. Summary notes never own drafts.
        for (auto& card : cards_) if (!card.removed)
        {
            if (!card.window->Key().id.empty()) card.key = card.window->Key();
            if (!service_.Find(card.key) && service_.CanWrite(card.key.kind) && !card.window->HasDraft() && !card.window->IsBusy())
                static_cast<void>(Unpin(card.key));
            else card.window->Refresh();
        }
    }
    catch (...) { refreshing_ = false; throw; }
    refreshing_ = false;
}
void ProductivityWorkspace::Tick()
{
    const auto now = GetTickCount64(); if (now < nextTick_) return;
    nextTick_ = now + 1000; Refresh();
    if (draftStore_ && draftStore_->IsDirty()) static_cast<void>(draftStore_->Flush());
}

bool ProductivityWorkspace::PreTranslateMessage(const MSG& message)
{
    std::erase_if(cards_, [](const auto& card) { return card.removed; });
    std::erase_if(summaries_, [](const auto& summary) { return summary.removed; });
    if (companion_.PreTranslateMessage(message)) return true;
    for (auto& card : cards_) if (card.window->PreTranslateMessage(message)) return true;
    for (auto& summary : summaries_) if (summary.window->PreTranslateMessage(message)) return true;
    return false;
}
bool ProductivityWorkspace::IsBusy() const noexcept
{
    if (companion_.IsBusy()) return true;
    for (const auto& card : cards_) if (card.window->IsBusy()) return true;
    return false;
}
bool ProductivityWorkspace::ConfirmExit()
{
    if (IsBusy() || !companion_.ConfirmExit()) return false;
    for (auto& card : cards_) if (!card.removed && !card.window->ConfirmExit()) return false;
    return true;
}
bool ProductivityWorkspace::FlushDrafts() noexcept
{
    bool saved = companion_.FlushDraft();
    for (auto& card : cards_) if (!card.removed && !card.window->FlushDraft()) saved = false;
    return saved;
}
void ProductivityWorkspace::DiscardDraftsForReset() noexcept
{
    if (draftStore_) draftStore_->StopAndClear();
}
void ProductivityWorkspace::Synchronize(bool topmost)
{
    companion_.SetTopmost(topmost); companion_.ClampToWorkArea();
    for (auto& card : cards_) if (!card.removed) card.window->ClampToWorkArea();
    for (auto& summary : summaries_) if (!summary.removed) summary.window->ClampToWorkArea();
}
void ProductivityWorkspace::Destroy() noexcept
{
    summaries_.clear(); cards_.clear(); companion_.Destroy(); placements_.clear(); onManage = {}; onFeedback = {};
    restored_ = false; initialized_ = false;
}
