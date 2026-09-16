#include "platform/windows/CharacterWindow.h"

#include "platform/windows/DesktopPresentationDebugLog.h"
#include "platform/windows/FloatingScaleGeometry.h"

#include <Windowsx.h>

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsCharacterWindow";

[[noreturn]] void ThrowWin32Error(const char* stage, DWORD error)
{
    wchar_t convertedStage[512]{};
    if (MultiByteToWideChar(
            CP_ACP,
            0,
            stage,
            -1,
            convertedStage,
            static_cast<int>(_countof(convertedStage))) != 0)
    {
        DesktopPresentationDebugLog::WriteWin32Failure(convertedStage, error);
    }
    throw std::system_error(
        static_cast<int>(error),
        std::system_category(),
        stage);
}

[[noreturn]] void ThrowLastError(const char* stage)
{
    ThrowWin32Error(stage, GetLastError());
}

void SetWindowLongChecked(HWND windowHandle, int index, LONG_PTR value, const char* stage)
{
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR previousValue = SetWindowLongPtrW(windowHandle, index, value);
    const DWORD error = previousValue == 0 ? GetLastError() : ERROR_SUCCESS;
    if (error != ERROR_SUCCESS)
    {
        ThrowWin32Error(stage, error);
    }
}

LONG_PTR GetWindowLongChecked(HWND windowHandle, int index, const char* stage)
{
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR value = GetWindowLongPtrW(windowHandle, index);
    if (value == 0 && GetLastError() != ERROR_SUCCESS)
    {
        ThrowLastError(stage);
    }
    return value;
}
}

CharacterWindow::~CharacterWindow()
{
    Destroy();
}

void CharacterWindow::Create(
    HINSTANCE instance,
    const CharacterWindowCreateOptions& options)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("CharacterWindow already owns an HWND.");
    }

    instance_ = instance;

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    windowClass.lpfnWndProc = &CharacterWindow::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hIconSm = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = WindowClassName;

    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW failed");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        options.extendedStyle,
        WindowClassName,
        L"AI Friends Next",
        options.style,
        0,
        0,
        1,
        1,
        nullptr,
        nullptr,
        instance_,
        this);

    if (windowHandle_ == nullptr)
    {
        const DWORD error = GetLastError();
        Destroy();
        ThrowWin32Error("CreateWindowExW failed", error);
    }
}

void CharacterWindow::Show(int showCommand) const
{
    if (windowHandle_ == nullptr)
    {
        throw std::logic_error("CharacterWindow must be created before it is shown.");
    }

    const int effectiveShowCommand = showCommand == SW_SHOWDEFAULT ? SW_SHOWNORMAL : showCommand;
    ShowWindow(windowHandle_, effectiveShowCommand);
    UpdateWindow(windowHandle_);
}

void CharacterWindow::Close() const noexcept
{
    if (windowHandle_ != nullptr)
    {
        PostMessageW(windowHandle_, WM_CLOSE, 0, 0);
    }
}

void CharacterWindow::Destroy() noexcept
{
    UnregisterGlobalHotKey();
    resizeCallback_ = {};
    displayChangedCallback_ = {};
    clientHitTestCallback_ = {};
    keyDownCallback_ = {};
    rightClickCallback_ = {};
    consumeEscapeCallback_ = {};
    closeRequestedCallback_ = {};
    hotKeyCallback_ = {};
    doubleClickCallback_ = {};
    pointerPressedCallback_ = {};
    pointerSequenceCompletedCallback_ = {};
    CancelPointerSequence();

    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;

    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
}

void CharacterWindow::SetWindowStyles(DWORD style, DWORD extendedStyle)
{
    if (windowHandle_ == nullptr)
    {
        throw std::logic_error("CharacterWindow has no HWND to style.");
    }

    SetWindowLongChecked(
        windowHandle_,
        GWL_STYLE,
        static_cast<LONG_PTR>(style),
        "SetWindowLongPtrW for window style failed");
    SetWindowLongChecked(
        windowHandle_,
        GWL_EXSTYLE,
        static_cast<LONG_PTR>(extendedStyle),
        "SetWindowLongPtrW for extended window style failed");

    if (!SetWindowPos(
            windowHandle_,
            nullptr,
            0,
            0,
            0,
            0,
            SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER))
    {
        ThrowLastError("SetWindowPos after window style update failed");
    }
}

