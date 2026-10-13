#pragma once
#include "platform/windows/FloatingToolVisuals.h"
#include "productivity/ProductivityService.h"
#include "productivity/ProductivityDraftStore.h"
#include "reminder/ReminderSchedule.h"
#include <array>
#include <functional>
#include <optional>
#include <memory>
#include "attachments/LocalAttachmentStore.h"

// A single interactive record/capture, also used as a draggable desktop note.
// It contains no list control and shares the existing services with the panels.
class ProductivityCardWindow final
{
public:
    explicit ProductivityCardWindow(ProductivityService& service, bool desktop = false) : service_(service), desktop_(desktop) {}
    ~ProductivityCardWindow() { Destroy(); }
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost,
        ProductivityKind kind, bool browse = false, bool activate = true);
    void ShowRecord(const ProductivityRecord& record);
    [[nodiscard]] bool OpenRecord(HWND owner, const RECT& anchor, const RECT& work,
        UINT dpi, bool topmost, const ProductivityKey& key);
    bool Capture(ProductivityKind kind, std::wstring_view text = {}, std::uint64_t due = 0);
    [[nodiscard]] bool HasDraft() const { return composing_ || Dirty() || HasConflict(); }
    void SetMessage(std::wstring text, bool error = false);
    void Refresh();
    void Hide() noexcept;
    void Destroy() noexcept;
    void SetTopmost(bool value) noexcept;
    void ClampToWorkArea() noexcept;
    void SetCompact(bool compact);
    void ConfigureAttachmentStore(std::shared_ptr<LocalAttachmentStore> store) { attachmentStore_ = std::move(store); }
    void ApplyDesktopPlacement(int width, int height, bool topmost);
    [[nodiscard]] bool DesktopTopmost() const noexcept { return desktopTopmost_; }
    [[nodiscard]] POINT DesktopSize() const noexcept { return {expandedWidth_, expandedHeight_}; }
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool IsBusy() const noexcept { return prompting_ || saving_; }
    [[nodiscard]] bool ConfirmExit();
    [[nodiscard]] bool ConfirmCurrentDraft();
    void ConfigureDraftStore(std::shared_ptr<ProductivityDraftStore> store, std::wstring surface);
    [[nodiscard]] bool FlushDraft() noexcept;
    [[nodiscard]] bool PreTranslateMessage(const MSG& message);
    [[nodiscard]] HWND Hwnd() const noexcept { return window_; }
    [[nodiscard]] const ProductivityKey& Key() const noexcept { return key_; }
    [[nodiscard]] bool IsCompact() const noexcept { return compact_; }
    std::function<bool(const ProductivityKey&)> onPin;
    std::function<bool(const ProductivityKey&)> onUnpin;
    std::function<bool(const ProductivityKey&, std::wstring_view, const std::optional<ReminderEditorDraft>&)> onManage;
    // Acceptance opens an editable draft; it does not create a reminder.
    std::function<bool(std::wstring_view)> onRemind;
    std::function<void(ProductivityKind, bool, std::wstring_view)> onFeedback;
    std::function<void(const RECT&, UINT, bool)> onMoved;
private:
    struct Draft final
    {
        bool active = false;
        ProductivityKey key;
        std::wstring text, original;
        std::uint64_t due = 0, originalDue = 0;
        int minutes = 30;
        std::uint64_t originalCreatedAt = 0;
    };
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK BodyProcedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT Handle(UINT, WPARAM, LPARAM);
    void CreateControls();
    void Layout();
    void Actions();
    void Paint(HDC dc);
    void ChooseKind(ProductivityKind kind, bool browse);
    void Browse(int direction);
    void Edit();
    [[nodiscard]] bool CancelEdit();
    void Stash(bool finishComposition = true);
    void Restore(const Draft& draft);
    void ScheduleDraftSave() noexcept;
    void Execute(int action);
    void DesktopPlacementChanged();
    void EnsureFocusVisible();
    [[nodiscard]] bool Dirty() const;
    [[nodiscard]] bool ProtectDraft();
    [[nodiscard]] bool SaveDraft(bool saveConflictAsNew = false);
    [[nodiscard]] bool ResolveReminderConflict();
    [[nodiscard]] bool HasConflict() const;
    [[nodiscard]] std::uint64_t Due() const;
    [[nodiscard]] std::wstring Text() const;
    [[nodiscard]] std::vector<ProductivityRecord> BrowseRecords() const;

    ProductivityService& service_;
    bool desktop_ = false, compact_ = false, capture_ = true, updating_ = false, layingOut_ = false;
    bool composing_ = false, prompting_ = false, saving_ = false, error_ = false, moreExpanded_ = false;
    bool conflictShown_ = false;
    bool desktopTopmost_ = true;
    int expandedWidth_ = 280, expandedHeight_ = 248;
    std::shared_ptr<LocalAttachmentStore> attachmentStore_;
    HWND attachmentsButton_ = nullptr, topmostButton_ = nullptr, completeCheck_ = nullptr;
    HWND window_ = nullptr, body_ = nullptr, tooltip_ = nullptr;
    std::array<HWND, 3> tabs_{}, auxiliary_{}, presets_{};
    HWND close_ = nullptr, fold_ = nullptr, previous_ = nullptr, next_ = nullptr, primary_ = nullptr, secondary_ = nullptr, manage_ = nullptr, more_ = nullptr;
    HFONT font_ = nullptr;
    HBRUSH bodyBrush_ = nullptr;
    UINT dpi_ = 96;
    int scrollOffset_ = 0, scrollMaximum_ = 0, minutes_ = 30;
    POINT swipeStart_{};
    bool swiping_ = false;
    ProductivityKey key_;
    std::wstring original_, message_, tooltipText_;
    std::uint64_t absoluteDue_ = 0, originalDue_ = 0;
    std::uint64_t originalCreatedAt_ = 0;
    std::array<Draft, 3> drafts_{};
    std::shared_ptr<ProductivityDraftStore> draftStore_;
    std::wstring draftSurface_;
    bool draftRestorePending_ = false;
    std::optional<ProductivityRecord> record_;
    FloatingToolVisuals::ProductivityCardLayout layout_;
    FloatingToolVisuals::Shadow shadow_;
    FloatingToolVisuals::ScrollRail rail_;
    ULONGLONG celebrationStart_ = 0;
};
