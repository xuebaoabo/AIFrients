#pragma once

#include <Windows.h>

#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <functional>
#include <string>
#include <string_view>

class ReplyBubbleWindow final
{
public:
    using ClickCallback = std::function<void()>;

    ReplyBubbleWindow() = default;
    ~ReplyBubbleWindow();

    ReplyBubbleWindow(const ReplyBubbleWindow&) = delete;
    ReplyBubbleWindow& operator=(const ReplyBubbleWindow&) = delete;

    void Create(HINSTANCE instance);
    void Destroy() noexcept;
    void Show(std::wstring_view text, HWND characterWindow, RECT characterClientRectangle) noexcept;
    void Reposition(HWND characterWindow, RECT characterClientRectangle) noexcept;
    void Hide() noexcept;
    void SetClickCallback(ClickCallback callback) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;

private:
    enum class TailSide
    {
        Left,
        Right
    };

    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle,
        UINT message,
        WPARAM wParam,
        LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void CreateGraphicsResources();
    void DiscardDeviceResources() noexcept;
    void MeasureContent();
    void PlaceWindow();
    void ApplyWindowRegion() noexcept;
    void Paint() noexcept;
    [[nodiscard]] unsigned int CalculateDisplayDurationMs() const noexcept;
    [[nodiscard]] RECT GetCharacterScreenRectangle() const noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND characterWindow_ = nullptr;
    RECT characterClientRectangle_{};
    std::wstring text_;
    ClickCallback clickCallback_;
    SIZE windowSizePx_{};
    unsigned int layoutDpi_ = USER_DEFAULT_SCREEN_DPI;
    TailSide tailSide_ = TailSide::Left;
    bool windowClassRegistered_ = false;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> renderTarget_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> backgroundBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush_;
    Microsoft::WRL::ComPtr<IDWriteFactory> writeFactory_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> textFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> textLayout_;
    Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsisSign_;
};
