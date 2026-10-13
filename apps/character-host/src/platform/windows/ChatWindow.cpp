#include "platform/windows/ChatWindow.h"

#include "platform/windows/CompanionUiPalette.h"
#include "platform/windows/FloatingToolStyle.h"
#include "platform/windows/FloatingToolDialog.h"

#include <CommCtrl.h>
#include <imm.h>

#include <algorithm>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsChatWindow";
constexpr wchar_t WindowTitle[] = L"与小棉聊聊";
constexpr wchar_t PlaceholderText[] = L"输入消息…";
constexpr wchar_t SendButtonText[] = L"发送";
constexpr wchar_t SendingButtonText[] = L"等待回复";
constexpr int InputControlId = 1002;
constexpr int SendButtonControlId = 1003;
constexpr UINT_PTR InputSubclassId = 1;
constexpr unsigned int InitialWidthDip = 560;
constexpr unsigned int InitialClientHeightDip = 208;
constexpr unsigned int MinimumWidthDip = 420;
constexpr unsigned int MinimumClientHeightDip = 180;
constexpr unsigned int WindowMarginDip = 20;
constexpr unsigned int StatusHeightDip = 34;
constexpr unsigned int StatusGapDip = 8;
constexpr unsigned int ComposerRadiusDip = 18;
constexpr unsigned int InputPaddingDip = 12;
constexpr unsigned int SendButtonWidthDip = 92;
constexpr unsigned int SendButtonHeightDip = 38;
constexpr unsigned int CharacterGapDip = 16;
constexpr LRESULT InputTextLimit = 4000;
constexpr WPARAM EditSelectionEndWParam = static_cast<WPARAM>(-1);
constexpr LPARAM EditSelectionEndLParam = static_cast<LPARAM>(-1);

[[noreturn]] void ThrowLastError(const char* stage)
{
    throw std::system_error(
        static_cast<int>(GetLastError()),
        std::system_category(),
        stage);
}

int ScaleDip(unsigned int valueDip, unsigned int dpi) noexcept
{
    return MulDiv(
        static_cast<int>(valueDip),
        static_cast<int>(dpi),
        USER_DEFAULT_SCREEN_DPI);
}

RECT ComposerRectangle(int widthPx, int heightPx, unsigned int dpi, bool hasStatus) noexcept
{
    const int margin = ScaleDip(WindowMarginDip, dpi);
    const int statusSpace = ScaleDip(StatusHeightDip + StatusGapDip, dpi);
    const int top = margin + ScaleDip(42, dpi);
    static_cast<void>(hasStatus); // Status and keyboard hints share a stable footer.
    return RECT{
        margin,
        top,
        std::max(margin + 1, widthPx - margin),
        std::max(top + 1, heightPx - margin - statusSpace)};
}

std::wstring TrimMessage(std::wstring message)
{
    const auto isWhitespace = [](wchar_t character)
    {
        return character == L' '
            || character == L'\t'
            || character == L'\r'
            || character == L'\n';
    };

    const auto first = std::find_if_not(message.begin(), message.end(), isWhitespace);
    if (first == message.end())
    {
        return {};
    }

    const auto last = std::find_if_not(message.rbegin(), message.rend(), isWhitespace).base();
    return std::wstring(first, last);
}

void FillRoundedRectangle(
    HDC deviceContext,
    const RECT& rectangle,
    int radius,
    COLORREF fillColor,
    COLORREF borderColor)
{
    const HBRUSH brush = CreateSolidBrush(fillColor);
    const HPEN pen = CreatePen(PS_SOLID, 1, borderColor);
    const HGDIOBJ previousBrush = SelectObject(deviceContext, brush);
    const HGDIOBJ previousPen = SelectObject(deviceContext, pen);
    RoundRect(
        deviceContext,
        rectangle.left,
        rectangle.top,
        rectangle.right,
        rectangle.bottom,
        radius,
        radius);
    SelectObject(deviceContext, previousPen);
    SelectObject(deviceContext, previousBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}
}

ChatWindow::~ChatWindow()
{
    Destroy();
}

