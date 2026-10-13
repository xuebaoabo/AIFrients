#pragma once

#include <Windows.h>

#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <functional>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

class ReplyBubbleWindow final
{
public:
    using ClickCallback = std::function<void()>;

    ReplyBubbleWindow() = default;
    ~ReplyBubbleWindow();

    ReplyBubbleWindow(const ReplyBubbleWindow&) = delete;
    ReplyBubbleWindow& operator=(const ReplyBubbleWindow&) = delete;

    void Create(HINSTANCE instance);
    void SetAvatarAsset(const std::filesystem::path& path) noexcept;
    void Destroy() noexcept;
    void Show(std::wstring_view text, HWND characterWindow, RECT characterClientRectangle,
        bool autoHide = true) noexcept;
    void HideAfter(unsigned int delayMs) noexcept;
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
    ULONGLONG hideDeadlineTick_ = 0;
    TailSide tailSide_ = TailSide::Left;
    bool windowClassRegistered_ = false;
    std::vector<std::uint8_t> avatarPixels_;
    unsigned int avatarWidth_ = 0;
    unsigned int avatarHeight_ = 0;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> renderTarget_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> avatarBitmap_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> backgroundBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush_;
    Microsoft::WRL::ComPtr<IDWriteFactory> writeFactory_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> textFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> labelFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> textLayout_;
    Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsisSign_;
};
