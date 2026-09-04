#include "platform/windows/DataManagementWindow.h"

#include "platform/windows/DesktopPresentationDebugLog.h"
#include "platform/windows/RuntimeUiTheme.h"

#include <ShObjIdl.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cwchar>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsDataManagementWindow";
constexpr wchar_t WindowTitle[] = L"AI Friends 数据管理";
constexpr int InitialClientWidthDip = 560;
constexpr int InitialClientHeightDip = 500;
constexpr int MarginDip = 24;

constexpr int OpenFolderButtonId = 101;
constexpr int ExportButtonId = 102;
constexpr int ClearConversationButtonId = 103;
constexpr int ClearMemoryButtonId = 104;
constexpr int ResetButtonId = 105;
constexpr int CloseButtonId = 106;

int Dip(int value, unsigned int dpi) noexcept
{
    return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

void ThrowLastError(const char* stage)
{
    throw std::system_error(
        static_cast<int>(GetLastError()), std::system_category(), stage);
}

HWND CreateControl(
    HINSTANCE instance,
    HWND parent,
    const wchar_t* className,
    const wchar_t* text,
    DWORD style,
    int id = 0)
{
    HWND control = CreateWindowExW(
        0,
        className,
        text,
        WS_CHILD | WS_VISIBLE | style,
        0,
        0,
        1,
        1,
        parent,
        id == 0 ? nullptr : reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        instance,
        nullptr);
    if (control == nullptr)
    {
        ThrowLastError("CreateWindowExW for Data Management control failed");
    }
    return control;
}

BOOL CALLBACK SetChildFont(HWND child, LPARAM font) noexcept
{
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
    return TRUE;
}

std::filesystem::path SelectExportParent(HWND owner, HRESULT& selectionResult)
{
    IFileOpenDialog* dialog = nullptr;
    HRESULT result = CoCreateInstance(
        CLSID_FileOpenDialog,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&dialog));
    if (FAILED(result) || dialog == nullptr)
    {
        selectionResult = result;
        return {};
    }

    FILEOPENDIALOGOPTIONS options{};
    result = dialog->GetOptions(&options);
    if (SUCCEEDED(result))
    {
        result = dialog->SetOptions(
            options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    }
    if (SUCCEEDED(result))
    {
        result = dialog->SetTitle(L"选择 AI Friends 数据导出位置");
    }
    if (SUCCEEDED(result))
    {
        result = dialog->Show(owner);
    }
    if (FAILED(result))
    {
        dialog->Release();
        selectionResult = result;
        return {};
    }

    IShellItem* item = nullptr;
    result = dialog->GetResult(&item);
    dialog->Release();
    if (FAILED(result) || item == nullptr)
    {
        selectionResult = result;
        return {};
    }
    PWSTR selectedPath = nullptr;
    result = item->GetDisplayName(SIGDN_FILESYSPATH, &selectedPath);
    item->Release();
    if (FAILED(result) || selectedPath == nullptr)
    {
        if (selectedPath != nullptr)
        {
            CoTaskMemFree(selectedPath);
        }
        selectionResult = result;
        return {};
    }
    std::filesystem::path path(selectedPath);
    CoTaskMemFree(selectedPath);
    selectionResult = S_OK;
    return path;
}

std::filesystem::path CreateUniqueExportPath(
    const std::filesystem::path& parent,
    std::error_code& error) noexcept
{
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t name[80]{};
    swprintf_s(
        name,
        _countof(name),
        L"AI Friends Data %04u-%02u-%02u %02u%02u%02u",
        time.wYear,
        time.wMonth,
        time.wDay,
        time.wHour,
        time.wMinute,
        time.wSecond);
    std::filesystem::path candidate = parent / name;
    for (unsigned int suffix = 2;
         std::filesystem::exists(candidate, error) && !error;
         ++suffix)
    {
        candidate = parent / (std::wstring(name) + L" ("
            + std::to_wstring(suffix) + L")");
    }
    return error ? std::filesystem::path{} : candidate;
}
}

DataManagementWindow::~DataManagementWindow()
{
    Destroy();
}

void DataManagementWindow::Create(HINSTANCE instance)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("Data Management Window already owns an HWND.");
    }
    instance_ = instance;
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &DataManagementWindow::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for Data Management Window failed");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        WindowClassName,
        WindowTitle,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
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
            "CreateWindowExW for Data Management Window failed");
    }
    PositionInitialWindow();
}

