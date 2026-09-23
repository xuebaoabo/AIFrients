#include "platform/windows/ReminderWindow.h"
#include "platform/windows/ReminderToastWindow.h"
#include "platform/windows/FloatingMenuWindow.h"
#include "platform/windows/MemoWindow.h"
#include "reminder/ReminderStore.h"

#include <wincodec.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

// The local page must never make an inference request. Fail if it does.
ChatClient::ChatClient(ChatRequestOptions) { throw std::runtime_error("Unexpected model request"); }
ChatResponse ChatClient::CompleteAuxiliary(std::wstring_view, std::wstring_view,
    OnlineApiUsageSource, AuxiliaryCompletionOptions) const { throw std::runtime_error("Unexpected model request"); }

namespace
{
int checks = 0;
void Expect(bool condition, const char* message)
{
    ++checks;
    if (!condition) throw std::runtime_error(message);
}
HWND Window(const wchar_t* className, const wchar_t* title = nullptr)
{
    struct Search { const wchar_t* name; const wchar_t* title; HWND window = nullptr; } search{className, title};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM data) -> BOOL
    {
        auto& search = *reinterpret_cast<Search*>(data);
        wchar_t name[128]{}; GetClassNameW(window, name, 128);
        wchar_t title[128]{}; GetWindowTextW(window, title, 128);
        if (std::wstring_view(name) == search.name && (!search.title || std::wstring_view(title) == search.title))
        { search.window = window; return FALSE; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.window;
}
void Pump()
{
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&message); DispatchMessageW(&message);
    }
}
void Click(HWND window, int id) { SendMessageW(GetDlgItem(window, id), BM_CLICK, 0, 0); }
std::wstring Value(HWND control)
{
    wchar_t value[32]{}; GetWindowTextW(control, value, 32);
    return value;
}
void Select(HWND window, int row)
{
    SendMessageW(GetDlgItem(window, 400), LB_SETCURSEL, row, 0);
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(400, LBN_SELCHANGE), reinterpret_cast<LPARAM>(GetDlgItem(window, 400)));
}
std::uint64_t LocalUtc(int year, int month, int day, int hour, int minute)
{
    SYSTEMTIME local{}, utc{};
    local.wYear = static_cast<WORD>(year); local.wMonth = static_cast<WORD>(month); local.wDay = static_cast<WORD>(day);
    local.wHour = static_cast<WORD>(hour); local.wMinute = static_cast<WORD>(minute);
    FILETIME file{};
    Expect(TzSpecificLocalTimeToSystemTime(nullptr, &local, &utc) && SystemTimeToFileTime(&utc, &file), "Local test clock conversion");
    return (static_cast<std::uint64_t>(file.dwHighDateTime) << 32) | file.dwLowDateTime;
}
void SaveWindows(std::initializer_list<HWND> windows, const std::filesystem::path& path)
{
    RECT r{};
    for (const auto window : windows)
    {
        RECT client{}; GetClientRect(window, &client);
        r.right += client.right + 16;
        r.bottom = std::max(r.bottom, client.bottom);
    }
    r.right -= 16;
    const HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info{}; info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = r.right; info.bmiHeader.biHeight = -r.bottom;
    info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    const HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    Expect(dc && bitmap && bits, "Capture surface");
    const auto previous = SelectObject(dc, bitmap);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    int x = 0;
    for (const auto window : windows)
    {
        const int state = SaveDC(dc);
        SetViewportOrgEx(dc, x, 0, nullptr);
        HRGN region = CreateRectRgn(0, 0, 0, 0);
        if (GetWindowRgn(window, region) != ERROR)
        {
            OffsetRgn(region, x, 0);
            SelectClipRgn(dc, region);
        }
        SendMessageW(window, WM_PRINT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT | PRF_CHILDREN | PRF_ERASEBKGND);
        RestoreDC(dc, state); DeleteObject(region);
        RECT client{}; GetClientRect(window, &client);
        x += client.right + 16;
    }
    GdiFlush();
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> wic;
    Expect(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))), "WIC factory");
    ComPtr<IWICBitmap> source;
    Expect(SUCCEEDED(wic->CreateBitmapFromHBITMAP(bitmap, nullptr, WICBitmapIgnoreAlpha, &source)), "Capture source");
    ComPtr<IWICStream> stream;
    Expect(SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)), "Capture stream");
    ComPtr<IWICBitmapEncoder> encoder;
    Expect(SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)), "PNG encoder");
    ComPtr<IWICBitmapFrameEncode> frame;
    Expect(SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)), "PNG frame");
    Expect(SUCCEEDED(frame->WriteSource(source.Get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()), "PNG save");
    SelectObject(dc, previous); DeleteObject(bitmap); DeleteDC(dc);
}

