#pragma once

#include "practice/PracticeReviewStore.h"
#include "practice/PracticeAbilityReference.h"
#include "platform/windows/FloatingToolVisuals.h"

#include <Windows.h>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace PracticeReviewControl
{
inline constexpr int Close = 9000, ReturnPractice = 9001, English = 9002, Russian = 9003, Filter = 9004;
inline constexpr int Items = 9010, CaptureSources = 9011, SaveSource = 9012, SelectionKind = 9013;
inline constexpr int CaptureText = 9014, Title = 9020, Note = 9021, Source = 9022, Prompt = 9023;
inline constexpr int Answer = 9024, Feedback = 9025, Status = 9026, Blank1 = 9027, Blank2 = 9028, Blank3 = 9029;
inline constexpr int SaveDraft = 9030, Check = 9031, Reveal = 9032, Rating = 9033, Finish = 9034;
inline constexpr int Interval = 9035, Due = 9036;
inline constexpr int Pause = 9040, Resume = 9041, Mastered = 9042, Skip = 9043, Delete = 9044, Reload = 9045, CancelDraft = 9046;
inline constexpr int CollectionKind = 9049;
inline constexpr int ReviewView = 9050, LearningView = 9051, Paths = 9052, NewPath = 9053;
inline constexpr int PathGoal = 9054, PathMinutes = 9055, SavePath = 9056, DiscardPath = 9057, DeletePath = 9058;
inline constexpr int Stages = 9060, NewStage = 9061, StageLabel = 9062, StageDate = 9063, StageItems = 9064;
inline constexpr int SaveStage = 9066, RemoveStage = 9067, SkipStage = 9068, StartStage = 9069;
inline constexpr int PausePath = 9070, ResumePath = 9071, StopPath = 9072, PathStats = 9073, ProgressDetails = 9074;
inline constexpr int StatsScope = 9075, StatsFrom = 9076, StatsTo = 9077, StageSkipReason = 9078;
inline constexpr int ProgressRecords = 9079, OpenProgressItem = 9083;
inline constexpr int BoundState = 9080, BoundFinish = 9081, ClearBinding = 9082;
inline constexpr int GoalSection = 9084, StageSection = 9085, HistorySection = 9086;
inline constexpr int AnswerSection = 9087, DetailSection = 9088;
inline constexpr int AbilityView = 9400, AbilitySummary = 9401, AbilityFilter = 9402;
inline constexpr int AbilityRecords = 9403, AbilityDetails = 9404, OpenAbilityItem = 9405;
inline constexpr int AbilityDimension = 9406, AbilityLabel = 9407;
inline constexpr UINT_PTR RefreshTimer = 9090;
}