void DataManagementWindow::Destroy() noexcept
{
    openFolderCallback_ = {};
    exportCallback_ = {};
    clearConversationCallback_ = {};
    clearMemoryCallback_ = {};
    resetCallback_ = {};
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;
    title_ = nullptr;
    description_ = nullptr;
    openFolderButton_ = nullptr;
    exportButton_ = nullptr;
    clearConversationButton_ = nullptr;
    clearMemoryButton_ = nullptr;
    resetButton_ = nullptr;
    credentialNote_ = nullptr;
    closeButton_ = nullptr;
    if (controlFont_ != nullptr) DeleteObject(controlFont_);
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (smallFont_ != nullptr) DeleteObject(smallFont_);
    if (iconFont_ != nullptr) DeleteObject(iconFont_);
    if (backgroundBrush_ != nullptr) DeleteObject(backgroundBrush_);
    if (surfaceBrush_ != nullptr) DeleteObject(surfaceBrush_);
    controlFont_ = nullptr;
    titleFont_ = nullptr;
    smallFont_ = nullptr;
    iconFont_ = nullptr;
    backgroundBrush_ = nullptr;
    surfaceBrush_ = nullptr;
    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
}

void DataManagementWindow::Show() noexcept
{
    if (windowHandle_ == nullptr)
    {
        return;
    }
    ShowWindow(windowHandle_, SW_SHOWNORMAL);
    SetForegroundWindow(windowHandle_);
}

void DataManagementWindow::Hide() noexcept
{
    if (windowHandle_ != nullptr)
    {
        ShowWindow(windowHandle_, SW_HIDE);
    }
}

bool DataManagementWindow::IsVisible() const noexcept
{
    return windowHandle_ != nullptr && IsWindowVisible(windowHandle_);
}

bool DataManagementWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible()
        || (message.hwnd != windowHandle_ && !IsChild(windowHandle_, message.hwnd)))
    {
        return false;
    }
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    {
        Hide();
        return true;
    }
    if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN)
    {
        return false;
    }
    MSG dialogMessage = message;
    return IsDialogMessageW(windowHandle_, &dialogMessage) != FALSE;
}

void DataManagementWindow::SetOpenFolderCallback(
    OpenFolderCallback callback) noexcept
{
    openFolderCallback_ = std::move(callback);
}

void DataManagementWindow::SetExportCallback(ExportCallback callback) noexcept
{
    exportCallback_ = std::move(callback);
}

void DataManagementWindow::SetClearConversationCallback(
    ClearCallback callback) noexcept
{
    clearConversationCallback_ = std::move(callback);
}

void DataManagementWindow::SetClearMemoryCallback(
    ClearCallback callback) noexcept
{
    clearMemoryCallback_ = std::move(callback);
}

void DataManagementWindow::SetResetCallback(ResetCallback callback) noexcept
{
    resetCallback_ = std::move(callback);
}

LRESULT CALLBACK DataManagementWindow::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    DataManagementWindow* window = reinterpret_cast<DataManagementWindow*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<DataManagementWindow*>(create->lpCreateParams);
        window->windowHandle_ = windowHandle;
        SetWindowLongPtrW(
            windowHandle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (window == nullptr)
    {
        return DefWindowProcW(windowHandle, message, wParam, lParam);
    }

    LRESULT result = 0;
    try
    {
        result = window->HandleMessage(message, wParam, lParam);
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Data Management Window callback failed.");
        result = message == WM_CREATE ? -1 : 0;
    }
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
        window->windowHandle_ = nullptr;
    }
    return result;
}

