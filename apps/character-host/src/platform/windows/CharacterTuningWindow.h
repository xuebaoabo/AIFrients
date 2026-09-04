#pragma once

#include "character/CharacterExpression.h"
#include "tts/TtsCoordinator.h"
#include "tts/TtsModelRegistry.h"
#include "tuning/RuntimeTuningConfig.h"

#include <Windows.h>

#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class CharacterTuningPage;
class DialogueTuningPage;
class TtsTuningPage;

class CharacterTuningWindow final
{
public:
    using PlacementChangedCallback = std::function<void(const CharacterPlacementTuning&)>;
    using DesktopChangedCallback = std::function<void(const DesktopRuntimeConfig&)>;
    using MotionChangedCallback = std::function<void(const MotionRuntimeConfig&)>;
    using LifeChangedCallback = std::function<void(const CharacterLifeRuntimeConfig&)>;
    using RoamChangedCallback = std::function<void(const RoamRuntimeConfig&)>;
    using PreviewCallback = std::function<void(CharacterExpression)>;
    using DialogueChangedCallback = std::function<void(const DialogueRuntimeConfig&)>;
    using ProactiveChangedCallback = std::function<void(const ProactiveRuntimeConfig&)>;
    using ReminderChangedCallback = std::function<void(const ReminderRuntimeConfig&)>;
    using VoiceChangedCallback = std::function<void(const VoiceRuntimeConfig&)>;
    using ActionCallback = std::function<void()>;
    using SaveCallback = std::function<bool()>;

    CharacterTuningWindow();
    ~CharacterTuningWindow();
    CharacterTuningWindow(const CharacterTuningWindow&) = delete;
    CharacterTuningWindow& operator=(const CharacterTuningWindow&) = delete;

    void Create(
        HINSTANCE instance,
        const std::filesystem::path& installRoot,
        const AIFriendsRuntimeConfig& config);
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
    void SetLifeChangedCallback(LifeChangedCallback callback) noexcept;
    void SetRoamChangedCallback(RoamChangedCallback callback) noexcept;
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
    void SetSaveCallback(SaveCallback callback) noexcept;
    void SetReloadCallback(ActionCallback callback) noexcept;
    void SetResetCallback(ActionCallback callback) noexcept;

    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateShellControls();
    void LayoutShell(int widthPx, int heightPx) noexcept;
    void ConstrainSizingRect(WPARAM edge, RECT& rectangle) const noexcept;
    void RecreateFonts(unsigned int dpi) noexcept;
    void PaintWindow(HDC deviceContext) noexcept;
    void DrawOwnerDrawButton(const DRAWITEMSTRUCT& item) noexcept;
    void SetActivePage(int page) noexcept;
    void AssertPageVisibility() const noexcept;
    void RefreshPagesFromConfig() noexcept;
    [[nodiscard]] bool SyncPagesToConfig() noexcept;
    void PositionInitialWindow();

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    std::array<HWND, 3> navigationButtons_{};
    HWND pageTitle_ = nullptr;
    HWND pageInfo_ = nullptr;
    HWND pageSubtitle_ = nullptr;
    HWND saveButton_ = nullptr;
    HWND reloadButton_ = nullptr;
    HWND resetButton_ = nullptr;
    HFONT controlFont_ = nullptr;
    HFONT buttonFont_ = nullptr;
    HFONT pageTitleFont_ = nullptr;
    HFONT iconFont_ = nullptr;
    HBRUSH backgroundBrush_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr;
    RECT layoutRectangle_{};
    RECT footerRectangle_{};
    unsigned int layoutDpi_ = USER_DEFAULT_SCREEN_DPI;
    int activePage_ = 0;
    std::filesystem::path installRoot_;
    AIFriendsRuntimeConfig config_;
    std::unique_ptr<DialogueTuningPage> dialoguePage_;
    std::unique_ptr<CharacterTuningPage> characterPage_;
    std::unique_ptr<TtsTuningPage> ttsPage_;
    SaveCallback saveCallback_;
    ActionCallback reloadCallback_;
    ActionCallback resetCallback_;
    bool windowClassRegistered_ = false;
};
