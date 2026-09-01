#include "platform/windows/OnlineApiUsageWindow.h"

#include "chat/DialogueCredentialStore.h"
#include "platform/windows/RuntimeUiTheme.h"
#include "usage/OnlineApiUsageService.h"

#include <CommCtrl.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsOnlineApiUsageWindow";
constexpr wchar_t WindowTitle[] = L"AIFriends 在线 API 用量";
constexpr int RefreshBalanceButtonId = 101;
constexpr int InitialWidthDip = 1448;
constexpr int InitialHeightDip = 1086;
constexpr int ReferenceClientWidthDip = 1432;
constexpr int ReferenceClientHeightDip = 1047;
constexpr int MinimumLayoutScalePercent = 70;
constexpr int MarginDip = 16;
constexpr int GapDip = 16;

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
    DWORD extendedStyle,
    const wchar_t* className,
    const wchar_t* text,
    DWORD style,
    int id = 0)
{
    HWND control = CreateWindowExW(
        extendedStyle, className, text, WS_CHILD | WS_VISIBLE | style,
        0, 0, 1, 1, parent,
        id == 0 ? nullptr : reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        instance, nullptr);
    if (control == nullptr)
    {
        ThrowLastError("CreateWindowExW for Online API Usage control failed");
    }
    return control;
}

std::wstring FormatInteger(std::uint64_t value)
{
    std::wstring digits = std::to_wstring(value);
    for (std::ptrdiff_t position = static_cast<std::ptrdiff_t>(digits.size()) - 3;
         position > 0; position -= 3)
    {
        digits.insert(static_cast<std::size_t>(position), 1, L',');
    }
    return digits;
}

std::wstring FormatCost(double value)
{
    wchar_t text[64]{};
    swprintf_s(text, L"$%.8f", value);
    std::wstring result(text);
    while (result.size() > 4 && result.back() == L'0')
    {
        result.pop_back();
    }
    if (result.back() == L'.')
    {
        result.push_back(L'0');
    }
    return result;
}

const wchar_t* SourceName(OnlineApiUsageSource source) noexcept
{
    switch (source)
    {
    case OnlineApiUsageSource::Conversation: return L"普通对话";
    case OnlineApiUsageSource::LongTermMemory: return L"长期记忆";
    case OnlineApiUsageSource::Reminder: return L"提醒";
    case OnlineApiUsageSource::Proactive: return L"主动陪伴";
    case OnlineApiUsageSource::Other: return L"其他";
    }
    return L"其他";
}

const wchar_t* ModelName(std::wstring_view model) noexcept
{
    if (model == L"deepseek-v4-flash") return L"V4 Flash";
    if (model == L"deepseek-v4-pro") return L"V4 Pro";
    return nullptr;
}

std::wstring FormatLocalTime(std::uint64_t timestamp)
{
    ULARGE_INTEGER value{};
    value.QuadPart = timestamp;
    FILETIME utc{value.LowPart, value.HighPart};
    FILETIME localFileTime{};
    SYSTEMTIME local{};
    if (!FileTimeToLocalFileTime(&utc, &localFileTime)
        || !FileTimeToSystemTime(&localFileTime, &local))
    {
        return L"—";
    }
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t text[32]{};
    if (local.wYear == now.wYear && local.wMonth == now.wMonth
        && local.wDay == now.wDay)
    {
        swprintf_s(text, L"%02u:%02u:%02u",
            static_cast<unsigned int>(local.wHour),
            static_cast<unsigned int>(local.wMinute),
            static_cast<unsigned int>(local.wSecond));
    }
    else
    {
        swprintf_s(text, L"%02u-%02u %02u:%02u",
            static_cast<unsigned int>(local.wMonth),
            static_cast<unsigned int>(local.wDay),
            static_cast<unsigned int>(local.wHour),
            static_cast<unsigned int>(local.wMinute));
    }
    return text;
}

void SetListText(HWND list, int row, int column, const std::wstring& text) noexcept
{
    ListView_SetItemText(
        list, row, column, const_cast<wchar_t*>(text.c_str()));
}
}

struct OnlineApiUsageWindow::BalanceAsyncState final
{
    std::mutex mutex;
    HWND windowHandle = nullptr;
    std::uint64_t generation = 0;
    bool inFlight = false;
    std::optional<DeepSeekBalanceResult> result;
};

OnlineApiUsageWindow::~OnlineApiUsageWindow()
{
    Destroy();
}

void OnlineApiUsageWindow::Create(
    HINSTANCE instance,
    const DialogueRuntimeConfig& dialogue)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("Online API Usage Window already owns an HWND");
    }
    instance_ = instance;
    dialogue_ = dialogue;
    balanceState_ = std::make_shared<BalanceAsyncState>();

    INITCOMMONCONTROLSEX commonControls{};
    commonControls.dwSize = sizeof(commonControls);
    commonControls.dwICC = ICC_LISTVIEW_CLASSES;
    if (!InitCommonControlsEx(&commonControls))
    {
        ThrowLastError("InitCommonControlsEx for Online API Usage Window failed");
    }

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &OnlineApiUsageWindow::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for Online API Usage Window failed");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_APPWINDOW, WindowClassName, WindowTitle,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME
            | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1, 1,
        nullptr, nullptr, instance_, this);
    if (windowHandle_ == nullptr)
    {
        const DWORD error = GetLastError();
        Destroy();
        throw std::system_error(
            static_cast<int>(error), std::system_category(),
            "CreateWindowExW for Online API Usage Window failed");
    }
    {
        std::lock_guard lock(balanceState_->mutex);
        balanceState_->windowHandle = windowHandle_;
    }
    OnlineApiUsageService::Instance().SetNotificationWindow(windowHandle_);
    PositionInitialWindow();
}

