#pragma once

#include "character/CharacterExpression.h"
#include "tts/TtsCoordinator.h"
#include "tts/TtsModelRegistry.h"
#include "tuning/RuntimeTuningConfig.h"

#include <Windows.h>

#include <array>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

class CharacterTuningWindow final
{
public:
    using PlacementChangedCallback = std::function<void(const CharacterPlacementTuning&)>;
    using DesktopChangedCallback = std::function<void(const DesktopRuntimeConfig&)>;
    using MotionChangedCallback = std::function<void(const MotionRuntimeConfig&)>;
    using PreviewCallback = std::function<void(CharacterExpression)>;
    using DialogueChangedCallback = std::function<void(const DialogueRuntimeConfig&)>;
    using ProactiveChangedCallback = std::function<void(const ProactiveRuntimeConfig&)>;
    using ReminderChangedCallback = std::function<void(const ReminderRuntimeConfig&)>;
    using VoiceChangedCallback = std::function<void(const VoiceRuntimeConfig&)>;
    using ActionCallback = std::function<void()>;

    CharacterTuningWindow() = default;
    ~CharacterTuningWindow();
    CharacterTuningWindow(const CharacterTuningWindow&) = delete;
    CharacterTuningWindow& operator=(const CharacterTuningWindow&) = delete;

    void Create(HINSTANCE instance, const AIFriendsRuntimeConfig& config);
    void Destroy() noexcept;
    void Toggle() noexcept;
    void Show() noexcept;
    void Hide() noexcept;
    void SetConfig(const AIFriendsRuntimeConfig& config) noexcept;
    void SetOllamaModels(
        const std::vector<std::wstring>& models,
        std::wstring_view error) noexcept;
    void SetTtsModels(
        const std::vector<SupportedTtsModel>& models,
        std::wstring_view error) noexcept;
    void SetTtsRuntimeStatus(
        TtsRuntimeStatus status,
        const std::filesystem::path& effectiveModel,
        std::wstring_view diagnostic) noexcept;
    void SetTtsValidationError(std::wstring_view diagnostic) noexcept;
    void SetPlaybackCapabilities(PcmPlayer::Capabilities capabilities) noexcept;

