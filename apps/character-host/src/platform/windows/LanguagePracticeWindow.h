#pragma once

#include "platform/windows/FloatingToolVisuals.h"
#include "practice/LanguagePracticeSession.h"
#include "platform/windows/PracticeVoiceWindow.h"
#include "platform/windows/PracticeReviewWindow.h"

#include <array>
#include <memory>

class LanguagePracticeWindow final
{
public:
    explicit LanguagePracticeWindow(LanguagePracticeSession& session) : session_(session) { draftSettings_.readingQuestionLimit = 1; }
    ~LanguagePracticeWindow();
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost,
        ChatRequestOptions options);
    bool ShowAbilityReference(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost) noexcept;
    bool ShowLocalReview(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost) noexcept;
    void Hide() noexcept;
    void Destroy() noexcept;
    void Refresh();
    void ConfigureReviewStore(PracticeReviewStore& store);
    void DiscardForReset() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool IsBusy() const noexcept { return reviewWindow_ && reviewWindow_->IsBusy(); }
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    [[nodiscard]] bool ConfirmExit();
    std::function<bool()> onStartVoice;
    std::function<void()> onOpenVoiceSettings;
    std::function<PracticeVoiceSelectionState()> onGetVoiceSelectionState;

private:
    enum Control { Close, Pause, End, Expand, Settings, English, Russian, Level, Topic,
        Chinese, ReadAloud, Start, Transcript, Input, Send, Microphone, Keyboard,
        Captions, Slow, Repeat, Meaning, Retry, VoiceMode, Notice,
        ConversationMode, TranslationMode, Source, Question, Blank1, Blank2, Blank3,
        CheckAnswer, Hint, Reveal, NextQuestion, Feedback, Record, More, StartVoice, VoiceSettings, ReadingMode,
        ReviewMistakes, NextMistake, ReturnCurrent, VoiceDetails, SaveReview, OpenReview, ReadingQuestions, FeedbackVoice, Count };
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK InputProcedure(HWND window, UINT message, WPARAM wParam,
        LPARAM lParam, UINT_PTR subclassId, DWORD_PTR data);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Layout();
    void UpdateTranslationScrollbars();
    void SetView(FloatingToolVisuals::PracticeView view);
    void Action(Control control);
    void SendDraft();
    [[nodiscard]] bool ConfirmReadingNavigation(const wchar_t* prompt, bool resumeOnConfirm = true);
    [[nodiscard]] bool TranslationImeActive() const noexcept;
    [[nodiscard]] bool ConfirmTranslationNavigation(const wchar_t* prompt,
        bool includeOriginalDraft = false, bool resumeOnConfirm = true);
    void ShowVoice();
    void ShowDetails(bool keyboard);
    void VoiceAction(PracticeVoiceAction action);
    void Paint(HDC dc, const RECT& bounds);
    [[nodiscard]] bool IsEdit(Control control) const noexcept;
    [[nodiscard]] bool Lesson() const noexcept;
    [[nodiscard]] bool Reading() const noexcept;
    [[nodiscard]] bool VoiceRecoveryNeeded() const noexcept;
    [[nodiscard]] bool VoiceRecoveryVisible() const noexcept;
    std::wstring ReadInput() const;
    LanguagePracticeSession& session_;
    PracticeVoiceWindow voiceWindow_{session_};
    std::unique_ptr<PracticeReviewWindow> reviewWindow_;
    bool reviewOpened_ = false;
    bool localReviewOnly_ = false;
    ChatRequestOptions options_;
    PracticeSettings draftSettings_;
    HWND window_ = nullptr;
    HWND owner_ = nullptr;
    RECT anchor_{}, work_{};
    bool topmost_ = false, advanced_ = false;
    bool voiceReady_ = false, retryVisible_ = false, readingManual_ = false;
    bool voiceRecovery_ = false, voiceDetails_ = false;
    std::array<HWND, Count> controls_{};
    HFONT font_ = nullptr, smallFont_ = nullptr, lessonFont_ = nullptr;
    UINT dpi_ = 96;
    FloatingToolVisuals::PracticeView view_ = FloatingToolVisuals::PracticeView::Setup;
    FloatingToolVisuals::Shadow shadow_;
    std::uint64_t revision_ = 0;
    std::wstring transcriptCache_;
    std::size_t questionNumber_ = 0;
    bool history_ = false;
    bool layingOut_ = false, captions_ = true, updatingInput_ = false;
    int scrollOffset_ = 0, scrollMaximum_ = 0;
    std::array<bool, Count> bodyControls_{};
    D2D1_RECT_F sentenceArea_{};
};
