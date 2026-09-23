#pragma once

#include <Windows.h>
#include <array>
#include <functional>
#include "platform/windows/FloatingToolVisuals.h"

enum class FloatingMenuAction { Memo, Todo, Focus, Reminder, Chat, Practice, More,
    GeneralSettings, CharacterSettings, ChatSettings, DataSettings, PrivacySettings,
    VoiceSettings, Tools };

class FloatingMenuWindow final
{
public:
    FloatingMenuWindow() = default;
    ~FloatingMenuWindow();
    FloatingMenuWindow(const FloatingMenuWindow&) = delete;
    FloatingMenuWindow& operator=(const FloatingMenuWindow&) = delete;
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    void ShowTools() noexcept;
    void Hide() noexcept;
    void Destroy() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    std::function<void(FloatingMenuAction)> onAction;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void Layout() noexcept;
    enum class Mode { ArcSettings, Tools };
    HWND window_ = nullptr;
    HWND owner_ = nullptr;
    std::array<HWND, 7> buttons_{};
    HFONT font_ = nullptr;
    UINT dpi_ = 96;
    bool layingOut_ = false;
    int activeIndex_ = 0;
    Mode mode_ = Mode::ArcSettings;
    RECT anchor_{};
    RECT work_{};
    bool topmost_ = false;
    FloatingToolVisuals::Shadow shadow_;
};