void CharacterWindow::SetWindowBounds(const RECT& bounds)
{
    SetWindowPosition(
        nullptr,
        bounds,
        SWP_NOACTIVATE | SWP_NOZORDER);
}

void CharacterWindow::SetFloatingViewportSizeDip(unsigned int width, unsigned int height) noexcept
{
    floatingWidthDip_ = width;
    floatingHeightDip_ = height;
}

void CharacterWindow::SetWindowPosition(
    HWND insertAfter,
    const RECT& bounds,
    UINT flags)
{
    if (windowHandle_ == nullptr)
    {
        throw std::logic_error("CharacterWindow has no HWND to position.");
    }

    if (!SetWindowPos(
            windowHandle_,
            insertAfter,
            bounds.left,
            bounds.top,
            bounds.right - bounds.left,
            bounds.bottom - bounds.top,
            flags))
    {
        ThrowLastError("SetWindowPos for CharacterWindow bounds failed");
    }
}

void CharacterWindow::SetWindowZOrder(HWND insertAfter)
{
    if (windowHandle_ == nullptr)
    {
        throw std::logic_error("CharacterWindow has no HWND to reorder.");
    }

    if (!SetWindowPos(
            windowHandle_,
            insertAfter,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE))
    {
        ThrowLastError("SetWindowPos for CharacterWindow z-order failed");
    }
}

void CharacterWindow::SetParentWindow(HWND parentWindow)
{
    if (windowHandle_ == nullptr)
    {
        throw std::logic_error("CharacterWindow has no HWND to reparent.");
    }

    SetLastError(ERROR_SUCCESS);
    const HWND previousParent = SetParent(windowHandle_, parentWindow);
    if (previousParent == nullptr && GetLastError() != ERROR_SUCCESS)
    {
        ThrowLastError("SetParent for CharacterWindow failed");
    }
}

void CharacterWindow::SetOwnerWindow(HWND ownerWindow)
{
    if (windowHandle_ == nullptr || !IsWindow(windowHandle_))
    {
        throw std::logic_error("CharacterWindow has no valid HWND to assign an owner.");
    }

    if (GetWindow(windowHandle_, GW_OWNER) == ownerWindow)
    {
        return;
    }

    SetWindowLongChecked(
        windowHandle_,
        GWLP_HWNDPARENT,
        reinterpret_cast<LONG_PTR>(ownerWindow),
        "SetWindowLongPtrW for CharacterWindow owner failed");
}

void CharacterWindow::SetVisible(bool visible) noexcept
{
    if (windowHandle_ != nullptr)
    {
        ShowWindow(windowHandle_, visible ? SW_SHOWNA : SW_HIDE);
    }
}

