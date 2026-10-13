#pragma once

#include "character/CharacterResourceInspection.h"
#include "platform/windows/FloatingToolVisuals.h"
#include "renderer/CharacterRenderer.h"

#include <Windows.h>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace CharacterResourcesControl
{
inline constexpr int Close = 9300, Appearances = 9301, Inspect = 9302, Mappings = 9303;
inline constexpr int Summary = 9304, Details = 9305, Preview = 9306, Apply = 9307;
inline constexpr int RestoreDefault = 9308, StopPreview = 9309, AppliedState = 9310, PlayPreview = 9311;
inline constexpr int Status = 9312;
inline constexpr UINT_PTR PreviewTimer = 9390, StateTimer = 9391;
}

struct CharacterResourcesAppliedState final
{
    std::wstring appearanceId;
    std::uint64_t revision = 0;
    std::string rawToken;
    bool persisted = false;
    std::wstring diagnostic;
};

struct CharacterResourcesApplyResult final
{
    bool applied = false;
    bool persisted = false;
    CharacterResourcesAppliedState current;
    std::wstring error;
};

// A local, nonpersistent selection and an independent renderer. The application
// owns the actual character and the narrow, durable appearance-choice operation.
class CharacterResourcesWindow final
{
public:
    CharacterResourcesWindow() = default;
    ~CharacterResourcesWindow();
    CharacterResourcesWindow(const CharacterResourcesWindow&) = delete;
    CharacterResourcesWindow& operator=(const CharacterResourcesWindow&) = delete;
    bool Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost,
        const std::filesystem::path& installRoot);
    void Hide() noexcept;
    void Destroy() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    void SetAppliedState(const CharacterResourcesAppliedState& state) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool IsBusy() const noexcept { return checking_ || prompting_ || applying_; }
    [[nodiscard]] bool ConfirmExit() const noexcept { return !IsBusy(); }
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;

    std::function<CharacterResourcesAppliedState()> onReadAppliedState;
    // expected includes the actual appearance, choice revision and raw token. The host
    // revalidates checked bytes and expected state before committing. A renderer
    // success and a durable-choice success are separate facts in the result.
    std::function<CharacterResourcesApplyResult(
        std::shared_ptr<const CharacterResourceInspectionSnapshot>,
        const CharacterResourcesAppliedState& expected, bool restoreDefault)> onApply;

private:
    friend struct CharacterResourcesWindowTestAccess;
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT, WPARAM, LPARAM);
    void EnsureWindow(HWND owner);
    void CreateControls();
    void Layout() noexcept;
    void EnsureFocusVisible(HWND control) noexcept;
    void Paint(HDC) noexcept;
    void RefreshActions() noexcept;
    void RefreshAppliedState() noexcept;
    [[nodiscard]] std::wstring SelectedAppearance() const;
    void SelectAppearance() noexcept;
    void InspectSelection() noexcept;
    void FillInspection();
    void SelectMapping() noexcept;
    void LoadPreview();
    void RenderMapping(std::size_t index);
    void PlayPreview() noexcept;
    void StopPreview(bool restore = true) noexcept;
    void TickPreview() noexcept;
    void ApplySelection(bool restoreDefault) noexcept;
    void SetStatus(std::wstring_view message, bool error = false) noexcept;

    HWND window_ = nullptr, previewWindow_ = nullptr;
    HFONT font_ = nullptr, titleFont_ = nullptr;
    HBRUSH paperBrush_ = nullptr, inputBrush_ = nullptr;
    FloatingToolVisuals::Shadow shadow_;
    CharacterRenderer previewRenderer_;
    std::filesystem::path installRoot_;
    std::shared_ptr<const CharacterResourceInspectionSnapshot> snapshot_;
    CharacterResourcesAppliedState appliedState_;
    std::optional<std::size_t> selectedMapping_;
    std::optional<CharacterAnimationKind> playingKind_;
    CharacterExpression playingBase_ = CharacterExpression::Idle;
    std::chrono::steady_clock::time_point previewStarted_{};
    UINT dpi_ = 96;
    int scrollOffset_ = 0, scrollMaximum_ = 0;
    RECT bodyViewport_{}, footerViewport_{};
    bool rendererReady_ = false, previewLoaded_ = false;
    bool checking_ = false, prompting_ = false, applying_ = false;
    bool layingOut_ = false, statusError_ = false;
};
