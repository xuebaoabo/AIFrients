#pragma once

#include "character/ChibiEmotionPreviewController.h"
#include "platform/windows/FloatingToolVisuals.h"

#include <Windows.h>
#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

class CharacterResourceInspectionSnapshot;

// Process-local composition preview. Uses only the installed approved Q artwork.
class ChibiEmotionWindow final
{
public:
    ChibiEmotionWindow() = default;
    ~ChibiEmotionWindow();
    ChibiEmotionWindow(const ChibiEmotionWindow&) = delete;
    ChibiEmotionWindow& operator=(const ChibiEmotionWindow&) = delete;

    // assetsDirectory is the cream_knit_chibi_pixel_v1 directory (faces + effects).
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi,
        bool topmost, const std::filesystem::path& assetsDirectory);
    void Hide() noexcept;
    void Destroy() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    void SetEffectsEnabled(bool enabled) noexcept;
    // A loaded Q Host supplies its immutable checked bytes, so the preview uses
    // the same artwork. Without one, Show checks the fixed installed Q pack.
    void SetCheckedResources(
        std::shared_ptr<const CharacterResourceInspectionSnapshot> resources) noexcept;
    [[nodiscard]] std::shared_ptr<const CharacterResourceInspectionSnapshot>
        GetCheckedResources() const noexcept;
    // Runtime state is independent of the panel's unapplied selections.
    void SetAppliedState(const ChibiEmotionPreviewController::Snapshot& state) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;

    // nullopt follows the expression; None explicitly hides its symbol.
    std::function<bool(CharacterExpression, std::optional<CharacterEffect>, bool hold)> onApply;
    std::function<void()> onRestore;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Layout() noexcept;
    void RefreshPreview() noexcept;
    void RefreshAppliedStatus() noexcept;
    void InvalidateStatus() noexcept;
    void Paint(HDC dc, const RECT& bounds) noexcept;
    void Apply(bool hold) noexcept;
    void Restore() noexcept;
    [[nodiscard]] CharacterExpression SelectedExpression() const noexcept;
    [[nodiscard]] std::optional<CharacterEffect> SelectedEffect() const noexcept;

    HWND window_ = nullptr;
    HWND owner_ = nullptr;
    HWND expression_ = nullptr;
    HWND effect_ = nullptr;
    std::array<HWND, 4> buttons_{};
    HFONT font_ = nullptr;
    HFONT titleFont_ = nullptr;
    HBRUSH inputBrush_ = nullptr;
    HBITMAP previewBitmap_ = nullptr;
    RECT previewBounds_{};
    UINT dpi_ = 96;
    UINT layoutDpi_ = 96;
    bool topmost_ = false;
    bool layingOut_ = false;
    bool previewReady_ = false;
    bool effectsEnabled_ = true;
    bool hasAppliedState_ = false;
    bool selectionEdited_ = false;
    int previewWidth_ = 0;
    int previewHeight_ = 0;
    std::filesystem::path assetsDirectory_;
    std::shared_ptr<const CharacterResourceInspectionSnapshot> checkedResources_;
    enum class StatusKind { None, Resources, Apply, Restore };
    StatusKind statusKind_ = StatusKind::None;
    std::wstring status_;
    ChibiEmotionPreviewController::Snapshot appliedState_;
    std::wstring appliedStatus_;
    std::wstring selectionStatus_;
    FloatingToolVisuals::Shadow shadow_;
};
