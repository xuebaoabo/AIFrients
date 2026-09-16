#pragma once

#include "chat/ChatClient.h"
#include "tts/TtsCoordinator.h"
#include "practice/PracticeSpeechInput.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

enum class PracticeLanguage { English, Russian };
enum class PracticePhase { Ready, Thinking, PreparingSpeech, Speaking, Paused, Error, Ended };
struct PracticeSettings final
{
    PracticeLanguage language = PracticeLanguage::English;
    int level = 0;
    int topic = 0;
    bool chineseHelp = true;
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
    void Resume();
    void End();
    void Shutdown() noexcept;
    void Tick();
    void OnSpeechEvent(const TtsSpeechEvent& event);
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
    [[nodiscard]] PracticeInputPhase InputPhase() const noexcept { return speechInput_.Phase(); }
    [[nodiscard]] bool MicrophoneBlocked() const noexcept { return microphoneBlocked_ || speechInput_.CaptureCloseFailed(); }
    [[nodiscard]] PracticeSpeechDiagnostics GetSpeechDiagnostics() const noexcept { return speechInput_.GetDiagnostics(); }

private:
    struct Completion
    {
        std::uint64_t epoch = 0;
        std::wstring reply, error;
    };
    bool Request(std::wstring text, bool opening);
    void SpeakReply(std::wstring_view text);
    void StopOwnSpeech();
    void StopListening() noexcept;
    void ReconcileListening();
    [[nodiscard]] bool MayListen() const noexcept;
    void Touch() noexcept { ++revision_; }
    TtsCoordinator& tts_;
    PracticeSpeechInput speechInput_;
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
    PracticePhase phase_ = PracticePhase::Ended;
    bool active_ = false, paused_ = false, keyboard_ = false;
    bool microphone_ = true, readAloud_ = true, opening_ = false, pending_ = false;
    bool failed_ = false;
    bool microphoneBlocked_ = false, speechStarted_ = false;
    bool awaitingSpeechRecovery_ = false;
    float rateScale_ = 1.0f;
};