void SaveWindow(HWND window, const std::filesystem::path& path) { SaveWindows({window}, path); }

void CompareNotebookPages(const std::filesystem::path& root, HWND reminder, UINT dpi)
{
    const auto suffix = std::to_string(dpi);
    MemoService memos; memos.Initialize(root / ("memos-" + suffix + ".json"));
    TodoService todos; todos.Initialize(root / ("todos-" + suffix + ".json"));
    for (const auto text : {L"给妈妈打电话\n分享最近的生活 ♡", L"下午回邮件\n处理合作方的方案", L"记得喝水\n多喝水，身体更棒！"})
        Expect(memos.Save({}, text) && todos.Save({}, text), "Isolated memo and todo comparison fixtures");
    MemoWindow memo(memos), todo(todos);
    const RECT anchor{-5500, -2500, -5300, -2000}, work{-6000, -4000, -3000, -1000};
    memo.Show(nullptr, anchor, work, dpi, false);
    todo.Show(nullptr, anchor, work, dpi, false);
    const auto memoHwnd = Window(L"AIFriends.Memo.F1", L"备忘录 · 小棉");
    const auto todoHwnd = Window(L"AIFriends.Memo.F1", L"待办 · 小棉");
    Expect(memoHwnd && todoHwnd, "Real memo and todo windows open for comparison");
    Expect(!IsWindowVisible(GetDlgItem(todoHwnd, 214)), "Todo completion uses the list rather than a redundant footer action");
    SendMessageW(GetDlgItem(todoHwnd, 200), LB_SETCURSEL, 0, 0);
    SendMessageW(todoHwnd, WM_COMMAND, MAKEWPARAM(200, LBN_SELCHANGE), reinterpret_cast<LPARAM>(GetDlgItem(todoHwnd, 200)));
    MSG todoKey{}; todoKey.hwnd = GetDlgItem(todoHwnd, 200); todoKey.message = WM_KEYDOWN; todoKey.wParam = VK_SPACE;
    Expect(todo.PreTranslateMessage(todoKey) && todos.Items().front().completed,
        "Space still completes a todo after removing the duplicate footer action");
    SetFocus(nullptr);
    RECT reference{}; GetClientRect(memoHwnd, &reference);
    const HRGN paper = CreateRectRgn(0, 0, 0, 0), other = CreateRectRgn(0, 0, 0, 0);
    GetWindowRgn(memoHwnd, paper);
    for (const auto window : {todoHwnd, reminder})
    {
        RECT bounds{}; GetClientRect(window, &bounds);
        GetWindowRgn(window, other);
        Expect(EqualRect(&reference, &bounds) && EqualRgn(paper, other), "Notebook sizes and binding silhouettes match across all three real windows");
    }
    DeleteObject(paper); DeleteObject(other);
    SaveWindows({memoHwnd, todoHwnd, reminder}, root / ("notebook-comparison-" + suffix + ".png"));
    memo.Destroy(); todo.Destroy();
}

