#include "platform/windows/DialogueTuningPage.h"

#include "chat/DialogueCredentialStore.h"
#include "platform/windows/RuntimeUiTheme.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cwchar>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
constexpr wchar_t PageClassName[] = L"AIFriendsDialogueTuningPage";
constexpr int DialogueModelComboId = 401;
constexpr int RefreshOllamaButtonId = 402;
constexpr int DialogueProviderComboId = 403;
constexpr int DeepSeekApiKeyEditId = 404;
constexpr int ClearDeepSeekApiKeyButtonId = 405;
constexpr int ProactiveEnabledCheckId = 410;
constexpr int ProactiveIdleEditId = 411;
constexpr int ProactiveCooldownEditId = 412;
constexpr int ProactiveMaxPerDayEditId = 413;
constexpr int ProactiveQuietHoursCheckId = 414;
constexpr int ProactiveQuietStartEditId = 415;
constexpr int ProactiveQuietEndEditId = 416;
constexpr int ProactiveVoiceEnabledCheckId = 417;
constexpr int ReminderVoiceEnabledCheckId = 418;
constexpr int ProactiveReturnGreetingEnabledCheckId = 419;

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
    int id)
{
    HWND control = CreateWindowExW(
        extendedStyle,
        className,
        text,
        WS_CHILD | WS_VISIBLE | style,
        0,
        0,
        1,
        1,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        instance,
        nullptr);
    if (control == nullptr)
    {
        ThrowLastError("CreateWindowExW for Dialogue Tuning control failed");
    }
    assert(GetParent(control) == parent);
    return control;
}

void SetIntegerText(HWND edit, std::uint64_t value) noexcept
{
    wchar_t text[32]{};
    std::swprintf(
        text, std::size(text), L"%llu",
        static_cast<unsigned long long>(value));
    SetWindowTextW(edit, text);
}

bool TryReadUint32(HWND edit, std::uint32_t& value) noexcept
{
    wchar_t text[64]{};
    if (GetWindowTextW(edit, text, static_cast<int>(std::size(text))) <= 0
        || text[0] == L'-')
    {
        return false;
    }
    wchar_t* end = nullptr;
    errno = 0;
    const unsigned long long parsed = std::wcstoull(text, &end, 10);
    while (end != nullptr && *end == L' ') ++end;
    if (errno == ERANGE || end == nullptr || end == text || *end != L'\0'
        || parsed > std::numeric_limits<std::uint32_t>::max())
    {
        return false;
    }
    value = static_cast<std::uint32_t>(parsed);
    return true;
}

std::wstring GetControlText(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    if (length <= 0) return {};
    std::wstring value(static_cast<std::size_t>(length) + 1U, L'\0');
    const int copied = GetWindowTextW(control, value.data(), length + 1);
    value.resize(copied > 0 ? static_cast<std::size_t>(copied) : 0U);
    return value;
}

BOOL CALLBACK SetChildFont(HWND child, LPARAM font) noexcept
{
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
    return TRUE;
}
}

DialogueTuningPage::~DialogueTuningPage()
{
    Destroy();
}

void DialogueTuningPage::Create(
    HINSTANCE instance,
    HWND parent,
    AIFriendsRuntimeConfig& config)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("Dialogue Tuning Page already owns an HWND.");
    }
    instance_ = instance;
    config_ = &config;
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &DialogueTuningPage::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = PageClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for Dialogue Tuning Page failed");
    }
    windowClassRegistered_ = true;
    windowHandle_ = CreateWindowExW(
        WS_EX_CONTROLPARENT,
        PageClassName,
        L"",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0,
        0,
        1,
        1,
        parent,
        nullptr,
        instance_,
        this);
    if (windowHandle_ == nullptr)
    {
        ThrowLastError("CreateWindowExW for Dialogue Tuning Page failed");
    }
    assert(GetParent(windowHandle_) == parent);
}

