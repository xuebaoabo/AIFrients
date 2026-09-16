#pragma once

#include <Windows.h>

#include <array>
#include <cstddef>
#include <functional>

struct CharacterWindowCreateOptions final
{
    DWORD style = 0;
    DWORD extendedStyle = 0;
};

class CharacterWindow final
{
public:
    using ResizeCallback = std::function<void(unsigned int widthPx, unsigned int heightPx)>;
    using DisplayChangedCallback = std::function<void()>;
    using PositionChangedCallback = std::function<void()>;
    using MoveDragStartedCallback = std::function<void()>;
    using ClientHitTestCallback = std::function<bool(POINT clientPosition)>;
    using KeyDownCallback = std::function<void(unsigned int virtualKey)>;
    using HotKeyCallback = std::function<void(int hotKeyId)>;
    using DoubleClickCallback = std::function<void(POINT clientPosition)>;
    using PointerPressedCallback =
        std::function<void(CharacterWindow& window, POINT clientPosition)>;
    using PointerSequenceCompletedCallback =
        std::function<void(
            POINT pressedClientPosition,
            POINT releasedClientPosition,
            bool windowMoved)>;

    CharacterWindow() = default;
    ~CharacterWindow();

    CharacterWindow(const CharacterWindow&) = delete;
    CharacterWindow& operator=(const CharacterWindow&) = delete;

    void Create(HINSTANCE instance, const CharacterWindowCreateOptions& options);
    void Show(int showCommand) const;
    void Close() const noexcept;
    void Destroy() noexcept;

    void SetWindowStyles(DWORD style, DWORD extendedStyle);
    void SetWindowBounds(const RECT& bounds);
    // Nonzero only for an explicitly customized Floating size. Desktop child
    // windows and the default size keep the original DPI handling path.
    void SetFloatingViewportSizeDip(unsigned int width, unsigned int height) noexcept;
    void SetWindowPosition(HWND insertAfter, const RECT& bounds, UINT flags);
    void SetWindowZOrder(HWND insertAfter);
    void SetParentWindow(HWND parentWindow);
    void SetOwnerWindow(HWND ownerWindow);
    void SetVisible(bool visible) noexcept;
    void BeginMoveDrag() noexcept;

    bool TryRegisterGlobalHotKey(
        int hotKeyId,
        UINT modifiers,
        UINT virtualKey,
        DWORD& error) noexcept;
    void UnregisterGlobalHotKey() noexcept;

    void SetResizeCallback(ResizeCallback callback) noexcept;
    void SetDisplayChangedCallback(DisplayChangedCallback callback) noexcept;
    void SetPositionChangedCallback(PositionChangedCallback callback) noexcept;
    void SetMoveDragStartedCallback(MoveDragStartedCallback callback) noexcept;
    void SetClientHitTestCallback(ClientHitTestCallback callback) noexcept;
    void SetKeyDownCallback(KeyDownCallback callback) noexcept;
    void SetRightClickCallback(std::function<void()> callback) noexcept;
    void SetConsumeEscapeCallback(std::function<bool()> callback) noexcept;
    void SetCloseRequestedCallback(std::function<bool()> callback) noexcept;
    void SetHotKeyCallback(HotKeyCallback callback) noexcept;
    void SetDoubleClickCallback(DoubleClickCallback callback) noexcept;
    void SetPointerPressedCallback(PointerPressedCallback callback) noexcept;
    void SetPointerSequenceCompletedCallback(
        PointerSequenceCompletedCallback callback) noexcept;

    [[nodiscard]] HWND GetHwnd() const noexcept;
    [[nodiscard]] unsigned int GetDpi() const;
    [[nodiscard]] SIZE GetClientSize() const;
    [[nodiscard]] RECT GetClientRectangle() const;
    [[nodiscard]] RECT GetWindowRectangle() const;
    [[nodiscard]] DWORD GetNativeWindowStyle() const;
    [[nodiscard]] DWORD GetNativeWindowExStyle() const;
    [[nodiscard]] HWND GetParentWindow() const noexcept;
    [[nodiscard]] HWND GetOwnerWindow() const noexcept;
    [[nodiscard]] HWND GetPreviousZOrderWindow() const noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle,
        UINT message,
        WPARAM wParam,
        LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CompletePointerSequence(POINT releasedClientPosition) noexcept;
    void CancelPointerSequence() noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    ResizeCallback resizeCallback_;
    DisplayChangedCallback displayChangedCallback_;
    PositionChangedCallback positionChangedCallback_;
    MoveDragStartedCallback moveDragStartedCallback_;
    ClientHitTestCallback clientHitTestCallback_;
    KeyDownCallback keyDownCallback_;
    std::function<void()> rightClickCallback_;
    std::function<bool()> consumeEscapeCallback_;
    std::function<bool()> closeRequestedCallback_;
    HotKeyCallback hotKeyCallback_;
    DoubleClickCallback doubleClickCallback_;
    PointerPressedCallback pointerPressedCallback_;
    PointerSequenceCompletedCallback pointerSequenceCompletedCallback_;
    POINT pointerPressedClientPosition_{};
    RECT pointerPressedWindowRectangle_{};
    std::array<int, 8> registeredHotKeyIds_{};
    std::size_t registeredHotKeyCount_ = 0;
    bool pointerSequenceActive_ = false;
    bool pointerSequenceWindowMoved_ = false;
    bool windowClassRegistered_ = false;
    unsigned int floatingWidthDip_ = 0, floatingHeightDip_ = 0;
};