void ChatWindow::Create(HINSTANCE instance)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("ChatWindow already owns an HWND.");
    }

    instance_ = instance;

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &ChatWindow::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = WindowClassName;

    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for ChatWindow failed");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        WindowClassName,
        WindowTitle,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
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
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "CreateWindowExW for ChatWindow failed");
    }

    PositionInitialWindow();
}

void ChatWindow::Destroy() noexcept
{
    submitCallback_ = {};

    if (inputEdit_ != nullptr && IsWindow(inputEdit_))
    {
        RemoveWindowSubclass(inputEdit_, &ChatWindow::InputSubclassProcedure, InputSubclassId);
    }
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }

    windowHandle_ = nullptr;
    inputEdit_ = nullptr;
    sendButton_ = nullptr;
    if (controlFont_ != nullptr)
    {
        DeleteObject(controlFont_);
    }
    if (backgroundBrush_ != nullptr)
    {
        DeleteObject(backgroundBrush_);
    }
    if (inputBrush_ != nullptr)
    {
        DeleteObject(inputBrush_);
    }
    controlFont_ = nullptr;
    if (headingFont_) DeleteObject(headingFont_);
    if (captionFont_) DeleteObject(captionFont_);
    headingFont_ = captionFont_ = nullptr;
    backgroundBrush_ = nullptr;
    inputBrush_ = nullptr;

    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }

    windowClassRegistered_ = false;
    instance_ = nullptr;
}

void ChatWindow::Toggle() noexcept
{
    IsVisible() ? Hide() : Show();
}

void ChatWindow::Show() noexcept
{
    if (confirmingExit_) return;
    if (windowHandle_ == nullptr)
    {
        return;
    }

    ShowWindow(windowHandle_, SW_SHOWNORMAL);
    SetForegroundWindow(windowHandle_);
    if (inputEdit_ != nullptr)
    {
        SetFocus(inputEdit_);
        SendMessageW(
            inputEdit_,
            EM_SETSEL,
            EditSelectionEndWParam,
            EditSelectionEndLParam);
    }
}

void ChatWindow::Hide() noexcept
{
    if (confirmingExit_) return;
    if (windowHandle_ != nullptr)
    {
        ShowWindow(windowHandle_, SW_HIDE);
    }
}

void ChatWindow::PositionNearRectangle(
    const RECT& anchorRectangle,
    const RECT& workRectangle,
    unsigned int targetDpi) noexcept
{
    if (windowHandle_ == nullptr
        || targetDpi == 0
        || anchorRectangle.right <= anchorRectangle.left
        || anchorRectangle.bottom <= anchorRectangle.top
        || workRectangle.right <= workRectangle.left
        || workRectangle.bottom <= workRectangle.top)
    {
        return;
    }

    RECT currentRectangle{};
    if (!GetWindowRect(windowHandle_, &currentRectangle))
    {
        return;
    }

    const unsigned int currentDpi = std::max(1U, GetDpiForWindow(windowHandle_));
    const int currentWidth = static_cast<int>(
        currentRectangle.right - currentRectangle.left);
    const int currentHeight = static_cast<int>(
        currentRectangle.bottom - currentRectangle.top);
    const int width = MulDiv(currentWidth, static_cast<int>(targetDpi), static_cast<int>(currentDpi));
    const int height = MulDiv(currentHeight, static_cast<int>(targetDpi), static_cast<int>(currentDpi));
    const int gap = ScaleDip(CharacterGapDip, targetDpi);

    const int workLeft = static_cast<int>(workRectangle.left);
    const int workTop = static_cast<int>(workRectangle.top);
    const int workRight = static_cast<int>(workRectangle.right);
    const int workBottom = static_cast<int>(workRectangle.bottom);
    const int anchorLeft = static_cast<int>(anchorRectangle.left);
    const int anchorTop = static_cast<int>(anchorRectangle.top);
    const int anchorRight = static_cast<int>(anchorRectangle.right);

    int left = anchorLeft - gap - width;
    if (left < workLeft)
    {
        left = anchorRight + gap;
    }
    left = std::clamp(left, workLeft, std::max(workLeft, workRight - width));
    const int preferredTop = anchorTop - (height / 4);
    const int top = std::clamp(
        preferredTop,
        workTop,
        std::max(workTop, workBottom - height));

    SetWindowPos(
        windowHandle_,
        nullptr,
        left,
        top,
        width,
        height,
        SWP_NOACTIVATE | SWP_NOZORDER);
}

