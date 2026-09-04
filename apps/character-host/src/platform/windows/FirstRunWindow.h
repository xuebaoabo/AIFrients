#pragma once

#include "settings/FirstRunFlow.h"

#include <Windows.h>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

enum class FirstRunCompletionResult
{
    Success,
    ConfigSaveFailed,
    CredentialSaveFailed,
    StartupUpdateFailed,
    DisplayUpdateFailed,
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

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void LayoutControls(int width, int height) noexcept;
    void Paint(HDC deviceContext) noexcept;
    void RecreateFonts(unsigned int dpi) noexcept;
    void PositionInitialWindow();
    void UpdatePage();
    void UpdateDraftFromControls();
    void UpdateControlsFromDraft() noexcept;
    void HandleNext();
    void HandleBack();
    void Cancel() noexcept;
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
    FirstRunFlow flow_;
    std::wstring stagedApiKey_;
    AiValidationCallback aiValidationCallback_;
    CompleteCallback completeCallback_;
    CancelCallback cancelCallback_;
    unsigned int layoutDpi_ = USER_DEFAULT_SCREEN_DPI;
    bool windowClassRegistered_ = false;
};
