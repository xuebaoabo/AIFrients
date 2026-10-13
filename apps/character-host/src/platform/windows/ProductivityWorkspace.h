#pragma once
#include "platform/windows/ProductivityCardWindow.h"
#include "platform/windows/ProductivitySummaryWindow.h"
#include "productivity/DesktopCardStore.h"
#include "platform/windows/LocalAppDataPaths.h"
#include <memory>
#include "attachments/LocalAttachmentStore.h"

class ProductivityWorkspace final
{
public:
    ProductivityWorkspace(MemoService& memos, TodoService& todos, ReminderService& reminders)
        : memos_(memos), todos_(todos), service_(memos, todos, reminders), companion_(service_) {}
    void Initialize(const AIFriendsAppDataLayout& layout);
    [[nodiscard]] ProductivityService& Service() noexcept { return service_; }
    [[nodiscard]] std::shared_ptr<ProductivityDraftStore> DraftStore() const noexcept { return draftStore_; }
    [[nodiscard]] std::shared_ptr<LocalAttachmentStore> AttachmentStore() const noexcept { return attachmentStore_; }
    [[nodiscard]] bool FlushDrafts() noexcept;
    void DiscardDraftsForReset() noexcept;
    void Restore(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    void Open(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost, ProductivityKind kind, bool browse = false, bool activate = true);
    [[nodiscard]] ProductivityResult HandleIntent(const ProductivityIntent& intent);
    [[nodiscard]] bool Pin(const ProductivityKey& key);
    [[nodiscard]] bool ShowDesktopCards();
    [[nodiscard]] bool OpenDaily(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    [[nodiscard]] bool OpenNote(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost, ProductivityKind kind);
    [[nodiscard]] ProductivitySummaryWindow* DesktopSummary(ProductivityKind kind) const noexcept;
    [[nodiscard]] bool OpenRecord(const ProductivityKey& key);
    // Accept the complete body as a draft; creation still requires saving.
    [[nodiscard]] bool RequestReminder(std::wstring_view text);
    void ObserveReminder(const ReminderOperationResult& result);
    void Refresh();
    void Tick();
    void HideCompanion() noexcept { companion_.Hide(); }
    void Destroy() noexcept;
    void Synchronize(bool topmost);
    [[nodiscard]] bool PreTranslateMessage(const MSG& message);
    [[nodiscard]] bool IsVisible() const noexcept { return companion_.IsVisible(); }
    [[nodiscard]] bool IsBusy() const noexcept;
    [[nodiscard]] bool ConfirmExit();
    [[nodiscard]] HWND CompanionHwnd() const noexcept { return companion_.Hwnd(); }
    [[nodiscard]] const std::vector<DesktopCardPlacement>& Placements() const noexcept { return placements_; }
    std::function<bool(const ProductivityKey&, std::wstring_view, const std::optional<ReminderEditorDraft>&)> onManage;
    std::function<void(ProductivityKind, bool, std::wstring_view)> onFeedback;
private:
    struct Card final
    {
        ProductivityKey key;
        std::unique_ptr<ProductivityCardWindow> window;
        bool removed = false;
    };
    struct Summary final
    {
        ProductivityKind kind;
        std::unique_ptr<ProductivitySummaryWindow> window;
        bool removed = false;
    };
    void Bind(ProductivityCardWindow& window, std::wstring surface = L"companion");
    void CreatePinned(const DesktopCardPlacement& placement);
    void CreateSummary(const DesktopCardPlacement& placement);
    [[nodiscard]] bool SeparateDesktopCards();
    void SummaryMoved(ProductivityKind kind, const RECT& bounds, UINT dpi, bool compact, ProductivitySummaryWindow& window);
    [[nodiscard]] bool Commit(std::vector<DesktopCardPlacement> candidate);
    [[nodiscard]] bool Unpin(const ProductivityKey& key);
    void Moved(const ProductivityKey& key, const RECT& bounds, UINT dpi, bool compact, ProductivityCardWindow& window);

    MemoService& memos_;
    TodoService& todos_;
    ProductivityService service_;
    ProductivityCardWindow companion_;
    std::shared_ptr<ProductivityDraftStore> draftStore_;
    std::shared_ptr<LocalAttachmentStore> attachmentStore_;
    std::vector<Card> cards_;
    std::vector<Summary> summaries_;
    std::vector<DesktopCardPlacement> placements_;
    std::filesystem::path path_;
    bool initialized_ = false, restored_ = false, writable_ = true, refreshing_ = false;
    HWND owner_ = nullptr;
    RECT anchor_{}, work_{};
    UINT dpi_ = 96;
    bool topmost_ = false;
    ULONGLONG nextTick_ = 0;
};
