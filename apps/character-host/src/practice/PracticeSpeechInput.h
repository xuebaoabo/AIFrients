#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

enum class PracticeInputPhase { Idle, Loading, Opening, Listening, Hearing, Transcribing, Fault };
enum class PracticeInputError
{
    None, RuntimeMissing, ModelMissing, VadMissing, VersionMismatch, ModelMismatch,
    LoadFailed, MicrophoneUnavailable, CaptureStalled, CaptureOverrun, VadFailed,
    RecognitionFailed, TextTooLong, CaptureStopFailed, Unexpected
};
struct PracticeInputResult final
{
    std::uint64_t token = 0;
    PracticeInputError error = PracticeInputError::None;
    std::wstring text;
    bool reachedLimit = false;
};

// Read-only observations, not an inference/recording probe. No audio, text,
// device names or paths can cross this diagnostics snapshot.
struct PracticeSpeechDiagnostics final
{
    PracticeInputPhase phase = PracticeInputPhase::Idle;
    PracticeInputError lastError = PracticeInputError::None;
    bool apiVerified = false;
    bool runtimeLoaded = false;
    bool captureCloseFailed = false;
};

// UI owns turn tokens; one background thread owns the optional DLL/model.
// Cancel closes capture synchronously and invalidates all delayed work. PCM
// exists only in bounded memory, never in a temporary file, logger or pipe.
class PracticeSpeechInput final
{
public:
    PracticeSpeechInput();
    ~PracticeSpeechInput();
    PracticeSpeechInput(const PracticeSpeechInput&) = delete;
    PracticeSpeechInput& operator=(const PracticeSpeechInput&) = delete;
    [[nodiscard]] std::uint64_t BeginTurn();
    void Cancel() noexcept;
    void Shutdown() noexcept;
    [[nodiscard]] std::optional<PracticeInputResult> Poll();
    [[nodiscard]] PracticeInputPhase Phase() const noexcept;
    [[nodiscard]] float Level() const noexcept;
    [[nodiscard]] bool Busy() const noexcept;
    [[nodiscard]] bool CaptureCloseFailed() const noexcept;
    [[nodiscard]] PracticeSpeechDiagnostics GetDiagnostics() const noexcept;
    [[nodiscard]] static std::wstring Describe(PracticeInputError error);
private:
    struct Implementation;
    std::unique_ptr<Implementation> impl_;
};
