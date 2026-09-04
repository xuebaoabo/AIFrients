#pragma once

#include "tts/TtsCoordinator.h"
#include "tts/TtsModelRegistry.h"
#include "tuning/RuntimeTuningConfig.h"

#include <Windows.h>

#include <array>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

class TtsTuningPage final
{
public:
    using VoiceChangedCallback = std::function<void(const VoiceRuntimeConfig&)>;
    using ActionCallback = std::function<void()>;

    TtsTuningPage() = default;
    ~TtsTuningPage();
    TtsTuningPage(const TtsTuningPage&) = delete;
    TtsTuningPage& operator=(const TtsTuningPage&) = delete;

    void Create(
        HINSTANCE instance,
        HWND parent,
        const std::filesystem::path& installRoot,
        AIFriendsRuntimeConfig& config);
    void Destroy() noexcept;
    [[nodiscard]] HWND Hwnd() const noexcept { return windowHandle_; }
    void Show(bool visible) noexcept;
    void Layout(int x, int y, int widthPx, int heightPx) noexcept;
    void RefreshFromConfig() noexcept;
    void SyncToConfig() noexcept;
    void SetFont(HFONT controlFont) noexcept;
    void SetModels(
        const std::vector<SupportedTtsModel>& models,
        std::wstring_view error) noexcept;
    void SetRuntimeStatus(
        TtsRuntimeStatus status,
        const std::filesystem::path& effectiveModel,
        std::wstring_view diagnostic) noexcept;
    void SetValidationError(std::wstring_view diagnostic) noexcept;
    void SetPlaybackCapabilities(PcmPlayer::Capabilities capabilities) noexcept;

    void SetVoiceChangedCallback(VoiceChangedCallback callback) noexcept;
    void SetRefreshTtsCallback(ActionCallback callback) noexcept;
    void SetApplyVoiceModelCallback(ActionCallback callback) noexcept;
    void SetPreviewVoiceCallback(ActionCallback callback) noexcept;

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Paint(HDC deviceContext) noexcept;
    void DrawOwnerDrawButton(const DRAWITEMSTRUCT& item) noexcept;
    LRESULT DrawTrackbar(LPARAM notification) noexcept;
    void DrawInputFrames(HDC deviceContext, unsigned int dpi) noexcept;
    [[nodiscard]] bool IsHelpControl(HWND control) const noexcept;
    void UpdateInstructCount() noexcept;
    void PopulateModels() noexcept;
    void PopulateCustomVoiceSpeakers() noexcept;
    void UpdateVoiceSelectionText() noexcept;
    void UpdateControls() noexcept;
    void UpdateAvailability() noexcept;
    void HandleSliderChanged(HWND slider) noexcept;
    void HandleEditChanged(int controlId) noexcept;
    void RestoreEditValue(int controlId) noexcept;
    void NotifyVoiceChanged() noexcept;
    void RestoreVerifiedBaseline() noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    std::filesystem::path installRoot_;
    AIFriendsRuntimeConfig* config_ = nullptr;
    HWND ttsEnabledCheck_ = nullptr;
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
    HWND customVoiceInstructCount_ = nullptr;
    HWND refreshTtsButton_ = nullptr;
    HWND applyVoiceButton_ = nullptr;
    HWND ttsStatusLabel_ = nullptr;
    HWND ttsStatusValue_ = nullptr;
    HWND ttsEffectiveLabel_ = nullptr;
    HWND ttsEffectiveValue_ = nullptr;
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
    HWND codecChunkFramesLabel_ = nullptr;
    HWND codecChunkFramesEdit_ = nullptr;
    HWND codecChunkFramesHelp_ = nullptr;
    HWND playbackPrebufferLabel_ = nullptr;
    HWND playbackPrebufferEdit_ = nullptr;
    HWND playbackPrebufferHelp_ = nullptr;
    HWND streamingSummary_ = nullptr;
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
    HBRUSH backgroundBrush_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr;
    HBRUSH disabledSurfaceBrush_ = nullptr;
    HFONT sectionTitleFont_ = nullptr;
    HFONT helpFont_ = nullptr;
    HFONT statusFont_ = nullptr;
    HFONT iconFont_ = nullptr;
    std::array<RECT, 5> cardRectangles_{};
    std::vector<HWND> framedControls_;
    std::vector<HWND> helpControls_;
    std::vector<SupportedTtsModel> models_;
    VoiceChangedCallback voiceChangedCallback_;
    ActionCallback refreshTtsCallback_;
    ActionCallback applyVoiceModelCallback_;
    ActionCallback previewVoiceCallback_;
    PcmPlayer::Capabilities playbackCapabilities_;
    TtsRuntimeStatus runtimeStatus_ = TtsRuntimeStatus::NotStarted;
    bool windowClassRegistered_ = false;
    bool updatingControls_ = false;
};
