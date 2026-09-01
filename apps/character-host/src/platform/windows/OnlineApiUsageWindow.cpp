#include "platform/windows/OnlineApiUsageWindow.h"

#include "chat/DialogueCredentialStore.h"
#include "usage/OnlineApiUsageService.h"

#include <CommCtrl.h>

#include <algorithm>
#include <array>
#include <cstddef>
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
constexpr int InitialWidthDip = 1100;
constexpr int InitialHeightDip = 800;
constexpr int MinimumWidthDip = 880;
constexpr int MinimumHeightDip = 680;
constexpr int MarginDip = 12;
constexpr int GapDip = 10;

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

std::wstring FormatSummary(
    const OnlineApiUsageSummary& summary,
    bool detailed)
{
    std::wstring text = L"调用次数             " + FormatInteger(summary.callCount);
    text += L"\r\n成功 / 失败          " + FormatInteger(summary.successCount)
        + L" / " + FormatInteger(summary.failureCount);
    text += L"\r\n输入 Tokens          " + FormatInteger(summary.promptTokens);
    if (detailed)
    {
        text += L"\r\n  缓存命中           "
            + FormatInteger(summary.promptCacheHitTokens);
        text += L"\r\n  缓存未命中         "
            + FormatInteger(summary.promptCacheMissTokens);
    }
    text += L"\r\n输出 Tokens          " + FormatInteger(summary.completionTokens);
    text += L"\r\n总 Tokens            " + FormatInteger(summary.totalTokens);
    text += L"\r\n估算费用             ";
    text += summary.hasUnavailableEstimate
        ? L"—"
        : FormatCost(summary.estimatedCostUsd);
    if (detailed)
    {
        wchar_t latency[48]{};
        const double seconds = summary.callCount == 0
            ? 0.0
            : static_cast<double>(summary.totalLatencyMilliseconds)
                / static_cast<double>(summary.callCount) / 1000.0;
        swprintf_s(latency, L"%.2f s", seconds);
        text += L"\r\n平均延迟             ";
        text += latency;
    }
    return text;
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
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for Online API Usage Window failed");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_APPWINDOW, WindowClassName, WindowTitle,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME,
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
    currentGroup_ = providerValue_ = modelValue_ = onlineStatusValue_ = nullptr;
    balanceGroup_ = balanceStatusValue_ = balanceValues_ = nullptr;
    refreshBalanceButton_ = todayGroup_ = todayValues_ = nullptr;
    monthGroup_ = monthValues_ = sourcesGroup_ = sourcesValues_ = nullptr;
    recentLabel_ = recentList_ = nullptr;
    if (controlFont_ != nullptr)
    {
        DeleteObject(controlFont_);
        controlFont_ = nullptr;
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
        CreateControls();
        UpdateCurrentService();
        return 0;
    case WM_SIZE:
        LayoutControls(
            static_cast<int>(LOWORD(lParam)),
            static_cast<int>(HIWORD(lParam)));
        return 0;
    case WM_GETMINMAXINFO:
    {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
        const unsigned int dpi = GetDpiForWindow(windowHandle_);
        limits->ptMinTrackSize.x = Dip(MinimumWidthDip, dpi);
        limits->ptMinTrackSize.y = Dip(MinimumHeightDip, dpi);
        return 0;
    }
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
    currentGroup_ = CreateControl(instance_, windowHandle_, 0,
        L"BUTTON", L"当前对话服务", BS_GROUPBOX);
    providerValue_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"", SS_LEFT);
    modelValue_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"", SS_LEFT);
    onlineStatusValue_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"", SS_LEFT);

    balanceGroup_ = CreateControl(instance_, windowHandle_, 0,
        L"BUTTON", L"DeepSeek 账户余额", BS_GROUPBOX);
    balanceStatusValue_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"状态：未查询", SS_LEFT);
    balanceValues_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"人民币：—\r\n美元：—", SS_LEFT);
    refreshBalanceButton_ = CreateControl(instance_, windowHandle_, 0,
        L"BUTTON", L"刷新余额", BS_PUSHBUTTON | WS_TABSTOP,
        RefreshBalanceButtonId);

    todayGroup_ = CreateControl(instance_, windowHandle_, 0,
        L"BUTTON", L"今日", BS_GROUPBOX);
    todayValues_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"", SS_LEFT);
    monthGroup_ = CreateControl(instance_, windowHandle_, 0,
        L"BUTTON", L"本月", BS_GROUPBOX);
    monthValues_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"", SS_LEFT);
    sourcesGroup_ = CreateControl(instance_, windowHandle_, 0,
        L"BUTTON", L"调用来源（本月）", BS_GROUPBOX);
    sourcesValues_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"", SS_LEFT);
    recentLabel_ = CreateControl(instance_, windowHandle_, 0,
        L"STATIC", L"最近调用", SS_LEFT);
    recentList_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE,
        WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS);
    ListView_SetExtendedListViewStyle(
        recentList_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);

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

    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    if (SystemParametersInfoW(
            SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0))
    {
        controlFont_ = CreateFontIndirectW(&metrics.lfMessageFont);
    }
    if (controlFont_ != nullptr)
    {
        EnumChildWindows(windowHandle_, [](HWND child, LPARAM font) -> BOOL
        {
            SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
            return TRUE;
        }, reinterpret_cast<LPARAM>(controlFont_));
    }
}

