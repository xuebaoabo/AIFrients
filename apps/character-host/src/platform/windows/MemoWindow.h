#pragma once

#include "platform/windows/NotebookPageSource.h"
#include "platform/windows/FloatingToolVisuals.h"
#include "todo/MemoTodoCopy.h"

#include <Windows.h>
#include <CommCtrl.h>
#include <array>
#include <functional>
#include <memory>

class ProductivityDraftStore;
class LocalAttachmentStore;

// Shared paper-window shell. Each instance owns its own draft and binds to
// either memos or todos; storage and completion state stay in their services.
class MemoWindow final
{
public:
    explicit MemoWindow(MemoService& service) noexcept : service_(service) {}
    explicit MemoWindow(TodoService& service) noexcept : service_(service) {}
    ~MemoWindow();
    MemoWindow(const MemoWindow&) = delete;
    MemoWindow& operator=(const MemoWindow&) = delete;
    void ConfigureDraftStore(std::shared_ptr<ProductivityDraftStore> store) noexcept;
    void ConfigureAttachmentStore(std::shared_ptr<LocalAttachmentStore> store) noexcept { attachmentStore_ = std::move(store); }
    [[nodiscard]] bool FlushDraft() noexcept;
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    void Hide() noexcept;
    void Destroy() noexcept;
    void DiscardForReset() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool ConfirmExit() noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool IsBusy() const noexcept { return prompting_ || saving_ || returning_; }
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    [[nodiscard]] bool OpenRecord(std::wstring_view id, std::wstring_view draft = {});
    std::function<MemoTodoCopyResult(std::wstring_view, std::wstring_view)> onCopyToTodo;
    std::function<bool(std::wstring_view)> onCreateReminder;
    std::function<bool(std::wstring_view)> onPinToDesktop;
    std::function<bool(std::wstring_view)> onShowCard;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK InputProcedure(HWND window, UINT message, WPARAM wParam,
        LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData);
    static LRESULT CALLBACK ListProcedure(HWND window, UINT message, WPARAM wParam,
        LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Layout() noexcept;
    void ShowEditor(bool editor) noexcept;
    void RefreshVisibility() noexcept;
    void PlaceControl(HWND child, D2D1_RECT_F bounds, bool body = true) noexcept;
    [[nodiscard]] bool IsBodyControl(HWND child) const noexcept;
    void EnsureFocusVisible() noexcept;
    void RefreshList();
    void RefreshActions() noexcept;
    void CompleteComposition() noexcept;
    [[nodiscard]] bool RestoreStoredDraft() noexcept;
    [[nodiscard]] bool CaptureEditorDraft() noexcept;
    [[nodiscard]] bool UpdateStoredDraft() noexcept;
    [[nodiscard]] bool ClearStoredDraft() noexcept;
    void ScheduleDraftFlush() noexcept;
    [[nodiscard]] std::wstring_view DraftSurface() const noexcept;
    void SelectMemo(std::wstring id);
    void RestoreSelection() noexcept;
    void DeleteSelected() noexcept;
    void ToggleTodo(std::wstring_view id) noexcept;
    void CompleteVisibleTodos() noexcept;
    void UndoCompletedBatch() noexcept;
    void CopyToTodo() noexcept;
    void ShowSelectedCard() noexcept;
    void ShowAttachments();
    [[nodiscard]] int TodoCheckAt(LPARAM position) const noexcept;
    [[nodiscard]] bool SaveDraft(bool saveConflictAsNew = false) noexcept;
    [[nodiscard]] bool HasConflict() const;
    [[nodiscard]] bool ReloadLatest() noexcept;
    [[nodiscard]] bool ProtectDraft() noexcept;
    [[nodiscard]] bool Dirty() const noexcept { return draft_ != original_ || attachments_ != originalAttachments_; }
    void SetStatus(std::wstring text, bool information = false) noexcept;
    void Paint() noexcept;
    void DrawMemo(const DRAWITEMSTRUCT& item) noexcept;

    NotebookPageSource service_;
    std::shared_ptr<ProductivityDraftStore> draftStore_;
    std::shared_ptr<LocalAttachmentStore> attachmentStore_;
    std::vector<LocalAttachment> attachments_, originalAttachments_;
    HWND attachmentsButton_ = nullptr;
    HWND backButton_ = nullptr;
    bool draftRestored_ = false;
    bool draftFlushFailed_ = false;
    HWND window_ = nullptr;
    HWND list_ = nullptr;
    HWND emptyState_ = nullptr;
    HWND input_ = nullptr;
    HWND status_ = nullptr;
    HWND mode_ = nullptr;
    HWND search_ = nullptr;
    HWND sortCombo_ = nullptr;
    std::array<HWND, 3> filters_{};
    std::vector<std::wstring> visibleIds_;
    NotebookFilter filter_ = NotebookFilter::Pending;
    NotebookSort sort_ = NotebookSort::RecentlyUpdated;
    int listWheelRemainder_ = 0;
    std::array<HWND, 8> buttons_{};
    HWND batchComplete_ = nullptr;
    HWND batchUndo_ = nullptr;
    std::vector<TodoItem> undoBatch_;
    bool batchActive_ = false;
    HFONT font_ = nullptr;
    HBRUSH paperBrush_ = nullptr;
    HBRUSH inputBrush_ = nullptr;
    UINT dpi_ = 96;
    UINT fontDpi_ = 0;
    FloatingToolVisuals::MemoLayout layout_;
    FloatingToolVisuals::Shadow shadow_;
    FloatingToolVisuals::ScrollRail inputRail_;
    FloatingToolVisuals::ScrollRail listRail_;
    bool expandedInput_ = false;
    bool editorView_ = false;
    bool statusError_ = false;
    int statusLines_ = 0;
    std::wstring editingId_;
    std::wstring draft_;
    std::wstring original_;
    bool updating_ = false;
    bool prompting_ = false;
    bool saving_ = false;
    bool returning_ = false;
    bool conflictShown_ = false;
    bool imeComposing_ = false;
    bool layingOut_ = false;
    int pressedTodo_ = -1;
    int scrollOffset_ = 0;
    int scrollMaximum_ = 0;
};
