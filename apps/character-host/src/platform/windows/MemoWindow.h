#pragma once

#include "platform/windows/NotebookPageSource.h"
#include "platform/windows/FloatingToolVisuals.h"
#include "todo/MemoTodoCopy.h"

#include <Windows.h>
#include <CommCtrl.h>
#include <array>
#include <functional>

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
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    void Hide() noexcept;
    void Destroy() noexcept;
    void DiscardForReset() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool ConfirmExit() noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool IsBusy() const noexcept { return prompting_ || saving_; }
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    std::function<MemoTodoCopyResult(std::wstring_view, std::wstring_view)> onCopyToTodo;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK InputProcedure(HWND window, UINT message, WPARAM wParam,
        LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData);
    static LRESULT CALLBACK ListProcedure(HWND window, UINT message, WPARAM wParam,
        LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Layout() noexcept;
    void EnsureFocusVisible() noexcept;
    void RefreshList();
    void RefreshActions() noexcept;
    void CompleteComposition() noexcept;
    void SelectMemo(std::wstring id);
    void RestoreSelection() noexcept;
    void DeleteSelected() noexcept;
    void ToggleTodo(std::wstring_view id) noexcept;
    void CopyToTodo() noexcept;
    [[nodiscard]] int TodoCheckAt(LPARAM position) const noexcept;
    [[nodiscard]] bool SaveDraft() noexcept;
    [[nodiscard]] bool ProtectDraft() noexcept;
    [[nodiscard]] bool Dirty() const noexcept { return draft_ != original_; }
    void SetStatus(std::wstring text, bool information = false) noexcept;
    void Paint() noexcept;
    void DrawMemo(const DRAWITEMSTRUCT& item) noexcept;

    NotebookPageSource service_;
    HWND window_ = nullptr;
    HWND list_ = nullptr;
    HWND emptyState_ = nullptr;
    HWND input_ = nullptr;
    HWND status_ = nullptr;
    HWND mode_ = nullptr;
    std::array<HWND, 5> buttons_{};
    HFONT font_ = nullptr;
    HBRUSH paperBrush_ = nullptr;
    HBRUSH inputBrush_ = nullptr;
    UINT dpi_ = 96;
    FloatingToolVisuals::MemoLayout layout_;
    FloatingToolVisuals::Shadow shadow_;
    FloatingToolVisuals::ScrollRail inputRail_;
    FloatingToolVisuals::ScrollRail listRail_;
    bool expandedInput_ = false;
    bool statusError_ = false;
    int statusLines_ = 0;
    std::wstring editingId_;
    std::wstring draft_;
    std::wstring original_;
    bool updating_ = false;
    bool prompting_ = false;
    bool saving_ = false;
    bool imeComposing_ = false;
    bool layingOut_ = false;
    int pressedTodo_ = -1;
    int scrollOffset_ = 0;
    int scrollMaximum_ = 0;
};
