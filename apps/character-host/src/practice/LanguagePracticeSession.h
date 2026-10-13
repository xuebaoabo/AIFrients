#pragma once

#include "chat/ChatClient.h"
#include "tts/TtsCoordinator.h"
#include "practice/PracticeSpeechInput.h"
#include "practice/PracticePlayback.h"
#include "practice/TranslationExercise.h"
#include "practice/ReadingExercise.h"
#include "practice/PracticeReviewItem.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

enum class PracticeMode { Conversation, Translation, Reading };
enum class PracticePhase { Ready, Thinking, PreparingSpeech, Speaking, Paused, Error, Ended };
struct PracticeSettings final
{
    PracticeLanguage language = PracticeLanguage::English;
    PracticeMode mode = PracticeMode::Conversation;
    int level = 0;
    int topic = 0;
    bool chineseHelp = true;
    int readingQuestionLimit = 0; // Zero keeps explicit next-question practice open-ended.
};

struct PracticeVoiceSelectionState
{
    bool checking = false;
    bool failed = false;
    std::wstring diagnostic;
};

// UI-thread-owned, ephemeral practice context. Deliberately does not reference
// ConversationCoordinator, memory stores, reminder parsers or product events.
class LanguagePracticeSession final
{
public:
    explicit LanguagePracticeSession(TtsCoordinator& tts) : tts_(tts) {}
    ~LanguagePracticeSession();
    LanguagePracticeSession(const LanguagePracticeSession&) = delete;
    LanguagePracticeSession& operator=(const LanguagePracticeSession&) = delete;
    bool Start(PracticeSettings settings, ChatRequestOptions options);
    bool Submit(std::wstring text);
    void Retry();
    void Pause();
    void Resume(bool preserveInputState = false);
    void End();
    void Shutdown() noexcept;
    void Tick();
    void OnSpeechEvent(const TtsSpeechEvent& event);
    void OnSpeechText(std::uint64_t requestId, std::wstring_view text);
    void SetTranslationDraft(std::size_t blank, std::wstring text);
    bool CheckTranslation();
    void ShowTranslationHint();
    void RevealTranslation();
    bool NextTranslation();
    [[nodiscard]] std::size_t TranslationMistakeCount() const noexcept { return translationMistakes_.size(); }
    [[nodiscard]] bool TranslationReviewing() const noexcept { return translationBeforeReview_.has_value(); }
    [[nodiscard]] std::size_t TranslationReviewPosition() const noexcept { return TranslationReviewing() ? translationReviewIndex_ + 1 : 0; }
    [[nodiscard]] bool CanBeginTranslationReview() const noexcept;
    [[nodiscard]] bool CanNextTranslationMistake() const noexcept;
    [[nodiscard]] bool CanReturnFromTranslationReview() const noexcept;
    [[nodiscard]] bool HasUnfinishedCurrentTranslationDraft() const noexcept;
    [[nodiscard]] bool HasUnfinishedTranslationDraft() const noexcept;
    bool BeginTranslationReview();
    bool NextTranslationMistake();
    bool ReturnFromTranslationReview();
    void ReplayReply(bool slow = false);
    [[nodiscard]] bool CanReplayReply() const noexcept;
    [[nodiscard]] bool CanCheckTranslation() const noexcept;
    [[nodiscard]] bool CanNextTranslation() const noexcept;
    [[nodiscard]] const std::optional<TranslationExercise>& Exercise() const noexcept { return exercise_; }
    [[nodiscard]] const std::vector<std::wstring>& TranslationDrafts() const noexcept { return translationDrafts_; }
    [[nodiscard]] const std::vector<bool>& TranslationResults() const noexcept { return translationResults_; }
    [[nodiscard]] bool TranslationHintShown() const noexcept { return translationHintShown_; }
    [[nodiscard]] bool TranslationRevealed() const noexcept { return translationRevealed_; }
    [[nodiscard]] std::wstring TranslationFeedback() const;
    [[nodiscard]] std::size_t QuestionNumber() const noexcept { return questionNumber_; }
    [[nodiscard]] const PracticePlayback& Playback() const noexcept { return playback_; }
    [[nodiscard]] const std::optional<ReadingExercise>& Reading() const noexcept { return readingExercise_; }
    [[nodiscard]] const std::optional<ReadingCheck>& ReadingResult() const noexcept { return readingResult_; }
    [[nodiscard]] std::wstring ReadingFeedback() const;
    [[nodiscard]] bool CanBeginReading() const noexcept;
    [[nodiscard]] bool CanCheckReading() const noexcept;
    [[nodiscard]] const std::wstring& ReadingDraft() const noexcept { return readingDraft_; }
    void SetReadingDraft(std::wstring text);
    [[nodiscard]] bool HasUnfinishedReadingDraft() const;
    [[nodiscard]] bool ReadingListening() const noexcept { return readingListening_; }
    bool BeginReading();
    bool NextReading();
    [[nodiscard]] bool CanNextReading() const noexcept;
    [[nodiscard]] bool ReadingRoundComplete() const noexcept;
    [[nodiscard]] std::wstring ReadingProgress() const;
    bool RestartReadingRound();
    [[nodiscard]] bool CanReplayReadingFeedback() const noexcept;
    bool ReplayReadingFeedback();
    void SetKeyboard(bool enabled);
    void SetMicrophone(bool enabled);
    void SetReadAloud(bool enabled);
    void BeforeOtherSpeech();
    [[nodiscard]] bool Active() const noexcept { return active_; }
    [[nodiscard]] bool Paused() const noexcept { return paused_; }
    [[nodiscard]] bool Keyboard() const noexcept { return keyboard_; }
    [[nodiscard]] bool Microphone() const noexcept { return microphone_; }
    [[nodiscard]] bool ReadAloud() const noexcept { return readAloud_; }
    [[nodiscard]] bool CanSubmit() const noexcept;
    [[nodiscard]] bool CanRetry() const noexcept;
    [[nodiscard]] bool HasPendingRequest() const noexcept { return requestThread_.joinable(); }
    [[nodiscard]] PracticePhase Phase() const noexcept { return phase_; }
    [[nodiscard]] const PracticeSettings& Settings() const noexcept { return settings_; }
    [[nodiscard]] const std::wstring& Draft() const noexcept { return draft_; }
    void SetDraft(std::wstring text) { draft_ = std::move(text); }
    [[nodiscard]] std::wstring Title() const;
    [[nodiscard]] std::wstring Status() const;
    [[nodiscard]] std::wstring Transcript() const;
    [[nodiscard]] std::wstring ProviderNotice() const;
    [[nodiscard]] std::uint64_t Revision() const noexcept { return revision_; }
    [[nodiscard]] float SpeechLevel() const noexcept;
    [[nodiscard]] bool VoiceReady() const noexcept { return tts_.IsReady(); }
    [[nodiscard]] TtsRuntimeStatus VoiceRuntimeStatus() const noexcept { return tts_.GetRuntimeStatus(); }
    void SetVoiceSelectionState(PracticeVoiceSelectionState state);
    [[nodiscard]] bool VoiceSelectionChecking() const noexcept { return voiceSelectionState_.checking; }
    [[nodiscard]] bool VoicePreparationBusy() const noexcept
    {
        return voiceSelectionState_.checking || tts_.GetRuntimeStatus() == TtsRuntimeStatus::Loading;
    }
    [[nodiscard]] bool VoicePreparationFailed() const noexcept
    {
        return voiceSelectionState_.failed || tts_.GetRuntimeStatus() == TtsRuntimeStatus::Error;
    }
    [[nodiscard]] std::wstring VoicePreparationStatus() const;
    [[nodiscard]] std::wstring VoicePreparationDetails() const;
    [[nodiscard]] PracticeInputPhase InputPhase() const noexcept { return speechInput_.Phase(); }
    [[nodiscard]] bool MicrophoneBlocked() const noexcept { return microphoneBlocked_ || speechInput_.CaptureCloseFailed(); }
    [[nodiscard]] PracticeSpeechDiagnostics GetSpeechDiagnostics() const noexcept { return speechInput_.GetDiagnostics(); }
    // Completed text/check snapshots only. Opening the review UI copies these;
    // the session never persists them or changes a frozen original answer.
    [[nodiscard]] const std::vector<PracticeReviewSource>& ReviewSources() const noexcept { return reviewSources_; }

private:
    struct TranslationMistake
    {
        TranslationExercise exercise;
        std::size_t questionNumber = 0;
        std::wstring sourceId;
    };
    struct TranslationState
    {
        TranslationExercise exercise;
        std::vector<std::wstring> drafts;
        std::vector<bool> results;
        std::wstring reply;
        std::size_t questionNumber = 0;
        bool hintShown = false, revealed = false;
        std::wstring diagnostic, pendingText;
        bool failed = false, opening = false;
        std::wstring sourceId;
    };
    struct Completion
    {
        std::uint64_t epoch = 0;
        PracticeLanguage language = PracticeLanguage::English;
        std::wstring reply, error;
    };
    bool Request(std::wstring text, bool opening);
    bool SubmitWithReviewInput(std::wstring text, PracticeReviewInputKind inputKind);
    void CaptureTranslationReviewSource() noexcept;
    void CaptureReadingReviewSource(PracticeReviewInputKind inputKind) noexcept;
    void CaptureConversationReviewSource(std::wstring_view reply) noexcept;
    void AppendReviewSource(PracticeReviewSource source);
    void SpeakReply(std::wstring_view text);
    void StopOwnSpeech();
    void StopListening() noexcept;
    void ReconcileListening();
    void RememberTranslationMistake();
    void LoadTranslationMistake(std::size_t index);
    [[nodiscard]] bool MayListen() const noexcept;
    void Touch() noexcept { ++revision_; }
    TtsCoordinator& tts_;
    PracticeSpeechInput speechInput_;
    PracticePlayback playback_;
    std::optional<TranslationExercise> exercise_;
    std::optional<ReadingExercise> readingExercise_;
    std::optional<ReadingCheck> readingResult_;
    std::wstring readingDraft_;
    bool readingListening_ = false;
    bool readingRestartPending_ = false;
    std::vector<std::wstring> translationDrafts_;
    std::vector<bool> translationResults_;
    std::vector<TranslationMistake> translationMistakes_;
    std::optional<TranslationState> translationBeforeReview_;
    std::size_t translationReviewIndex_ = 0;
    std::size_t questionNumber_ = 0;
    std::wstring questionSourceId_;
    std::vector<PracticeReviewSource> reviewSources_;
    PracticeReviewInputKind pendingReviewInput_ = PracticeReviewInputKind::ManualText;
    bool translationHintShown_ = false, translationRevealed_ = false;
    PracticeSettings settings_;
    ChatRequestOptions options_;
    std::vector<ChatMessage> history_;
    std::wstring draft_, pendingText_, lastReply_, diagnostic_;
    std::wstring deferredSpeech_;
    std::wstring unsentVoiceText_;
    std::wstring inputNotice_;
    std::thread requestThread_;
    std::mutex completionMutex_;
    std::optional<Completion> completion_;
    std::atomic_bool workerDone_ = false;
    std::uint64_t epoch_ = 0, revision_ = 1, speechId_ = 0;
    std::uint64_t inputTurn_ = 0, otherSpeechId_ = 0;
    std::chrono::steady_clock::time_point listenNotBefore_{};
    PracticeInputPhase observedInputPhase_ = PracticeInputPhase::Idle;
    TtsRuntimeStatus observedVoiceStatus_ = TtsRuntimeStatus::NotStarted;
    std::wstring observedVoiceDiagnostic_;
    PracticeSpeechDiagnostics observedSpeechDiagnostics_{};
    PracticeVoiceSelectionState voiceSelectionState_;
    PracticePhase phase_ = PracticePhase::Ended;
    bool active_ = false, paused_ = false, keyboard_ = false;
    bool microphone_ = true, readAloud_ = true, opening_ = false, pending_ = false;
    bool failed_ = false;
    bool microphoneBlocked_ = false, speechStarted_ = false;
    bool awaitingSpeechRecovery_ = false;
    float rateScale_ = 1.0f;
};