void OnlineApiUsageWindow::LayoutControls(int width, int height) noexcept
{
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    const int margin = Dip(MarginDip, dpi);
    const int gap = Dip(GapDip, dpi);
    const int contentWidth = std::max(1, width - margin * 2);
    const int topHeight = Dip(112, dpi);
    const int leftTopWidth = (contentWidth - gap) * 2 / 5;
    const int rightTopWidth = contentWidth - gap - leftTopWidth;
    MoveWindow(currentGroup_, margin, margin, leftTopWidth, topHeight, TRUE);
    MoveWindow(providerValue_, margin + Dip(14, dpi), margin + Dip(24, dpi),
        leftTopWidth - Dip(28, dpi), Dip(22, dpi), TRUE);
    MoveWindow(modelValue_, margin + Dip(14, dpi), margin + Dip(48, dpi),
        leftTopWidth - Dip(28, dpi), Dip(22, dpi), TRUE);
    MoveWindow(onlineStatusValue_, margin + Dip(14, dpi), margin + Dip(74, dpi),
        leftTopWidth - Dip(28, dpi), Dip(22, dpi), TRUE);

    const int balanceX = margin + leftTopWidth + gap;
    MoveWindow(balanceGroup_, balanceX, margin, rightTopWidth, topHeight, TRUE);
    MoveWindow(balanceStatusValue_, balanceX + Dip(14, dpi), margin + Dip(24, dpi),
        rightTopWidth - Dip(140, dpi), Dip(22, dpi), TRUE);
    MoveWindow(balanceValues_, balanceX + Dip(14, dpi), margin + Dip(49, dpi),
        rightTopWidth - Dip(28, dpi), Dip(50, dpi), TRUE);
    MoveWindow(refreshBalanceButton_,
        balanceX + rightTopWidth - Dip(112, dpi), margin + Dip(20, dpi),
        Dip(96, dpi), Dip(30, dpi), TRUE);

    const int statsY = margin + topHeight + gap;
    const int statsHeight = Dip(205, dpi);
    const int statsWidth = (contentWidth - gap) / 2;
    MoveWindow(todayGroup_, margin, statsY, statsWidth, statsHeight, TRUE);
    MoveWindow(todayValues_, margin + Dip(14, dpi), statsY + Dip(24, dpi),
        statsWidth - Dip(28, dpi), statsHeight - Dip(32, dpi), TRUE);
    MoveWindow(monthGroup_, margin + statsWidth + gap, statsY,
        contentWidth - statsWidth - gap, statsHeight, TRUE);
    MoveWindow(monthValues_, margin + statsWidth + gap + Dip(14, dpi),
        statsY + Dip(24, dpi), statsWidth - Dip(28, dpi),
        statsHeight - Dip(32, dpi), TRUE);

    const int sourcesY = statsY + statsHeight + gap;
    const int sourcesHeight = Dip(110, dpi);
    MoveWindow(sourcesGroup_, margin, sourcesY, contentWidth, sourcesHeight, TRUE);
    MoveWindow(sourcesValues_, margin + Dip(14, dpi), sourcesY + Dip(24, dpi),
        contentWidth - Dip(28, dpi), sourcesHeight - Dip(30, dpi), TRUE);

    const int recentY = sourcesY + sourcesHeight + gap;
    MoveWindow(recentLabel_, margin, recentY, contentWidth, Dip(22, dpi), TRUE);
    const int listY = recentY + Dip(24, dpi);
    MoveWindow(recentList_, margin, listY, contentWidth,
        std::max(Dip(120, dpi), height - listY - margin), TRUE);

    const std::array<int, 10> columnDips{100, 90, 90, 120, 80, 80, 80, 75, 90, 100};
    for (int index = 0; index < static_cast<int>(columnDips.size()); ++index)
    {
        ListView_SetColumnWidth(recentList_, index, Dip(
            columnDips[static_cast<std::size_t>(index)], dpi));
    }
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
            SetWindowTextW(providerValue_, L"Provider：DeepSeek");
            const wchar_t* friendlyModel = ModelName(dialogue_.deepSeek.model);
            std::wstring model = L"模型：";
            model += friendlyModel == nullptr ? dialogue_.deepSeek.model : friendlyModel;
            SetWindowTextW(modelValue_, model.c_str());
            SetWindowTextW(onlineStatusValue_, L"在线 API 当前已启用");
        }
        else
        {
            SetWindowTextW(providerValue_, L"Provider：本地 Ollama");
            std::wstring model = L"模型：" + dialogue_.ollama.model;
            SetWindowTextW(modelValue_, model.c_str());
            SetWindowTextW(onlineStatusValue_, L"在线 API 当前未启用");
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
        SetWindowTextW(todayValues_, FormatSummary(snapshot.today, true).c_str());
        SetWindowTextW(monthValues_, FormatSummary(snapshot.currentMonth, false).c_str());

        std::wstring sources;
        for (const OnlineApiUsageSourceSummary& item : snapshot.currentMonthBySource)
        {
            if (item.callCount == 0 && item.source == OnlineApiUsageSource::Other)
            {
                continue;
            }
            const std::uint64_t percent = snapshot.currentMonth.callCount == 0
                ? 0
                : (item.callCount * 100 + snapshot.currentMonth.callCount / 2)
                    / snapshot.currentMonth.callCount;
            if (!sources.empty()) sources += L"\r\n";
            sources += SourceName(item.source);
            sources += L"  ";
            sources += FormatInteger(item.callCount);
            sources += L" 次  ";
            sources += FormatInteger(percent);
            sources += L"%";
        }
        SetWindowTextW(sourcesValues_, sources.c_str());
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
            L"状态：DeepSeek API 密钥尚未配置。");
        SetWindowTextW(balanceValues_, L"人民币：—\r\n美元：—");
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
    SetWindowTextW(balanceStatusValue_, L"状态：查询中…");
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
        SetWindowTextW(balanceStatusValue_, L"状态：查询失败");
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
                L"状态：DeepSeek API 密钥尚未配置。");
        }
        else if (result.status == DeepSeekBalanceQueryStatus::HttpError
            && result.httpStatus > 0)
        {
            const std::wstring status = L"状态：查询失败（HTTP "
                + std::to_wstring(result.httpStatus) + L"）";
            SetWindowTextW(balanceStatusValue_, status.c_str());
        }
        else
        {
            SetWindowTextW(balanceStatusValue_, L"状态：查询失败");
        }
        SetWindowTextW(balanceValues_, L"人民币：—\r\n美元：—");
        return;
    }

    SetWindowTextW(balanceStatusValue_,
        result.isAvailable ? L"状态：可用" : L"状态：不可用");
    std::wstring values;
    for (const wchar_t* currency : {L"CNY", L"USD"})
    {
        const auto found = std::find_if(
            result.balances.begin(), result.balances.end(),
            [currency](const DeepSeekBalanceInfo& info)
            {
                return info.currency == currency;
            });
        if (!values.empty()) values += L"\r\n";
        values += std::wstring(std::wstring_view(currency) == L"CNY"
            ? L"人民币" : L"美元") + L"：";
        if (found == result.balances.end())
        {
            values += L"—";
        }
        else
        {
            values += L"总 " + found->totalBalance
                + L"  充值 " + found->toppedUpBalance
                + L"  赠送 " + found->grantedBalance;
        }
    }
    SetWindowTextW(balanceValues_, values.c_str());
}