void OnlineApiUsageWindow::Destroy() noexcept
{
    OnlineApiUsageService::Instance().SetNotificationWindow(nullptr);
    if (balanceState_)
    {
        std::lock_guard lock(balanceState_->mutex);
        balanceState_->windowHandle = nullptr;
        ++balanceState_->generation;
        balanceState_->result.reset();
    }
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;
    providerValue_ = modelValue_ = onlineStatusValue_ = nullptr;
    balanceStatusValue_ = balanceValues_ = balanceUsdValue_ = nullptr;
    refreshBalanceButton_ = nullptr;
    recentList_ = nullptr;
    if (surfaceBrush_ != nullptr) DeleteObject(surfaceBrush_);
    surfaceBrush_ = nullptr;
    if (controlFont_ != nullptr)
    {
        DeleteObject(controlFont_);
        controlFont_ = nullptr;
    }
    if (sectionTitleFont_ != nullptr) DeleteObject(sectionTitleFont_);
    if (smallFont_ != nullptr) DeleteObject(smallFont_);
    if (iconFont_ != nullptr) DeleteObject(iconFont_);
    sectionTitleFont_ = nullptr;
    smallFont_ = nullptr;
    iconFont_ = nullptr;
    if (rowHeightImageList_ != nullptr)
    {
        ImageList_Destroy(rowHeightImageList_);
        rowHeightImageList_ = nullptr;
    }
    balanceState_.reset();
    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
}

void OnlineApiUsageWindow::Show() noexcept
{
    if (windowHandle_ == nullptr)
    {
        return;
    }
    UpdateCurrentService();
    RefreshSnapshot();
    ShowWindow(windowHandle_, SW_SHOWNORMAL);
    SetForegroundWindow(windowHandle_);
}

void OnlineApiUsageWindow::Hide() noexcept
{
    if (windowHandle_ != nullptr)
    {
        ShowWindow(windowHandle_, SW_HIDE);
    }
}

void OnlineApiUsageWindow::SetDialogue(
    const DialogueRuntimeConfig& dialogue) noexcept
{
    try
    {
        dialogue_ = dialogue;
        UpdateCurrentService();
    }
    catch (...)
    {
    }
}

bool OnlineApiUsageWindow::IsVisible() const noexcept
{
    return windowHandle_ != nullptr && IsWindowVisible(windowHandle_);
}

LRESULT CALLBACK OnlineApiUsageWindow::WindowProcedure(
    HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam)
{
    OnlineApiUsageWindow* window = reinterpret_cast<OnlineApiUsageWindow*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<OnlineApiUsageWindow*>(create->lpCreateParams);
        window->windowHandle_ = windowHandle;
        SetWindowLongPtrW(
            windowHandle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (window == nullptr)
    {
        return DefWindowProcW(windowHandle, message, wParam, lParam);
    }
    try
    {
        const LRESULT result = window->HandleMessage(message, wParam, lParam);
        if (message == WM_NCDESTROY)
        {
            SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
            window->windowHandle_ = nullptr;
        }
        return result;
    }
    catch (...)
    {
        return message == WM_CREATE ? -1 : 0;
    }
}

LRESULT OnlineApiUsageWindow::HandleMessage(
    UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        layoutDpi_ = GetDpiForWindow(windowHandle_);
        RuntimeUiTheme::SetLayoutDpi(windowHandle_, layoutDpi_);
        surfaceBrush_ = CreateSolidBrush(RuntimeUiTheme::Surface);
        CreateControls();
        RecreateFonts(layoutDpi_);
        UpdateCurrentService();
        return 0;
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) return 0;
        LayoutControls(
            static_cast<int>(LOWORD(lParam)),
            static_cast<int>(HIWORD(lParam)));
        return 0;
    case WM_GETMINMAXINFO:
    {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
        const unsigned int dpi = GetDpiForWindow(windowHandle_);
        RECT minimumRectangle{
            0, 0,
            MulDiv(ReferenceClientWidthDip * MinimumLayoutScalePercent,
                static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI * 100),
            MulDiv(ReferenceClientHeightDip * MinimumLayoutScalePercent,
                static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI * 100)};
        const DWORD style = static_cast<DWORD>(
            GetWindowLongPtrW(windowHandle_, GWL_STYLE));
        const DWORD exStyle = static_cast<DWORD>(
            GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE));
        if (AdjustWindowRectExForDpi(
                &minimumRectangle, style, FALSE, exStyle, dpi))
        {
            limits->ptMinTrackSize.x =
                minimumRectangle.right - minimumRectangle.left;
            limits->ptMinTrackSize.y =
                minimumRectangle.bottom - minimumRectangle.top;
        }
        return 0;
    }
    case WM_SIZING:
        ConstrainSizingRect(wParam, *reinterpret_cast<RECT*>(lParam));
        return TRUE;
    case WM_DPICHANGED:
    {
        const auto* rectangle = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(windowHandle_, nullptr,
            rectangle->left, rectangle->top,
            rectangle->right - rectangle->left,
            rectangle->bottom - rectangle->top,
            SWP_NOACTIVATE | SWP_NOZORDER);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT paint{};
        HDC deviceContext = BeginPaint(windowHandle_, &paint);
        Paint(deviceContext);
        EndPaint(windowHandle_, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        Paint(reinterpret_cast<HDC>(wParam));
        return 0;
    case WM_CTLCOLORSTATIC:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        SetBkMode(deviceContext, TRANSPARENT);
        COLORREF color = RuntimeUiTheme::Text;
        if (control == onlineStatusValue_ || control == balanceStatusValue_)
        {
            wchar_t text[128]{};
            GetWindowTextW(control, text, static_cast<int>(std::size(text)));
            color = std::wcsstr(text, L"●") != nullptr
                ? RuntimeUiTheme::Success
                : RuntimeUiTheme::MutedText;
        }
        SetTextColor(deviceContext, color);
        return reinterpret_cast<LRESULT>(surfaceBrush_);
    }
    case WM_DRAWITEM:
        DrawOwnerDrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_NOTIFY:
    {
        const auto* header = reinterpret_cast<NMHDR*>(lParam);
        if (header->hwndFrom == recentList_ && header->code == NM_CUSTOMDRAW)
        {
            auto* custom = reinterpret_cast<NMLVCUSTOMDRAW*>(lParam);
            if (custom->nmcd.dwDrawStage == CDDS_PREPAINT)
                return CDRF_NOTIFYITEMDRAW;
            if (custom->nmcd.dwDrawStage == CDDS_ITEMPREPAINT)
                return CDRF_NOTIFYSUBITEMDRAW;
            if (custom->nmcd.dwDrawStage
                == (CDDS_ITEMPREPAINT | CDDS_SUBITEM))
            {
                custom->clrText = RuntimeUiTheme::Text;
                custom->clrTextBk = RuntimeUiTheme::Surface;
                if (custom->iSubItem == 8)
                {
                    wchar_t status[64]{};
                    ListView_GetItemText(recentList_,
                        static_cast<int>(custom->nmcd.dwItemSpec), 8,
                        status, static_cast<int>(std::size(status)));
                    custom->clrText = std::wcscmp(status, L"成功") == 0
                        ? RuntimeUiTheme::Success
                        : RuntimeUiTheme::Danger;
                }
                return CDRF_NEWFONT;
            }
        }
        break;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == RefreshBalanceButtonId
            && HIWORD(wParam) == BN_CLICKED)
        {
            RefreshBalance();
            return 0;
        }
        break;
    case OnlineApiUsageService::RecordsChangedMessage:
        if (IsVisible())
        {
            RefreshSnapshot();
        }
        return 0;
    case BalanceCompletedMessage:
    {
        std::optional<DeepSeekBalanceResult> result;
        if (balanceState_)
        {
            std::lock_guard lock(balanceState_->mutex);
            result = std::move(balanceState_->result);
            balanceState_->result.reset();
        }
        EnableWindow(refreshBalanceButton_, TRUE);
        if (result)
        {
            ApplyBalanceResult(*result);
        }
        return 0;
    }
    case WM_CLOSE:
        Hide();
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void OnlineApiUsageWindow::CreateControls()
{
    providerValue_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"", SS_LEFT);
    modelValue_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"", SS_LEFT);
    onlineStatusValue_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"", SS_OWNERDRAW);

    balanceStatusValue_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"未查询", SS_LEFT);
    balanceValues_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"—", SS_LEFT);
    balanceUsdValue_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"—", SS_LEFT);
    refreshBalanceButton_ = CreateControl(instance_, windowHandle_, 0,
        L"BUTTON", L"刷新余额",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP,
        RefreshBalanceButtonId);

    recentList_ = CreateControl(instance_, windowHandle_, 0,
        WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS
            | LVS_NOCOLUMNHEADER);
    ListView_SetExtendedListViewStyle(
        recentList_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER
            | LVS_EX_GRIDLINES);
    ListView_SetBkColor(recentList_, RuntimeUiTheme::Surface);
    ListView_SetTextBkColor(recentList_, RuntimeUiTheme::Surface);
    ListView_SetTextColor(recentList_, RuntimeUiTheme::Text);

    const std::array<const wchar_t*, 10> columns{
        L"时间", L"来源", L"Provider", L"模型", L"输入",
        L"输出", L"总计", L"耗时", L"状态", L"估算费用"};
    for (int index = 0; index < static_cast<int>(columns.size()); ++index)
    {
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        column.pszText = const_cast<wchar_t*>(columns[static_cast<std::size_t>(index)]);
        column.cx = 90;
        column.iSubItem = index;
        ListView_InsertColumn(recentList_, index, &column);
    }

    RuntimeUiTheme::StyleOwnerDrawButton(refreshBalanceButton_);
}