void ChatWindow::SetSending(bool isSending) noexcept
{
    isSending_ = isSending;
    if (sendButton_ != nullptr)
    {
        SetWindowTextW(sendButton_, isSending ? SendingButtonText : SendButtonText);
        EnableWindow(sendButton_, isSending ? FALSE : TRUE);
        InvalidateRect(sendButton_, nullptr, TRUE);
    }
    if (isSending || !statusIsError_)
    {
        SetStatusMessage({}, false);
    }
}

void ChatWindow::AppendUserMessage(const std::wstring&)
{
    // ConversationCoordinator owns the real history. Compact Composer has no history surface.
}

void ChatWindow::AppendAssistantMessage(const std::wstring&)
{
    // Final replies are presented by ReplyBubbleWindow while the coordinator retains history.
}

void ChatWindow::AppendSystemMessage(const std::wstring& message)
{
    SetStatusMessage(message, true);
    Show();
}

void ChatWindow::SetSubmitCallback(SubmitCallback callback) noexcept
{
    submitCallback_ = std::move(callback);
}

bool ChatWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (windowHandle_ == nullptr
        || message.message != WM_KEYDOWN
        || (message.hwnd != windowHandle_ && !IsChild(windowHandle_, message.hwnd)))
    {
        return false;
    }

    if (confirmingExit_) return true;

    if (message.wParam == VK_ESCAPE)
    {
        Hide();
        return true;
    }

    if (message.hwnd != inputEdit_ || message.wParam != VK_RETURN)
    {
        return false;
    }

    const bool shiftPressed = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (shiftPressed || IsInputMethodComposing())
    {
        return false;
    }

    SubmitInput();
    return true;
}

bool ChatWindow::IsVisible() const noexcept
{
    return windowHandle_ != nullptr && IsWindowVisible(windowHandle_);
}

