#pragma once

#include "character/CharacterExpression.h"
#include "tts/TtsCoordinator.h"
#include "tts/TtsModelRegistry.h"
#include "tuning/RuntimeTuningConfig.h"

#include <Windows.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

class CharacterTuningWindow final
{
public:
    using PlacementChangedCallback = std::function<void(const CharacterPlacementTuning&)>;
    using PreviewCallback = std::function<void(CharacterExpression)>;
    using DialogueChangedCallback = std::function<void(const DialogueRuntimeConfig&)>;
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

    void SetPlacementChangedCallback(PlacementChangedCallback callback) noexcept;
    void SetPreviewCallback(PreviewCallback callback) noexcept;
    void SetDialogueChangedCallback(DialogueChangedCallback callback) noexcept;
    void SetVoiceChangedCallback(VoiceChangedCallback callback) noexcept;
    void SetRefreshOllamaCallback(ActionCallback callback) noexcept;
    void SetRefreshTtsCallback(ActionCallback callback) noexcept;
    void SetApplyVoiceModelCallback(ActionCallback callback) noexcept;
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
    void PopulateDialogueModels(const std::vector<std::wstring>& models) noexcept;
    void PopulateTtsModels(const std::vector<SupportedTtsModel>& models) noexcept;
    void UpdateVoiceSelectionText() noexcept;
    void HandleSliderChanged(HWND slider) noexcept;
    void HandleEditChanged(int controlId) noexcept;
    void RestoreEditValue(int controlId) noexcept;
    void NotifyPlacementChanged() noexcept;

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
    HWND dialogueProviderLabel_ = nullptr;
    HWND dialogueProviderValue_ = nullptr;
    HWND dialogueEndpointLabel_ = nullptr;
    HWND dialogueEndpointValue_ = nullptr;
    HWND dialogueModelLabel_ = nullptr;
    HWND dialogueModelCombo_ = nullptr;
    HWND refreshOllamaButton_ = nullptr;
    HWND dialogueStatusLabel_ = nullptr;
    HWND dialogueStatusValue_ = nullptr;
    HWND dialogueEffectiveLabel_ = nullptr;
    HWND dialogueEffectiveValue_ = nullptr;
    HWND ttsEnabledCheck_ = nullptr;
    HWND ttsEngineLabel_ = nullptr;
    HWND ttsEngineValue_ = nullptr;
    HWND ttsModelLabel_ = nullptr;
    HWND ttsModelCombo_ = nullptr;
    HWND ttsSelectedLabel_ = nullptr;
    HWND ttsSelectedValue_ = nullptr;
    HWND voiceProfileLabel_ = nullptr;
    HWND voiceProfileCombo_ = nullptr;
    HWND refreshTtsButton_ = nullptr;
    HWND applyVoiceButton_ = nullptr;
    HWND ttsStatusLabel_ = nullptr;
    HWND ttsStatusValue_ = nullptr;
    HWND ttsEffectiveLabel_ = nullptr;
    HWND ttsEffectiveValue_ = nullptr;
    HWND saveButton_ = nullptr;
    HWND reloadButton_ = nullptr;
    HWND resetButton_ = nullptr;
    HFONT controlFont_ = nullptr;
    AIFriendsRuntimeConfig config_;
    std::vector<std::wstring> dialogueModels_;
    std::vector<SupportedTtsModel> ttsModels_;
    PlacementChangedCallback placementChangedCallback_;
    PreviewCallback previewCallback_;
    DialogueChangedCallback dialogueChangedCallback_;
    VoiceChangedCallback voiceChangedCallback_;
    ActionCallback refreshOllamaCallback_;
    ActionCallback refreshTtsCallback_;
    ActionCallback applyVoiceModelCallback_;
    ActionCallback resumeRuntimeCallback_;
    ActionCallback saveCallback_;
    ActionCallback reloadCallback_;
    ActionCallback resetCallback_;
    bool windowClassRegistered_ = false;
    bool updatingControls_ = false;
};
