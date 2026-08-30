#include "platform/windows/ChatWindow.h"

#include <imm.h>

#include <algorithm>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsChatWindow";
constexpr wchar_t WindowTitle[] = L"与小绵聊天";
constexpr wchar_t SendButtonText[] = L"发送";
constexpr int HistoryControlId = 1001;
constexpr int InputControlId = 1002;
constexpr int SendButtonControlId = 1003;
constexpr unsigned int InitialWidthDip = 520;
constexpr unsigned int InitialHeightDip = 620;
constexpr unsigned int WindowMarginDip = 24;
constexpr unsigned int ControlGapDip = 10;
constexpr unsigned int InputHeightDip = 118;
constexpr unsigned int SendButtonWidthDip = 82;
constexpr unsigned int SendButtonHeightDip = 34;
constexpr LRESULT InputTextLimit = 4000;
constexpr LRESULT HistoryTextLimit = 1'000'000;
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

std::wstring NormalizeEditLineEndings(std::wstring_view text)
{
    std::wstring normalized;
    normalized.reserve(text.size());

    for (std::size_t index = 0; index < text.size(); ++index)
    {
        const wchar_t character = text[index];
        if (character == L'\r')
        {
            normalized += L"\r\n";
            if (index + 1 < text.size() && text[index + 1] == L'\n')
            {
                ++index;
            }
            continue;
        }
        if (character == L'\n')
        {
            normalized += L"\r\n";
            continue;
        }
        normalized.push_back(character);
    }

    return normalized;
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
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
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
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX,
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

    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }

    windowHandle_ = nullptr;
    historyEdit_ = nullptr;
    inputEdit_ = nullptr;
    sendButton_ = nullptr;
    controlFont_ = nullptr;

    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }

    windowClassRegistered_ = false;
    instance_ = nullptr;
}

void ChatWindow::Toggle() noexcept
{
    if (IsVisible())
    {
        Hide();
        return;
    }

    Show();
}

void ChatWindow::Show() noexcept
{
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
    if (windowHandle_ != nullptr)
    {
        ShowWindow(windowHandle_, SW_HIDE);
    }
}

void ChatWindow::SetSending(bool isSending) noexcept
{
    isSending_ = isSending;
    if (sendButton_ != nullptr)
    {
        EnableWindow(sendButton_, isSending ? FALSE : TRUE);
    }
}

void ChatWindow::AppendUserMessage(const std::wstring& message)
{
    AppendHistoryLine(L"你", message);
}

void ChatWindow::AppendAssistantMessage(const std::wstring& message)
{
    AppendHistoryLine(L"小绵", message);
}

void ChatWindow::AppendSystemMessage(const std::wstring& message)
{
    AppendHistoryLine(L"系统", message);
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
        return 0;
    }

    case WM_COMMAND:
        if (LOWORD(wParam) == SendButtonControlId && HIWORD(wParam) == BN_CLICKED)
        {
            SubmitInput();
            return 0;
        }
        break;

    case WM_CLOSE:
        Hide();
        return 0;
    }

    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void ChatWindow::CreateControls()
{
    historyEdit_ = CreateWindowExW(
        WS_EX_CLIENTEDGE,
        L"EDIT",
        L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL
            | ES_LEFT | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
        0,
        0,
        1,
        1,
        windowHandle_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(HistoryControlId)),
        instance_,
        nullptr);

    inputEdit_ = CreateWindowExW(
        WS_EX_CLIENTEDGE,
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
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0,
        0,
        1,
        1,
        windowHandle_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(SendButtonControlId)),
        instance_,
        nullptr);

    if (historyEdit_ == nullptr || inputEdit_ == nullptr || sendButton_ == nullptr)
    {
        ThrowLastError("CreateWindowExW for ChatWindow control failed");
    }

    controlFont_ = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    SendMessageW(historyEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(controlFont_), TRUE);
    SendMessageW(inputEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(controlFont_), TRUE);
    SendMessageW(sendButton_, WM_SETFONT, reinterpret_cast<WPARAM>(controlFont_), TRUE);
    SendMessageW(inputEdit_, EM_SETLIMITTEXT, InputTextLimit, 0);
    SendMessageW(historyEdit_, EM_SETLIMITTEXT, HistoryTextLimit, 0);
}

