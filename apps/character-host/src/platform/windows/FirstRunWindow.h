#pragma once

#include "settings/FirstRunFlow.h"

#include <Windows.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

enum class FirstRunCompletionResult
{
    Success,
    ConfigSaveFailed,
    CredentialSaveFailed,
    StartupUpdateFailed,
    DisplayUpdateFailed,
    VoiceNotConfirmed,
    VoiceUnavailable,
};

enum class FirstRunVoicePreparationState
{
    NotStarted,
    Loading,
    Ready,
    Error,
};

enum class FirstRunVoicePreviewEvent
{
    PlaybackStarted,
    PlaybackCompleted,
    Failed,
    Cancelled,
};

class FirstRunWindow final
{
public:
    using AiValidationCallback = std::function<std::optional<std::wstring>(
        ConsumerAiMode,
        std::wstring_view)>;
    using CompleteCallback = std::function<FirstRunCompletionResult(
        const FirstRunDraft&,
        std::wstring_view)>;
    using CancelCallback = std::function<void()>;
    using TextOnlyCallback = std::function<bool(const FirstRunDraft&)>;
    using VoicePreviewCallback = std::function<std::uint64_t()>;
    using VoiceRetryCallback = std::function<bool()>;
    using VoiceCancelCallback = std::function<void()>;
    using ModelSelectedCallback = std::function<void(const std::filesystem::path&)>;

    FirstRunWindow() = default;
    ~FirstRunWindow();

    FirstRunWindow(const FirstRunWindow&) = delete;
    FirstRunWindow& operator=(const FirstRunWindow&) = delete;

    void Create(HINSTANCE instance);
    void Destroy() noexcept;
    void Show() noexcept;
    void Hide() noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;

    void SetAiValidationCallback(AiValidationCallback callback) noexcept;
    void SetCompleteCallback(CompleteCallback callback) noexcept;
    void SetCancelCallback(CancelCallback callback) noexcept;
    void SetTextOnlyCallback(TextOnlyCallback callback) noexcept;
    void SetVoicePreviewCallback(VoicePreviewCallback callback) noexcept;
    void SetVoiceRetryCallback(VoiceRetryCallback callback) noexcept;
    void SetVoiceCancelCallback(VoiceCancelCallback callback) noexcept;
    void SetModelSelectedCallback(ModelSelectedCallback callback) noexcept;
    void SetModelDirectory(const std::filesystem::path& modelDir);
    void SetIllustrationAssetsDirectory(std::filesystem::path assetsDirectory);
    void UpdateVoicePreparationState(
        FirstRunVoicePreparationState state,
        std::wstring_view diagnostic);
    void UpdateVoicePreviewEvent(
        std::uint64_t requestId,
        FirstRunVoicePreviewEvent event,
        std::wstring_view diagnostic);

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void LayoutControls(int width, int height) noexcept;
    void Paint(HDC deviceContext) noexcept;
    void StartIllustrationLoading() noexcept;
    void PaintIllustration(HDC deviceContext) noexcept;
    void RecreateFonts(unsigned int dpi) noexcept;
    void PositionInitialWindow();
    void UpdatePage();
    void UpdateDraftFromControls();
    void UpdateControlsFromDraft() noexcept;
    void HandleNext();
    void HandleBack();
    void HandleVoicePreview();
    void HandleModelFolder();
    void HandleModelLoad();
    void ShowModelDownloadInstructions();
    void HandleVoiceHeard();
    void HandleVoiceNotHeard();
    void CancelVoicePreview() noexcept;
    void UpdateVoiceControls();
    void Cancel() noexcept;
    void HandleTextOnly() noexcept;
    void ClearApiKey() noexcept;
    [[nodiscard]] std::wstring BuildSummary() const;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND title_ = nullptr;
    HWND body_ = nullptr;
    std::array<HWND, 2> aiRadioButtons_{};
    HWND apiKeyLabel_ = nullptr;
    HWND apiKeyEdit_ = nullptr;
    std::array<HWND, 2> voiceRadioButtons_{};
    HWND voiceStatus_ = nullptr;
    HWND modelPath_ = nullptr;
    HWND modelDownloadButton_ = nullptr;
    HWND modelFolderButton_ = nullptr;
    HWND modelLoadButton_ = nullptr;
    HWND voicePreviewButton_ = nullptr;
    HWND voiceStopButton_ = nullptr;
    HWND voiceHeardButton_ = nullptr;
    HWND voiceNotHeardButton_ = nullptr;
    std::array<HWND, 2> displayRadioButtons_{};
    std::array<HWND, 3> proactiveRadioButtons_{};
    HWND startupCheckBox_ = nullptr;
    HWND summary_ = nullptr;
    HWND backButton_ = nullptr;
    HWND nextButton_ = nullptr;
    HWND cancelButton_ = nullptr;
    HBRUSH backgroundBrush_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr;
    HFONT controlFont_ = nullptr;
    HFONT titleFont_ = nullptr;
    HFONT bodyFont_ = nullptr;
    RECT cardRectangle_{};
    struct IllustrationState;
    std::filesystem::path illustrationAssetsDirectory_;
    std::shared_ptr<IllustrationState> illustrationState_;
    std::jthread illustrationLoader_;
    FirstRunFlow flow_;
    std::wstring stagedApiKey_;
    AiValidationCallback aiValidationCallback_;
    CompleteCallback completeCallback_;
    CancelCallback cancelCallback_;
    TextOnlyCallback textOnlyCallback_;
    VoicePreviewCallback voicePreviewCallback_;
    VoiceRetryCallback voiceRetryCallback_;
    VoiceCancelCallback voiceCancelCallback_;
    ModelSelectedCallback modelSelectedCallback_;
    FirstRunVoicePreparationState voicePreparationState_ =
        FirstRunVoicePreparationState::NotStarted;
    std::uint64_t voicePreparationRevision_ = 0;
    FirstRunVoicePreviewEvent lastVoicePreviewEvent_ =
        FirstRunVoicePreviewEvent::Cancelled;
    std::wstring voiceDiagnostic_;
    std::uint64_t activeVoicePreviewRequestId_ = 0;
    bool voicePlaybackStarted_ = false;
    unsigned int layoutDpi_ = USER_DEFAULT_SCREEN_DPI;
    bool windowClassRegistered_ = false;
};