void CharacterWindow::BeginMoveDrag() noexcept
{
    if (windowHandle_ == nullptr)
    {
        return;
    }

    if (moveDragStartedCallback_)
    {
        moveDragStartedCallback_();
    }
    ReleaseCapture();
    SetForegroundWindow(windowHandle_);
    SendMessageW(windowHandle_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
}

bool CharacterWindow::TryRegisterGlobalHotKey(
    int hotKeyId,
    UINT modifiers,
    UINT virtualKey,
    DWORD& error) noexcept
{
    error = ERROR_SUCCESS;
    if (windowHandle_ == nullptr
        || registeredHotKeyCount_ == registeredHotKeyIds_.size()
        || std::find(
            registeredHotKeyIds_.begin(),
            registeredHotKeyIds_.begin() + registeredHotKeyCount_,
            hotKeyId) != registeredHotKeyIds_.begin() + registeredHotKeyCount_)
    {
        error = ERROR_INVALID_PARAMETER;
        return false;
    }

    if (!RegisterHotKey(windowHandle_, hotKeyId, modifiers, virtualKey))
    {
        error = GetLastError();
        return false;
    }

    registeredHotKeyIds_[registeredHotKeyCount_] = hotKeyId;
    ++registeredHotKeyCount_;
    return true;
}

void CharacterWindow::UnregisterGlobalHotKey() noexcept
{
    if (windowHandle_ != nullptr)
    {
        for (std::size_t index = 0; index < registeredHotKeyCount_; ++index)
        {
            const int hotKeyId = registeredHotKeyIds_[index];
            if (!UnregisterHotKey(windowHandle_, hotKeyId))
            {
                DesktopPresentationDebugLog::WriteWin32Failure(
                    L"UnregisterHotKey",
                    GetLastError());
            }
        }
    }
    registeredHotKeyIds_.fill(0);
    registeredHotKeyCount_ = 0;
}

void CharacterWindow::SetResizeCallback(ResizeCallback callback) noexcept
{
    resizeCallback_ = std::move(callback);
}

void CharacterWindow::SetDisplayChangedCallback(
    DisplayChangedCallback callback) noexcept
{
    displayChangedCallback_ = std::move(callback);
}

void CharacterWindow::SetPositionChangedCallback(
    PositionChangedCallback callback) noexcept
{
    positionChangedCallback_ = std::move(callback);
}

void CharacterWindow::SetMoveDragStartedCallback(
    MoveDragStartedCallback callback) noexcept
{
    moveDragStartedCallback_ = std::move(callback);
}

void CharacterWindow::SetClientHitTestCallback(
    ClientHitTestCallback callback) noexcept
{
    clientHitTestCallback_ = std::move(callback);
}

void CharacterWindow::SetKeyDownCallback(KeyDownCallback callback) noexcept
{
    keyDownCallback_ = std::move(callback);
}

void CharacterWindow::SetRightClickCallback(std::function<void()> callback) noexcept
{
    rightClickCallback_ = std::move(callback);
}

void CharacterWindow::SetConsumeEscapeCallback(std::function<bool()> callback) noexcept
{
    consumeEscapeCallback_ = std::move(callback);
}

void CharacterWindow::SetCloseRequestedCallback(std::function<bool()> callback) noexcept
{
    closeRequestedCallback_ = std::move(callback);
}

void CharacterWindow::SetHotKeyCallback(HotKeyCallback callback) noexcept
{
    hotKeyCallback_ = std::move(callback);
}

void CharacterWindow::SetDoubleClickCallback(
    DoubleClickCallback callback) noexcept
{
    doubleClickCallback_ = std::move(callback);
}

void CharacterWindow::SetPointerPressedCallback(PointerPressedCallback callback) noexcept
{
    pointerPressedCallback_ = std::move(callback);
}

void CharacterWindow::SetPointerSequenceCompletedCallback(
    PointerSequenceCompletedCallback callback) noexcept
{
    pointerSequenceCompletedCallback_ = std::move(callback);
}

HWND CharacterWindow::GetHwnd() const noexcept
{
    return windowHandle_;
}

unsigned int CharacterWindow::GetDpi() const
{
    if (windowHandle_ == nullptr)
    {
        throw std::logic_error("CharacterWindow has no HWND.");
    }

    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    if (dpi == 0)
    {
        throw std::runtime_error("GetDpiForWindow returned an invalid DPI value of 0.");
    }
    return dpi;
}

SIZE CharacterWindow::GetClientSize() const
{
    const RECT clientRectangle = GetClientRectangle();
    return SIZE{
        clientRectangle.right - clientRectangle.left,
        clientRectangle.bottom - clientRectangle.top};
}

RECT CharacterWindow::GetClientRectangle() const
{
    if (windowHandle_ == nullptr)
    {
        throw std::logic_error("CharacterWindow has no HWND.");
    }

    RECT clientRectangle{};
    if (!GetClientRect(windowHandle_, &clientRectangle))
    {
        ThrowLastError("GetClientRect failed");
    }
    return clientRectangle;
}

RECT CharacterWindow::GetWindowRectangle() const
{
    if (windowHandle_ == nullptr)
    {
        throw std::logic_error("CharacterWindow has no HWND.");
    }

    RECT windowRectangle{};
    if (!GetWindowRect(windowHandle_, &windowRectangle))
    {
        ThrowLastError("GetWindowRect failed");
    }
    return windowRectangle;
}

DWORD CharacterWindow::GetNativeWindowStyle() const
{
    if (windowHandle_ == nullptr)
    {
        throw std::logic_error("CharacterWindow has no HWND.");
    }
    return static_cast<DWORD>(GetWindowLongChecked(
        windowHandle_,
        GWL_STYLE,
        "GetWindowLongPtrW for CharacterWindow style failed"));
}

DWORD CharacterWindow::GetNativeWindowExStyle() const
{
    if (windowHandle_ == nullptr)
    {
        throw std::logic_error("CharacterWindow has no HWND.");
    }
    return static_cast<DWORD>(GetWindowLongChecked(
        windowHandle_,
        GWL_EXSTYLE,
        "GetWindowLongPtrW for CharacterWindow extended style failed"));
}

HWND CharacterWindow::GetParentWindow() const noexcept
{
    return windowHandle_ != nullptr ? GetParent(windowHandle_) : nullptr;
}

HWND CharacterWindow::GetOwnerWindow() const noexcept
{
    return windowHandle_ != nullptr ? GetWindow(windowHandle_, GW_OWNER) : nullptr;
}

HWND CharacterWindow::GetPreviousZOrderWindow() const noexcept
{
    return windowHandle_ != nullptr ? GetWindow(windowHandle_, GW_HWNDPREV) : nullptr;
}

bool CharacterWindow::IsVisible() const noexcept
{
    return windowHandle_ != nullptr && IsWindowVisible(windowHandle_);
}

void CharacterWindow::CompletePointerSequence(
    POINT releasedClientPosition) noexcept
{
    if (!pointerSequenceActive_)
    {
        return;
    }

    bool windowMoved = pointerSequenceWindowMoved_;
    RECT currentWindowRectangle{};
    if (windowHandle_ != nullptr
        && GetWindowRect(windowHandle_, &currentWindowRectangle))
    {
        windowMoved = windowMoved
            || currentWindowRectangle.left != pointerPressedWindowRectangle_.left
            || currentWindowRectangle.top != pointerPressedWindowRectangle_.top;
    }

    const POINT pressedClientPosition = pointerPressedClientPosition_;
    CancelPointerSequence();
    if (pointerSequenceCompletedCallback_)
    {
        pointerSequenceCompletedCallback_(
            pressedClientPosition,
            releasedClientPosition,
            windowMoved);
    }
}

void CharacterWindow::CancelPointerSequence() noexcept
{
    pointerSequenceActive_ = false;
    pointerSequenceWindowMoved_ = false;
    pointerPressedClientPosition_ = {};
    pointerPressedWindowRectangle_ = {};
}

LRESULT CALLBACK CharacterWindow::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    CharacterWindow* window = reinterpret_cast<CharacterWindow*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));

    if (message == WM_NCCREATE)
    {
        const auto* createStructure = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<CharacterWindow*>(createStructure->lpCreateParams);
        window->windowHandle_ = windowHandle;

        SetLastError(ERROR_SUCCESS);
        const LONG_PTR previousUserData = SetWindowLongPtrW(
            windowHandle,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(window));
        if (previousUserData == 0 && GetLastError() != ERROR_SUCCESS)
        {
            window->windowHandle_ = nullptr;
            return FALSE;
        }
    }

    if (window == nullptr)
    {
        return DefWindowProcW(windowHandle, message, wParam, lParam);
    }

    const LRESULT result = window->HandleMessage(message, wParam, lParam);

    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
        window->windowHandle_ = nullptr;
    }

    return result;
}