LRESULT DataManagementWindow::HandleMessage(
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        layoutDpi_ = GetDpiForWindow(windowHandle_);
        RuntimeUiTheme::SetLayoutDpi(windowHandle_, layoutDpi_);
        backgroundBrush_ = CreateSolidBrush(RuntimeUiTheme::Background);
        surfaceBrush_ = CreateSolidBrush(RuntimeUiTheme::Surface);
        if (backgroundBrush_ == nullptr || surfaceBrush_ == nullptr)
        {
            ThrowLastError("CreateSolidBrush for Data Management failed");
        }
        CreateControls();
        RecreateFonts(layoutDpi_);
        return 0;
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED)
        {
            LayoutControls(
                static_cast<int>(LOWORD(lParam)),
                static_cast<int>(HIWORD(lParam)));
            InvalidateRect(windowHandle_, nullptr, TRUE);
        }
        return 0;
    case WM_DPICHANGED:
    {
        layoutDpi_ = HIWORD(wParam);
        RuntimeUiTheme::SetLayoutDpi(windowHandle_, layoutDpi_);
        RecreateFonts(layoutDpi_);
        const auto* rectangle = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(
            windowHandle_,
            nullptr,
            rectangle->left,
            rectangle->top,
            rectangle->right - rectangle->left,
            rectangle->bottom - rectangle->top,
            SWP_NOACTIVATE | SWP_NOZORDER);
        return 0;
    }
    case WM_ERASEBKGND:
    {
        RECT client{};
        GetClientRect(windowHandle_, &client);
        FillRect(
            reinterpret_cast<HDC>(wParam),
            &client,
            backgroundBrush_ != nullptr
                ? backgroundBrush_
                : GetSysColorBrush(COLOR_WINDOW));
        return 1;
    }
    case WM_PAINT:
    {
        PAINTSTRUCT paint{};
        HDC deviceContext = BeginPaint(windowHandle_, &paint);
        Paint(deviceContext);
        EndPaint(windowHandle_, &paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(
            deviceContext,
            reinterpret_cast<HWND>(lParam) == credentialNote_
                || reinterpret_cast<HWND>(lParam) == description_
                ? RuntimeUiTheme::MutedText
                : RuntimeUiTheme::Text);
        return reinterpret_cast<LRESULT>(
            reinterpret_cast<HWND>(lParam) == title_
                || reinterpret_cast<HWND>(lParam) == description_
                ? backgroundBrush_
                : surfaceBrush_);
    }
    case WM_CTLCOLORBTN:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, RuntimeUiTheme::Text);
        return reinterpret_cast<LRESULT>(surfaceBrush_);
    }
    case WM_DRAWITEM:
        DrawOwnerDrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(wParam) != BN_CLICKED)
        {
            break;
        }
        switch (LOWORD(wParam))
        {
        case OpenFolderButtonId:
            if (!openFolderCallback_ || !openFolderCallback_())
            {
                MessageBoxW(
                    windowHandle_,
                    L"无法打开数据文件夹，请稍后重试。",
                    L"打开失败",
                    MB_OK | MB_ICONERROR);
            }
            return 0;
        case ExportButtonId: ExportData(); return 0;
        case ClearConversationButtonId: ClearConversationHistory(); return 0;
        case ClearMemoryButtonId: ClearLongTermMemory(); return 0;
        case ResetButtonId: ResetAiFriends(); return 0;
        case CloseButtonId: Hide(); return 0;
        default: break;
        }
        break;
    case WM_CLOSE:
        Hide();
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void DataManagementWindow::CreateControls()
{
    title_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"数据管理", SS_LEFT);
    description_ = CreateControl(
        instance_, windowHandle_, L"STATIC",
        L"查看、导出或清理保存在这台电脑上的 AI Friends 数据。",
        SS_LEFT);
    openFolderButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"打开数据文件夹",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, OpenFolderButtonId);
    exportButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"导出我的数据...",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ExportButtonId);
    clearConversationButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"清除最近对话",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ClearConversationButtonId);
    clearMemoryButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"清除长期记忆",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ClearMemoryButtonId);
    resetButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"重置 AI Friends",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ResetButtonId);
    credentialNote_ = CreateControl(
        instance_, windowHandle_, L"STATIC",
        L"重置不会删除保存在 Windows 凭据管理器中的 API Key；请在高级设置中单独清除。",
        SS_LEFT);
    closeButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"关闭",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, CloseButtonId);

    const std::array buttons{
        openFolderButton_,
        exportButton_,
        clearConversationButton_,
        clearMemoryButton_,
        resetButton_,
        closeButton_};
    for (HWND button : buttons)
    {
        RuntimeUiTheme::StyleOwnerDrawButton(button);
    }
}