class PracticeReviewWindow final
{
public:
    explicit PracticeReviewWindow(PracticeReviewStore& store) noexcept;
    ~PracticeReviewWindow();
    PracticeReviewWindow(const PracticeReviewWindow&) = delete;
    PracticeReviewWindow& operator=(const PracticeReviewWindow&) = delete;
    bool Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost, PracticeLanguage language);
    bool ShowAbilityReference(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    bool ShowCapture(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost,
        const std::vector<PracticeReviewSource>& sources);
    void Hide() noexcept;
    void Destroy() noexcept;
    void DiscardForReset() noexcept;
    void Refresh() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool ConfirmExit() noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool IsBusy() const noexcept { return prompting_ || saving_; }
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    [[nodiscard]] PracticeLanguage Language() const noexcept { return language_; }
    std::function<void()> onReturnPractice;
    // Defaults use the user's local calendar and UTC timestamp. Tests may supply
    // deterministic clocks without changing the OS clock or creating a session.
    std::function<std::string()> onLocalDate;
    std::function<std::string()> onUtcNow;

private:
    struct ProgressReceiptTime
    {
        std::string localDate, atUtc;
        bool operator==(const ProgressReceiptTime&) const = default;
    };
    struct ProgressRecordReference
    {
        PracticeLearningItemReference item;
        std::wstring attemptId;
        std::optional<ProgressReceiptTime> receiptTime;
        bool operator==(const ProgressRecordReference&) const = default;
    };
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT, WPARAM, LPARAM);
    void EnsureWindow(HWND owner);
    void CreateControls();
    void Layout() noexcept;
    void Paint(HDC) noexcept;
    void RefreshItems();
    void RefreshCapture();
    void RefreshActions() noexcept;
    void LoadItem(std::wstring_view id);
    void RestoreSelection() noexcept;
    void SelectCapture();
    void ChangeCaptureKind();
    [[nodiscard]] std::optional<PracticeReviewCandidate> CaptureCandidate() const;
    [[nodiscard]] PracticeReviewDraft ReadAnswer() const;
    [[nodiscard]] bool Dirty() const noexcept;
    [[nodiscard]] bool ProtectDraft() noexcept;
    [[nodiscard]] bool SaveDraft() noexcept;
    void SaveSource() noexcept;
    void CheckAnswer() noexcept;
    void Reveal() noexcept;
    void ShowFeedback() noexcept;
    void Finish() noexcept;
    void ChangeStatus(PracticeReviewStatus status) noexcept;
    void Delete() noexcept;
    void Reload() noexcept;
    void CancelDraft() noexcept;
    void SwitchLanguage(PracticeLanguage language) noexcept;
    void SetStatus(std::wstring_view text, bool error = false) noexcept;
    [[nodiscard]] std::string Today() const;
    [[nodiscard]] std::string NowUtc() const;
    [[nodiscard]] bool ItemMatches() const noexcept;
    void SwitchView(bool learning);
    void SwitchAbilityView();
    void RefreshAbilityReference();
    void ShowAbilityEvidence();
    void OpenAbilityItem() noexcept;
    void RefreshPaths();
    void RefreshStages();
    void LoadPath(std::wstring_view id, std::wstring_view stageId = {});
    void LoadStage(std::wstring_view id);
    void RefreshStageChoices();
    [[nodiscard]] std::vector<PracticeLearningItemReference> SelectedStageItems() const;
    [[nodiscard]] bool StageDirty() const noexcept;
    [[nodiscard]] bool PathDirty() const noexcept;
    [[nodiscard]] bool ProtectPathDraft() noexcept;
    [[nodiscard]] bool SavePath(bool requireStage = false) noexcept;
    void DiscardPath() noexcept;
    void NewPath();
    void NewStage();
    void RemoveStage() noexcept;
    void ToggleStageSkip() noexcept;
    void ChangePathStatus(PracticeLearningPathStatus status) noexcept;
    void StartStage() noexcept;
    void FinishBound() noexcept;
    void ClearBinding() noexcept;
    void RefreshStatistics() noexcept;
    void RefreshBinding() noexcept;
    void RefreshPathActions() noexcept;
    void ShowProgressRecord();
    void OpenProgressItem() noexcept;
    [[nodiscard]] const PracticeReviewAttempt* ResolveProgressRecord(const ProgressRecordReference& record) const noexcept;

    PracticeReviewStore& store_;
    HWND window_ = nullptr;
    HFONT font_ = nullptr, smallFont_ = nullptr, headingFont_ = nullptr;
    HBRUSH paperBrush_ = nullptr, inputBrush_ = nullptr;
    FloatingToolVisuals::Shadow shadow_;
    PracticeLanguage language_ = PracticeLanguage::English;
    std::vector<std::wstring> itemIds_;
    std::vector<PracticeReviewSource> captures_;
    std::vector<std::size_t> captureIndices_;
    std::vector<PracticeReviewSelection> captureKinds_;
    std::optional<std::size_t> selectedCapture_;
    std::optional<PracticeReviewItem> original_;
    PracticeReviewDraft baselineAnswer_;
    std::optional<PracticeReviewCheck> check_;
    std::optional<PracticeReviewDraft> checkedAnswer_;
    bool hintShown_ = false, revealed_ = false;
    bool completed_ = false;
    bool captureMode_ = false, prompting_ = false, saving_ = false, updating_ = false;
    bool conflict_ = false, statusError_ = false, layingOut_ = false;
    bool learningView_ = false, creatingPath_ = false, creatingStage_ = false, pathConflict_ = false;
    int learningSection_ = 0;
    bool reviewDetails_ = false, abilityView_ = false;
    std::vector<PracticeAbilityEvidence> abilityRecords_;
    std::vector<int> bodyControlIds_;
    std::vector<std::wstring> pathIds_, stageIds_;
    std::vector<PracticeLearningItemReference> stageChoices_;
    std::optional<PracticeLearningPath> originalPath_;
    std::optional<PracticeLearningStage> originalStage_;
    std::wstring newStageId_;
    std::optional<PracticeLearningBoundReviewRequest> binding_;
    std::optional<PracticeReviewDraft> boundAnswer_;
    std::optional<PracticeReviewRating> boundRating_;
    std::string boundLocalDate_, boundUtc_;
    std::vector<ProgressRecordReference> progressRecords_;
    std::vector<std::wstring> progressRecordText_;
    UINT dpi_ = 96;
    int scrollOffset_ = 0, scrollMaximum_ = 0;
    int frameHeader_ = 120, frameFooter_ = 104;
};