void OnlineApiUsageWindow::LayoutControls(int width, int height) noexcept
{
    if (providerValue_ == nullptr) return;
    const unsigned int windowDpi = GetDpiForWindow(windowHandle_);
    const int referenceWidth = Dip(ReferenceClientWidthDip, windowDpi);
    const int referenceHeight = Dip(ReferenceClientHeightDip, windowDpi);
    const double widthScale = referenceWidth > 0
        ? static_cast<double>(width) / referenceWidth : 1.0;
    const double heightScale = referenceHeight > 0
        ? static_cast<double>(height) / referenceHeight : 1.0;
    const unsigned int newLayoutDpi = std::max(
        1U, static_cast<unsigned int>(std::lround(
            windowDpi * std::max(0.01, std::min(widthScale, heightScale)))));
    if (newLayoutDpi != layoutDpi_)
    {
        layoutDpi_ = newLayoutDpi;
        RuntimeUiTheme::SetLayoutDpi(windowHandle_, layoutDpi_);
        RecreateFonts(layoutDpi_);
    }
    const unsigned int dpi = layoutDpi_;
    const int layoutWidth = Dip(ReferenceClientWidthDip, dpi);
    const int layoutHeight = Dip(ReferenceClientHeightDip, dpi);
    layoutRectangle_ = RECT{
        std::max(0, (width - layoutWidth) / 2),
        std::max(0, (height - layoutHeight) / 2), 0, 0};
    layoutRectangle_.right = layoutRectangle_.left + layoutWidth;
    layoutRectangle_.bottom = layoutRectangle_.top + layoutHeight;
    const int margin = Dip(MarginDip, dpi);
    const int gap = Dip(GapDip, dpi);
    const int contentLeft = layoutRectangle_.left + margin;
    const int contentTop = layoutRectangle_.top + Dip(44, dpi);
    const int contentWidth = std::max(1, layoutWidth - margin * 2);
    const int topHeight = Dip(204, dpi);
    const int leftTopWidth = (contentWidth - gap) * 43 / 100;
    const int rightTopWidth = contentWidth - gap - leftTopWidth;
    const int balanceX = contentLeft + leftTopWidth + gap;
    cardRectangles_[0] = RECT{
        contentLeft, contentTop, contentLeft + leftTopWidth, contentTop + topHeight};
    cardRectangles_[1] = RECT{
        balanceX, contentTop, balanceX + rightTopWidth, contentTop + topHeight};
    MoveWindow(providerValue_, contentLeft + Dip(210, dpi),
        contentTop + Dip(64, dpi), leftTopWidth - Dip(234, dpi), Dip(26, dpi), TRUE);
    MoveWindow(modelValue_, contentLeft + Dip(210, dpi),
        contentTop + Dip(108, dpi), leftTopWidth - Dip(234, dpi), Dip(26, dpi), TRUE);
    MoveWindow(onlineStatusValue_, contentLeft + Dip(210, dpi),
        contentTop + Dip(150, dpi), Dip(126, dpi), Dip(30, dpi), TRUE);

    MoveWindow(balanceStatusValue_, balanceX + Dip(132, dpi),
        contentTop + Dip(64, dpi), rightTopWidth - Dip(306, dpi), Dip(26, dpi), TRUE);
    MoveWindow(balanceValues_, balanceX + Dip(132, dpi),
        contentTop + Dip(108, dpi), rightTopWidth - Dip(156, dpi), Dip(26, dpi), TRUE);
    MoveWindow(balanceUsdValue_, balanceX + Dip(132, dpi),
        contentTop + Dip(152, dpi), rightTopWidth - Dip(156, dpi), Dip(26, dpi), TRUE);
    MoveWindow(refreshBalanceButton_,
        balanceX + rightTopWidth - Dip(136, dpi), contentTop + Dip(54, dpi),
        Dip(112, dpi), Dip(36, dpi), TRUE);

    const int statsY = contentTop + topHeight + gap;
    const int statsHeight = Dip(256, dpi);
    const int statsWidth = (contentWidth - gap) * 49 / 100;
    const int monthWidth = contentWidth - gap - statsWidth;
    const int monthX = contentLeft + statsWidth + gap;
    cardRectangles_[2] = RECT{
        contentLeft, statsY, contentLeft + statsWidth, statsY + statsHeight};
    cardRectangles_[3] = RECT{
        monthX, statsY, monthX + monthWidth, statsY + statsHeight};

    const int sourcesY = statsY + statsHeight + gap;
    const int sourcesHeight = Dip(148, dpi);
    cardRectangles_[4] = RECT{
        contentLeft, sourcesY, contentLeft + contentWidth, sourcesY + sourcesHeight};
    const int sourceGap = Dip(12, dpi);
    const int sourceInnerWidth = contentWidth - Dip(32, dpi);
    const int sourceWidth = (sourceInnerWidth - sourceGap * 3) / 4;
    for (std::size_t index = 0; index < sourceRectangles_.size(); ++index)
    {
        const int left = contentLeft + Dip(16, dpi)
            + static_cast<int>(index) * (sourceWidth + sourceGap);
        sourceRectangles_[index] = RECT{
            left, sourcesY + Dip(48, dpi), left + sourceWidth,
            sourcesY + Dip(132, dpi)};
    }

    const int recentY = sourcesY + sourcesHeight + gap;
    const int footerHeight = Dip(40, dpi);
    const int recentBottom = layoutRectangle_.bottom - margin - footerHeight;
    cardRectangles_[5] = RECT{
        contentLeft, recentY, contentLeft + contentWidth, recentBottom};
    const int listX = contentLeft + Dip(20, dpi);
    recentHeaderRectangle_ = RECT{
        listX, recentY + Dip(56, dpi),
        contentLeft + contentWidth - Dip(20, dpi),
        recentY + Dip(90, dpi)};
    const int listY = recentHeaderRectangle_.bottom;
    MoveWindow(recentList_, listX, listY,
        recentHeaderRectangle_.right - recentHeaderRectangle_.left,
        std::max(Dip(120, dpi), recentBottom - listY - Dip(18, dpi)), TRUE);

    RECT listClient{};
    GetClientRect(recentList_, &listClient);
    const int listWidth = std::max(1, static_cast<int>(listClient.right));
    const std::array<int, 10> weights{10, 12, 11, 15, 8, 8, 8, 9, 10, 12};
    int usedWidth = 0;
    for (int index = 0; index < 9; ++index)
    {
        const int columnWidth = MulDiv(
            listWidth, weights[static_cast<std::size_t>(index)], 103);
        ListView_SetColumnWidth(recentList_, index, columnWidth);
        usedWidth += columnWidth;
    }
    ListView_SetColumnWidth(recentList_, 9, std::max(1, listWidth - usedWidth));
    InvalidateRect(windowHandle_, nullptr, FALSE);
}

