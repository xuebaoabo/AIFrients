#pragma once
#include "character/RestCompanionController.h"
#include "character/FocusRestFlowController.h"
#include "platform/windows/FloatingToolVisuals.h"
#include <Windows.h>
#include <array>
#include <functional>
#include <string>

class RestCompanionWindow final
{
public:
    enum class Action { Primary, Next, End, ReturnFocus, Following, Mode };
    ~RestCompanionWindow();
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    void Refresh(const RestCompanionController::Snapshot& state, bool canStart) noexcept;
    void RefreshFlow(const FocusRestFlowController::Snapshot& flow, bool canStart, bool canRest) noexcept;
    bool IsFlowMode() const noexcept { return flowMode_; }
    int SelectedRounds() const noexcept;
    void Hide() noexcept;
    void Destroy() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    bool IsVisible() const noexcept;
    bool PreTranslateMessage(const MSG& message) noexcept;
    int SelectedSeconds() const noexcept;
    bool CharacterFollowing() const noexcept;
    std::function<void(Action)> onAction;
private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l);
    LRESULT Handle(UINT message, WPARAM w, LPARAM l);
    void CreateControls();
    void Layout() noexcept;
    void Paint(HDC dc, const RECT& bounds) noexcept;
    HWND window_ = nullptr, duration_ = nullptr, following_ = nullptr;
    HWND mode_ = nullptr, rounds_ = nullptr;
    bool flowMode_ = false, flowLocked_ = false;
    std::array<HWND, 4> labels_{}, buttons_{};
    HFONT font_ = nullptr;
    UINT dpi_ = 96;
    bool layingOut_ = false;
    std::wstring displayKey_;
    FloatingToolVisuals::Shadow shadow_;
};
