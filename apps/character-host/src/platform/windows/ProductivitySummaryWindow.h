#pragma once

#include "platform/windows/FloatingToolVisuals.h"
#include "productivity/DesktopCardStore.h"
#include <functional>
#include <optional>

// One desktop note for a complete category. Record editors remain separate.
class ProductivitySummaryWindow final
{
public:
    ProductivitySummaryWindow(ProductivityService& service, ProductivityKind kind) : service_(service), kind_(kind) {}
    ~ProductivitySummaryWindow();
    void Show(const DesktopCardPlacement& placement, const RECT& work, UINT dpi);
    void Refresh();
    void Hide() noexcept;
    void SetCompact(bool compact);
    void ClampToWorkArea() noexcept;
    void SetMessage(std::wstring message);
    [[nodiscard]] bool PreTranslateMessage(const MSG& message);
    [[nodiscard]] HWND Hwnd() const noexcept { return window_; }
    [[nodiscard]] ProductivityKind Kind() const noexcept { return kind_; }
    [[nodiscard]] UINT Dpi() const noexcept { return dpi_; }
    [[nodiscard]] bool IsCompact() const noexcept { return compact_; }
    [[nodiscard]] bool DesktopTopmost() const noexcept { return topmost_; }
    [[nodiscard]] POINT DesktopSize() const noexcept { return {width_, height_}; }
    [[nodiscard]] const std::vector<ProductivityRecord>& Records() const noexcept { return records_; }
    [[nodiscard]] RECT RowBounds(std::wstring_view id) const noexcept;
    std::function<bool()> onClose;
    std::function<void()> onCreate;
    std::function<bool(const ProductivityKey&)> onEdit;
    std::function<void(ProductivityKind, bool, std::wstring_view)> onFeedback;
    std::function<void(const RECT&, UINT, bool)> onMoved;
private:
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT, WPARAM, LPARAM);
    void CreateControls();
    void Layout();
    void Paint(HDC dc);
    void PlacementChanged();
    void Complete(const ProductivityRecord& record);
    void Select(int direction);
    [[nodiscard]] int HitRow(POINT point) const noexcept;
    [[nodiscard]] RECT BodyBounds() const noexcept;
    ProductivityService& service_;
    ProductivityKind kind_;
    HWND window_ = nullptr, close_ = nullptr, fold_ = nullptr, pin_ = nullptr, add_ = nullptr;
    HWND tooltip_ = nullptr;
    HFONT font_ = nullptr, smallFont_ = nullptr, completedFont_ = nullptr;
    UINT dpi_ = 96;
    RECT work_{};
    int width_ = 360, height_ = 420, scroll_ = 0, contentHeight_ = 0;
    bool compact_ = false, topmost_ = true, layingOut_ = false;
    std::vector<ProductivityRecord> records_;
    std::vector<RECT> rows_;
    std::optional<ProductivityRecord> pressed_;
    std::wstring selectedId_, message_;
    FloatingToolVisuals::ProductivityCardLayout layout_;
};