void OnlineApiUsageWindow::Paint(HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(windowHandle_, &client);
    RuntimeUiTheme::Fill(deviceContext, client, RuntimeUiTheme::Background);
    const unsigned int dpi = layoutDpi_;
    for (const RECT& card : cardRectangles_)
    {
        if (card.right > card.left && card.bottom > card.top)
            RuntimeUiTheme::DrawCard(deviceContext, card, dpi);
    }

    RECT currentTitle = cardRectangles_[0];
    currentTitle.left += Dip(20, dpi);
    currentTitle.right -= Dip(20, dpi);
    currentTitle.top += Dip(16, dpi);
    currentTitle.bottom = currentTitle.top + Dip(24, dpi);
    RuntimeUiTheme::DrawSectionTitle(
        deviceContext, currentTitle, L"当前对话服务",
        sectionTitleFont_, dpi);

    auto drawIconTitle = [&](std::size_t index,
                             std::wstring_view glyph,
                             std::wstring_view title)
    {
        RECT icon = cardRectangles_[index];
        icon.left += Dip(20, dpi);
        icon.right = icon.left + Dip(24, dpi);
        icon.top += Dip(15, dpi);
        icon.bottom = icon.top + Dip(24, dpi);
        const HGDIOBJ oldFont = SelectObject(deviceContext, iconFont_);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, RuntimeUiTheme::Accent);
        DrawTextW(deviceContext, glyph.data(), static_cast<int>(glyph.size()),
            &icon, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(deviceContext, sectionTitleFont_);
        RECT text = icon;
        text.left = icon.right + Dip(8, dpi);
        text.right = cardRectangles_[index].right - Dip(20, dpi);
        SetTextColor(deviceContext, RuntimeUiTheme::Text);
        DrawTextW(deviceContext, title.data(), static_cast<int>(title.size()),
            &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(deviceContext, oldFont);
    };
    drawIconTitle(1, L"\xE916", L"DeepSeek 账户余额");
    drawIconTitle(2, L"\xE787", L"今日");
    drawIconTitle(3, L"\xE787", L"本月");
    drawIconTitle(4, L"\xE8F1", L"调用来源（本月）");

    RECT recentTitle = cardRectangles_[5];
    recentTitle.left += Dip(24, dpi);
    recentTitle.right -= Dip(20, dpi);
    recentTitle.top += Dip(16, dpi);
    recentTitle.bottom = recentTitle.top + Dip(24, dpi);
    const HGDIOBJ oldTitleFont = SelectObject(
        deviceContext, sectionTitleFont_);
    SetBkMode(deviceContext, TRANSPARENT);
    SetTextColor(deviceContext, RuntimeUiTheme::Text);
    DrawTextW(deviceContext, L"最近调用", -1, &recentTitle,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(deviceContext, oldTitleFont);

    for (std::size_t index : {std::size_t{2}, std::size_t{3}})
    {
        const RECT& card = cardRectangles_[index];
        RuntimeUiTheme::DrawVerticalSeparator(
            deviceContext,
            card.left + (card.right - card.left) / 2,
            card.top + Dip(68, dpi),
            card.bottom - Dip(24, dpi));
    }

    wchar_t averageLatency[48]{};
    const double averageSeconds = todaySummary_.callCount == 0
        ? 0.0
        : static_cast<double>(todaySummary_.totalLatencyMilliseconds)
            / static_cast<double>(todaySummary_.callCount) / 1000.0;
    swprintf_s(averageLatency, L"%.2f s", averageSeconds);
    const std::wstring todayCost = todaySummary_.hasUnavailableEstimate
        ? L"—" : FormatCost(todaySummary_.estimatedCostUsd);
    const std::wstring monthCost = monthSummary_.hasUnavailableEstimate
        ? L"—" : FormatCost(monthSummary_.estimatedCostUsd);
    const std::array<std::pair<std::wstring, std::wstring>, 5> todayPrimary{
        std::pair{std::wstring(L"调用次数"), FormatInteger(todaySummary_.callCount)},
        std::pair{std::wstring(L"成功 / 失败"),
            FormatInteger(todaySummary_.successCount) + L" / "
                + FormatInteger(todaySummary_.failureCount)},
        std::pair{std::wstring(L"输入 Tokens"), FormatInteger(todaySummary_.promptTokens)},
        std::pair{std::wstring(L"缓存命中"), FormatInteger(todaySummary_.promptCacheHitTokens)},
        std::pair{std::wstring(L"缓存未命中"), FormatInteger(todaySummary_.promptCacheMissTokens)}};
    const std::array<std::pair<std::wstring, std::wstring>, 4> todaySecondary{
        std::pair{std::wstring(L"输出 Tokens"), FormatInteger(todaySummary_.completionTokens)},
        std::pair{std::wstring(L"总 Tokens"), FormatInteger(todaySummary_.totalTokens)},
        std::pair{std::wstring(L"估算费用"), todayCost},
        std::pair{std::wstring(L"平均延迟"), std::wstring(averageLatency)}};
    const std::array<std::pair<std::wstring, std::wstring>, 4> monthPrimary{
        std::pair{std::wstring(L"调用次数"), FormatInteger(monthSummary_.callCount)},
        std::pair{std::wstring(L"成功 / 失败"),
            FormatInteger(monthSummary_.successCount) + L" / "
                + FormatInteger(monthSummary_.failureCount)},
        std::pair{std::wstring(L"输入 Tokens"), FormatInteger(monthSummary_.promptTokens)},
        std::pair{std::wstring(L"输出 Tokens"), FormatInteger(monthSummary_.completionTokens)}};
    const std::array<std::pair<std::wstring, std::wstring>, 2> monthSecondary{
        std::pair{std::wstring(L"总 Tokens"), FormatInteger(monthSummary_.totalTokens)},
        std::pair{std::wstring(L"估算费用"), monthCost}};
    const HGDIOBJ oldControlFont = SelectObject(deviceContext, controlFont_);
    SetBkMode(deviceContext, TRANSPARENT);
    const std::array<std::wstring_view, 3> serviceLabels{
        L"Provider", L"模型", L"在线 API"};
    const std::array<std::wstring_view, 3> serviceGlyphs{
        L"\xE716", L"\xE713", L"\xE7F4"};
    for (std::size_t index = 0; index < serviceLabels.size(); ++index)
    {
        const int top = cardRectangles_[0].top + Dip(
            64 + static_cast<int>(index) * 44, dpi);
        RECT icon{
            cardRectangles_[0].left + Dip(28, dpi), top,
            cardRectangles_[0].left + Dip(52, dpi), top + Dip(26, dpi)};
        SelectObject(deviceContext, iconFont_);
        SetTextColor(deviceContext, RuntimeUiTheme::Text);
        DrawTextW(deviceContext, serviceGlyphs[index].data(),
            static_cast<int>(serviceGlyphs[index].size()), &icon,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(deviceContext, controlFont_);
        RECT label{
            cardRectangles_[0].left + Dip(60, dpi), top,
            cardRectangles_[0].left + Dip(180, dpi), top + Dip(26, dpi)};
        DrawTextW(deviceContext, serviceLabels[index].data(),
            static_cast<int>(serviceLabels[index].size()), &label,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    const std::array<std::wstring_view, 3> balanceLabels{
        L"状态", L"人民币", L"美元"};
    for (std::size_t index = 0; index < balanceLabels.size(); ++index)
    {
        const int top = cardRectangles_[1].top + Dip(
            64 + static_cast<int>(index) * 44, dpi);
        RECT label{
            cardRectangles_[1].left + Dip(28, dpi), top,
            cardRectangles_[1].left + Dip(116, dpi), top + Dip(26, dpi)};
        SetTextColor(deviceContext, RuntimeUiTheme::Text);
        DrawTextW(deviceContext, balanceLabels[index].data(),
            static_cast<int>(balanceLabels[index].size()), &label,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    auto drawRows = [&](const RECT& column, const auto& rows)
    {
        int top = column.top;
        for (const auto& row : rows)
        {
            RECT label{column.left, top, column.right - Dip(86, dpi),
                top + Dip(24, dpi)};
            RECT value{column.right - Dip(96, dpi), top, column.right,
                top + Dip(24, dpi)};
            SetTextColor(deviceContext, RuntimeUiTheme::Text);
            DrawTextW(deviceContext, row.first.c_str(), -1, &label,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            DrawTextW(deviceContext, row.second.c_str(), -1, &value,
                DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            top += Dip(36, dpi);
        }
    };
    auto columnsFor = [&](const RECT& card)
    {
        const int middle = card.left + (card.right - card.left) / 2;
        return std::array<RECT, 2>{
            RECT{card.left + Dip(24, dpi), card.top + Dip(68, dpi),
                middle - Dip(24, dpi), card.bottom - Dip(20, dpi)},
            RECT{middle + Dip(24, dpi), card.top + Dip(68, dpi),
                card.right - Dip(24, dpi), card.bottom - Dip(20, dpi)}};
    };
    const auto todayColumns = columnsFor(cardRectangles_[2]);
    const auto monthColumns = columnsFor(cardRectangles_[3]);
    drawRows(todayColumns[0], todayPrimary);
    drawRows(todayColumns[1], todaySecondary);
    drawRows(monthColumns[0], monthPrimary);
    drawRows(monthColumns[1], monthSecondary);
    SelectObject(deviceContext, oldControlFont);

    const std::array<COLORREF, 4> sourceTints{
        RGB(228, 247, 249), RGB(255, 246, 224),
        RGB(244, 238, 255), RGB(232, 249, 241)};
    const std::array<COLORREF, 4> sourceColors{
        RuntimeUiTheme::Accent, RGB(205, 139, 35),
        RGB(123, 87, 205), RuntimeUiTheme::Success};
    const std::array<std::wstring_view, 4> sourceGlyphs{
        L"\xE8BD", L"\xE8A5", L"\xEA8F", L"\xEA86"};
    const std::array<std::wstring_view, 4> sourceNames{
        L"普通对话", L"长期记忆", L"提醒", L"主动陪伴"};
    for (std::size_t index = 0; index < sourceRectangles_.size(); ++index)
    {
        const RECT& source = sourceRectangles_[index];
        RuntimeUiTheme::DrawControlFrame(
            deviceContext, source, dpi, true, false);
        RECT icon{
            source.left + Dip(14, dpi), source.top + Dip(20, dpi),
            source.left + Dip(50, dpi), source.top + Dip(56, dpi)};
        RuntimeUiTheme::FillRounded(
            deviceContext, icon, sourceTints[index], Dip(8, dpi));
        const HGDIOBJ oldFont = SelectObject(deviceContext, iconFont_);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, sourceColors[index]);
        DrawTextW(deviceContext, sourceGlyphs[index].data(),
            static_cast<int>(sourceGlyphs[index].size()), &icon,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(deviceContext, oldFont);
        RECT sourceName{
            source.left + Dip(60, dpi), source.top + Dip(15, dpi),
            source.right - Dip(12, dpi), source.top + Dip(37, dpi)};
        RECT sourceValue = sourceName;
        sourceValue.top += Dip(27, dpi);
        sourceValue.bottom += Dip(27, dpi);
        SelectObject(deviceContext, controlFont_);
        SetTextColor(deviceContext, sourceColors[index]);
        DrawTextW(deviceContext, sourceNames[index].data(),
            static_cast<int>(sourceNames[index].size()), &sourceName,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        const std::wstring sourceText = FormatInteger(sourceCallCounts_[index])
            + L" 次  " + FormatInteger(sourcePercentages_[index]) + L"%";
        SetTextColor(deviceContext, RuntimeUiTheme::Text);
        DrawTextW(deviceContext, sourceText.c_str(), -1, &sourceValue,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(deviceContext, oldFont);
    }

    if (recentHeaderRectangle_.right > recentHeaderRectangle_.left)
    {
        RuntimeUiTheme::Fill(
            deviceContext, recentHeaderRectangle_, RuntimeUiTheme::SurfaceDisabled);
        RuntimeUiTheme::DrawControlOutline(
            deviceContext, recentHeaderRectangle_, dpi, true, false);
        const std::array<std::wstring_view, 10> headers{
            L"时间", L"来源", L"Provider", L"模型", L"输入",
            L"输出", L"总计", L"耗时", L"状态", L"估算费用"};
        const std::array<int, 10> weights{
            10, 12, 11, 15, 8, 8, 8, 9, 10, 12};
        const int headerWidth = static_cast<int>(
            recentHeaderRectangle_.right - recentHeaderRectangle_.left);
        const HGDIOBJ oldFont = SelectObject(deviceContext, smallFont_);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, RuntimeUiTheme::Text);
        int left = recentHeaderRectangle_.left;
        int usedWidth = 0;
        for (std::size_t index = 0; index < headers.size(); ++index)
        {
            const int columnWidth = index + 1 == headers.size()
                ? headerWidth - usedWidth
                : MulDiv(headerWidth, weights[index], 103);
            RECT cell{left, recentHeaderRectangle_.top,
                left + columnWidth, recentHeaderRectangle_.bottom};
            DrawTextW(deviceContext, headers[index].data(),
                static_cast<int>(headers[index].size()), &cell,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            left += columnWidth;
            usedWidth += columnWidth;
            if (index + 1 < headers.size())
            {
                RuntimeUiTheme::DrawVerticalSeparator(
                    deviceContext, left, recentHeaderRectangle_.top,
                    recentHeaderRectangle_.bottom);
            }
        }
        SelectObject(deviceContext, oldFont);
    }

    if (smallFont_ != nullptr)
    {
        const HGDIOBJ oldFont = SelectObject(deviceContext, smallFont_);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, RuntimeUiTheme::MutedText);
        RECT more = cardRectangles_[5];
        more.left = more.right - Dip(100, dpi);
        more.right -= Dip(20, dpi);
        more.top += Dip(16, dpi);
        more.bottom = more.top + Dip(24, dpi);
        DrawTextW(deviceContext, L"更多 〉", -1, &more,
            DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        RECT footer{
            layoutRectangle_.left,
            cardRectangles_[5].bottom + Dip(8, dpi),
            layoutRectangle_.right,
            layoutRectangle_.bottom};
        DrawTextW(deviceContext, L"所有时间均为本地时间（UTC+8）", -1,
            &footer, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(deviceContext, oldFont);
    }
}

void OnlineApiUsageWindow::RecreateFonts(unsigned int dpi) noexcept
{
    HFONT controlFont = RuntimeUiTheme::CreateUiFont(dpi, 13, FW_NORMAL);
    HFONT sectionFont = RuntimeUiTheme::CreateUiFont(dpi, 14, FW_SEMIBOLD);
    HFONT smallFont = RuntimeUiTheme::CreateUiFont(dpi, 11, FW_NORMAL);
    HFONT iconFont = RuntimeUiTheme::CreateIconFont(dpi, 16);
    if (controlFont != nullptr)
    {
        HFONT oldFont = std::exchange(controlFont_, controlFont);
        EnumChildWindows(windowHandle_, [](HWND child, LPARAM font) -> BOOL
        {
            SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
            return TRUE;
        }, reinterpret_cast<LPARAM>(controlFont_));
        if (oldFont != nullptr) DeleteObject(oldFont);
    }
    HIMAGELIST newRowHeightImageList = ImageList_Create(
        1, Dip(34, dpi), ILC_COLOR32, 1, 1);
    if (newRowHeightImageList != nullptr)
    {
        ListView_SetImageList(
            recentList_, newRowHeightImageList, LVSIL_SMALL);
        if (rowHeightImageList_ != nullptr)
            ImageList_Destroy(rowHeightImageList_);
        rowHeightImageList_ = newRowHeightImageList;
    }
    if (sectionFont != nullptr)
    {
        if (sectionTitleFont_ != nullptr) DeleteObject(sectionTitleFont_);
        sectionTitleFont_ = sectionFont;
    }
    if (smallFont != nullptr)
    {
        HFONT oldFont = std::exchange(smallFont_, smallFont);
        const HWND header = ListView_GetHeader(recentList_);
        if (header != nullptr)
            SendMessageW(header, WM_SETFONT,
                reinterpret_cast<WPARAM>(smallFont_), TRUE);
        if (oldFont != nullptr) DeleteObject(oldFont);
    }
    if (iconFont != nullptr)
    {
        if (iconFont_ != nullptr) DeleteObject(iconFont_);
        iconFont_ = iconFont;
    }
}

void OnlineApiUsageWindow::ConstrainSizingRect(
    WPARAM edge,
    RECT& rectangle) const noexcept
{
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    RECT nonClient{};
    const DWORD style = static_cast<DWORD>(
        GetWindowLongPtrW(windowHandle_, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(
        GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE));
    if (!AdjustWindowRectExForDpi(&nonClient, style, FALSE, exStyle, dpi))
        return;
    const int nonClientWidth = nonClient.right - nonClient.left;
    const int nonClientHeight = nonClient.bottom - nonClient.top;
    const int outerWidthBeforeSizing = static_cast<int>(
        rectangle.right - rectangle.left);
    const int outerHeightBeforeSizing = static_cast<int>(
        rectangle.bottom - rectangle.top);
    int clientWidth = std::max(
        1, outerWidthBeforeSizing - nonClientWidth);
    int clientHeight = std::max(
        1, outerHeightBeforeSizing - nonClientHeight);
    if (edge == WMSZ_LEFT || edge == WMSZ_RIGHT)
        clientHeight = MulDiv(
            clientWidth, ReferenceClientHeightDip, ReferenceClientWidthDip);
    else if (edge == WMSZ_TOP || edge == WMSZ_BOTTOM)
        clientWidth = MulDiv(
            clientHeight, ReferenceClientWidthDip, ReferenceClientHeightDip);
    else
    {
        const double scale = std::min(
            static_cast<double>(clientWidth) / ReferenceClientWidthDip,
            static_cast<double>(clientHeight) / ReferenceClientHeightDip);
        clientWidth = static_cast<int>(std::lround(
            ReferenceClientWidthDip * scale));
        clientHeight = static_cast<int>(std::lround(
            ReferenceClientHeightDip * scale));
    }
    const int outerWidth = clientWidth + nonClientWidth;
    const int outerHeight = clientHeight + nonClientHeight;
    if (edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT
        || edge == WMSZ_BOTTOMLEFT)
        rectangle.left = rectangle.right - outerWidth;
    else
        rectangle.right = rectangle.left + outerWidth;
    if (edge == WMSZ_TOP || edge == WMSZ_TOPLEFT
        || edge == WMSZ_TOPRIGHT)
        rectangle.top = rectangle.bottom - outerHeight;
    else
        rectangle.bottom = rectangle.top + outerHeight;
}

void OnlineApiUsageWindow::DrawOwnerDrawButton(
    const DRAWITEMSTRUCT& item) noexcept
{
    if (item.hwndItem == onlineStatusValue_)
    {
        RuntimeUiTheme::FillRounded(
            item.hDC, item.rcItem, RuntimeUiTheme::AccentTint,
            Dip(15, layoutDpi_));
        wchar_t text[64]{};
        GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
        const HGDIOBJ oldFont = SelectObject(item.hDC, controlFont_);
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC,
            std::wcsstr(text, L"●") != nullptr
                ? RuntimeUiTheme::Success : RuntimeUiTheme::Accent);
        RECT textRectangle = item.rcItem;
        DrawTextW(item.hDC, text, -1, &textRectangle,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(item.hDC, oldFont);
        return;
    }
    RuntimeUiTheme::DrawOutlineButton(item, L"\xE72C", iconFont_);
}

void OnlineApiUsageWindow::PositionInitialWindow()
{
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    RECT workArea{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0))
    {
        workArea = RECT{0, 0, Dip(InitialWidthDip, dpi), Dip(InitialHeightDip, dpi)};
    }
    const int width = std::min<int>(
        Dip(InitialWidthDip, dpi),
        static_cast<int>(workArea.right - workArea.left));
    const int height = std::min<int>(
        Dip(InitialHeightDip, dpi),
        static_cast<int>(workArea.bottom - workArea.top));
    SetWindowPos(windowHandle_, nullptr,
        workArea.left + (workArea.right - workArea.left - width) / 2,
        workArea.top + (workArea.bottom - workArea.top - height) / 2,
        width, height, SWP_NOACTIVATE | SWP_NOZORDER);
}

void OnlineApiUsageWindow::UpdateCurrentService() noexcept
{
    if (providerValue_ == nullptr)
    {
        return;
    }
    try
    {
        if (dialogue_.provider == ChatProvider::DeepSeek)
        {
            SetWindowTextW(providerValue_, L"DeepSeek");
            const wchar_t* friendlyModel = ModelName(dialogue_.deepSeek.model);
            std::wstring model;
            model += friendlyModel == nullptr ? dialogue_.deepSeek.model : friendlyModel;
            SetWindowTextW(modelValue_, model.c_str());
            SetWindowTextW(onlineStatusValue_, L"● 当前已启用");
        }
        else
        {
            SetWindowTextW(providerValue_, L"本地 Ollama");
            std::wstring model = dialogue_.ollama.model;
            SetWindowTextW(modelValue_, model.c_str());
            SetWindowTextW(onlineStatusValue_, L"当前未启用  ⊘");
        }
    }
    catch (...)
    {
    }
}

void OnlineApiUsageWindow::RefreshSnapshot() noexcept
{
    try
    {
        const OnlineApiUsageSnapshot snapshot =
            OnlineApiUsageService::Instance().CreateSnapshot();
        todaySummary_ = snapshot.today;
        monthSummary_ = snapshot.currentMonth;

        const std::array<OnlineApiUsageSource, 4> sourceOrder{
            OnlineApiUsageSource::Conversation,
            OnlineApiUsageSource::LongTermMemory,
            OnlineApiUsageSource::Reminder,
            OnlineApiUsageSource::Proactive};
        for (std::size_t index = 0; index < sourceOrder.size(); ++index)
        {
            const auto found = std::find_if(
                snapshot.currentMonthBySource.begin(),
                snapshot.currentMonthBySource.end(),
                [&](const OnlineApiUsageSourceSummary& item)
                {
                    return item.source == sourceOrder[index];
                });
            const std::uint64_t callCount =
                found == snapshot.currentMonthBySource.end()
                ? 0 : found->callCount;
            const std::uint64_t percent = snapshot.currentMonth.callCount == 0
                ? 0
                : (callCount * 100 + snapshot.currentMonth.callCount / 2)
                    / snapshot.currentMonth.callCount;
            sourceCallCounts_[index] = callCount;
            sourcePercentages_[index] = percent;
        }
        InvalidateRect(windowHandle_, &cardRectangles_[2], FALSE);
        InvalidateRect(windowHandle_, &cardRectangles_[3], FALSE);
        InvalidateRect(windowHandle_, &cardRectangles_[4], FALSE);
        PopulateRecentCalls(snapshot.recentCalls);
    }
    catch (...)
    {
        // A usage display failure is isolated from the rest of the app.
    }
}

void OnlineApiUsageWindow::PopulateRecentCalls(
    const std::vector<OnlineApiUsageRecord>& records)
{
    ListView_DeleteAllItems(recentList_);
    for (std::size_t index = 0; index < records.size(); ++index)
    {
        const OnlineApiUsageRecord& record = records[index];
        const std::wstring time = FormatLocalTime(record.timestampFileTimeUtc);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(index);
        item.pszText = const_cast<wchar_t*>(time.c_str());
        const int row = ListView_InsertItem(recentList_, &item);
        if (row < 0) continue;
        SetListText(recentList_, row, 1, SourceName(record.source));
        SetListText(recentList_, row, 2, L"DeepSeek");
        const wchar_t* friendlyModel = ModelName(record.model);
        SetListText(recentList_, row, 3,
            friendlyModel == nullptr ? record.model : std::wstring(friendlyModel));
        const std::wstring unavailable = L"—";
        SetListText(recentList_, row, 4,
            record.success ? FormatInteger(record.promptTokens) : unavailable);
        SetListText(recentList_, row, 5,
            record.success ? FormatInteger(record.completionTokens) : unavailable);
        SetListText(recentList_, row, 6,
            record.success ? FormatInteger(record.totalTokens) : unavailable);
        wchar_t latency[32]{};
        swprintf_s(latency, L"%.2f s",
            static_cast<double>(record.latencyMilliseconds) / 1000.0);
        SetListText(recentList_, row, 7, latency);
        std::wstring status;
        if (record.success) status = L"成功";
        else if (record.httpStatus > 0)
            status = L"HTTP " + std::to_wstring(record.httpStatus);
        else status = L"失败";
        SetListText(recentList_, row, 8, status);
        SetListText(recentList_, row, 9,
            record.success && record.hasEstimate
                ? FormatCost(record.estimatedCostUsd) : unavailable);
    }
}

void OnlineApiUsageWindow::RefreshBalance()
{
    if (!balanceState_)
    {
        return;
    }
    if (!DialogueCredentialStore::HasDeepSeekApiKey())
    {
        SetWindowTextW(balanceStatusValue_,
            L"DeepSeek API 密钥尚未配置");
        SetWindowTextW(balanceValues_, L"—");
        SetWindowTextW(balanceUsdValue_, L"—");
        return;
    }

    std::uint64_t generation = 0;
    {
        std::lock_guard lock(balanceState_->mutex);
        if (balanceState_->inFlight)
        {
            return;
        }
        balanceState_->inFlight = true;
        generation = ++balanceState_->generation;
    }
    EnableWindow(refreshBalanceButton_, FALSE);
    SetWindowTextW(balanceStatusValue_, L"查询中…");
    const std::shared_ptr<BalanceAsyncState> state = balanceState_;
    try
    {
        std::thread([state, generation]
        {
            DeepSeekBalanceResult result = DeepSeekBalanceClient::Query();
            std::lock_guard lock(state->mutex);
            if (state->generation != generation || state->windowHandle == nullptr)
            {
                return;
            }
            state->inFlight = false;
            state->result = std::move(result);
            static_cast<void>(PostMessageW(
                state->windowHandle, BalanceCompletedMessage, 0, 0));
        }).detach();
    }
    catch (...)
    {
        std::lock_guard lock(balanceState_->mutex);
        balanceState_->inFlight = false;
        EnableWindow(refreshBalanceButton_, TRUE);
        SetWindowTextW(balanceStatusValue_, L"查询失败");
    }
}

void OnlineApiUsageWindow::ApplyBalanceResult(
    const DeepSeekBalanceResult& result)
{
    if (result.status != DeepSeekBalanceQueryStatus::Success)
    {
        if (result.status == DeepSeekBalanceQueryStatus::MissingCredential)
        {
            SetWindowTextW(balanceStatusValue_,
                L"DeepSeek API 密钥尚未配置");
        }
        else if (result.status == DeepSeekBalanceQueryStatus::HttpError
            && result.httpStatus > 0)
        {
            const std::wstring status = L"查询失败（HTTP "
                + std::to_wstring(result.httpStatus) + L"）";
            SetWindowTextW(balanceStatusValue_, status.c_str());
        }
        else
        {
            SetWindowTextW(balanceStatusValue_, L"查询失败");
        }
        SetWindowTextW(balanceValues_, L"—");
        SetWindowTextW(balanceUsdValue_, L"—");
        return;
    }

    SetWindowTextW(balanceStatusValue_,
        result.isAvailable ? L"● 可用" : L"不可用");
    std::array<std::wstring, 2> values;
    std::size_t valueIndex = 0;
    for (const wchar_t* currency : {L"CNY", L"USD"})
    {
        const auto found = std::find_if(
            result.balances.begin(), result.balances.end(),
            [currency](const DeepSeekBalanceInfo& info)
            {
                return info.currency == currency;
            });
        if (found == result.balances.end())
        {
            values[valueIndex] = L"—";
        }
        else
        {
            values[valueIndex] = L"总 " + found->totalBalance
                + L"  充值 " + found->toppedUpBalance
                + L"  赠送 " + found->grantedBalance;
        }
        ++valueIndex;
    }
    SetWindowTextW(balanceValues_, values[0].c_str());
    SetWindowTextW(balanceUsdValue_, values[1].c_str());
}