    void SetPlacementChangedCallback(PlacementChangedCallback callback) noexcept;
    void SetDesktopChangedCallback(DesktopChangedCallback callback) noexcept;
    void SetMotionChangedCallback(MotionChangedCallback callback) noexcept;
    void SetPreviewCallback(PreviewCallback callback) noexcept;
    void SetDialogueChangedCallback(DialogueChangedCallback callback) noexcept;
    void SetProactiveChangedCallback(ProactiveChangedCallback callback) noexcept;
    void SetReminderChangedCallback(ReminderChangedCallback callback) noexcept;
    void SetVoiceChangedCallback(VoiceChangedCallback callback) noexcept;
    void SetRefreshOllamaCallback(ActionCallback callback) noexcept;
    void SetRefreshTtsCallback(ActionCallback callback) noexcept;
    void SetApplyVoiceModelCallback(ActionCallback callback) noexcept;
    void SetPreviewVoiceCallback(ActionCallback callback) noexcept;
    void SetResumeRuntimeCallback(ActionCallback callback) noexcept;
    void SetSaveCallback(ActionCallback callback) noexcept;
    void SetReloadCallback(ActionCallback callback) noexcept;
    void SetResetCallback(ActionCallback callback) noexcept;

    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void LayoutControls(int widthPx, int heightPx) noexcept;
    void PositionInitialWindow();
    void UpdateControlsFromConfig() noexcept;
    void UpdatePageVisibility() noexcept;
    void UpdateDialogueControls() noexcept;
    void UpdateDeepSeekCredentialStatus() noexcept;
    [[nodiscard]] bool SavePendingDeepSeekCredential() noexcept;
    void PopulateDesktopMonitors() noexcept;
    void PopulateDialogueModels(const std::vector<std::wstring>& models) noexcept;
    void PopulateTtsModels(const std::vector<SupportedTtsModel>& models) noexcept;
    void PopulateCustomVoiceSpeakers() noexcept;
    void UpdateVoiceSelectionText() noexcept;
    void UpdateMotionTuningControls() noexcept;
    void UpdateProactiveControls() noexcept;
    void UpdateProactiveAvailability() noexcept;
    void UpdateVoiceTuningControls() noexcept;
    void UpdateVoiceAvailability() noexcept;
    void HandleSliderChanged(HWND slider) noexcept;
    void HandleEditChanged(int controlId) noexcept;
    void HandleProactiveEditChanged(int controlId) noexcept;
    void HandleMotionEditChanged(int controlId) noexcept;
    void RestoreEditValue(int controlId) noexcept;
    void NotifyPlacementChanged() noexcept;
    void NotifyProactiveChanged() noexcept;
    void NotifyReminderChanged() noexcept;
    void NotifyVoiceChanged() noexcept;
    void RestoreVerifiedVoiceBaseline() noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND tabControl_ = nullptr;
    HWND placementGroup_ = nullptr;
    HWND positionXLabel_ = nullptr;
    HWND positionXSlider_ = nullptr;
    HWND positionXEdit_ = nullptr;
    HWND positionYLabel_ = nullptr;
    HWND positionYSlider_ = nullptr;
    HWND positionYEdit_ = nullptr;
    HWND scaleLabel_ = nullptr;
    HWND scaleSlider_ = nullptr;
    HWND scaleEdit_ = nullptr;
    HWND previewGroup_ = nullptr;
    HWND idleButton_ = nullptr;
    HWND thinkingButton_ = nullptr;
    HWND smileButton_ = nullptr;
    HWND happyButton_ = nullptr;
    HWND shyButton_ = nullptr;
    HWND surprisedButton_ = nullptr;
    HWND resumeRuntimeButton_ = nullptr;
    HWND desktopGroup_ = nullptr;
    HWND targetMonitorLabel_ = nullptr;
    HWND targetMonitorCombo_ = nullptr;
    HWND motionGroup_ = nullptr;
    std::array<HWND, 3> motionActivityGroups_{};
    std::array<HWND, 11> motionLabels_{};
    std::array<HWND, 11> motionEdits_{};
    HWND dialogueProviderLabel_ = nullptr;
    HWND dialogueProviderValue_ = nullptr;
    HWND dialogueEndpointLabel_ = nullptr;
    HWND dialogueEndpointValue_ = nullptr;
    HWND deepSeekApiKeyLabel_ = nullptr;
    HWND deepSeekApiKeyEdit_ = nullptr;
    HWND clearDeepSeekApiKeyButton_ = nullptr;
    HWND dialogueModelLabel_ = nullptr;
    HWND dialogueModelCombo_ = nullptr;
    HWND refreshOllamaButton_ = nullptr;
    HWND dialogueStatusLabel_ = nullptr;
    HWND dialogueStatusValue_ = nullptr;
    HWND dialogueEffectiveLabel_ = nullptr;
    HWND dialogueEffectiveValue_ = nullptr;
    HWND proactiveGroup_ = nullptr;
    HWND proactiveEnabledCheck_ = nullptr;
    HWND proactiveReturnGreetingEnabledCheck_ = nullptr;
    HWND proactiveVoiceEnabledCheck_ = nullptr;
    HWND proactiveIdleLabel_ = nullptr;
    HWND proactiveIdleEdit_ = nullptr;
    HWND proactiveIdleUnit_ = nullptr;
    HWND proactiveCooldownLabel_ = nullptr;
    HWND proactiveCooldownEdit_ = nullptr;
    HWND proactiveCooldownUnit_ = nullptr;
    HWND proactiveMaxPerDayLabel_ = nullptr;
    HWND proactiveMaxPerDayEdit_ = nullptr;
    HWND proactiveMaxPerDayUnit_ = nullptr;
    HWND proactiveQuietHoursCheck_ = nullptr;
    HWND proactiveQuietStartLabel_ = nullptr;
    HWND proactiveQuietStartEdit_ = nullptr;
    HWND proactiveQuietEndLabel_ = nullptr;
    HWND proactiveQuietEndEdit_ = nullptr;
    HWND reminderGroup_ = nullptr;
    HWND reminderVoiceEnabledCheck_ = nullptr;
    HWND ttsEnabledCheck_ = nullptr;
    HWND voiceSetupGroup_ = nullptr;
    HWND ttsEngineLabel_ = nullptr;
    HWND ttsEngineValue_ = nullptr;
    HWND ttsModelLabel_ = nullptr;
    HWND ttsModelCombo_ = nullptr;
    HWND ttsSelectedLabel_ = nullptr;
    HWND ttsSelectedValue_ = nullptr;
    HWND voiceProfileLabel_ = nullptr;
    HWND voiceProfileCombo_ = nullptr;
    HWND customVoiceSpeakerLabel_ = nullptr;
    HWND customVoiceSpeakerCombo_ = nullptr;
    HWND customVoiceInstructLabel_ = nullptr;
    HWND customVoiceInstructEdit_ = nullptr;
    HWND refreshTtsButton_ = nullptr;
    HWND applyVoiceButton_ = nullptr;
    HWND ttsStatusLabel_ = nullptr;
    HWND ttsStatusValue_ = nullptr;
    HWND ttsEffectiveLabel_ = nullptr;
    HWND ttsEffectiveValue_ = nullptr;
    HWND voiceEffectsGroup_ = nullptr;
    HWND volumeLabel_ = nullptr;
    HWND volumeSlider_ = nullptr;
    HWND volumeEdit_ = nullptr;
    HWND playbackRateLabel_ = nullptr;
    HWND playbackRateSlider_ = nullptr;
    HWND playbackRateEdit_ = nullptr;
    HWND playbackRateSupport_ = nullptr;
    HWND pitchLabel_ = nullptr;
    HWND pitchSlider_ = nullptr;
    HWND pitchEdit_ = nullptr;
    HWND pitchSupport_ = nullptr;
    HWND expressivenessLabel_ = nullptr;
    HWND expressivenessSlider_ = nullptr;
    HWND expressivenessEdit_ = nullptr;
    HWND expressivenessHelp_ = nullptr;
    HWND previewVoiceButton_ = nullptr;
    HWND restoreVoiceBaselineButton_ = nullptr;
    HWND streamingOutputGroup_ = nullptr;
    HWND codecChunkFramesLabel_ = nullptr;
    HWND codecChunkFramesEdit_ = nullptr;
    HWND codecChunkFramesHelp_ = nullptr;
    HWND playbackPrebufferLabel_ = nullptr;
    HWND playbackPrebufferEdit_ = nullptr;
    HWND playbackPrebufferHelp_ = nullptr;
    HWND longTextSegmentationGroup_ = nullptr;
    HWND segmentationMinCharsLabel_ = nullptr;
    HWND segmentationMinCharsEdit_ = nullptr;
    HWND segmentationMinCharsHelp_ = nullptr;
    HWND segmentationTargetCharsLabel_ = nullptr;
    HWND segmentationTargetCharsEdit_ = nullptr;
    HWND segmentationTargetCharsHelp_ = nullptr;
    HWND segmentationSoftMaxCharsLabel_ = nullptr;
    HWND segmentationSoftMaxCharsEdit_ = nullptr;
    HWND segmentationSoftMaxCharsHelp_ = nullptr;
    HWND segmentationTailMergeMaxCharsLabel_ = nullptr;
    HWND segmentationTailMergeMaxCharsEdit_ = nullptr;
    HWND segmentationTailMergeMaxCharsHelp_ = nullptr;
    HWND advancedGenerationGroup_ = nullptr;
    HWND temperatureLabel_ = nullptr;
    HWND temperatureEdit_ = nullptr;
    HWND temperatureHelp_ = nullptr;
    HWND topKLabel_ = nullptr;
    HWND topKEdit_ = nullptr;
    HWND topKHelp_ = nullptr;
    HWND topPLabel_ = nullptr;
    HWND topPEdit_ = nullptr;
    HWND topPHelp_ = nullptr;
    HWND repetitionPenaltyLabel_ = nullptr;
    HWND repetitionPenaltyEdit_ = nullptr;
    HWND repetitionPenaltyHelp_ = nullptr;
    HWND seedModeLabel_ = nullptr;
    HWND seedModeCombo_ = nullptr;
    HWND seedLabel_ = nullptr;
    HWND seedEdit_ = nullptr;
    HWND seedHelp_ = nullptr;
    HWND subtalkerTemperatureLabel_ = nullptr;
    HWND subtalkerTemperatureEdit_ = nullptr;
    HWND subtalkerTemperatureHelp_ = nullptr;
    HWND subtalkerTopKLabel_ = nullptr;
    HWND subtalkerTopKEdit_ = nullptr;
    HWND subtalkerTopKHelp_ = nullptr;
    HWND subtalkerTopPLabel_ = nullptr;
    HWND subtalkerTopPEdit_ = nullptr;
    HWND subtalkerTopPHelp_ = nullptr;
    HWND saveButton_ = nullptr;
    HWND reloadButton_ = nullptr;
    HWND resetButton_ = nullptr;
    HFONT controlFont_ = nullptr;
    AIFriendsRuntimeConfig config_;
    std::vector<std::wstring> dialogueModels_;
    std::vector<std::wstring> desktopMonitorDevices_;
    std::vector<SupportedTtsModel> ttsModels_;
    PlacementChangedCallback placementChangedCallback_;
    DesktopChangedCallback desktopChangedCallback_;
    MotionChangedCallback motionChangedCallback_;
    PreviewCallback previewCallback_;
    DialogueChangedCallback dialogueChangedCallback_;
    ProactiveChangedCallback proactiveChangedCallback_;
    ReminderChangedCallback reminderChangedCallback_;
    VoiceChangedCallback voiceChangedCallback_;
    ActionCallback refreshOllamaCallback_;
    ActionCallback refreshTtsCallback_;
    ActionCallback applyVoiceModelCallback_;
    ActionCallback previewVoiceCallback_;
    ActionCallback resumeRuntimeCallback_;
    ActionCallback saveCallback_;
    ActionCallback reloadCallback_;
    ActionCallback resetCallback_;
    bool windowClassRegistered_ = false;
    bool updatingControls_ = false;
    PcmPlayer::Capabilities playbackCapabilities_;
    TtsRuntimeStatus ttsRuntimeStatus_ = TtsRuntimeStatus::NotStarted;
};
