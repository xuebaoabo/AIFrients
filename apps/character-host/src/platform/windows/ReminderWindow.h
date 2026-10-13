#pragma once

#include "platform/windows/FloatingToolVisuals.h"
#include "platform/windows/ReminderTimePicker.h"
#include "productivity/ProductivityDraftStore.h"
#include "reminder/ReminderSchedule.h"
#include "reminder/ReminderService.h"

#include <CommCtrl.h>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include "attachments/LocalAttachmentStore.h"

class ReminderWindow final
{
public:
    explicit ReminderWindow(ReminderService& service) noexcept : service_(service) {}
    ~ReminderWindow();
    ReminderWindow(const ReminderWindow&) = delete;
    ReminderWindow& operator=(const ReminderWindow&) = delete;
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    void Hide() noexcept;
    void Destroy() noexcept;
    void Refresh() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool IsBusy() const noexcept { return prompting_ || returning_; }
    [[nodiscard]] bool ConfirmExit() noexcept;
    void ConfigureDraftStore(std::shared_ptr<ProductivityDraftStore> store) noexcept;
    void ConfigureAttachmentStore(std::shared_ptr<LocalAttachmentStore> store) noexcept { attachmentStore_ = std::move(store); }
    [[nodiscard]] bool FlushDraft() noexcept;
    [[nodiscard]] bool Prefill(std::wstring_view text);
    [[nodiscard]] bool CanAcceptEditorDraft() const;
    [[nodiscard]] bool OpenRecord(std::uint64_t id, std::wstring_view draft = {},
        const std::optional<ReminderEditorDraft>& timeDraft = std::nullopt);
    std::function<bool(std::uint64_t)> onPinToDesktop;
    std::function<bool(std::uint64_t)> onShowCard;
    [[nodiscard]] bool GetBounds(RECT& bounds) const noexcept { return window_ && GetWindowRect(window_, &bounds); }
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;

private:
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK ControlProcedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Layout() noexcept;
    void PlaceControl(HWND child, D2D1_RECT_F bounds, bool body = true) noexcept;
    [[nodiscard]] bool IsBodyControl(HWND child) const noexcept;
    void SelectReminder();
    void LoadEditor(const ReminderItem& item);
    void NewReminder();
    void ResetEditor(bool clearInput = true);
    void RestoreDraft();
    void ScheduleDraft() noexcept;
    [[nodiscard]] bool ClearStoredDraft(bool keepDraftOnFailure = false) noexcept;
    void ClearListFilters() noexcept;
    [[nodiscard]] bool ProtectEditor();
    [[nodiscard]] bool EditorDirty() const;
    [[nodiscard]] bool EditorConflict() const;
    [[nodiscard]] bool ResolveEditorConflict();
    [[nodiscard]] std::uint64_t ChosenDue() const;
    void SetCalendarTime(std::uint64_t due);
    void EnsureFocusVisible() noexcept;
    void RefreshActions() noexcept;
    void SetStatus(std::wstring_view status, bool error = false) noexcept;
    void ChooseTime();
    void ShowAttachments();
    void ShowSelectedCard();
    bool Execute(FloatingToolVisuals::ReminderButton action);
    void Paint(HDC dc) noexcept;
    void DrawRow(const DRAWITEMSTRUCT& item) noexcept;

    ReminderService& service_;
    std::shared_ptr<ProductivityDraftStore> draftStore_;
    std::shared_ptr<LocalAttachmentStore> attachmentStore_;
    std::vector<LocalAttachment> attachments_, originalAttachments_;
    HWND attachmentsButton_ = nullptr;
    HWND window_ = nullptr, list_ = nullptr, input_ = nullptr, time_ = nullptr;
    HWND date_ = nullptr, search_ = nullptr, newButton_ = nullptr;
    HWND pin_ = nullptr, showCard_ = nullptr;
    std::array<HWND, 10> buttons_{};
    std::array<HWND, 3> dateFilters_{};
    HFONT font_ = nullptr;
    HBRUSH inputBrush_ = nullptr;
    UINT dpi_ = 96;
    UINT fontDpi_ = 0;
    int listWheelRemainder_ = 0;
    int scrollOffset_ = 0, scrollMaximum_ = 0;
    FloatingToolVisuals::ReminderLayout layout_;
    FloatingToolVisuals::Shadow shadow_;
    FloatingToolVisuals::ScrollRail rail_;
    ReminderTimePicker timePicker_;
    std::vector<ReminderItem> items_;
    std::vector<ReminderItem> snapshot_;
    std::uint64_t selectedId_ = 0;
    std::uint64_t absoluteDue_ = 0, originalDue_ = 0;
    std::uint64_t originalCreatedAt_ = 0;
    std::wstring originalText_;
    ReminderTimeChoice choice_ = ReminderTimeChoice::None;
    ReminderListDateFilter dateFilter_ = ReminderListDateFilter::All;
    std::wstring status_;
    bool error_ = false, updating_ = false, layingOut_ = false, composing_ = false, prompting_ = false;
    bool preservingConflict_ = false;
    bool returning_ = false;
    bool draftRestored_ = false;
    bool draftRecoveryFailed_ = false;
};