void DataManagementWindow::LayoutControls(int width, int) noexcept
{
    if (title_ == nullptr)
    {
        return;
    }
    const unsigned int dpi = layoutDpi_;
    const int margin = Dip(MarginDip, dpi);
    const int contentWidth = std::max(1, width - margin * 2);
    MoveWindow(title_, margin, Dip(18, dpi), contentWidth, Dip(36, dpi), TRUE);
    MoveWindow(
        description_, margin, Dip(58, dpi), contentWidth, Dip(24, dpi), TRUE);
    cardRectangle_ = RECT{
        margin, Dip(94, dpi), margin + contentWidth, Dip(405, dpi)};

    const int buttonLeft = margin + Dip(20, dpi);
    const int buttonWidth = contentWidth - Dip(40, dpi);
    MoveWindow(
        openFolderButton_, buttonLeft, Dip(112, dpi), buttonWidth, Dip(42, dpi), TRUE);
    MoveWindow(
        exportButton_, buttonLeft, Dip(164, dpi), buttonWidth, Dip(42, dpi), TRUE);
    MoveWindow(
        clearConversationButton_, buttonLeft, Dip(224, dpi), buttonWidth, Dip(42, dpi), TRUE);
    MoveWindow(
        clearMemoryButton_, buttonLeft, Dip(276, dpi), buttonWidth, Dip(42, dpi), TRUE);
    MoveWindow(
        resetButton_, buttonLeft, Dip(328, dpi), buttonWidth, Dip(42, dpi), TRUE);
    MoveWindow(
        credentialNote_, buttonLeft, Dip(377, dpi), buttonWidth, Dip(42, dpi), TRUE);
    MoveWindow(
        closeButton_, width - margin - Dip(120, dpi), Dip(432, dpi),
        Dip(120, dpi), Dip(42, dpi), TRUE);
}

void DataManagementWindow::Paint(HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(windowHandle_, &client);
    RuntimeUiTheme::Fill(deviceContext, client, RuntimeUiTheme::Background);
    RuntimeUiTheme::DrawCard(deviceContext, cardRectangle_, layoutDpi_);
}

void DataManagementWindow::RecreateFonts(unsigned int dpi) noexcept
{
    if (controlFont_ != nullptr) DeleteObject(controlFont_);
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (smallFont_ != nullptr) DeleteObject(smallFont_);
    if (iconFont_ != nullptr) DeleteObject(iconFont_);
    controlFont_ = RuntimeUiTheme::CreateUiFont(dpi, 15, FW_NORMAL);
    titleFont_ = RuntimeUiTheme::CreateUiFont(dpi, 26, FW_SEMIBOLD);
    smallFont_ = RuntimeUiTheme::CreateUiFont(dpi, 13, FW_NORMAL);
    iconFont_ = RuntimeUiTheme::CreateIconFont(dpi, 15);
    EnumChildWindows(
        windowHandle_, SetChildFont, reinterpret_cast<LPARAM>(controlFont_));
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
    SendMessageW(
        description_, WM_SETFONT, reinterpret_cast<WPARAM>(smallFont_), TRUE);
    SendMessageW(
        credentialNote_, WM_SETFONT, reinterpret_cast<WPARAM>(smallFont_), TRUE);
}

void DataManagementWindow::PositionInitialWindow()
{
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    RECT rectangle{
        0,
        0,
        Dip(InitialClientWidthDip, dpi),
        Dip(InitialClientHeightDip, dpi)};
    const DWORD style = static_cast<DWORD>(
        GetWindowLongPtrW(windowHandle_, GWL_STYLE));
    const DWORD extendedStyle = static_cast<DWORD>(
        GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE));
    if (!AdjustWindowRectExForDpi(&rectangle, style, FALSE, extendedStyle, dpi))
    {
        ThrowLastError("AdjustWindowRectExForDpi for Data Management failed");
    }
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(
            MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY),
            &monitor))
    {
        ThrowLastError("GetMonitorInfoW for Data Management failed");
    }
    const int width = rectangle.right - rectangle.left;
    const int height = rectangle.bottom - rectangle.top;
    SetWindowPos(
        windowHandle_,
        nullptr,
        monitor.rcWork.left + (monitor.rcWork.right - monitor.rcWork.left - width) / 2,
        monitor.rcWork.top + (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2,
        width,
        height,
        SWP_NOACTIVATE | SWP_NOZORDER | SWP_HIDEWINDOW);
}

