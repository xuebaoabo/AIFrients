#pragma once

#include "settings/ConsumerSettings.h"

#include <Windows.h>

#include <array>
#include <functional>

class ConsumerSettingsWindow final
{
public:
    using LoadCallback = std::function<ConsumerSettings()>;
    using SaveCallback = std::function<bool(const ConsumerSettings&)>;
    using ActionCallback = std::function<void()>;

    ConsumerSettingsWindow() = default;
    ~ConsumerSettingsWindow();

    ConsumerSettingsWindow(const ConsumerSettingsWindow&) = delete;
    ConsumerSettingsWindow& operator=(const ConsumerSettingsWindow&) = delete;

    void Create(HINSTANCE instance);
    void Destroy() noexcept;
    void Show() noexcept;
    void Hide() noexcept;
    void Refresh() noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;

    void SetLoadCallback(LoadCallback callback) noexcept;
    void SetSaveCallback(SaveCallback callback) noexcept;
    void SetAdvancedCallback(ActionCallback callback) noexcept;
    void SetDataManagementCallback(ActionCallback callback) noexcept;

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void LayoutControls(int width, int height) noexcept;
    void Paint(HDC deviceContext) noexcept;
    void RecreateFonts(unsigned int dpi) noexcept;
    void PositionInitialWindow();
    void RefreshFromSource() noexcept;
    void UpdateControlsFromSettings() noexcept;
    void UpdateEditingSettingsFromControls() noexcept;
    void UpdateCredentialStatus() noexcept;
    void DrawOwnerDrawButton(const DRAWITEMSTRUCT& item) noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND title_ = nullptr;
    HWND character_ = nullptr;
    HWND aiHeading_ = nullptr;
    std::array<HWND, 2> aiRadioButtons_{};
    HWND credentialStatus_ = nullptr;
    HWND voiceHeading_ = nullptr;
    std::array<HWND, 3> voiceRadioButtons_{};
    HWND voiceDescription_ = nullptr;
    HWND proactiveHeading_ = nullptr;
    std::array<HWND, 4> proactiveRadioButtons_{};
    HWND proactiveDescription_ = nullptr;
    HWND displayHeading_ = nullptr;
    std::array<HWND, 2> displayRadioButtons_{};
    HWND floatingAlwaysOnTopCheckBox_ = nullptr;
    HWND startupCheckBox_ = nullptr;
    HWND advancedButton_ = nullptr;
    HWND dataManagementButton_ = nullptr;
    HWND saveButton_ = nullptr;
    HWND cancelButton_ = nullptr;
    HBRUSH backgroundBrush_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr;
    HFONT controlFont_ = nullptr;
    HFONT titleFont_ = nullptr;
    HFONT sectionFont_ = nullptr;
    HFONT smallFont_ = nullptr;
    HFONT iconFont_ = nullptr;
    std::array<RECT, 4> cardRectangles_{};
    ConsumerSettings editingSettings_;
    LoadCallback loadCallback_;
    SaveCallback saveCallback_;
    ActionCallback advancedCallback_;
    ActionCallback dataManagementCallback_;
    unsigned int layoutDpi_ = USER_DEFAULT_SCREEN_DPI;
    bool credentialConfigured_ = false;
    bool refreshWhenActivated_ = false;
    bool windowClassRegistered_ = false;
};