void DialogueTuningPage::Destroy() noexcept
{
    dialogueChangedCallback_ = {};
    proactiveChangedCallback_ = {};
    reminderChangedCallback_ = {};
    refreshOllamaCallback_ = {};
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;
    if (surfaceBrush_ != nullptr) DeleteObject(surfaceBrush_);
    if (sectionTitleFont_ != nullptr) DeleteObject(sectionTitleFont_);
    surfaceBrush_ = nullptr;
    sectionTitleFont_ = nullptr;
    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(PageClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
    config_ = nullptr;
}

void DialogueTuningPage::Show(bool visible) noexcept
{
    if (windowHandle_ == nullptr) return;
    ShowWindow(windowHandle_, visible ? SW_SHOW : SW_HIDE);
}

void DialogueTuningPage::Layout(
    int x,
    int y,
    int width,
    int height) noexcept
{
    if (windowHandle_ == nullptr) return;
    MoveWindow(windowHandle_, x, y, width, height, TRUE);
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    const int gap = Dip(16, dpi);
    const int row = Dip(38, dpi);
    const int buttonHeight = Dip(40, dpi);
    const int leftWidth = (width - gap) / 2;
    const int rightLeft = leftWidth + gap;
    const int rightWidth = width - leftWidth - gap;
    const int padding = Dip(20, dpi);
    const int serviceHeight = Dip(296, dpi);
    const int connectionHeight = Dip(176, dpi);
    const int connectionTop = serviceHeight + gap;
    const int reminderTop = connectionTop + connectionHeight + gap;
    const int reminderHeight = Dip(168, dpi);
    const int proactiveHeight = Dip(672, dpi);
    cardRectangles_[0] = RECT{0, 0, leftWidth, serviceHeight};
    cardRectangles_[1] = RECT{
        0, connectionTop, leftWidth, connectionTop + connectionHeight};
    cardRectangles_[2] = RECT{
        0, reminderTop, leftWidth, reminderTop + reminderHeight};
    cardRectangles_[3] = RECT{
        rightLeft, 0, rightLeft + rightWidth, proactiveHeight};

    const int serviceLeft = padding;
    const int serviceWidth = leftWidth - padding * 2;
    const int labelWidth = Dip(118, dpi);
    const int fieldLeft = serviceLeft + labelWidth;
    const int fieldWidth = serviceWidth - labelWidth;
    const int rowTop = Dip(64, dpi);
    auto placePair = [&](HWND label, HWND value, int top, int valueHeight)
    {
        MoveWindow(label, serviceLeft, top + Dip(9, dpi),
            labelWidth - gap, row, TRUE);
        MoveWindow(value, fieldLeft, top, fieldWidth, valueHeight, TRUE);
    };
    placePair(dialogueProviderLabel_, dialogueProviderValue_, rowTop, Dip(180, dpi));
    const int serviceRowGap = Dip(24, dpi);
    const int credentialTop = rowTop + row + serviceRowGap;
    MoveWindow(dialogueEndpointLabel_, serviceLeft, credentialTop + Dip(9, dpi),
        labelWidth - gap, row, TRUE);
    MoveWindow(deepSeekApiKeyLabel_, serviceLeft, credentialTop + Dip(9, dpi),
        labelWidth - gap, row, TRUE);
    const int clearWidth = Dip(72, dpi);
    MoveWindow(dialogueEndpointValue_, fieldLeft, credentialTop,
        fieldWidth, row, TRUE);
    MoveWindow(deepSeekApiKeyEdit_, fieldLeft, credentialTop,
        fieldWidth - clearWidth - gap, row, TRUE);
    MoveWindow(clearDeepSeekApiKeyButton_, fieldLeft + fieldWidth - clearWidth,
        credentialTop, clearWidth, row, TRUE);
    const int modelTop = credentialTop + row + serviceRowGap;
    MoveWindow(dialogueModelLabel_, serviceLeft, modelTop + Dip(9, dpi),
        labelWidth - gap, row, TRUE);
    MoveWindow(dialogueModelCombo_, fieldLeft, modelTop,
        fieldWidth, Dip(180, dpi), TRUE);
    const int refreshWidth = Dip(128, dpi);
    MoveWindow(refreshOllamaButton_, fieldLeft + fieldWidth - refreshWidth,
        modelTop + row + Dip(4, dpi), refreshWidth, buttonHeight, TRUE);

    MoveWindow(dialogueStatusLabel_, padding, connectionTop + Dip(56, dpi),
        Dip(118, dpi), row, TRUE);
    MoveWindow(dialogueStatusValue_, padding + Dip(118, dpi),
        connectionTop + Dip(56, dpi), leftWidth - Dip(158, dpi), row, TRUE);
    MoveWindow(dialogueEffectiveLabel_, padding, connectionTop + Dip(112, dpi),
        Dip(150, dpi), row, TRUE);
    MoveWindow(dialogueEffectiveValue_, padding + Dip(150, dpi),
        connectionTop + Dip(112, dpi), leftWidth - Dip(190, dpi), row, TRUE);
    MoveWindow(reminderVoiceEnabledCheck_, padding, reminderTop + Dip(54, dpi),
        Dip(180, dpi), row, TRUE);
    MoveWindow(reminderHelpLabel_, padding, reminderTop + Dip(96, dpi),
        leftWidth - padding * 2, Dip(24, dpi), TRUE);

    const int proactiveLeft = rightLeft + padding;
    const int checksTop = Dip(78, dpi);
    MoveWindow(proactiveEnabledCheck_, proactiveLeft, checksTop,
        Dip(220, dpi), row, TRUE);
    MoveWindow(proactiveReturnGreetingEnabledCheck_, proactiveLeft,
        checksTop + Dip(70, dpi), Dip(240, dpi), row, TRUE);
    MoveWindow(proactiveVoiceEnabledCheck_, proactiveLeft,
        checksTop + Dip(140, dpi), Dip(220, dpi), row, TRUE);
    const int valuesTop = Dip(308, dpi);
    const int proactiveLabelWidth = Dip(156, dpi);
    const int editWidth = Dip(92, dpi);
    auto placeValue = [&](HWND label, HWND edit, HWND unit, int top)
    {
        MoveWindow(label, proactiveLeft, top + Dip(9, dpi),
            proactiveLabelWidth, row, TRUE);
        MoveWindow(edit, proactiveLeft + proactiveLabelWidth, top,
            editWidth, row, TRUE);
        MoveWindow(unit, proactiveLeft + proactiveLabelWidth + editWidth + gap,
            top + Dip(9, dpi), Dip(50, dpi), row, TRUE);
    };
    placeValue(proactiveIdleLabel_, proactiveIdleEdit_, proactiveIdleUnit_, valuesTop);
    placeValue(proactiveCooldownLabel_, proactiveCooldownEdit_,
        proactiveCooldownUnit_, valuesTop + Dip(56, dpi));
    placeValue(proactiveMaxPerDayLabel_, proactiveMaxPerDayEdit_,
        proactiveMaxPerDayUnit_, valuesTop + Dip(112, dpi));
    const int quietTop = Dip(522, dpi);
    MoveWindow(proactiveQuietHoursCheck_, proactiveLeft, quietTop,
        Dip(160, dpi), row, TRUE);
    MoveWindow(proactiveQuietStartLabel_, proactiveLeft + Dip(20, dpi),
        quietTop + Dip(53, dpi), Dip(58, dpi), row, TRUE);
    MoveWindow(proactiveQuietStartEdit_, proactiveLeft + Dip(78, dpi),
        quietTop + Dip(45, dpi), editWidth, row, TRUE);
    MoveWindow(proactiveQuietEndLabel_, proactiveLeft + Dip(205, dpi),
        quietTop + Dip(53, dpi), Dip(58, dpi), row, TRUE);
    MoveWindow(proactiveQuietEndEdit_, proactiveLeft + Dip(263, dpi),
        quietTop + Dip(45, dpi), editWidth, row, TRUE);
    InvalidateRect(windowHandle_, nullptr, FALSE);
}

void DialogueTuningPage::RefreshFromConfig() noexcept
{
    if (windowHandle_ == nullptr || config_ == nullptr) return;
    updatingControls_ = true;
    SendMessageW(dialogueProviderValue_, CB_SETCURSEL,
        config_->dialogue.provider == ChatProvider::DeepSeek ? 1 : 0, 0);
    SetWindowTextW(dialogueEndpointValue_, config_->dialogue.ollama.endpoint.c_str());
    SetWindowTextW(deepSeekApiKeyEdit_, L"");
    PopulateDialogueModels();
    SetWindowTextW(dialogueEffectiveValue_,
        config_->dialogue.provider == ChatProvider::DeepSeek
            ? config_->dialogue.deepSeek.model.c_str()
            : config_->dialogue.ollama.model.c_str());
    UpdateDeepSeekCredentialStatus();
    UpdateProactiveControls();
    SendMessageW(reminderVoiceEnabledCheck_, BM_SETCHECK,
        config_->reminder.voiceEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    updatingControls_ = false;
    UpdateProactiveAvailability();
    UpdateDialogueControls();
}

bool DialogueTuningPage::SyncToConfig() noexcept
{
    if (windowHandle_ == nullptr) return true;
    ProactiveChangedCallback callback = std::exchange(
        proactiveChangedCallback_, ProactiveChangedCallback{});
    HandleProactiveEditChanged(ProactiveIdleEditId);
    HandleProactiveEditChanged(ProactiveCooldownEditId);
    HandleProactiveEditChanged(ProactiveMaxPerDayEditId);
    HandleProactiveEditChanged(ProactiveQuietStartEditId);
    HandleProactiveEditChanged(ProactiveQuietEndEditId);
    proactiveChangedCallback_ = std::move(callback);
    return SavePendingDeepSeekCredential();
}

void DialogueTuningPage::PrepareForShow() noexcept
{
    if (windowHandle_ == nullptr) return;
    SetWindowTextW(deepSeekApiKeyEdit_, L"");
    UpdateDeepSeekCredentialStatus();
}

void DialogueTuningPage::SetFonts(
    HFONT controlFont,
    HFONT) noexcept
{
    if (windowHandle_ == nullptr) return;
    EnumChildWindows(
        windowHandle_, SetChildFont, reinterpret_cast<LPARAM>(controlFont));
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    const std::array<HWND, 7> editControls{
        dialogueEndpointValue_, deepSeekApiKeyEdit_, proactiveIdleEdit_,
        proactiveCooldownEdit_, proactiveMaxPerDayEdit_,
        proactiveQuietStartEdit_, proactiveQuietEndEdit_};
    for (HWND editControl : editControls)
    {
        SendMessageW(editControl, EM_SETMARGINS,
            EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELPARAM(Dip(10, dpi), Dip(8, dpi)));
    }
    for (HWND comboControl : {dialogueProviderValue_, dialogueModelCombo_})
    {
        SendMessageW(comboControl, CB_SETITEMHEIGHT,
            static_cast<WPARAM>(-1), Dip(25, dpi));
        SendMessageW(comboControl, CB_SETITEMHEIGHT, 0, Dip(25, dpi));
    }
    HFONT newSectionFont = RuntimeUiTheme::CreateUiFont(
        dpi, 17, FW_SEMIBOLD);
    if (newSectionFont != nullptr)
    {
        HFONT oldFont = std::exchange(sectionTitleFont_, newSectionFont);
        if (oldFont != nullptr) DeleteObject(oldFont);
    }
}

void DialogueTuningPage::SetOllamaModels(
    const std::vector<std::wstring>& models,
    std::wstring_view error) noexcept
{
    dialogueModels_ = models;
    if (windowHandle_ == nullptr || config_ == nullptr
        || config_->dialogue.provider != ChatProvider::Ollama)
    {
        return;
    }
    PopulateDialogueModels();
    std::wstring status = error.empty() ? L"● 已连接" : L"错误";
    if (!error.empty())
    {
        status += L": ";
        status += error;
    }
    SetWindowTextW(dialogueStatusValue_, status.c_str());
    SetWindowTextW(dialogueEffectiveValue_, config_->dialogue.ollama.model.c_str());
}

void DialogueTuningPage::SetDialogueChangedCallback(
    DialogueChangedCallback callback) noexcept
{
    dialogueChangedCallback_ = std::move(callback);
}

void DialogueTuningPage::SetProactiveChangedCallback(
    ProactiveChangedCallback callback) noexcept
{
    proactiveChangedCallback_ = std::move(callback);
}

void DialogueTuningPage::SetReminderChangedCallback(
    ReminderChangedCallback callback) noexcept
{
    reminderChangedCallback_ = std::move(callback);
}

void DialogueTuningPage::SetRefreshOllamaCallback(
    ActionCallback callback) noexcept
{
    refreshOllamaCallback_ = std::move(callback);
}

LRESULT CALLBACK DialogueTuningPage::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    DialogueTuningPage* page = reinterpret_cast<DialogueTuningPage*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        page = static_cast<DialogueTuningPage*>(create->lpCreateParams);
        page->windowHandle_ = windowHandle;
        SetWindowLongPtrW(
            windowHandle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(page));
    }
    if (page == nullptr)
    {
        return DefWindowProcW(windowHandle, message, wParam, lParam);
    }
    const LRESULT result = page->HandleMessage(message, wParam, lParam);
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
        page->windowHandle_ = nullptr;
    }
    return result;
}