void ScheduleTests()
{
    const auto now = LocalUtc(2026, 12, 31, 14, 20);
    Expect(ResolveReminderTime(ReminderTimeChoice::TenMinutes, {}, now) == now + 10 * 600000000ULL, "Ten minute relative choice");
    Expect(ResolveReminderTime(ReminderTimeChoice::ThirtyMinutes, {}, now) == now + 30 * 600000000ULL, "Thirty minute relative choice");
    Expect(ResolveReminderTime(ReminderTimeChoice::OneHour, {}, now) == now + 60 * 600000000ULL, "One hour relative choice");
    Expect(ResolveReminderTime(ReminderTimeChoice::Today, L"13:00", now) < now, "Past today never silently advances to tomorrow");
    Expect(ResolveReminderTime(ReminderTimeChoice::Tomorrow, L"09:30", now) == LocalUtc(2027, 1, 1, 9, 30), "Tomorrow crosses the calendar year");
    Expect(ResolveReminderTime(ReminderTimeChoice::Today, L"24:00", now) == 0, "Invalid hour rejected");
    Expect(ResolveReminderTime(ReminderTimeChoice::Today, L"12:60", now) == 0, "Invalid minute rejected");
    Expect(ResolveReminderTime(ReminderTimeChoice::Today, L"09:3x", now) == 0, "Incomplete clock rejected");
    Expect(ResolveReminderTime(ReminderTimeChoice::None, {}, now) == 0, "A time must be chosen explicitly");
}

void StoreTests(const std::filesystem::path& root)
{
    ReminderService service;
    const auto path = root / "operations.jsonl";
    service.SetStorePath(path); service.Load();
    const auto future = GetCurrentReminderUtcFileTime() + 10 * 600000000ULL;
    const auto created = service.CreateDirect(L"  回邮件，处理合作方的方案  ", future);
    Expect(created.success && created.reminderId, "Create directly without chat");
    const auto id = *created.reminderId;
    Expect(service.GetPendingSnapshot().front().text == L"回邮件，处理合作方的方案", "Stored text is trimmed");
    ReminderService reloaded; reloaded.SetStorePath(path); reloaded.Load();
    Expect(reloaded.GetPendingSnapshot().size() == 1, "Created reminder survives reload");
    Expect(service.RescheduleDirect(id, future + 600000000ULL).success, "Explicit reschedule");
    Expect(service.GetPendingSnapshot().front().id == id && service.GetPendingSnapshot().front().text == L"回邮件，处理合作方的方案", "Reschedule retains identity and text");
    Expect(!service.RescheduleDirect(id, 1).success, "Past time rejected by service");
    Expect(!service.CancelDirect(id + 100).success, "Stale id cannot cancel another item");
    const HANDLE locked = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Expect(locked != INVALID_HANDLE_VALUE, "Lock store for failure simulation");
    Expect(!service.CancelDirect(id).success && service.GetPendingSnapshot().size() == 1, "Failed cancel retains pending item");
    Expect(!service.MarkDelivered(id) && service.GetPendingSnapshot().size() == 1, "Failed delivery save remains retryable");
    CloseHandle(locked);
    Expect(service.MarkDelivered(id) && service.GetPendingSnapshot().empty(), "Delivery removes item after durable save");
    Expect(!service.CreateDirect(L"", future).success, "Empty content rejected");
    Expect(!service.CreateDirect(std::wstring(121, L'棉'), future).success, "Overlong content rejected");
    for (std::size_t i = 0; i < MaximumPendingReminders; ++i) Expect(service.CreateDirect(L"容量检查", future).success, "Fill pending capacity");
    Expect(service.CreateDirect(L"超过容量", future).failure == ReminderOperationFailure::CapacityReached, "Capacity enforced");
    const auto corrupt = root / "corrupt.jsonl";
    std::ofstream(corrupt) << "invalid data";
    ReminderService broken; broken.SetStorePath(corrupt); broken.Load();
    Expect(!broken.CreateDirect(L"不要覆盖损坏数据", future).success, "Unreadable store is not overwritten");
}

