#pragma once

#include "tuning/RuntimeTuningConfig.h"

#include <Windows.h>

#include <array>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

class DialogueTuningPage final
{
public:
    using DialogueChangedCallback = std::function<void(const DialogueRuntimeConfig&)>;
    using ProactiveChangedCallback = std::function<void(const ProactiveRuntimeConfig&)>;
    using ReminderChangedCallback = std::function<void(const ReminderRuntimeConfig&)>;
    using ActionCallback = std::function<void()>;

    DialogueTuningPage() = default;
    ~DialogueTuningPage();
    DialogueTuningPage(const DialogueTuningPage&) = delete;
    DialogueTuningPage& operator=(const DialogueTuningPage&) = delete;

    void Create(HINSTANCE instance, HWND parent, AIFriendsRuntimeConfig& config);
    void Destroy() noexcept;
    [[nodiscard]] HWND Hwnd() const noexcept { return windowHandle_; }
    void Show(bool visible) noexcept;
    void Layout(int x, int y, int widthPx, int heightPx) noexcept;
    void RefreshFromConfig() noexcept;
    [[nodiscard]] bool SyncToConfig() noexcept;
    void PrepareForShow() noexcept;
    void SetFonts(HFONT controlFont, HFONT sectionTitleFont) noexcept;
    void SetOllamaModels(
        const std::vector<std::wstring>& models,
        std::wstring_view error) noexcept;

    void SetDialogueChangedCallback(DialogueChangedCallback callback) noexcept;
    void SetProactiveChangedCallback(ProactiveChangedCallback callback) noexcept;
    void SetReminderChangedCallback(ReminderChangedCallback callback) noexcept;
    void SetRefreshOllamaCallback(ActionCallback callback) noexcept;

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Paint(HDC deviceContext) noexcept;
    void UpdateDialogueControls() noexcept;
    void UpdateDeepSeekCredentialStatus() noexcept;
    [[nodiscard]] bool SavePendingDeepSeekCredential() noexcept;
    void PopulateDialogueModels() noexcept;
    void UpdateProactiveControls() noexcept;
    void UpdateProactiveAvailability() noexcept;
    void HandleProactiveEditChanged(int controlId) noexcept;
    void RestoreEditValue(int controlId) noexcept;
    void NotifyProactiveChanged() noexcept;
    void NotifyReminderChanged() noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    AIFriendsRuntimeConfig* config_ = nullptr;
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
    HWND reminderVoiceEnabledCheck_ = nullptr;
    HWND reminderHelpLabel_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr;
    HFONT sectionTitleFont_ = nullptr;
    std::array<RECT, 4> cardRectangles_{};
    std::vector<std::wstring> dialogueModels_;
    DialogueChangedCallback dialogueChangedCallback_;
    ProactiveChangedCallback proactiveChangedCallback_;
    ReminderChangedCallback reminderChangedCallback_;
    ActionCallback refreshOllamaCallback_;
    bool windowClassRegistered_ = false;
    bool updatingControls_ = false;
};