LRESULT CharacterWindow::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_ERASEBKGND:
        return 1;

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE)
        {
            if (consumeEscapeCallback_ && consumeEscapeCallback_()) return 0;
            if (!closeRequestedCallback_ || closeRequestedCallback_()) DestroyWindow(windowHandle_);
            return 0;
        }

        if (keyDownCallback_)
        {
            keyDownCallback_(static_cast<unsigned int>(wParam));
            return 0;
        }
        break;

    case WM_HOTKEY:
        if (hotKeyCallback_)
        {
            hotKeyCallback_(static_cast<int>(wParam));
            return 0;
        }
        break;

    case WM_NCHITTEST:
        if (clientHitTestCallback_)
        {
            POINT clientPosition{
                GET_X_LPARAM(lParam),
                GET_Y_LPARAM(lParam)};
            if (ScreenToClient(windowHandle_, &clientPosition))
            {
                return clientHitTestCallback_(clientPosition)
                    ? HTCLIENT
                    : HTTRANSPARENT;
            }
        }
        break;

    case WM_NCLBUTTONDBLCLK:
        if (wParam == HTCAPTION && doubleClickCallback_ && clientHitTestCallback_)
        {
            POINT clientPosition{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (ScreenToClient(windowHandle_, &clientPosition)
                && clientHitTestCallback_(clientPosition))
            {
                CancelPointerSequence();
                doubleClickCallback_(clientPosition);
                return 0;
            }
        }
        break;

    case WM_LBUTTONDBLCLK:
        if (doubleClickCallback_ && clientHitTestCallback_)
        {
            const POINT clientPosition{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (clientHitTestCallback_(clientPosition))
            {
                CancelPointerSequence();
                doubleClickCallback_(clientPosition);
                return 0;
            }
        }
        break;

    case WM_RBUTTONUP:
        if (!pointerSequenceActive_ && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0
            && rightClickCallback_ && clientHitTestCallback_
            && clientHitTestCallback_(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}))
        {
            rightClickCallback_();
        }
        return 0;

    case WM_CONTEXTMENU:
        // Only WM_RBUTTONUP toggles the tool menu; never dispatch the gesture twice.
        return 0;

    case WM_LBUTTONDOWN:
        if (pointerPressedCallback_)
        {
            pointerSequenceActive_ = true;
            pointerSequenceWindowMoved_ = false;
            pointerPressedClientPosition_ =
                POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (!GetWindowRect(windowHandle_, &pointerPressedWindowRectangle_))
            {
                pointerPressedWindowRectangle_ = {};
            }
            pointerPressedCallback_(
                *this,
                pointerPressedClientPosition_);
            if (pointerSequenceActive_
                && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0)
            {
                POINT releasedClientPosition{};
                if (GetCursorPos(&releasedClientPosition)
                    && ScreenToClient(windowHandle_, &releasedClientPosition))
                {
                    CompletePointerSequence(releasedClientPosition);
                }
                else
                {
                    CancelPointerSequence();
                }
            }
            return 0;
        }
        break;

    case WM_LBUTTONUP:
        if (pointerSequenceActive_)
        {
            CompletePointerSequence(
                POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            return 0;
        }
        break;

    case WM_NCLBUTTONUP:
        if (pointerSequenceActive_)
        {
            POINT releasedClientPosition{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (ScreenToClient(windowHandle_, &releasedClientPosition))
            {
                CompletePointerSequence(releasedClientPosition);
            }
            else
            {
                CancelPointerSequence();
            }
        }
        break;

    case WM_SIZE:
        if (resizeCallback_)
        {
            resizeCallback_(
                static_cast<unsigned int>(LOWORD(lParam)),
                static_cast<unsigned int>(HIWORD(lParam)));
        }
        return 0;

    case WM_MOVE:
        if (pointerSequenceActive_)
        {
            RECT currentWindowRectangle{};
            if (GetWindowRect(windowHandle_, &currentWindowRectangle)
                && (currentWindowRectangle.left
                        != pointerPressedWindowRectangle_.left
                    || currentWindowRectangle.top
                        != pointerPressedWindowRectangle_.top))
            {
                pointerSequenceWindowMoved_ = true;
            }
        }
        if (positionChangedCallback_)
        {
            positionChangedCallback_();
        }
        return 0;

    case WM_DISPLAYCHANGE:
        if (displayChangedCallback_)
        {
            displayChangedCallback_();
        }
        return 0;

    case WM_DPICHANGED:
    {
        const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_STYLE));
        if ((style & WS_CHILD) != 0)
        {
            // DesktopPresentation owns child coordinates and size.
            return 0;
        }

        RECT next = *reinterpret_cast<RECT*>(lParam);
        if (floatingWidthDip_ && floatingHeightDip_)
        {
            MONITORINFO monitor{sizeof(MONITORINFO)};
            if (GetMonitorInfoW(MonitorFromRect(&next, MONITOR_DEFAULTTONEAREST), &monitor))
                next = FloatingScaleGeometry::FitToWorkArea(next, monitor.rcWork,
                    static_cast<double>(floatingWidthDip_) * LOWORD(wParam) / USER_DEFAULT_SCREEN_DPI,
                    static_cast<double>(floatingHeightDip_) * HIWORD(wParam) / USER_DEFAULT_SCREEN_DPI);
        }
        SetWindowPos(
            windowHandle_,
            nullptr,
            next.left,
            next.top,
            next.right - next.left,
            next.bottom - next.top,
            SWP_NOACTIVATE | SWP_NOZORDER);
        return 0;
    }

    case WM_CLOSE:
        if (!closeRequestedCallback_ || closeRequestedCallback_()) DestroyWindow(windowHandle_);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(EXIT_SUCCESS);
        return 0;
    }

    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}