bool ChatWindow::ConfirmExit() noexcept
{
    if (confirmingExit_) return false;
    if (windowHandle_ == nullptr && inputEdit_ == nullptr) return true;

    confirmingExit_ = true;
    struct ConfirmationScope final
    {
        bool& active;
        ~ConfirmationScope() { active = false; }
    } confirmationScope{confirmingExit_};

    const HWND exitWindow = windowHandle_;
    const HWND exitInput = inputEdit_;
    DWORD selectionStart = 0, selectionEnd = 0;
    LRESULT firstVisibleLine = 0;

    auto controlsValid = [&]() noexcept
    {
        return exitWindow != nullptr && exitInput != nullptr
            && windowHandle_ == exitWindow && inputEdit_ == exitInput
            && IsWindow(exitWindow) && IsWindow(exitInput);
    };
    auto captureViewport = [&]() noexcept
    {
        if (!controlsValid()) return false;
        DWORD start = MAXDWORD, end = MAXDWORD;
        SendMessageW(exitInput, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
        const LRESULT line = SendMessageW(exitInput, EM_GETFIRSTVISIBLELINE, 0, 0);
        if (start == MAXDWORD || end == MAXDWORD || line < 0) return false;
        selectionStart = start;
        selectionEnd = end;
        firstVisibleLine = line;
        return true;
    };
    auto revealDraft = [&]() noexcept
    {
        if (!controlsValid()) return false;
        // Show() intentionally selects the end during ordinary use. Exit
        // recovery shows the same editor without changing its selection.
        ShowWindow(exitWindow, SW_SHOWNORMAL);
        SetForegroundWindow(exitWindow);
        SetFocus(exitInput);
        SendMessageW(exitInput, EM_SETSEL, selectionStart, static_cast<LPARAM>(selectionEnd));
        const LRESULT currentLine = SendMessageW(exitInput, EM_GETFIRSTVISIBLELINE, 0, 0);
        if (currentLine < 0) return false;
        SendMessageW(exitInput, EM_LINESCROLL, 0, firstVisibleLine - currentLine);
        DWORD start = MAXDWORD, end = MAXDWORD;
        SendMessageW(exitInput, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
        return controlsValid() && IsWindowVisible(exitWindow) && GetFocus() == exitInput
            && start == selectionStart && end == selectionEnd
            && SendMessageW(exitInput, EM_GETFIRSTVISIBLELINE, 0, 0) == firstVisibleLine;
    };
    auto readDraft = [&](std::wstring& draft)
    {
        if (!controlsValid()) return false;
        SetLastError(ERROR_SUCCESS);
        const int length = GetWindowTextLengthW(exitInput);
        if (length < 0 || (length == 0 && GetLastError() != ERROR_SUCCESS)) return false;
        std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
        SetLastError(ERROR_SUCCESS);
        const int copied = GetWindowTextW(exitInput, text.data(), length + 1);
        if (copied != length || (copied == 0 && GetLastError() != ERROR_SUCCESS)
            || !controlsValid() || GetWindowTextLengthW(exitInput) != length) return false;
        text.resize(static_cast<std::size_t>(copied));
        draft = std::move(text);
        return true;
    };
    auto restoreDraft = [&](bool useLatestViewport) noexcept
    {
        if (useLatestViewport) static_cast<void>(captureViewport());
        static_cast<void>(revealDraft());
    };

    try
    {
        if (!captureViewport()) return false;
        const std::uint64_t revision = draftRevision_;
        std::wstring draft;
        if (!readDraft(draft)) { restoreDraft(true); return false; }
        if (IsInputMethodComposing()) { restoreDraft(false); return false; }
        if (draft.empty() && revision == draftRevision_) return true;

        if (!revealDraft()) { restoreDraft(false); return false; }
        if (revision != draftRevision_ || IsInputMethodComposing())
        {
            restoreDraft(true);
            return false;
        }

        const int answer = FloatingToolDialog::Show(exitWindow,
            L"聊天框里还有未发送的内容，退出后将丢弃。\n\n仍要退出小棉吗？",
            L"退出小棉", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
        std::wstring latestDraft;
        const bool sameText = readDraft(latestDraft) && latestDraft == draft;
        const bool unchanged = sameText && revision == draftRevision_ && !IsInputMethodComposing();
        if (answer == IDYES && unchanged) return true;

        // A modal callback can update the editor. Preserve that latest body and
        // caret rather than writing the old snapshot back into the control.
        restoreDraft(!sameText);
        return false;
    }
    catch (...)
    {
        restoreDraft(true);
        return false;
    }
}

LRESULT CALLBACK ChatWindow::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    ChatWindow* window = reinterpret_cast<ChatWindow*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));

    if (message == WM_NCCREATE)
    {
        const auto* createStructure = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<ChatWindow*>(createStructure->lpCreateParams);
        window->windowHandle_ = windowHandle;
        SetWindowLongPtrW(
            windowHandle,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(window));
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

LRESULT ChatWindow::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        try
        {
            CreateControls();
            return 0;
        }
        catch (...)
        {
            return -1;
        }

    case WM_SIZE:
        LayoutControls(
            static_cast<int>(LOWORD(lParam)),
            static_cast<int>(HIWORD(lParam)));
        return 0;

    case WM_GETMINMAXINFO:
    {
        const unsigned int dpi = GetDpiForWindow(windowHandle_);
        auto* minMax = reinterpret_cast<MINMAXINFO*>(lParam);
        RECT minimum{
            0,
            0,
            ScaleDip(MinimumWidthDip, dpi),
            ScaleDip(MinimumClientHeightDip, dpi)};
        const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_STYLE));
        const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE));
        AdjustWindowRectExForDpi(&minimum, style, FALSE, exStyle, dpi);
        minMax->ptMinTrackSize.x = minimum.right - minimum.left;
        minMax->ptMinTrackSize.y = minimum.bottom - minimum.top;
        return 0;
    }

    case WM_DPICHANGED:
    {
        const auto* suggestedRectangle = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(
            windowHandle_,
            nullptr,
            suggestedRectangle->left,
            suggestedRectangle->top,
            suggestedRectangle->right - suggestedRectangle->left,
            suggestedRectangle->bottom - suggestedRectangle->top,
            SWP_NOACTIVATE | SWP_NOZORDER);
        RecreateUiResources();
        return 0;
    }

    case WM_COMMAND:
        if (LOWORD(wParam) == SendButtonControlId && HIWORD(wParam) == BN_CLICKED)
        {
            SubmitInput();
            return 0;
        }
        if (LOWORD(wParam) == InputControlId && HIWORD(wParam) == EN_CHANGE)
        {
            ++draftRevision_;
            if (statusIsError_ && !confirmingExit_)
            {
                SetStatusMessage({}, false);
            }
            UpdateInputViewport();
            InvalidateRect(inputEdit_, nullptr, TRUE);
        }
        break;

    case WM_CTLCOLOREDIT:
    {
        const HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetTextColor(deviceContext, CompanionUiPalette::Text);
        SetBkColor(deviceContext, RuntimeUiTheme::Field);
        return reinterpret_cast<LRESULT>(inputBrush_);
    }

    case WM_DRAWITEM:
        if (wParam == SendButtonControlId)
        {
            DrawSendButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
            return TRUE;
        }
        break;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
        PaintWindow();
        return 0;

    case WM_PRINTCLIENT:
        PaintWindow(reinterpret_cast<HDC>(wParam));
        return 0;

    case WM_CLOSE:
        Hide();
        return 0;
    }

    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void ChatWindow::CreateControls()
{
    inputEdit_ = CreateWindowExW(
        0,
        L"EDIT",
        L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL
            | ES_LEFT | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
        0,
        0,
        1,
        1,
        windowHandle_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(InputControlId)),
        instance_,
        nullptr);

    sendButton_ = CreateWindowExW(
        0,
        L"BUTTON",
        SendButtonText,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        0,
        0,
        1,
        1,
        windowHandle_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(SendButtonControlId)),
        instance_,
        nullptr);

    if (inputEdit_ == nullptr || sendButton_ == nullptr)
    {
        ThrowLastError("CreateWindowExW for ChatWindow control failed");
    }
    if (!SetWindowSubclass(
            inputEdit_,
            &ChatWindow::InputSubclassProcedure,
            InputSubclassId,
            reinterpret_cast<DWORD_PTR>(this)))
    {
        ThrowLastError("SetWindowSubclass for ChatWindow input failed");
    }

    RecreateUiResources();
    SendMessageW(inputEdit_, EM_SETLIMITTEXT, InputTextLimit, 0);
}