void DataManagementWindow::ExportData()
{
    if (!exportCallback_)
    {
        return;
    }
    HRESULT selectionResult = S_OK;
    const std::filesystem::path parent =
        SelectExportParent(windowHandle_, selectionResult);
    if (parent.empty())
    {
        if (selectionResult != HRESULT_FROM_WIN32(ERROR_CANCELLED))
        {
            MessageBoxW(
                windowHandle_,
                L"无法打开导出位置选择器，请稍后重试。",
                L"导出失败",
                MB_OK | MB_ICONERROR);
        }
        return;
    }
    std::error_code pathError;
    const std::filesystem::path exportDirectory =
        CreateUniqueExportPath(parent, pathError);
    if (pathError || exportDirectory.empty())
    {
        MessageBoxW(
            windowHandle_,
            L"无法在所选位置创建导出文件夹，请选择其他位置后重试。",
            L"导出失败",
            MB_OK | MB_ICONERROR);
        return;
    }
    const UserDataOperationReport report = exportCallback_(exportDirectory);
    if (!report.Succeeded())
    {
        MessageBoxW(
            windowHandle_,
            L"导出未完整完成。原始数据没有被修改，请选择其他位置后重试。",
            L"导出失败",
            MB_OK | MB_ICONERROR);
        return;
    }
    const std::wstring message = report.completedFileCount == 0
        ? L"当前没有可导出的本地数据，已创建空的导出文件夹。"
        : L"数据已成功导出。API Key 和其他凭据未包含在导出中。";
    MessageBoxW(
        windowHandle_, message.c_str(), L"导出完成", MB_OK | MB_ICONINFORMATION);
}

void DataManagementWindow::ClearConversationHistory()
{
    if (MessageBoxW(
            windowHandle_,
            L"确定清除最近对话吗？长期记忆、提醒和设置不会受影响。",
            L"清除最近对话",
            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
    {
        return;
    }
    if (!clearConversationCallback_ || !clearConversationCallback_())
    {
        MessageBoxW(
            windowHandle_,
            L"最近对话未能清除。如果 AI Friends 正在处理消息，请稍后重试。",
            L"清除失败",
            MB_OK | MB_ICONERROR);
        return;
    }
    MessageBoxW(
        windowHandle_,
        L"最近对话已清除。长期记忆和其他数据保持不变。",
        L"已清除",
        MB_OK | MB_ICONINFORMATION);
}

void DataManagementWindow::ClearLongTermMemory()
{
    if (MessageBoxW(
            windowHandle_,
            L"确定清除长期记忆吗？最近对话、提醒和设置不会受影响。",
            L"清除长期记忆",
            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
    {
        return;
    }
    if (!clearMemoryCallback_ || !clearMemoryCallback_())
    {
        MessageBoxW(
            windowHandle_,
            L"长期记忆未能清除。如果 AI Friends 正在处理消息，请稍后重试。",
            L"清除失败",
            MB_OK | MB_ICONERROR);
        return;
    }
    MessageBoxW(
        windowHandle_,
        L"长期记忆已清除。最近对话和其他数据保持不变。",
        L"已清除",
        MB_OK | MB_ICONINFORMATION);
}

void DataManagementWindow::ResetAiFriends()
{
    if (MessageBoxW(
            windowHandle_,
            L"这会清除设置、对话、长期记忆、提醒、主动陪伴状态和本地用量记录。API Key 不会被删除。是否继续？",
            L"重置 AI Friends",
            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
    {
        return;
    }
    if (MessageBoxW(
            windowHandle_,
            L"请再次确认：重置后应用将关闭，下次启动会重新进入首次设置。",
            L"确认重置",
            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
    {
        return;
    }
    if (!resetCallback_)
    {
        return;
    }
    const std::optional<UserDataOperationReport> report = resetCallback_();
    if (!report)
    {
        MessageBoxW(
            windowHandle_,
            L"AI Friends 正在处理消息，请等待当前操作完成后再重置。",
            L"暂时无法重置",
            MB_OK | MB_ICONINFORMATION);
        return;
    }
    MessageBoxW(
        windowHandle_,
        report->Succeeded()
            ? L"AI Friends 已重置，应用现在将关闭。API Key 仍保存在 Windows 凭据管理器中。"
            : L"重置未完整完成，应用现在将关闭以避免数据被重新写入。请重新启动后重试。",
        report->Succeeded() ? L"重置完成" : L"重置未完整完成",
        MB_OK | (report->Succeeded() ? MB_ICONINFORMATION : MB_ICONERROR));
    PostQuitMessage(report->Succeeded() ? EXIT_SUCCESS : EXIT_FAILURE);
}

void DataManagementWindow::DrawOwnerDrawButton(
    const DRAWITEMSTRUCT& item) noexcept
{
    const wchar_t* icon = L"\xE8B7";
    if (item.CtlID == OpenFolderButtonId) icon = L"\xE838";
    else if (item.CtlID == ExportButtonId) icon = L"\xEDE1";
    else if (item.CtlID == ResetButtonId) icon = L"\xE777";
    else if (item.CtlID == CloseButtonId) icon = L"\xE711";
    RuntimeUiTheme::DrawOutlineButton(item, icon, iconFont_);
}
