#pragma once

#include "focus/FocusSession.h"
#include "platform/windows/FloatingToolVisuals.h"

#include <Windows.h>
#include <array>
#include <functional>

class FocusWindow final
{
public:
    explicit FocusWindow(FocusSession& session) noexcept : session_(session) {}
    ~FocusWindow();
    FocusWindow(const FocusWindow&) = delete;
    FocusWindow& operator=(const FocusWindow&) = delete;
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    void Hide() noexcept;
    void Destroy() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    // Runs on the UI thread; true means natural completion, false means a user action.
    std::function<void(bool completed)> onSessionChanged;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Layout() noexcept;
    void Refresh() noexcept;
    void Tick() noexcept;
    void PrimaryAction() noexcept;
    void SetCompact(bool compact) noexcept;
    void PlaceAt(POINT topLeft, const RECT& work) noexcept;
    void BeginPointer() noexcept;
    void MovePointer() noexcept;
    void EndPointer() noexcept;
    void CancelPointer() noexcept;
    void UpdateTooltip() noexcept;

    FocusSession& session_;
    HWND window_ = nullptr;
    std::array<HWND, 4> buttons_{};
    HWND tooltip_ = nullptr;
    UINT dpi_ = 96;
    FloatingToolVisuals::FocusLayout layout_;
    FloatingToolVisuals::Shadow shadow_;
    int displayedSeconds_ = -1;
    FocusSessionState displayedState_ = FocusSessionState::Ready;
    bool layingOut_ = false;
    bool compact_ = false;
    bool positioned_ = false;
    bool pointerDown_ = false;
    bool dragging_ = false;
    bool restoreOrbCenter_ = false;
    POINT pressScreen_{};
    POINT orbCenter_{};
    D2D1_POINT_2F grabOffsetDip_{};
};