void ChatWindow::LayoutControls(int widthPx, int heightPx) noexcept
{
    if (inputEdit_ == nullptr || sendButton_ == nullptr)
    {
        return;
    }

    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    const RECT composer = ComposerRectangle(widthPx, heightPx, dpi, !statusMessage_.empty());
    const int padding = ScaleDip(InputPaddingDip, dpi);
    const int buttonWidth = ScaleDip(SendButtonWidthDip, dpi);
    const int buttonHeight = ScaleDip(SendButtonHeightDip, dpi);
    const int composerHeight = static_cast<int>(composer.bottom - composer.top);
    const int verticalPadding = std::min(padding, std::max(0, (composerHeight - buttonHeight) / 2));
    const int buttonLeft = static_cast<int>(composer.right) - padding - buttonWidth;
    const int buttonTop = static_cast<int>(composer.bottom) - verticalPadding - buttonHeight;
    const int inputWidth = std::max(1, buttonLeft - padding - (static_cast<int>(composer.left) + padding));

    MoveWindow(
        inputEdit_,
        composer.left + padding,
        composer.top + verticalPadding,
        inputWidth,
        std::max(1, composerHeight - (verticalPadding * 2)),
        TRUE);
    MoveWindow(sendButton_, buttonLeft, buttonTop, buttonWidth, buttonHeight, TRUE);

    UpdateInputViewport();
    InvalidateRect(windowHandle_, nullptr, TRUE);
}

