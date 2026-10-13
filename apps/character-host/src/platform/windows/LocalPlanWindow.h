#pragma once

#include "productivity/LocalPlanService.h"
#include "platform/windows/FloatingToolVisuals.h"

#include <Windows.h>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace LocalPlanControl
{
inline constexpr int Plans = 8100, Template = 8101, Sources = 8102, Goal = 8103;
inline constexpr int Steps = 8104, StepText = 8105, StepSelected = 8106;
inline constexpr int SourceBody = 8107, SourceState = 8108, StepState = 8109;
inline constexpr int Summary = 8110, Status = 8111;
inline constexpr int NewPreview = 8120, SavePreview = 8121, Confirm = 8122;
inline constexpr int RunSelected = 8123, ContinueStep = 8124, Pause = 8125;
inline constexpr int CancelPlan = 8126, OpenResult = 8127, CancelDraft = 8128;
inline constexpr int Close = 8129, Reload = 8130, OpenSource = 8131, Reconcile = 8132;
inline constexpr UINT_PTR RefreshTimer = 8150;
inline constexpr UINT_PTR RunTimer = 8151;
inline constexpr UINT RunMessage = WM_APP + 313;
}

// UI-thread only. Saved previews and receipts belong to LocalPlanService;
// this surface holds only the unsaved editor draft and never creates cards itself.
class LocalPlanWindow final
{
public:
    explicit LocalPlanWindow(LocalPlanService& service) noexcept : service_(service) {}
    ~LocalPlanWindow();
    LocalPlanWindow(const LocalPlanWindow&) = delete;
    LocalPlanWindow& operator=(const LocalPlanWindow&) = delete;
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi,
        bool topmost, std::wstring_view projectId);
    [[nodiscard]] bool ShowReviewPreview(HWND owner, const RECT& anchor, const RECT& work,
        UINT dpi, bool topmost, const ProjectSpaceRecord& project,
        const std::vector<ProjectSourceReference>& sources, std::wstring_view nextGoal) noexcept;
    void Hide() noexcept;
    void Destroy() noexcept;
    void DiscardForReset() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool ConfirmExit() noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool IsShowingProject(std::wstring_view id) const noexcept
    { return IsVisible() && projectId_ == id; }
    [[nodiscard]] bool IsBusy() const noexcept
    { return prompting_ || saving_ || executing_ || running_ || service_.IsBusy(); }
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    std::function<bool(const ProjectSourceReference&)> onOpenSource;
    std::function<bool(const ProjectSourceReference&)> onOpenResult;

private:
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void EnsureWindow(HWND owner);
    void Layout() noexcept;
    void Paint(HDC dc) noexcept;
    void EnsureFocusVisible() noexcept;
    void RefreshPlans();
    void RefreshContext() noexcept;
    void RefreshSources();
    void RefreshSteps();
    void RefreshSummary() noexcept;
    void RefreshActions() noexcept;
    void LoadPlan(std::wstring_view id);
    void LoadStep(std::wstring_view id);
    void RestorePlanSelection() noexcept;
    void RestoreStepSelection() noexcept;
    void CaptureEditor();
    void CaptureSourceSelection();
    void CompleteComposition(bool discard = false) noexcept;
    [[nodiscard]] bool Dirty() const noexcept;
    [[nodiscard]] bool ProtectDraft() noexcept;
    [[nodiscard]] bool SavePreview() noexcept;
    [[nodiscard]] bool ConfirmPlan() noexcept;
    void NewPreview() noexcept;
    void CancelDraft() noexcept;
    void Reload() noexcept;
    void ContinueStep() noexcept;
    void StartRun() noexcept;
    void RunOne(std::uintptr_t generation) noexcept;
    void PausePlan() noexcept;
    void CancelPlan() noexcept;
    void Reconcile() noexcept;
    void StopRun() noexcept;
    void AcceptCurrent(std::wstring_view id, bool preserveEditor = false);
    void OpenSource() noexcept;
    void OpenResult() noexcept;
    void ShowSource() noexcept;
    void ShowStep() noexcept;
    [[nodiscard]] const LocalPlanStep* SelectedStep() const noexcept;
    [[nodiscard]] const ProjectSpaceSource* ResolveSource(const ProjectSourceReference&) const noexcept;
    [[nodiscard]] std::optional<ProjectSourceReference> CaretSource() const;
    void SetStatus(std::wstring_view text, bool error = false) noexcept;

    LocalPlanService& service_;
    HWND window_ = nullptr;
    HFONT font_ = nullptr, smallFont_ = nullptr, titleFont_ = nullptr;
    HBRUSH paperBrush_ = nullptr, inputBrush_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr, navigationBrush_ = nullptr;
    FloatingToolVisuals::Shadow shadow_;
    std::optional<LocalPlanRecord> original_, draft_;
    std::optional<LocalPlanContext> context_;
    std::wstring projectId_, editingStepId_, durablePlanId_;
    std::wstring newGoal_;
    std::vector<ProjectSourceReference> newSources_;
    LocalPlanTemplate newTemplate_ = LocalPlanTemplate::Meeting;
    std::vector<std::wstring> planIds_, stepIds_;
    std::vector<ProjectSourceReference> sourceChoices_;
    std::optional<ProjectSourceReference> sourceCaret_;
    UINT dpi_ = 96;
    int scrollOffset_ = 0, scrollMaximum_ = 0;
    RECT bodyViewport_{};
    RECT navigationBounds_{};
    std::array<RECT, 2> sectionBounds_{};
    std::size_t sectionCount_ = 0;
    std::uintptr_t runGeneration_ = 0;
    bool updating_ = false, prompting_ = false, saving_ = false, executing_ = false;
    bool running_ = false, contextFailed_ = false, conflict_ = false;
    bool statusError_ = false, layingOut_ = false;
};