void ChatWindow::LayoutControls(int widthPx, int heightPx) noexcept
{
    if (historyEdit_ == nullptr || inputEdit_ == nullptr || sendButton_ == nullptr)
    {
        return;
    }

    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    const int margin = ScaleDip(WindowMarginDip, dpi);
    const int gap = ScaleDip(ControlGapDip, dpi);
    const int inputHeight = ScaleDip(InputHeightDip, dpi);
    const int buttonWidth = ScaleDip(SendButtonWidthDip, dpi);
    const int buttonHeight = ScaleDip(SendButtonHeightDip, dpi);
    const int contentWidth = std::max(1, widthPx - (margin * 2));
    const int historyHeight = std::max(
        1,
        heightPx - (margin * 2) - gap - inputHeight - gap - buttonHeight);
    const int inputTop = margin + historyHeight + gap;
    const int buttonTop = inputTop + inputHeight + gap;

    MoveWindow(historyEdit_, margin, margin, contentWidth, historyHeight, TRUE);
    MoveWindow(inputEdit_, margin, inputTop, contentWidth, inputHeight, TRUE);
    MoveWindow(
        sendButton_,
        margin + contentWidth - buttonWidth,
        buttonTop,
        buttonWidth,
        buttonHeight,
        TRUE);
}

void ChatWindow::PositionInitialWindow()
{
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    RECT windowRectangle{
        0,
        0,
        ScaleDip(InitialWidthDip, dpi),
        ScaleDip(InitialHeightDip, dpi)};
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
    if (isSending_ || inputEdit_ == nullptr || !submitCallback_)
    {
        return;
    }

    try
    {
        const int textLength = GetWindowTextLengthW(inputEdit_);
        if (textLength <= 0)
        {
            return;
        }

        std::vector<wchar_t> textBuffer(static_cast<std::size_t>(textLength) + 1);
        GetWindowTextW(inputEdit_, textBuffer.data(), static_cast<int>(textBuffer.size()));
        std::wstring message = TrimMessage(std::wstring(textBuffer.data()));
        if (message.empty())
        {
            return;
        }

        if (submitCallback_(std::move(message)))
        {
            SetWindowTextW(inputEdit_, L"");
        }
    }
    catch (...)
    {
        SetSending(false);
        try
        {
            AppendSystemMessage(L"消息发送失败。");
        }
        catch (...)
        {
            OutputDebugStringW(L"ChatWindow could not display a submit error.\n");
        }
    }
}

void ChatWindow::AppendHistoryLine(
    const std::wstring& speaker,
    const std::wstring& message)
{
    if (historyEdit_ == nullptr)
    {
        return;
    }

    std::wstring line;
    if (GetWindowTextLengthW(historyEdit_) > 0)
    {
        line += L"\r\n\r\n";
    }
    line += L"[";
    line += speaker;
    line += L"] ";
    line += NormalizeEditLineEndings(message);

    SendMessageW(
        historyEdit_,
        EM_SETSEL,
        EditSelectionEndWParam,
        EditSelectionEndLParam);
    SendMessageW(
        historyEdit_,
        EM_REPLACESEL,
        FALSE,
        reinterpret_cast<LPARAM>(line.c_str()));
    SendMessageW(historyEdit_, EM_SCROLLCARET, 0, 0);
}

bool ChatWindow::IsInputMethodComposing() const noexcept
{
    if (inputEdit_ == nullptr)
    {
        return false;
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
    ImmReleaseContext(inputEdit_, inputContext);
    return compositionLength > 0;
}