void ChatWindow::UpdateInputViewport() noexcept
{
    if (inputEdit_ == nullptr) return;

    RECT inputRectangle{};
    GetClientRect(inputEdit_, &inputRectangle);
    const int horizontalPadding = ScaleDip(3, GetDpiForWindow(windowHandle_));
    inputRectangle.left += horizontalPadding;
    inputRectangle.right -= horizontalPadding;
    SendMessageW(inputEdit_, EM_SETRECTNP, 0, reinterpret_cast<LPARAM>(&inputRectangle));

    const HDC deviceContext = GetDC(inputEdit_);
    const HGDIOBJ previousFont = SelectObject(deviceContext, controlFont_);
    TEXTMETRICW metrics{};
    GetTextMetricsW(deviceContext, &metrics);
    SelectObject(deviceContext, previousFont);
    ReleaseDC(inputEdit_, deviceContext);
    const LONG visibleLines = std::max(1L, (inputRectangle.bottom - inputRectangle.top) / std::max(1L, metrics.tmHeight));
    const LRESULT lineCount = SendMessageW(inputEdit_, EM_GETLINECOUNT, 0, 0);
    ShowScrollBar(inputEdit_, SB_VERT, lineCount > visibleLines);

    // Showing or hiding the scrollbar changes the available wrapping width.
    GetClientRect(inputEdit_, &inputRectangle);
    inputRectangle.left += horizontalPadding;
    inputRectangle.right -= horizontalPadding;
    SendMessageW(inputEdit_, EM_SETRECTNP, 0, reinterpret_cast<LPARAM>(&inputRectangle));
}

void ChatWindow::PositionInitialWindow()
{
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    RECT windowRectangle{
        0,
        0,
        ScaleDip(InitialWidthDip, dpi),
        ScaleDip(InitialClientHeightDip, dpi)};
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_STYLE));
    const DWORD extendedStyle = static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE));
    if (!AdjustWindowRectExForDpi(&windowRectangle, style, FALSE, extendedStyle, dpi))
    {
        ThrowLastError("AdjustWindowRectExForDpi for ChatWindow failed");
    }

    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    const HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (!GetMonitorInfoW(monitor, &monitorInfo))
    {
        ThrowLastError("GetMonitorInfoW for ChatWindow failed");
    }

    const int width = windowRectangle.right - windowRectangle.left;
    const int height = windowRectangle.bottom - windowRectangle.top;
    const int margin = ScaleDip(WindowMarginDip, dpi);
    SetWindowPos(
        windowHandle_,
        HWND_TOPMOST,
        monitorInfo.rcWork.right - width - margin,
        monitorInfo.rcWork.bottom - height - margin,
        width,
        height,
        SWP_NOACTIVATE | SWP_HIDEWINDOW);
}

void ChatWindow::SubmitInput() noexcept
{
    if (confirmingExit_) return;
    if (inputEdit_ == nullptr || !submitCallback_)
    {
        return;
    }
    if (isSending_)
    {
        SetStatusMessage(L"小棉还在想上一句话。", true);
        return;
    }

    try
    {
        const int textLength = GetWindowTextLengthW(inputEdit_);
        if (textLength <= 0)
        {
            SetStatusMessage(L"先写点什么吧。", true);
            return;
        }

        std::vector<wchar_t> textBuffer(static_cast<std::size_t>(textLength) + 1);
        GetWindowTextW(inputEdit_, textBuffer.data(), static_cast<int>(textBuffer.size()));
        std::wstring message = TrimMessage(std::wstring(textBuffer.data()));
        if (message.empty())
        {
            SetStatusMessage(L"先写点什么吧。", true);
            return;
        }

        if (!submitCallback_(std::move(message)))
        {
            SetStatusMessage(L"暂时没能发送，请稍后再试。", true);
            return;
        }

        SetWindowTextW(inputEdit_, L"");
        UpdateInputViewport();
        SetStatusMessage({}, false);
        Hide();
    }
    catch (...)
    {
        SetSending(false);
        SetStatusMessage(L"消息发送失败，请稍后再试。", true);
        Show();
        OutputDebugStringW(L"ChatWindow submit callback failed.\n");
    }
}