LRESULT DialogueTuningPage::HandleMessage(
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        try
        {
            CreateControls();
            surfaceBrush_ = CreateSolidBrush(RuntimeUiTheme::Surface);
            return 0;
        }
        catch (...)
        {
            return -1;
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
        wchar_t firstCharacter[2]{};
        if (control == dialogueStatusValue_)
        {
            GetWindowTextW(control, firstCharacter,
                static_cast<int>(std::size(firstCharacter)));
        }
        SetBkMode(deviceContext, OPAQUE);
        SetBkColor(deviceContext, RuntimeUiTheme::Surface);
        SetTextColor(deviceContext,
            firstCharacter[0] == L'●'
                ? RuntimeUiTheme::Success
                : (control == reminderHelpLabel_
                    ? RuntimeUiTheme::MutedText
                    : RuntimeUiTheme::Text));
        return reinterpret_cast<LRESULT>(surfaceBrush_);
    }
    case WM_CTLCOLORBTN:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetBkMode(deviceContext, TRANSPARENT);
        SetBkColor(deviceContext, RuntimeUiTheme::Surface);
        SetTextColor(deviceContext, RuntimeUiTheme::Text);
        return reinterpret_cast<LRESULT>(surfaceBrush_);
    }
    case WM_DRAWITEM:
        RuntimeUiTheme::DrawOutlineButton(
            *reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_COMMAND:
    {
        const int id = LOWORD(wParam);
        const int notification = HIWORD(wParam);
        if (notification == EN_CHANGE)
        {
            HandleProactiveEditChanged(id);
            return 0;
        }
        if (notification == EN_KILLFOCUS)
        {
            RestoreEditValue(id);
            return 0;
        }
        if (id == DialogueProviderComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                dialogueProviderValue_, CB_GETCURSEL, 0, 0));
            if (!updatingControls_ && index >= 0)
            {
                config_->dialogue.provider = index == 1
                    ? ChatProvider::DeepSeek
                    : ChatProvider::Ollama;
                config_->Validate();
                PopulateDialogueModels();
                UpdateDialogueControls();
                if (dialogueChangedCallback_)
                    dialogueChangedCallback_(config_->dialogue);
            }
            return 0;
        }
        if (id == DialogueModelComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                dialogueModelCombo_, CB_GETCURSEL, 0, 0));
            if (index >= 0)
            {
                if (config_->dialogue.provider == ChatProvider::DeepSeek)
                {
                    config_->dialogue.deepSeek.model = index == 1
                        ? L"deepseek-v4-pro" : L"deepseek-v4-flash";
                    SetWindowTextW(dialogueEffectiveValue_,
                        config_->dialogue.deepSeek.model.c_str());
                }
                else
                {
                    wchar_t model[512]{};
                    SendMessageW(dialogueModelCombo_, CB_GETLBTEXT, index,
                        reinterpret_cast<LPARAM>(model));
                    config_->dialogue.ollama.model = model;
                    SetWindowTextW(dialogueEffectiveValue_, model);
                }
                if (dialogueChangedCallback_)
                    dialogueChangedCallback_(config_->dialogue);
            }
            return 0;
        }
        if (notification != BN_CLICKED) break;
        if (id == ProactiveEnabledCheckId)
        {
            config_->proactive.enabled = SendMessageW(
                proactiveEnabledCheck_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            UpdateProactiveAvailability();
            NotifyProactiveChanged();
        }
        else if (id == ProactiveVoiceEnabledCheckId)
        {
            config_->proactive.voiceEnabled = SendMessageW(
                proactiveVoiceEnabledCheck_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            NotifyProactiveChanged();
        }
        else if (id == ProactiveReturnGreetingEnabledCheckId)
        {
            config_->proactive.returnGreetingEnabled = SendMessageW(
                proactiveReturnGreetingEnabledCheck_, BM_GETCHECK, 0, 0)
                == BST_CHECKED;
            NotifyProactiveChanged();
        }
        else if (id == ProactiveQuietHoursCheckId)
        {
            config_->proactive.quietHoursEnabled = SendMessageW(
                proactiveQuietHoursCheck_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            UpdateProactiveAvailability();
            NotifyProactiveChanged();
        }
        else if (id == ReminderVoiceEnabledCheckId)
        {
            config_->reminder.voiceEnabled = SendMessageW(
                reminderVoiceEnabledCheck_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            NotifyReminderChanged();
        }
        else if (id == RefreshOllamaButtonId && refreshOllamaCallback_)
        {
            refreshOllamaCallback_();
        }
        else if (id == ClearDeepSeekApiKeyButtonId)
        {
            SetWindowTextW(deepSeekApiKeyEdit_, L"");
            if (!DialogueCredentialStore::DeleteDeepSeekApiKey())
                SetWindowTextW(dialogueStatusValue_, L"清除密钥失败");
            else
                UpdateDeepSeekCredentialStatus();
        }
        else
        {
            break;
        }
        return 0;
    }
    case WM_HSCROLL:
    case WM_NOTIFY:
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void DialogueTuningPage::CreateControls()
{
    auto create = [&](DWORD ex, const wchar_t* type, const wchar_t* text,
                      DWORD style, int id)
    {
        return CreateControl(instance_, windowHandle_, ex, type, text, style, id);
    };
    dialogueProviderLabel_ = create(0, L"STATIC", L"对话引擎", SS_LEFT, 0);
    dialogueProviderValue_ = create(0, L"COMBOBOX", L"",
        CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, DialogueProviderComboId);
    SendMessageW(dialogueProviderValue_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(L"本地 Ollama"));
    SendMessageW(dialogueProviderValue_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(L"DeepSeek API"));
    dialogueEndpointLabel_ = create(0, L"STATIC", L"服务地址", SS_LEFT, 0);
    dialogueEndpointValue_ = create(0, L"EDIT", L"",
        ES_LEFT | ES_AUTOHSCROLL | ES_READONLY, 0);
    deepSeekApiKeyLabel_ = create(0, L"STATIC", L"API 密钥", SS_LEFT, 0);
    deepSeekApiKeyEdit_ = create(0, L"EDIT", L"",
        ES_LEFT | ES_AUTOHSCROLL | ES_PASSWORD | WS_TABSTOP, DeepSeekApiKeyEditId);
    clearDeepSeekApiKeyButton_ = create(0, L"BUTTON", L"清除",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ClearDeepSeekApiKeyButtonId);
    dialogueModelLabel_ = create(0, L"STATIC", L"对话模型", SS_LEFT, 0);
    dialogueModelCombo_ = create(0, L"COMBOBOX", L"",
        CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, DialogueModelComboId);
    refreshOllamaButton_ = create(0, L"BUTTON", L"刷新本地模型",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, RefreshOllamaButtonId);
    dialogueStatusLabel_ = create(0, L"STATIC", L"连接状态", SS_LEFT, 0);
    dialogueStatusValue_ = create(0, L"STATIC", L"未检查", SS_LEFT, 0);
    dialogueEffectiveLabel_ = create(0, L"STATIC", L"当前对话模型", SS_LEFT, 0);
    dialogueEffectiveValue_ = create(0, L"STATIC", L"", SS_LEFT, 0);
    proactiveEnabledCheck_ = create(0, L"BUTTON", L"启用主动陪伴",
        BS_AUTOCHECKBOX | WS_TABSTOP, ProactiveEnabledCheckId);
    proactiveReturnGreetingEnabledCheck_ = create(0, L"BUTTON", L"回来后主动打招呼",
        BS_AUTOCHECKBOX | WS_TABSTOP, ProactiveReturnGreetingEnabledCheckId);
    proactiveVoiceEnabledCheck_ = create(0, L"BUTTON", L"主动消息语音",
        BS_AUTOCHECKBOX | WS_TABSTOP, ProactiveVoiceEnabledCheckId);
    proactiveIdleLabel_ = create(0, L"STATIC", L"空闲多久后：", SS_LEFT, 0);
    proactiveIdleEdit_ = create(0, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, ProactiveIdleEditId);
    proactiveIdleUnit_ = create(0, L"STATIC", L"分钟", SS_LEFT, 0);
    proactiveCooldownLabel_ = create(0, L"STATIC", L"主动消息冷却：", SS_LEFT, 0);
    proactiveCooldownEdit_ = create(0, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, ProactiveCooldownEditId);
    proactiveCooldownUnit_ = create(0, L"STATIC", L"分钟", SS_LEFT, 0);
    proactiveMaxPerDayLabel_ = create(0, L"STATIC", L"每日最多：", SS_LEFT, 0);
    proactiveMaxPerDayEdit_ = create(0, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, ProactiveMaxPerDayEditId);
    proactiveMaxPerDayUnit_ = create(0, L"STATIC", L"次", SS_LEFT, 0);
    proactiveQuietHoursCheck_ = create(0, L"BUTTON", L"安静时段",
        BS_AUTOCHECKBOX | WS_TABSTOP, ProactiveQuietHoursCheckId);
    proactiveQuietStartLabel_ = create(0, L"STATIC", L"开始：", SS_LEFT, 0);
    proactiveQuietStartEdit_ = create(0, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, ProactiveQuietStartEditId);
    proactiveQuietEndLabel_ = create(0, L"STATIC", L"结束：", SS_LEFT, 0);
    proactiveQuietEndEdit_ = create(0, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, ProactiveQuietEndEditId);
    reminderVoiceEnabledCheck_ = create(0, L"BUTTON", L"提醒语音",
        BS_AUTOCHECKBOX | WS_TABSTOP, ReminderVoiceEnabledCheckId);
    reminderHelpLabel_ = create(0, L"STATIC",
        L"启用后，系统将在提醒触发时通过语音进行提示。", SS_LEFT, 0);
    const std::array<HWND, 5> checkControls{
        proactiveEnabledCheck_, proactiveReturnGreetingEnabledCheck_,
        proactiveVoiceEnabledCheck_, proactiveQuietHoursCheck_,
        reminderVoiceEnabledCheck_};
    for (HWND checkControl : checkControls)
        RuntimeUiTheme::StyleCheckControl(checkControl, false);
    const std::array<HWND, 7> editControls{
        dialogueEndpointValue_, deepSeekApiKeyEdit_, proactiveIdleEdit_,
        proactiveCooldownEdit_, proactiveMaxPerDayEdit_,
        proactiveQuietStartEdit_, proactiveQuietEndEdit_};
    for (HWND editControl : editControls)
    {
        RuntimeUiTheme::StyleEdit(editControl);
        SendMessageW(editControl, EM_SETMARGINS,
            EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELPARAM(
                Dip(10, RuntimeUiTheme::GetLayoutDpi(windowHandle_)),
                Dip(8, RuntimeUiTheme::GetLayoutDpi(windowHandle_))));
    }
    for (HWND comboControl : {dialogueProviderValue_, dialogueModelCombo_})
    {
        RuntimeUiTheme::StyleComboBox(comboControl);
        SendMessageW(comboControl, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1),
            Dip(25, RuntimeUiTheme::GetLayoutDpi(windowHandle_)));
        SendMessageW(comboControl, CB_SETITEMHEIGHT, 0,
            Dip(25, RuntimeUiTheme::GetLayoutDpi(windowHandle_)));
    }
    RuntimeUiTheme::StyleOwnerDrawButton(clearDeepSeekApiKeyButton_);
    RuntimeUiTheme::StyleOwnerDrawButton(refreshOllamaButton_);
    assert(GetParent(dialogueProviderValue_) == windowHandle_);
    assert(GetParent(dialogueModelCombo_) == windowHandle_);
    assert(GetParent(proactiveEnabledCheck_) == windowHandle_);
}

void DialogueTuningPage::Paint(HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(windowHandle_, &client);
    RuntimeUiTheme::Fill(deviceContext, client, RuntimeUiTheme::Background);
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    for (const RECT& card : cardRectangles_)
        RuntimeUiTheme::DrawCard(deviceContext, card, dpi);
    const std::array<std::wstring_view, 4> titles{
        L"对话服务", L"连接信息", L"提醒", L"主动陪伴"};
    for (std::size_t index = 0; index < cardRectangles_.size(); ++index)
    {
        RECT title = cardRectangles_[index];
        title.left += Dip(20, dpi);
        title.right -= Dip(20, dpi);
        title.top += Dip(17, dpi);
        title.bottom = title.top + Dip(24, dpi);
        RuntimeUiTheme::DrawSectionTitle(
            deviceContext, title, titles[index], sectionTitleFont_, dpi);
    }
    const RECT& proactive = cardRectangles_[3];
    const RECT& connection = cardRectangles_[1];
    RuntimeUiTheme::DrawSeparator(deviceContext,
        connection.left + Dip(20, dpi), connection.right - Dip(20, dpi),
        connection.top + Dip(100, dpi));
    RuntimeUiTheme::DrawSeparator(deviceContext,
        proactive.left + Dip(20, dpi), proactive.right - Dip(20, dpi),
        proactive.top + Dip(276, dpi));
    RuntimeUiTheme::DrawSeparator(deviceContext,
        proactive.left + Dip(20, dpi), proactive.right - Dip(20, dpi),
        proactive.top + Dip(498, dpi));
}

void DialogueTuningPage::UpdateDialogueControls() noexcept
{
    if (config_ == nullptr) return;
    const bool deepSeek = config_->dialogue.provider == ChatProvider::DeepSeek;
    ShowWindow(dialogueEndpointLabel_, deepSeek ? SW_HIDE : SW_SHOW);
    ShowWindow(dialogueEndpointValue_, deepSeek ? SW_HIDE : SW_SHOW);
    ShowWindow(refreshOllamaButton_, deepSeek ? SW_HIDE : SW_SHOW);
    ShowWindow(deepSeekApiKeyLabel_, deepSeek ? SW_SHOW : SW_HIDE);
    ShowWindow(deepSeekApiKeyEdit_, deepSeek ? SW_SHOW : SW_HIDE);
    ShowWindow(clearDeepSeekApiKeyButton_, deepSeek ? SW_SHOW : SW_HIDE);
    SetWindowTextW(dialogueStatusLabel_, deepSeek ? L"密钥状态" : L"连接状态");
    if (deepSeek) UpdateDeepSeekCredentialStatus();
    else SetWindowTextW(dialogueStatusValue_, L"未检查");
    SetWindowTextW(dialogueEffectiveValue_,
        deepSeek ? config_->dialogue.deepSeek.model.c_str()
                 : config_->dialogue.ollama.model.c_str());
}

void DialogueTuningPage::UpdateDeepSeekCredentialStatus() noexcept
{
    if (config_ != nullptr && config_->dialogue.provider == ChatProvider::DeepSeek)
    {
        SetWindowTextW(dialogueStatusValue_,
            DialogueCredentialStore::HasDeepSeekApiKey()
                ? L"● 已就绪" : L"未配置 API Key");
    }
}

bool DialogueTuningPage::SavePendingDeepSeekCredential() noexcept
{
    try
    {
        std::wstring apiKey = GetControlText(deepSeekApiKeyEdit_);
        if (apiKey.empty())
        {
            UpdateDeepSeekCredentialStatus();
            return true;
        }
        const bool saved = DialogueCredentialStore::WriteDeepSeekApiKey(apiKey);
        SecureZeroMemory(apiKey.data(), apiKey.size() * sizeof(wchar_t));
        SetWindowTextW(deepSeekApiKeyEdit_, L"");
        if (!saved)
        {
            SetWindowTextW(dialogueStatusValue_, L"密钥保存失败");
            return false;
        }
        UpdateDeepSeekCredentialStatus();
        return true;
    }
    catch (...)
    {
        SetWindowTextW(dialogueStatusValue_, L"密钥保存失败");
        return false;
    }
}

void DialogueTuningPage::PopulateDialogueModels() noexcept
{
    SendMessageW(dialogueModelCombo_, CB_RESETCONTENT, 0, 0);
    if (config_->dialogue.provider == ChatProvider::DeepSeek)
    {
        SendMessageW(dialogueModelCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(L"DeepSeek V4 Flash"));
        SendMessageW(dialogueModelCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(L"DeepSeek V4 Pro"));
        SendMessageW(dialogueModelCombo_, CB_SETCURSEL,
            config_->dialogue.deepSeek.model == L"deepseek-v4-pro" ? 1 : 0, 0);
        return;
    }
    std::vector<std::wstring> values = dialogueModels_;
    if (std::find(values.begin(), values.end(), config_->dialogue.ollama.model)
        == values.end())
    {
        values.insert(values.begin(), config_->dialogue.ollama.model);
    }
    int selected = 0;
    for (std::size_t index = 0; index < values.size(); ++index)
    {
        SendMessageW(dialogueModelCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(values[index].c_str()));
        if (values[index] == config_->dialogue.ollama.model)
            selected = static_cast<int>(index);
    }
    SendMessageW(dialogueModelCombo_, CB_SETCURSEL, selected, 0);
}

void DialogueTuningPage::UpdateProactiveControls() noexcept
{
    const ProactiveRuntimeConfig& proactive = config_->proactive;
    SendMessageW(proactiveEnabledCheck_, BM_SETCHECK,
        proactive.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(proactiveReturnGreetingEnabledCheck_, BM_SETCHECK,
        proactive.returnGreetingEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(proactiveVoiceEnabledCheck_, BM_SETCHECK,
        proactive.voiceEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SetIntegerText(proactiveIdleEdit_, proactive.idleMinutes);
    SetIntegerText(proactiveCooldownEdit_, proactive.cooldownMinutes);
    SetIntegerText(proactiveMaxPerDayEdit_, proactive.maxPerDay);
    SendMessageW(proactiveQuietHoursCheck_, BM_SETCHECK,
        proactive.quietHoursEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SetIntegerText(proactiveQuietStartEdit_, proactive.quietStartHour);
    SetIntegerText(proactiveQuietEndEdit_, proactive.quietEndHour);
}

void DialogueTuningPage::UpdateProactiveAvailability() noexcept
{
    const BOOL enabled = config_->proactive.enabled ? TRUE : FALSE;
    EnableWindow(proactiveReturnGreetingEnabledCheck_, enabled);
    EnableWindow(proactiveVoiceEnabledCheck_, enabled);
    EnableWindow(proactiveIdleEdit_, enabled);
    EnableWindow(proactiveCooldownEdit_, enabled);
    EnableWindow(proactiveMaxPerDayEdit_, enabled);
    EnableWindow(proactiveQuietHoursCheck_, enabled);
    const BOOL quiet = enabled && config_->proactive.quietHoursEnabled;
    EnableWindow(proactiveQuietStartEdit_, quiet);
    EnableWindow(proactiveQuietEndEdit_, quiet);
}

void DialogueTuningPage::HandleProactiveEditChanged(int id) noexcept
{
    if (updatingControls_) return;
    HWND edit = nullptr;
    int minimum = 0;
    int maximum = 0;
    int* target = nullptr;
    switch (id)
    {
    case ProactiveIdleEditId:
        edit = proactiveIdleEdit_;
        minimum = ProactiveRuntimeConfig::MinimumIdleMinutes;
        maximum = ProactiveRuntimeConfig::MaximumIdleMinutes;
        target = &config_->proactive.idleMinutes;
        break;
    case ProactiveCooldownEditId:
        edit = proactiveCooldownEdit_;
        minimum = ProactiveRuntimeConfig::MinimumCooldownMinutes;
        maximum = ProactiveRuntimeConfig::MaximumCooldownMinutes;
        target = &config_->proactive.cooldownMinutes;
        break;
    case ProactiveMaxPerDayEditId:
        edit = proactiveMaxPerDayEdit_;
        minimum = ProactiveRuntimeConfig::MinimumMaxPerDay;
        maximum = ProactiveRuntimeConfig::MaximumMaxPerDay;
        target = &config_->proactive.maxPerDay;
        break;
    case ProactiveQuietStartEditId:
        edit = proactiveQuietStartEdit_;
        minimum = ProactiveRuntimeConfig::MinimumQuietHour;
        maximum = ProactiveRuntimeConfig::MaximumQuietHour;
        target = &config_->proactive.quietStartHour;
        break;
    case ProactiveQuietEndEditId:
        edit = proactiveQuietEndEdit_;
        minimum = ProactiveRuntimeConfig::MinimumQuietHour;
        maximum = ProactiveRuntimeConfig::MaximumQuietHour;
        target = &config_->proactive.quietEndHour;
        break;
    default:
        return;
    }
    std::uint32_t value = 0;
    if (!TryReadUint32(edit, value)
        || value < static_cast<std::uint32_t>(minimum)
        || value > static_cast<std::uint32_t>(maximum))
    {
        return;
    }
    *target = static_cast<int>(value);
    NotifyProactiveChanged();
}

void DialogueTuningPage::RestoreEditValue(int id) noexcept
{
    if (id < ProactiveIdleEditId || id > ProactiveQuietEndEditId) return;
    updatingControls_ = true;
    if (id == ProactiveIdleEditId)
        SetIntegerText(proactiveIdleEdit_, config_->proactive.idleMinutes);
    else if (id == ProactiveCooldownEditId)
        SetIntegerText(proactiveCooldownEdit_, config_->proactive.cooldownMinutes);
    else if (id == ProactiveMaxPerDayEditId)
        SetIntegerText(proactiveMaxPerDayEdit_, config_->proactive.maxPerDay);
    else if (id == ProactiveQuietStartEditId)
        SetIntegerText(proactiveQuietStartEdit_, config_->proactive.quietStartHour);
    else if (id == ProactiveQuietEndEditId)
        SetIntegerText(proactiveQuietEndEdit_, config_->proactive.quietEndHour);
    updatingControls_ = false;
}

void DialogueTuningPage::NotifyProactiveChanged() noexcept
{
    config_->proactive.Validate();
    if (proactiveChangedCallback_)
        proactiveChangedCallback_(config_->proactive);
}

void DialogueTuningPage::NotifyReminderChanged() noexcept
{
    if (reminderChangedCallback_)
        reminderChangedCallback_(config_->reminder);
}
