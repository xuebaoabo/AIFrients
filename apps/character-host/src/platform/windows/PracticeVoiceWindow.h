#pragma once

#include "platform/windows/FloatingToolVisuals.h"
#include "practice/LanguagePracticeSession.h"

#include <functional>

enum class PracticeVoiceAction { Pause, Details, End, Keyboard, VoiceSettings, StartVoice, Hide, Recovery };

class PracticeVoiceWindow final
{
public:
    explicit PracticeVoiceWindow(LanguagePracticeSession& session) : session_(session) {}
    ~PracticeVoiceWindow();
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    void Hide() noexcept;
    void Destroy() noexcept;
    void Refresh();
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] HWND GetHwnd() const noexcept { return window_; }
    [[nodiscard]] bool PreTranslateMessage(const MSG& message);
    std::function<void(PracticeVoiceAction)> onAction;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void Paint(HDC dc, const RECT& bounds);
    void ReleaseSurface() noexcept;
    void ContextMenu();
    LanguagePracticeSession& session_;
    HWND window_ = nullptr;
    HDC surfaceDc_ = nullptr;
    HBITMAP surface_ = nullptr;
    HGDIOBJ previousBitmap_ = nullptr;
    int width_ = 0, height_ = 0;
    UINT dpi_ = 96;
    std::uint64_t revision_ = 0;
    bool positioned_ = false;
};