void ChatWindow::PaintWindow(HDC targetDeviceContext) noexcept
{
    PAINTSTRUCT paint{};
    const HDC deviceContext = targetDeviceContext != nullptr
        ? targetDeviceContext : BeginPaint(windowHandle_, &paint);
    RECT clientRectangle{};
    GetClientRect(windowHandle_, &clientRectangle);
    FillRect(deviceContext, &clientRectangle, backgroundBrush_);

    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    const int margin = ScaleDip(WindowMarginDip, dpi);
    const HGDIOBJ originalFont = SelectObject(deviceContext, headingFont_ ? headingFont_ : controlFont_);
    SetBkMode(deviceContext, TRANSPARENT);
    SetTextColor(deviceContext, CompanionUiPalette::Text);
    RECT heading{margin, ScaleDip(15, dpi), clientRectangle.right - margin, ScaleDip(42, dpi)};
    DrawTextW(deviceContext, L"和小棉聊聊", -1, &heading, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(deviceContext, captionFont_ ? captionFont_ : controlFont_);
    SetTextColor(deviceContext, CompanionUiPalette::MutedText);
    RECT subtitle{margin, ScaleDip(42, dpi), clientRectangle.right - margin, ScaleDip(61, dpi)};
    DrawTextW(deviceContext, isSending_ ? L"小棉正在想你的上一句话" : L"从一句话开始，慢慢聊。", -1, &subtitle,
        DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(deviceContext, originalFont);
    const RECT composerRectangle = ComposerRectangle(
        static_cast<int>(clientRectangle.right),
        static_cast<int>(clientRectangle.bottom),
        dpi,
        !statusMessage_.empty());
    FillRoundedRectangle(
        deviceContext,
        composerRectangle,
        ScaleDip(ComposerRadiusDip, dpi),
        RuntimeUiTheme::Field,
        GetFocus() == inputEdit_ ? RuntimeUiTheme::BorderFocused : CompanionUiPalette::Border);

    {
        const HGDIOBJ previousFont = SelectObject(deviceContext, captionFont_ ? captionFont_ : controlFont_);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(
            deviceContext,
            statusIsError_ ? CompanionUiPalette::ErrorText : CompanionUiPalette::MutedText);
        RECT statusRectangle{
            margin + ScaleDip(2, dpi),
            composerRectangle.bottom + ScaleDip(StatusGapDip, dpi),
            clientRectangle.right - margin - ScaleDip(2, dpi),
            clientRectangle.bottom - margin};
        DrawTextW(
            deviceContext,
            statusMessage_.empty() ? L"Enter 发送   ·   Shift + Enter 换行   ·   Esc 暂时收起" : statusMessage_.c_str(),
            -1,
            &statusRectangle,
            DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(deviceContext, previousFont);
    }

    if (targetDeviceContext == nullptr) EndPaint(windowHandle_, &paint);
}

void ChatWindow::DrawSendButton(const DRAWITEMSTRUCT& drawItem) noexcept
{
    RuntimeUiTheme::DrawButton(drawItem, RuntimeUiTheme::ButtonRole::Primary);
}

void ChatWindow::RecreateUiResources() noexcept
{
    if (controlFont_ != nullptr)
    {
        DeleteObject(controlFont_);
    }
    if (headingFont_) DeleteObject(headingFont_);
    if (captionFont_) DeleteObject(captionFont_);
    if (backgroundBrush_ != nullptr)
    {
        DeleteObject(backgroundBrush_);
    }
    if (inputBrush_ != nullptr)
    {
        DeleteObject(inputBrush_);
    }

    const unsigned int dpi = windowHandle_ != nullptr
        ? GetDpiForWindow(windowHandle_)
        : USER_DEFAULT_SCREEN_DPI;
    controlFont_ = CreateFontW(
        -ScaleDip(14, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    headingFont_ = FloatingToolStyle::Font(dpi, 18, FW_SEMIBOLD);
    captionFont_ = FloatingToolStyle::Font(dpi, 11);
    backgroundBrush_ = CreateSolidBrush(CompanionUiPalette::Background);
    inputBrush_ = CreateSolidBrush(RuntimeUiTheme::Field);

    if (inputEdit_ != nullptr)
    {
        SendMessageW(inputEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(controlFont_), TRUE);
    }
    if (sendButton_ != nullptr)
    {
        SendMessageW(sendButton_, WM_SETFONT, reinterpret_cast<WPARAM>(controlFont_), TRUE);
    }
    if (windowHandle_ != nullptr)
    {
        RECT clientRectangle{};
        GetClientRect(windowHandle_, &clientRectangle);
        LayoutControls(static_cast<int>(clientRectangle.right), static_cast<int>(clientRectangle.bottom));
    }
}

void ChatWindow::SetStatusMessage(std::wstring message, bool isError) noexcept
{
    const bool hadStatus = !statusMessage_.empty();
    statusMessage_ = std::move(message);
    statusIsError_ = isError && !statusMessage_.empty();
    if (windowHandle_ != nullptr)
    {
        if (hadStatus != !statusMessage_.empty())
        {
            RECT clientRectangle{};
            GetClientRect(windowHandle_, &clientRectangle);
            LayoutControls(static_cast<int>(clientRectangle.right), static_cast<int>(clientRectangle.bottom));
        }
        InvalidateRect(windowHandle_, nullptr, FALSE);
    }
}

bool ChatWindow::IsInputMethodComposing() const noexcept
{
    if (inputEdit_ == nullptr || imeComposing_)
    {
        return imeComposing_;
    }

    const HIMC inputContext = ImmGetContext(inputEdit_);
    if (inputContext == nullptr)
    {
        return false;
    }

    const LONG compositionLength = ImmGetCompositionStringW(
        inputContext,
        GCS_COMPSTR,
        nullptr,
        0);
    const DWORD candidateBytes = ImmGetCandidateListW(inputContext, 0, nullptr, 0);
    ImmReleaseContext(inputEdit_, inputContext);
    return compositionLength > 0 || candidateBytes > 0;
}

LRESULT CALLBACK ChatWindow::InputSubclassProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR subclassId,
    DWORD_PTR referenceData)
{
    auto* window = reinterpret_cast<ChatWindow*>(referenceData);
    if (window != nullptr)
    {
        if (message == WM_IME_STARTCOMPOSITION || message == WM_IME_ENDCOMPOSITION
            || message == WM_IME_COMPOSITION
            || (message == WM_IME_NOTIFY && (wParam == IMN_OPENCANDIDATE
                || wParam == IMN_CHANGECANDIDATE || wParam == IMN_CLOSECANDIDATE)))
            ++window->draftRevision_;
        if (message == WM_IME_STARTCOMPOSITION)
        {
            window->imeComposing_ = true;
        }
        else if (message == WM_IME_ENDCOMPOSITION)
        {
            window->imeComposing_ = false;
        }
        else if (message == WM_SETFOCUS || message == WM_KILLFOCUS)
        {
            InvalidateRect(window->windowHandle_, nullptr, FALSE);
        }
    }

    const LRESULT result = DefSubclassProc(windowHandle, message, wParam, lParam);
    if (window != nullptr && ((message == WM_SETTEXT && result != FALSE) || message == EM_REPLACESEL))
        ++window->draftRevision_;
    if (window != nullptr
        && (message == WM_PAINT || message == WM_PRINTCLIENT)
        && GetWindowTextLengthW(windowHandle) == 0)
    {
        const HDC deviceContext = message == WM_PRINTCLIENT
            ? reinterpret_cast<HDC>(wParam) : GetDC(windowHandle);
        RECT textRectangle{};
        GetClientRect(windowHandle, &textRectangle);
        const int inset = ScaleDip(3, GetDpiForWindow(windowHandle));
        textRectangle.left += inset;
        textRectangle.top += inset;
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, CompanionUiPalette::MutedText);
        const HGDIOBJ previousFont = SelectObject(deviceContext, window->controlFont_);
        DrawTextW(
            deviceContext,
            PlaceholderText,
            -1,
            &textRectangle,
            DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(deviceContext, previousFont);
        if (message != WM_PRINTCLIENT) ReleaseDC(windowHandle, deviceContext);
    }

    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(windowHandle, &ChatWindow::InputSubclassProcedure, subclassId);
    }
    return result;
}