void WindowTests(const std::filesystem::path& root)
{
    ReminderService service; service.SetStorePath(root / "window.jsonl"); service.Load();
    ReminderWindow page(service);
    // All pixels come from our real HWNDs. Test windows stay outside the desktop.
    const RECT anchor{-5500, -2500, -5300, -2000}, work{-6000, -4000, -3000, -1000};
    page.Show(nullptr, anchor, work, 96, false);
    const HWND window = Window(L"AIFriends.Reminder.F4");
    Expect(window != nullptr, "Real reminder window opens");
    Expect(!IsWindowEnabled(GetDlgItem(window, 412)) && !IsWindowEnabled(GetDlgItem(window, 413)), "Selection actions disabled without a selection");
    Expect(!IsWindowVisible(GetDlgItem(window, 412)) && !IsWindowVisible(GetDlgItem(window, 413)),
        "Reminder selection actions do not clutter the empty form");
    SetWindowTextW(GetDlgItem(window, 401), L"下午回邮件，处理合作方的方案");
    Click(window, 414); Click(window, 411);
    Expect(service.GetPendingSnapshot().size() == 1, "Create button persists a reminder");
    const auto id = service.GetPendingSnapshot().front().id;
    Select(window, 0);
    Expect(IsWindowVisible(GetDlgItem(window, 412)) && IsWindowVisible(GetDlgItem(window, 413)),
        "Selecting a reminder exposes reschedule and cancel actions");
    Click(window, 415); Click(window, 412);
    Expect(service.GetPendingSnapshot().front().id == id, "Reschedule button preserves reminder identity");
    Expect(service.GetPendingSnapshot().front().dueAtFileTime > GetCurrentReminderUtcFileTime() + 29 * 600000000ULL, "Reschedule button applies chosen time");
    Select(window, 0); Click(window, 413);
    Expect(service.GetPendingSnapshot().empty(), "Cancel button removes selected reminder");
    SetWindowTextW(GetDlgItem(window, 401), L"中文输入草稿");
    SendMessageW(GetDlgItem(window, 401), WM_IME_STARTCOMPOSITION, 0, 0);
    MSG enter{}; enter.hwnd = GetDlgItem(window, 401); enter.message = WM_KEYDOWN; enter.wParam = VK_RETURN;
    Expect(!page.PreTranslateMessage(enter) && service.GetPendingSnapshot().empty(), "IME confirmation cannot create a reminder");
    enter.wParam = VK_ESCAPE;
    Expect(!page.PreTranslateMessage(enter) && page.IsVisible(), "IME escape cannot close the page");
    SendMessageW(GetDlgItem(window, 401), WM_IME_ENDCOMPOSITION, 0, 0);
    page.Hide(); page.Show(nullptr, anchor, work, 96, false);
    Expect(GetWindowTextLengthW(GetDlgItem(window, 401)) == 6, "Hiding preserves draft");

    const auto timeInput = GetDlgItem(window, 402);
    SetWindowTextW(timeInput, L"09:07");
    Click(window, 419);
    const HWND picker = Window(L"AIFriends.ReminderTimePicker.F4");
    Expect(picker && IsWindowVisible(picker), "Styled time picker opens from the dropdown");
    Expect(SendMessageW(GetDlgItem(picker, 500), LB_GETCURSEL, 0, 0) == 9
        && SendMessageW(GetDlgItem(picker, 501), LB_GETCURSEL, 0, 0) == 7, "Picker restores the manually entered hour and arbitrary minute");
    const auto minuteTop = SendMessageW(GetDlgItem(picker, 501), LB_GETTOPINDEX, 0, 0);
    SendMessageW(GetDlgItem(picker, 501), WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), 0);
    Expect(SendMessageW(GetDlgItem(picker, 501), LB_GETTOPINDEX, 0, 0) > minuteTop,
        "Mouse wheel reaches minutes beyond the five visible rows without stock scrollbars");
    SendMessageW(GetDlgItem(picker, 501), LB_SETTOPINDEX, minuteTop, 0);
    SendMessageW(GetDlgItem(picker, 500), WM_KEYDOWN, VK_DOWN, 0);
    MSG pickerKey{}; pickerKey.hwnd = GetDlgItem(picker, 500); pickerKey.message = WM_KEYDOWN; pickerKey.wParam = VK_RIGHT;
    Expect(page.PreTranslateMessage(pickerKey) && GetFocus() == GetDlgItem(picker, 501), "Right arrow moves from hours to minutes");
    SendMessageW(GetDlgItem(picker, 501), WM_KEYDOWN, VK_DOWN, 0);
    Expect(SendMessageW(GetDlgItem(picker, 500), LB_GETCURSEL, 0, 0) == 10
        && SendMessageW(GetDlgItem(picker, 501), LB_GETCURSEL, 0, 0) == 8, "Arrow keys edit both clock columns");
    pickerKey.hwnd = GetDlgItem(picker, 501); pickerKey.wParam = VK_ESCAPE;
    Expect(page.PreTranslateMessage(pickerKey) && !IsWindowVisible(picker) && page.IsVisible()
        && Value(timeInput) == L"09:07", "Escape dismisses only the picker and preserves the previous clock");

    pickerKey.hwnd = timeInput; pickerKey.wParam = VK_F4;
    Expect(page.PreTranslateMessage(pickerKey) && IsWindowVisible(picker), "F4 opens the clock without a mouse");
    SendMessageW(GetDlgItem(picker, 500), LB_SETCURSEL, 14, 0);
    SendMessageW(GetDlgItem(picker, 501), LB_SETCURSEL, 37, 0);
    SendMessageW(GetDlgItem(picker, 500), LB_SETTOPINDEX, 12, 0);
    SendMessageW(GetDlgItem(picker, 501), LB_SETTOPINDEX, 35, 0);
    SaveWindow(picker, root / "reminder-time-picker-96.png");
    pickerKey.hwnd = GetDlgItem(picker, 501); pickerKey.wParam = VK_RETURN;
    Expect(page.PreTranslateMessage(pickerKey) && !IsWindowVisible(picker) && Value(timeInput) == L"14:37"
        && service.GetPendingSnapshot().empty(), "Enter confirms an exact minute without creating a reminder");

    Click(window, 419);
    SendMessageW(GetDlgItem(picker, 501), LB_SETCURSEL, 0, 0);
    SendMessageW(picker, WM_ACTIVATE, WA_INACTIVE, 0);
    Expect(!IsWindowVisible(picker) && Value(timeInput) == L"14:37", "Losing activation discards the unconfirmed selection");
    Click(window, 418); Click(window, 419);
    SendMessageW(GetDlgItem(picker, 500), LB_SETCURSEL, 0, 0);
    SendMessageW(GetDlgItem(picker, 501), LB_SETCURSEL, 59, 0);
    Click(picker, 502);
    Expect(Value(timeInput) == L"00:59" && !IsWindowVisible(picker), "Confirm button supports midnight hour and minute 59");
    Click(window, 411);
    Expect(service.GetPendingSnapshot().size() == 1 && service.GetPendingSnapshot().front().dueAtFileTime
        == ResolveReminderTime(ReminderTimeChoice::Tomorrow, L"00:59", GetCurrentReminderUtcFileTime()), "Clock confirmation preserves the selected tomorrow date");
    Select(window, 0); Click(window, 413);
    Click(window, 419); page.Hide();
    Expect(!IsWindowVisible(picker), "Hiding the reminder page also hides its clock popup");
    page.Show(nullptr, anchor, work, 96, false);
    SetWindowTextW(GetDlgItem(window, 401), L"");
    const auto now = GetCurrentReminderUtcFileTime();
    Expect(service.CreateDirect(L"下午回邮件，处理合作方的方案", now + 3 * 60 * 600000000ULL).success, "Email fixture");
    page.Refresh(); SendMessageW(window, WM_TIMER, 2, 0);
    SaveWindow(window, root / "reminder-single-96.png");
    Expect(service.CreateDirect(L"给妈妈打电话，分享最近的生活 ♡", ResolveReminderTime(ReminderTimeChoice::Tomorrow, L"20:00", now)).success, "Phone fixture");
    Expect(service.CreateDirect(L"记得喝水，多喝水，身体更棒！", now + 30 * 600000000ULL).success, "Water fixture");
    page.Refresh();
    SendMessageW(window, WM_TIMER, 2, 0);
    SaveWindow(window, root / "reminder-96.png");
    CompareNotebookPages(root, window, 96);
    Select(window, 0);
    const auto externalId = service.GetPendingSnapshot().front().id;
    Expect(service.CancelDirect(externalId).success, "External cancellation fixture");
    page.Refresh();
    Expect(!IsWindowEnabled(GetDlgItem(window, 413)), "External cancellation clears stale selection");
    // Exercise scaling with the same native controls and production renderer.
    page.Hide(); page.Show(nullptr, anchor, work, 144, false);
    Pump(); SaveWindow(window, root / "reminder-144.png");
    Expect(page.IsVisible(), "Page remains usable at 150 percent DPI");
    CompareNotebookPages(root, window, 144);
    SetWindowTextW(timeInput, L"14:37"); Click(window, 419);
    Expect(IsWindowVisible(picker), "Clock remains usable at 150 percent DPI");
    SaveWindow(picker, root / "reminder-time-picker-144.png");
    page.Hide(); page.Show(nullptr, anchor, {-6000, -2500, -3000, -1900}, 120, false);
    SaveWindow(window, root / "reminder-short-screen.png");
    page.Destroy();
    Expect(!IsWindow(window) && !IsWindow(picker), "Page destroys itself and its clock popup");

    ReminderToastWindow toast;
    toast.Show(nullptr, anchor, work, 96, false, {1, L"下午回邮件", now, now});
    const HWND notice = Window(L"AIFriends.ReminderToast.F4");
    Expect(notice && (GetWindowLongPtrW(notice, GWL_EXSTYLE) & WS_EX_NOACTIVATE), "Toast cannot steal focus");
    SaveWindow(notice, root / "reminder-toast.png");
    SendMessageW(notice, WM_TIMER, 1, 0);
    Expect(!toast.IsVisible(), "Toast hides after timeout");
    FloatingMenuWindow menu;
    bool opened = false;
    menu.onAction = [&](FloatingMenuAction action) { opened = action == FloatingMenuAction::CharacterSettings; };
    menu.Show(nullptr, anchor, work, 96, false);
    const HWND menuWindow = Window(L"AIFriends.FloatingMenu.F1");
    RECT arcPosition{}; GetWindowRect(menuWindow, &arcPosition);
    Expect(arcPosition.top == anchor.top - 24,
        "Arc follows the character's upper body instead of floating far above it");
    const HWND arcBackdrop = Window(L"AIFriends.F1.SoftShadow");
    Expect(IsWindowVisible(arcBackdrop),
        "Arc keeps a translucent visual rail behind its separate hit targets");
    Expect((GetWindowLongPtrW(arcBackdrop, GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0
        && SendMessageW(arcBackdrop, WM_NCHITTEST, 0, 0) == HTTRANSPARENT,
        "Arc backdrop remains transparent to desktop input");
    Expect(IsWindowEnabled(GetDlgItem(menuWindow, 103)), "Appearance arc entry enabled");
    HRGN arcRegion = CreateRectRgn(0, 0, 0, 0);
    Expect(GetWindowRgn(menuWindow, arcRegion) != ERROR
        && !PtInRegion(arcRegion, 0, 0)
        && !PtInRegion(arcRegion, 116, 239)
        && PtInRegion(arcRegion, 48, 42), "Arc menu only intercepts its floating buttons");
    DeleteObject(arcRegion);
    Click(menuWindow, 103);
    Expect(opened, "Arc menu dispatches appearance settings");
    menu.Show(nullptr, anchor, work, 96, false);
    SaveWindow(menuWindow, root / "settings-arc-menu.png");
    Expect(Value(GetDlgItem(menuWindow, 102)) == L"声音" && !IsWindowVisible(GetDlgItem(menuWindow, 106)),
        "Arc shows voice but keeps the seventh tool control hidden");
    MSG menuKey{}; menuKey.hwnd = GetDlgItem(menuWindow, 101); menuKey.message = WM_KEYDOWN; menuKey.wParam = VK_UP;
    Expect(menu.PreTranslateMessage(menuKey) && GetFocus() == GetDlgItem(menuWindow, 100), "Up moves from daily to chat");
    menuKey.hwnd = GetFocus(); menuKey.wParam = VK_UP;
    Expect(menu.PreTranslateMessage(menuKey) && GetFocus() == GetDlgItem(menuWindow, 105), "Up wraps around arc actions");
    menuKey.hwnd = GetFocus(); menuKey.wParam = VK_DOWN;
    Expect(menu.PreTranslateMessage(menuKey) && GetFocus() == GetDlgItem(menuWindow, 100), "Down wraps to the first arc action");
    menuKey.hwnd = GetFocus(); menuKey.wParam = VK_HOME;
    Expect(menu.PreTranslateMessage(menuKey) && GetFocus() == GetDlgItem(menuWindow, 101), "Home reaches daily action");
    menuKey.hwnd = GetFocus(); menuKey.wParam = VK_DOWN;
    Expect(menu.PreTranslateMessage(menuKey) && GetFocus() == GetDlgItem(menuWindow, 102), "Down reaches voice action");
    bool voiceOpened = false;
    menu.onAction = [&](FloatingMenuAction action) { voiceOpened = action == FloatingMenuAction::VoiceSettings; };
    menuKey.hwnd = GetFocus(); menuKey.wParam = VK_RETURN;
    Expect(menu.PreTranslateMessage(menuKey) && voiceOpened && !menu.IsVisible(), "Enter dispatches voice settings and dismisses arc menu");
    menu.Show(nullptr, anchor, work, 96, false);
    bool settingsOpened = false;
    menu.onAction = [&](FloatingMenuAction action)
    {
        if (action == FloatingMenuAction::Tools) menu.ShowTools();
        else settingsOpened = action == FloatingMenuAction::More;
    };
    Click(menuWindow, 105);
    Expect(menu.IsVisible() && Value(GetDlgItem(menuWindow, 106)) == L"打开设置中心",
        "More opens the vertical quick-entry menu");
    RECT toolsBounds{}; GetClientRect(menuWindow, &toolsBounds);
    Expect(toolsBounds.right == FloatingToolVisuals::MenuWidth
        && toolsBounds.bottom == FloatingToolVisuals::MenuHeight,
        "Quick-entry menu uses its compact vertical size");
    menuKey.hwnd = GetDlgItem(menuWindow, 100); menuKey.wParam = VK_UP;
    Expect(menu.PreTranslateMessage(menuKey) && GetFocus() == GetDlgItem(menuWindow, 106),
        "Up wraps to the last quick entry");
    menuKey.hwnd = GetFocus(); menuKey.wParam = VK_DOWN;
    Expect(menu.PreTranslateMessage(menuKey) && GetFocus() == GetDlgItem(menuWindow, 100),
        "Down wraps to the first quick entry");
    SaveWindow(menuWindow, root / "floating-tools-menu.png");
    Click(menuWindow, 106);
    Expect(settingsOpened && !menu.IsVisible(), "Tool menu keeps its settings entry");
    menu.Show(nullptr, anchor, work, 144, false);
    RECT arcBounds{}; GetClientRect(menuWindow, &arcBounds);
    Expect(arcBounds.right == MulDiv(FloatingToolVisuals::ArcMenuWidth, 144, 96)
        && arcBounds.bottom == MulDiv(FloatingToolVisuals::ArcMenuHeight, 144, 96),
        "Arc menu scales evenly at 150 percent DPI");
    SaveWindow(menuWindow, root / "settings-arc-menu-144.png");
    menu.Hide();
    menu.Destroy();
    Expect(!IsWindow(menuWindow), "Menu window is released after use");
    toast.Destroy();
    Expect(!IsWindow(notice), "Toast window is released after use");
}
}

int wmain(int argc, wchar_t** argv)
{
    try
    {
        Expect(argc == 2, "Pass an isolated output directory");
        const auto root = std::filesystem::absolute(argv[1]) / ("run-" + std::to_string(GetCurrentProcessId()));
        std::filesystem::create_directories(root);
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES}; InitCommonControlsEx(&controls);
        ScheduleTests(); StoreTests(root); WindowTests(root);
        FloatingToolVisuals::ReleaseResources();
        CoUninitialize();
        std::cout << "PASS: " << checks << " checks. Artifacts: " << root.string() << std::endl;
        return 0;
    }
    catch (const std::exception& error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
