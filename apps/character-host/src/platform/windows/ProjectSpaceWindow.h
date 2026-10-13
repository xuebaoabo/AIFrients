#pragma once

#include "productivity/ProjectSpaceStore.h"
#include "productivity/ProjectFactReview.h"
#include "platform/windows/FloatingToolVisuals.h"

#include <Windows.h>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ProjectSpaceControl
{
inline constexpr int Projects = 7100, Name = 7101, Goal = 7102, ProjectStatus = 7103;
inline constexpr int NewProject = 7110, SaveProject = 7111, DeleteProject = 7112;
inline constexpr int Reload = 7113, Undo = 7114, Close = 7115, CancelDraft = 7116;
inline constexpr int AvailableSources = 7120, LinkSource = 7121, LinkedSources = 7122;
inline constexpr int SourceBody = 7123, SourceState = 7124, UnlinkSource = 7125;
inline constexpr int OpenSource = 7126, ReconfirmSource = 7127;
inline constexpr int Search = 7128, ClearSearch = 7129;
inline constexpr int Decisions = 7130, DecisionText = 7131, DecisionStatus = 7132;
inline constexpr int DecisionSource = 7133, NewDecision = 7134, SaveDecision = 7135;
inline constexpr int DeleteDecision = 7136, DecisionState = 7137, Status = 7140;
inline constexpr int LocateDecisionSource = 7138;
inline constexpr int LocalPlan = 7139;
inline constexpr int ReviewView = 7160, EditingView = 7161, ReviewFacts = 7162;
inline constexpr int ReviewBody = 7163, ReviewState = 7164, ReviewSources = 7165;
inline constexpr int ReviewNextGoal = 7166, ReviewRefresh = 7167, ReviewOpenSource = 7168;
inline constexpr int ReviewHandoff = 7169, ReviewSummary = 7170, AssociationHint = 7171;
}

class ProjectSpaceWindow final
{
public:
    explicit ProjectSpaceWindow(ProjectSpaceStore& store) noexcept : store_(store) {}
    ~ProjectSpaceWindow();
    ProjectSpaceWindow(const ProjectSpaceWindow&) = delete;
    ProjectSpaceWindow& operator=(const ProjectSpaceWindow&) = delete;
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
    std::function<std::vector<ProjectSpaceSource>()> onReadSources;
    std::function<bool(const ProductivityKey&)> onOpenSource;
    std::function<bool(std::wstring_view)> onOpenLocalPlan;
    std::function<std::optional<ProjectFactReview>(const ProjectSpaceRecord&)> onReadFactReview;
    std::function<bool(const ProjectSpaceRecord&, const std::vector<ProjectSourceReference>&,
        std::wstring_view)> onOpenReviewPreview;

private:
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Layout() noexcept;
    void Paint(HDC dc) noexcept;
    void EnsureFocusVisible() noexcept;
    void ReadSources() noexcept;
    void RefreshProjectList();
    void RefreshSources();
    void RefreshDecisions();
    void RefreshSearch() noexcept;
    void RebuildDecisionSourceChoices(const std::optional<ProjectSourceReference>& selected);
    void RefreshActions() noexcept;
    void LoadProject(std::wstring_view id);
    void LoadDecision(std::wstring_view id);
    void RestoreProjectSelection() noexcept;
    void RestoreDecisionSelection() noexcept;
    void ShowSelectedSource() noexcept;
    void ShowDecisionSource() noexcept;
    [[nodiscard]] std::wstring SourceLabel(const ProjectSourceReference&) const;
    [[nodiscard]] const ProjectSpaceSource* ResolveSource(const ProjectSourceReference&) const noexcept;
    [[nodiscard]] bool SourceCurrent(const ProjectSourceReference&) const noexcept;
    [[nodiscard]] const ProjectSourceReference* AssociatedSource(const ProjectSourceReference&) const noexcept;
    [[nodiscard]] bool AssociatedExactly(const ProjectSourceReference&) const noexcept;
    [[nodiscard]] std::optional<ProjectSourceReference> SelectedLinkedSource() const;
    [[nodiscard]] bool MatchesSearch(std::wstring_view text) const noexcept;
    [[nodiscard]] std::optional<ProjectSourceReference> SelectedDecisionSource() const;
    [[nodiscard]] bool Dirty() const noexcept;
    [[nodiscard]] bool ProjectDraftDirty() const noexcept;
    [[nodiscard]] bool ReviewDraftDirty() const noexcept;
    [[nodiscard]] bool ProtectProjectDraft() noexcept;
    [[nodiscard]] bool ProtectDraft() noexcept;
    [[nodiscard]] bool SaveDraft() noexcept;
    [[nodiscard]] bool Commit(ProjectSpaceRecord candidate, std::wstring_view message) noexcept;
    void NewProject() noexcept;
    void NewDecision() noexcept;
    void LinkSource() noexcept;
    void UnlinkSource() noexcept;
    void ReconfirmSource() noexcept;
    void OpenSource() noexcept;
    void LocateDecisionSource() noexcept;
    void OpenLocalPlan() noexcept;
    void DeleteProject() noexcept;
    void DeleteDecision() noexcept;
    void Reload() noexcept;
    void Undo() noexcept;
    void CancelDraft() noexcept;
    void CancelProjectDraft() noexcept;
    void ClearReviewDraft() noexcept;
    void SetReviewView(bool review) noexcept;
    void RefreshFactReview() noexcept;
    void PopulateFactReview();
    void ShowReviewFact() noexcept;
    void CaptureReviewSources();
    void OpenReviewSource() noexcept;
    void HandoffReviewPreview() noexcept;
    [[nodiscard]] const ProjectFactRow* SelectedReviewFact() const noexcept;
    void SetStatus(std::wstring_view text, bool error = false) noexcept;

    ProjectSpaceStore& store_;
    HWND window_ = nullptr;
    HFONT font_ = nullptr;
    HFONT smallFont_ = nullptr;
    HFONT titleFont_ = nullptr;
    HBRUSH paperBrush_ = nullptr;
    HBRUSH inputBrush_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr, navigationBrush_ = nullptr;
    FloatingToolVisuals::Shadow shadow_;
    std::vector<HWND> labels_;
    std::vector<ProjectSpaceSource> sources_;
    std::vector<ProjectSourceReference> availableSourceChoices_;
    std::vector<ProjectSourceReference> linkedSourceChoices_;
    std::vector<std::wstring> projectIds_;
    std::vector<std::wstring> decisionIds_;
    std::vector<ProjectSourceReference> decisionSourceChoices_;
    std::optional<ProjectSpaceRecord> original_;
    std::optional<ProjectDecision> originalDecision_;
    std::wstring selectedDecisionId_;
    std::wstring searchQuery_;
    std::optional<ProjectFactReview> factReview_;
    std::vector<ProjectSourceReference> reviewSourceChoices_, reviewSelectedSources_;
    std::optional<std::pair<ProjectFactRowKind, std::wstring>> selectedReviewFact_;
    bool reviewView_ = false, reviewReadFailed_ = false;
    UINT dpi_ = 96;
    int scrollOffset_ = 0;
    int scrollMaximum_ = 0;
    RECT bodyViewport_{};
    RECT navigationBounds_{};
    std::array<RECT, 3> sectionBounds_{};
    std::size_t sectionCount_ = 0;
    bool creating_ = false;
    bool updating_ = false;
    bool prompting_ = false;
    bool saving_ = false;
    bool sourceReadFailed_ = false;
    bool statusError_ = false;
    bool conflict_ = false;
    bool layingOut_ = false;
};
