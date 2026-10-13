#include "platform/windows/FirstRunWindow.h"
#include "platform/windows/ApplicationPaths.h"

#include "platform/windows/DesktopPresentationDebugLog.h"
#include "platform/windows/RuntimeUiTheme.h"
#include <shobjidl.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <wincodec.h>

#include <algorithm>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsFirstRunWindow";
constexpr wchar_t WindowTitle[] = L"欢迎使用 AI Friends";
constexpr int InitialClientWidthDip = 620;
constexpr int InitialClientHeightDip = 610;
constexpr int MarginDip = 28;
constexpr UINT IllustrationReadyMessage = WM_APP + 0x176;

struct FirstRunIllustration final
{
    UINT width = 0;
    UINT height = 0;
    std::vector<std::uint8_t> pixels;
};

std::optional<FirstRunIllustration> LoadFirstRunIllustration(
    IWICImagingFactory& factory, const std::filesystem::path& path)
{
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory.CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
        WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()))) return std::nullopt;
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) return std::nullopt;
    UINT width = 0, height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || width == 0 || height == 0
        || width > 8192 || height > 8192
        || static_cast<std::uint64_t>(width) * height > 16000000) return std::nullopt;
    const double scale = std::min(1.0, 512.0 / std::max(width, height));
    width = std::max(1u, static_cast<UINT>(width * scale));
    height = std::max(1u, static_cast<UINT>(height * scale));
    Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(factory.CreateBitmapScaler(scaler.GetAddressOf()))
        || FAILED(scaler->Initialize(frame.Get(), width, height, WICBitmapInterpolationModeFant)))
        return std::nullopt;
    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory.CreateFormatConverter(converter.GetAddressOf()))
        || FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGRA,
            WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return std::nullopt;
    FirstRunIllustration result{width, height, std::vector<std::uint8_t>(width * height * 4)};
    if (FAILED(converter->CopyPixels(nullptr, width * 4,
        static_cast<UINT>(result.pixels.size()), result.pixels.data()))) return std::nullopt;
    // GDI's bitmap stretch does not composite PNG alpha. Flatten on the white card.
    for (std::size_t pixel = 0; pixel < result.pixels.size(); pixel += 4)
    {
        const unsigned int alpha = result.pixels[pixel + 3];
        for (std::size_t channel = 0; channel < 3; ++channel)
            result.pixels[pixel + channel] = static_cast<std::uint8_t>(
                (result.pixels[pixel + channel] * alpha + 255 * (255 - alpha) + 127) / 255);
        result.pixels[pixel + 3] = 255;
    }
    return result;
}

constexpr int LocalAiRadioId = 101;
constexpr int ByokAiRadioId = 102;
constexpr int ApiKeyEditId = 103;
constexpr int VoiceOffRadioId = 201;
constexpr int VoiceDefaultRadioId = 202;
constexpr int VoicePreviewButtonId = 203;
constexpr int VoiceStopButtonId = 204;
constexpr int VoiceHeardButtonId = 205;
constexpr int VoiceNotHeardButtonId = 206;
constexpr int ModelDownloadButtonId = 207;
constexpr int ModelFolderButtonId = 208;
constexpr int ModelLoadButtonId = 209;
constexpr int DisplayFloatingRadioId = 301;
constexpr int DisplayDesktopRadioId = 302;
constexpr int ProactiveQuietRadioId = 401;
constexpr int ProactiveNormalRadioId = 402;
constexpr int ProactiveActiveRadioId = 403;
constexpr int StartupCheckBoxId = 501;
constexpr int BackButtonId = 601;
constexpr int NextButtonId = 602;
constexpr int CancelButtonId = 603;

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
    int id = 0,
    DWORD extendedStyle = 0)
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
        id == 0 ? nullptr : reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        instance,
        nullptr);
    if (control == nullptr)
    {
        ThrowLastError("CreateWindowExW for First Run control failed");
    }
    return control;
}

BOOL CALLBACK SetChildFont(HWND child, LPARAM font) noexcept
{
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
    return TRUE;
}

bool IsChecked(HWND control) noexcept
{
    return SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

template<std::size_t Size>
void SelectRadioButton(
    const std::array<HWND, Size>& controls,
    std::size_t selectedIndex) noexcept
{
    for (std::size_t index = 0; index < controls.size(); ++index)
    {
        SendMessageW(
            controls[index],
            BM_SETCHECK,
            index == selectedIndex ? BST_CHECKED : BST_UNCHECKED,
            0);
    }
}

template<std::size_t Size>
void SetControlsVisible(
    const std::array<HWND, Size>& controls,
    bool visible) noexcept
{
    for (HWND control : controls)
    {
        ShowWindow(control, visible ? SW_SHOW : SW_HIDE);
    }
}

std::wstring ReadControlText(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    if (length <= 0)
    {
        return {};
    }
    std::vector<wchar_t> buffer(static_cast<std::size_t>(length) + 1U, L'\0');
    const int copied = GetWindowTextW(
        control,
        buffer.data(),
        static_cast<int>(buffer.size()));
    return copied > 0
        ? std::wstring(buffer.data(), static_cast<std::size_t>(copied))
        : std::wstring{};
}

void SecureClear(std::wstring& value) noexcept
{
    if (!value.empty())
    {
        SecureZeroMemory(value.data(), value.size() * sizeof(wchar_t));
        value.clear();
    }
}

const wchar_t* VoiceName(ConsumerVoiceMode mode) noexcept
{
    return mode == ConsumerVoiceMode::Off ? L"暂时不用声音" : L"小棉默认声音";
}

const wchar_t* DisplayName(ConsumerDisplayMode mode) noexcept
{
    return mode == ConsumerDisplayMode::Desktop ? L"桌面" : L"浮窗";
}

const wchar_t* ProactiveName(ConsumerProactiveLevel level) noexcept
{
    switch (level)
    {
    case ConsumerProactiveLevel::Quiet: return L"安静";
    case ConsumerProactiveLevel::Active: return L"主动";
    case ConsumerProactiveLevel::Normal:
    case ConsumerProactiveLevel::Custom:
    default:
        return L"普通";
    }
}
}

struct FirstRunWindow::IllustrationState final
{
    std::mutex mutex;
    std::array<std::optional<FirstRunIllustration>, 4> images;
};

FirstRunWindow::~FirstRunWindow()
{
    Destroy();
}

void FirstRunWindow::Create(HINSTANCE instance)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("First Run Window already owns an HWND.");
    }

    instance_ = instance;
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &FirstRunWindow::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for First Run Window failed");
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
            "CreateWindowExW for First Run Window failed");
    }
    PositionInitialWindow();
}

void FirstRunWindow::Destroy() noexcept
{
    if (illustrationLoader_.joinable())
    {
        illustrationLoader_.request_stop();
        illustrationLoader_.join();
    }
    illustrationState_.reset();
    CancelVoicePreview();
    aiValidationCallback_ = {};
    completeCallback_ = {};
    cancelCallback_ = {};
    voicePreviewCallback_ = {};
    voiceRetryCallback_ = {};
    voiceCancelCallback_ = {};
    modelSelectedCallback_ = {};
    ClearApiKey();
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;
    title_ = nullptr;
    body_ = nullptr;
    aiRadioButtons_.fill(nullptr);
    apiKeyLabel_ = nullptr;
    apiKeyEdit_ = nullptr;
    voiceRadioButtons_.fill(nullptr);
    voiceStatus_ = nullptr;
    modelPath_ = nullptr;
    modelDownloadButton_ = nullptr;
    modelFolderButton_ = nullptr;
    modelLoadButton_ = nullptr;
    voicePreviewButton_ = nullptr;
    voiceStopButton_ = nullptr;
    voiceHeardButton_ = nullptr;
    voiceNotHeardButton_ = nullptr;
    displayRadioButtons_.fill(nullptr);
    proactiveRadioButtons_.fill(nullptr);
    startupCheckBox_ = nullptr;
    summary_ = nullptr;
    backButton_ = nullptr;
    nextButton_ = nullptr;
    cancelButton_ = nullptr;
    if (controlFont_ != nullptr) DeleteObject(controlFont_);
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (bodyFont_ != nullptr) DeleteObject(bodyFont_);
    if (backgroundBrush_ != nullptr) DeleteObject(backgroundBrush_);
    if (surfaceBrush_ != nullptr) DeleteObject(surfaceBrush_);
    controlFont_ = nullptr;
    titleFont_ = nullptr;
    bodyFont_ = nullptr;
    backgroundBrush_ = nullptr;
    surfaceBrush_ = nullptr;
    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
}

void FirstRunWindow::Show() noexcept
{
    if (windowHandle_ == nullptr)
    {
        return;
    }
    try
    {
        UpdatePage();
        StartIllustrationLoading();
        ShowWindow(windowHandle_, SW_SHOWNORMAL);
        SetForegroundWindow(windowHandle_);
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"First Run Window could not refresh its current page.");
    }
}

void FirstRunWindow::Hide() noexcept
{
    if (windowHandle_ != nullptr)
    {
        ShowWindow(windowHandle_, SW_HIDE);
    }
}

bool FirstRunWindow::IsVisible() const noexcept
{
    return windowHandle_ != nullptr && IsWindowVisible(windowHandle_);
}

bool FirstRunWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible()
        || (message.hwnd != windowHandle_
            && !IsChild(windowHandle_, message.hwnd)))
    {
        return false;
    }
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    {
        Cancel();
        return true;
    }
    if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN)
    {
        return false;
    }
    MSG dialogMessage = message;
    return IsDialogMessageW(windowHandle_, &dialogMessage) != FALSE;
}

void FirstRunWindow::SetAiValidationCallback(
    AiValidationCallback callback) noexcept
{
    aiValidationCallback_ = std::move(callback);
}

void FirstRunWindow::SetCompleteCallback(CompleteCallback callback) noexcept
{
    completeCallback_ = std::move(callback);
}

void FirstRunWindow::SetCancelCallback(CancelCallback callback) noexcept
{
    cancelCallback_ = std::move(callback);
}

void FirstRunWindow::SetTextOnlyCallback(TextOnlyCallback callback) noexcept
{
    textOnlyCallback_ = std::move(callback);
}

void FirstRunWindow::SetVoicePreviewCallback(
    VoicePreviewCallback callback) noexcept
{
    voicePreviewCallback_ = std::move(callback);
}

void FirstRunWindow::SetVoiceRetryCallback(
    VoiceRetryCallback callback) noexcept
{
    voiceRetryCallback_ = std::move(callback);
}

void FirstRunWindow::SetVoiceCancelCallback(
    VoiceCancelCallback callback) noexcept
{
    voiceCancelCallback_ = std::move(callback);
}

void FirstRunWindow::SetModelSelectedCallback(ModelSelectedCallback callback) noexcept
{
    modelSelectedCallback_ = std::move(callback);
}

void FirstRunWindow::SetModelDirectory(const std::filesystem::path& modelDir)
{
    flow_.GetDraft().modelDir = modelDir;
    UpdateVoicePreparationState(FirstRunVoicePreparationState::NotStarted,
        L"请选择完整模型文件夹，然后检查并加载。");
    if (modelPath_) SetWindowTextW(modelPath_, modelDir.empty() ? L"尚未配置语音模型" : modelDir.c_str());
}

void FirstRunWindow::SetIllustrationAssetsDirectory(std::filesystem::path assetsDirectory)
{
    // The host supplies its resolved installed assets root, never a downloaded archive path.
    illustrationAssetsDirectory_ = std::move(assetsDirectory);
}

void FirstRunWindow::StartIllustrationLoading() noexcept
{
    if (illustrationState_ || illustrationAssetsDirectory_.empty()) return;
    try
    {
        illustrationState_ = std::make_shared<IllustrationState>();
        const auto root = illustrationAssetsDirectory_ / L"ui" / L"character_pack_v03";
        illustrationLoader_ = std::jthread([state = illustrationState_, root, window = windowHandle_]
            (std::stop_token stop)
        {
            const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            if (FAILED(initialized)) return;
            try
            {
                Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
                if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                    IID_PPV_ARGS(factory.GetAddressOf()))))
                {
                    constexpr std::array names{L"welcome.png", L"privacy.png", L"loading.png", L"portrait.png"};
                    for (std::size_t index = 0; index < names.size() && !stop.stop_requested(); ++index)
                    {
                        auto image = LoadFirstRunIllustration(*factory.Get(), root / names[index]);
                        if (stop.stop_requested()) break;
                        if (image)
                        {
                            {
                                const std::lock_guard lock(state->mutex);
                                state->images[index] = std::move(image);
                            }
                            PostMessageW(window, IllustrationReadyMessage, 0, 0);
                        }
                    }
                }
            }
            catch (...)
            {
                // Illustrations are optional; setup remains fully usable without them.
            }
            CoUninitialize();
        });
    }
    catch (...)
    {
        illustrationState_.reset();
    }
}

void FirstRunWindow::UpdateVoicePreparationState(
    FirstRunVoicePreparationState state,
    std::wstring_view diagnostic)
{
    ++voicePreparationRevision_;
    voicePreparationState_ = state;
    voiceDiagnostic_.assign(diagnostic);
    if (state != FirstRunVoicePreparationState::Ready)
    {
        flow_.GetDraft().voicePreviewConfirmed = false;
        activeVoicePreviewRequestId_ = 0;
        voicePlaybackStarted_ = false;
        lastVoicePreviewEvent_ = FirstRunVoicePreviewEvent::Failed;
    }
    UpdateVoiceControls();
    if (windowHandle_) InvalidateRect(windowHandle_, nullptr, FALSE);
}

void FirstRunWindow::UpdateVoicePreviewEvent(
    std::uint64_t requestId,
    FirstRunVoicePreviewEvent event,
    std::wstring_view diagnostic)
{
    if (requestId == 0 || requestId != activeVoicePreviewRequestId_)
    {
        return;
    }
    lastVoicePreviewEvent_ = event;
    voiceDiagnostic_.assign(event == FirstRunVoicePreviewEvent::Failed && !diagnostic.empty()
        ? std::wstring_view(DescribeTtsRuntimeDiagnostic(diagnostic)) : diagnostic);
    if (event == FirstRunVoicePreviewEvent::PlaybackStarted)
    {
        voicePlaybackStarted_ = true;
    }
    else if (event == FirstRunVoicePreviewEvent::PlaybackCompleted
        || event == FirstRunVoicePreviewEvent::Failed
        || event == FirstRunVoicePreviewEvent::Cancelled)
    {
        activeVoicePreviewRequestId_ = 0;
    }
    if (event == FirstRunVoicePreviewEvent::Failed || event == FirstRunVoicePreviewEvent::Cancelled)
    {
        flow_.GetDraft().voicePreviewConfirmed = false;
        voicePlaybackStarted_ = false;
    }
    UpdateVoiceControls();
}

LRESULT CALLBACK FirstRunWindow::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    FirstRunWindow* window = reinterpret_cast<FirstRunWindow*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<FirstRunWindow*>(create->lpCreateParams);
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
        DesktopPresentationDebugLog::Write(L"First Run Window callback failed.");
        result = message == WM_CREATE ? -1 : 0;
    }
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
        window->windowHandle_ = nullptr;
    }
    return result;
}

LRESULT FirstRunWindow::HandleMessage(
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
            ThrowLastError("CreateSolidBrush for First Run failed");
        }
        CreateControls();
        RecreateFonts(layoutDpi_);
        UpdateControlsFromDraft();
        UpdatePage();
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
            windowHandle_, nullptr,
            rectangle->left, rectangle->top,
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
    case IllustrationReadyMessage:
        InvalidateRect(windowHandle_, nullptr, FALSE);
        return 0;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORBTN:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, RuntimeUiTheme::Text);
        return reinterpret_cast<LRESULT>(surfaceBrush_);
    }
    case WM_COMMAND:
    {
        if (HIWORD(wParam) != BN_CLICKED)
        {
            break;
        }
        const int id = LOWORD(wParam);
        if (id == BackButtonId)
        {
            HandleBack();
            return 0;
        }
        if (id == NextButtonId)
        {
            HandleNext();
            return 0;
        }
        if (id == CancelButtonId)
        {
            if (flow_.CanUseTextOnly()) HandleTextOnly();
            else Cancel();
            return 0;
        }
        if (id == VoicePreviewButtonId)
        {
            HandleVoicePreview();
            return 0;
        }
        if (id == ModelDownloadButtonId) { ShowModelDownloadInstructions(); return 0; }
        if (id == ModelFolderButtonId) { HandleModelFolder(); return 0; }
        if (id == ModelLoadButtonId) { HandleModelLoad(); return 0; }
        if (id == VoiceStopButtonId)
        {
            CancelVoicePreview();
            flow_.GetDraft().voicePreviewConfirmed = false;
            UpdateVoiceControls();
            return 0;
        }
        if (id == VoiceHeardButtonId)
        {
            HandleVoiceHeard();
            return 0;
        }
        if (id == VoiceNotHeardButtonId)
        {
            HandleVoiceNotHeard();
            return 0;
        }
        if (id == LocalAiRadioId || id == ByokAiRadioId)
        {
            UpdateDraftFromControls();
            UpdatePage();
            return 0;
        }
        if ((id >= VoiceOffRadioId && id <= VoiceDefaultRadioId)
            || (id >= DisplayFloatingRadioId
                && id <= DisplayDesktopRadioId)
            || (id >= ProactiveQuietRadioId
                && id <= ProactiveActiveRadioId)
            || id == StartupCheckBoxId)
        {
            UpdateDraftFromControls();
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        Cancel();
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void FirstRunWindow::CreateControls()
{
    title_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"", SS_LEFT);
    body_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"", SS_LEFT);

    aiRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"使用本机 AI",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, LocalAiRadioId);
    aiRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"使用自己的 API",
        BS_AUTORADIOBUTTON | WS_TABSTOP, ByokAiRadioId);
    apiKeyLabel_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"DeepSeek API Key", SS_LEFT);
    apiKeyEdit_ = CreateControl(
        instance_, windowHandle_, L"EDIT", L"",
        ES_LEFT | ES_AUTOHSCROLL | ES_PASSWORD | WS_TABSTOP,
        ApiKeyEditId,
        WS_EX_CLIENTEDGE);
    SendMessageW(apiKeyEdit_, EM_SETLIMITTEXT, 2048, 0);

    voiceRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"暂时不用声音",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, VoiceOffRadioId);
    voiceRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"使用小棉默认声音",
        BS_AUTORADIOBUTTON | WS_TABSTOP, VoiceDefaultRadioId);
    voiceStatus_ = CreateControl(
        instance_, windowHandle_, L"EDIT", L"尚未配置语音模型",
        ES_READONLY | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP);
    modelPath_ = CreateControl(instance_, windowHandle_, L"EDIT", L"尚未配置语音模型",
        ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP, 0, WS_EX_CLIENTEDGE);
    modelDownloadButton_ = CreateControl(instance_, windowHandle_, L"BUTTON", L"查看下载说明",
        BS_PUSHBUTTON | WS_TABSTOP, ModelDownloadButtonId);
    modelFolderButton_ = CreateControl(instance_, windowHandle_, L"BUTTON", L"选择模型文件夹",
        BS_PUSHBUTTON | WS_TABSTOP, ModelFolderButtonId);
    modelLoadButton_ = CreateControl(instance_, windowHandle_, L"BUTTON", L"检查并加载",
        BS_PUSHBUTTON | WS_TABSTOP, ModelLoadButtonId);
    voicePreviewButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"试听",
        BS_PUSHBUTTON | WS_TABSTOP, VoicePreviewButtonId);
    voiceStopButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"停止",
        BS_PUSHBUTTON | WS_TABSTOP, VoiceStopButtonId);
    voiceHeardButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"我听到了",
        BS_PUSHBUTTON | WS_TABSTOP, VoiceHeardButtonId);
    voiceNotHeardButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"没有听到",
        BS_PUSHBUTTON | WS_TABSTOP, VoiceNotHeardButtonId);

    displayRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"Floating / 浮窗",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP,
        DisplayFloatingRadioId);
    displayRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"Desktop / 桌面",
        BS_AUTORADIOBUTTON | WS_TABSTOP, DisplayDesktopRadioId);

    proactiveRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"安静",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP,
        ProactiveQuietRadioId);
    proactiveRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"普通",
        BS_AUTORADIOBUTTON | WS_TABSTOP, ProactiveNormalRadioId);
    proactiveRadioButtons_[2] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"主动",
        BS_AUTORADIOBUTTON | WS_TABSTOP, ProactiveActiveRadioId);

    startupCheckBox_ = CreateControl(
        instance_, windowHandle_, L"BUTTON",
        L"登录 Windows 时自动启动 AI Friends",
        BS_AUTOCHECKBOX | WS_GROUP | WS_TABSTOP,
        StartupCheckBoxId);
    summary_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"", SS_LEFT);

    backButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"返回",
        BS_PUSHBUTTON | WS_TABSTOP, BackButtonId);
    nextButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"下一步",
        BS_DEFPUSHBUTTON | WS_TABSTOP, NextButtonId);
    cancelButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"取消",
        BS_PUSHBUTTON | WS_TABSTOP, CancelButtonId);
}

void FirstRunWindow::LayoutControls(int width, int) noexcept
{
    if (title_ == nullptr)
    {
        return;
    }
    const unsigned int dpi = layoutDpi_;
    const int margin = Dip(MarginDip, dpi);
    const int contentWidth = std::max(1, width - margin * 2);
    cardRectangle_ = RECT{
        margin,
        Dip(24, dpi),
        width - margin,
        Dip(514, dpi)};
    const int left = margin + Dip(28, dpi);
    const int innerWidth = contentWidth - Dip(56, dpi);

    const bool headerIllustration = flow_.GetPage() == FirstRunPage::Voice
        || flow_.GetPage() == FirstRunPage::Complete;
    MoveWindow(title_, left, Dip(52, dpi), innerWidth - (headerIllustration ? Dip(84, dpi) : 0),
        Dip(44, dpi), TRUE);
    MoveWindow(body_, left, Dip(108, dpi), innerWidth,
        Dip(flow_.GetPage() == FirstRunPage::Privacy ? 180 : 100, dpi), TRUE);
    MoveWindow(
        aiRadioButtons_[0], left, Dip(220, dpi), Dip(220, dpi), Dip(30, dpi), TRUE);
    MoveWindow(
        aiRadioButtons_[1], left + Dip(240, dpi), Dip(220, dpi),
        Dip(230, dpi), Dip(30, dpi), TRUE);
    MoveWindow(apiKeyLabel_, left, Dip(274, dpi), innerWidth, Dip(24, dpi), TRUE);
    MoveWindow(apiKeyEdit_, left, Dip(304, dpi), innerWidth, Dip(34, dpi), TRUE);

    MoveWindow(
        voiceRadioButtons_[0], left, Dip(210, dpi), Dip(220, dpi), Dip(32, dpi), TRUE);
    MoveWindow(
        voiceRadioButtons_[1], left + Dip(240, dpi), Dip(210, dpi), Dip(260, dpi), Dip(32, dpi), TRUE);
    MoveWindow(modelPath_, left, Dip(248, dpi), innerWidth, Dip(30, dpi), TRUE);
    MoveWindow(modelDownloadButton_, left, Dip(288, dpi), Dip(130, dpi), Dip(34, dpi), TRUE);
    MoveWindow(modelFolderButton_, left + Dip(140, dpi), Dip(288, dpi), Dip(150, dpi), Dip(34, dpi), TRUE);
    MoveWindow(modelLoadButton_, left + Dip(300, dpi), Dip(288, dpi), Dip(130, dpi), Dip(34, dpi), TRUE);
    MoveWindow(voiceStatus_, left, Dip(332, dpi), innerWidth, Dip(80, dpi), TRUE);
    MoveWindow(
        voicePreviewButton_, left, Dip(420, dpi), Dip(100, dpi), Dip(38, dpi), TRUE);
    MoveWindow(
        voiceStopButton_, left + Dip(110, dpi), Dip(420, dpi), Dip(70, dpi), Dip(38, dpi), TRUE);
    MoveWindow(
        voiceHeardButton_, left + Dip(190, dpi), Dip(420, dpi), Dip(110, dpi), Dip(38, dpi), TRUE);
    MoveWindow(
        voiceNotHeardButton_, left + Dip(310, dpi), Dip(420, dpi), Dip(110, dpi), Dip(38, dpi), TRUE);
    MoveWindow(
        displayRadioButtons_[0], left, Dip(230, dpi), Dip(220, dpi), Dip(32, dpi), TRUE);
    MoveWindow(
        displayRadioButtons_[1], left, Dip(282, dpi), Dip(220, dpi), Dip(32, dpi), TRUE);
    for (std::size_t index = 0; index < proactiveRadioButtons_.size(); ++index)
    {
        MoveWindow(
            proactiveRadioButtons_[index],
            left + static_cast<int>(index) * Dip(155, dpi),
            Dip(246, dpi),
            Dip(140, dpi),
            Dip(32, dpi),
            TRUE);
    }
    MoveWindow(
        startupCheckBox_, left, Dip(246, dpi), innerWidth, Dip(34, dpi), TRUE);
    MoveWindow(summary_, left, Dip(208, dpi), innerWidth, Dip(170, dpi), TRUE);

    MoveWindow(
        cancelButton_, margin, Dip(542, dpi), Dip(180, dpi), Dip(42, dpi), TRUE);
    MoveWindow(
        backButton_, width - margin - Dip(238, dpi), Dip(542, dpi),
        Dip(104, dpi), Dip(42, dpi), TRUE);
    MoveWindow(
        nextButton_, width - margin - Dip(122, dpi), Dip(542, dpi),
        Dip(122, dpi), Dip(42, dpi), TRUE);
}

void FirstRunWindow::Paint(HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(windowHandle_, &client);
    RuntimeUiTheme::Fill(deviceContext, client, RuntimeUiTheme::Background);
    RuntimeUiTheme::DrawCard(deviceContext, cardRectangle_, layoutDpi_);
    PaintIllustration(deviceContext);
}

void FirstRunWindow::PaintIllustration(HDC deviceContext) noexcept
{
    if (!illustrationState_) return;
    std::size_t index = 0;
    const auto page = flow_.GetPage();
    if (page == FirstRunPage::Privacy) index = 1;
    else if (page == FirstRunPage::Voice)
    {
        if (voicePreparationState_ != FirstRunVoicePreparationState::Loading) return;
        index = 2;
    }
    else if (page == FirstRunPage::Complete) index = 3;
    else if (page != FirstRunPage::Welcome) return;
    const std::lock_guard lock(illustrationState_->mutex);
    const auto& illustration = illustrationState_->images[index];
    if (!illustration) return;
    const int dpi = static_cast<int>(layoutDpi_);
    const bool header = page == FirstRunPage::Voice || page == FirstRunPage::Complete;
    const int available = Dip(header ? 64 : 248, dpi);
    const double scale = static_cast<double>(available)
        / std::max(illustration->width, illustration->height);
    const int width = std::max(1, static_cast<int>(illustration->width * scale));
    const int height = std::max(1, static_cast<int>(illustration->height * scale));
    const int left = header ? cardRectangle_.right - Dip(28, dpi) - width
        : (cardRectangle_.left + cardRectangle_.right - width) / 2;
    const int top = header ? Dip(40, dpi) : Dip(234, dpi) + (available - height) / 2;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = static_cast<LONG>(illustration->width);
    info.bmiHeader.biHeight = -static_cast<LONG>(illustration->height);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    const int previousMode = SetStretchBltMode(deviceContext, HALFTONE);
    POINT previousOrigin{};
    SetBrushOrgEx(deviceContext, 0, 0, &previousOrigin);
    StretchDIBits(deviceContext, left, top, width, height, 0, 0,
        illustration->width, illustration->height, illustration->pixels.data(), &info,
        DIB_RGB_COLORS, SRCCOPY);
    SetBrushOrgEx(deviceContext, previousOrigin.x, previousOrigin.y, nullptr);
    SetStretchBltMode(deviceContext, previousMode);
}

void FirstRunWindow::RecreateFonts(unsigned int dpi) noexcept
{
    if (controlFont_ != nullptr) DeleteObject(controlFont_);
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (bodyFont_ != nullptr) DeleteObject(bodyFont_);
    controlFont_ = RuntimeUiTheme::CreateUiFont(dpi, 15, FW_NORMAL);
    titleFont_ = RuntimeUiTheme::CreateUiFont(dpi, 27, FW_SEMIBOLD);
    bodyFont_ = RuntimeUiTheme::CreateUiFont(dpi, 15, FW_NORMAL);
    EnumChildWindows(
        windowHandle_, SetChildFont, reinterpret_cast<LPARAM>(controlFont_));
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
    SendMessageW(body_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    SendMessageW(summary_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
}

void FirstRunWindow::PositionInitialWindow()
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
    if (!AdjustWindowRectExForDpi(
            &rectangle, style, FALSE, extendedStyle, dpi))
    {
        ThrowLastError("AdjustWindowRectExForDpi for First Run failed");
    }
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(
            MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY),
            &monitor))
    {
        ThrowLastError("GetMonitorInfoW for First Run failed");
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

void FirstRunWindow::UpdatePage()
{
    SetControlsVisible(aiRadioButtons_, false);
    ShowWindow(apiKeyLabel_, SW_HIDE);
    ShowWindow(apiKeyEdit_, SW_HIDE);
    SetControlsVisible(voiceRadioButtons_, false);
    ShowWindow(voiceStatus_, SW_HIDE);
    ShowWindow(modelPath_, SW_HIDE);
    ShowWindow(modelDownloadButton_, SW_HIDE);
    ShowWindow(modelFolderButton_, SW_HIDE);
    ShowWindow(modelLoadButton_, SW_HIDE);
    ShowWindow(voicePreviewButton_, SW_HIDE);
    ShowWindow(voiceStopButton_, SW_HIDE);
    ShowWindow(voiceHeardButton_, SW_HIDE);
    ShowWindow(voiceNotHeardButton_, SW_HIDE);
    SetControlsVisible(displayRadioButtons_, false);
    SetControlsVisible(proactiveRadioButtons_, false);
    ShowWindow(startupCheckBox_, SW_HIDE);
    ShowWindow(summary_, SW_HIDE);

    const FirstRunPage page = flow_.GetPage();
    const wchar_t* title = L"";
    const wchar_t* body = L"";
    const wchar_t* nextText = L"下一步";
    switch (page)
    {
    case FirstRunPage::Welcome:
        title = L"你好，我是小棉";
        body = L"小棉会生活在 Windows 桌面上，可以聊天、记住互动，并在合适的时候主动陪伴。";
        nextText = L"开始设置";
        break;
    case FirstRunPage::Ai:
        title = L"选择 AI";
        body = L"本机 AI 通过 Ollama 运行；也可以使用你自己的 DeepSeek API。这里不会显示技术参数。";
        SetControlsVisible(aiRadioButtons_, true);
        if (flow_.GetDraft().settings.aiMode == ConsumerAiMode::Byok)
        {
            body = L"使用 DeepSeek 时，对话及生成回复所需的必要上下文会发送给在线模型。API Key 保存在 Windows Credential Manager。";
            ShowWindow(apiKeyLabel_, SW_SHOW);
            ShowWindow(apiKeyEdit_, SW_SHOW);
        }
        break;
    case FirstRunPage::Voice:
        title = L"听听小棉的声音";
        body = L"本地语音需要完整模型、运行环境和小棉声线。准备好后选择模型文件夹、检查并加载，再真实试听和确认听到；缺件请按提示修复安装。";
        SetControlsVisible(voiceRadioButtons_, true);
        ShowWindow(voiceStatus_, SW_SHOW);
        ShowWindow(modelPath_, SW_SHOW);
        ShowWindow(modelDownloadButton_, SW_SHOW);
        ShowWindow(modelFolderButton_, SW_SHOW);
        ShowWindow(modelLoadButton_, SW_SHOW);
        ShowWindow(voicePreviewButton_, SW_SHOW);
        ShowWindow(voiceStopButton_, SW_SHOW);
        ShowWindow(voiceHeardButton_, SW_SHOW);
        ShowWindow(voiceNotHeardButton_, SW_SHOW);
        break;
    case FirstRunPage::Display:
        title = L"显示方式";
        body = L"浮窗会停留在普通桌面窗口层；桌面模式会让小棉生活在桌面背景中。";
        SetControlsVisible(displayRadioButtons_, true);
        break;
    case FirstRunPage::Proactive:
        title = L"主动陪伴";
        body = L"选择小棉主动发起互动的频率。安静更克制，普通适合大多数人，主动会更常出现。";
        SetControlsVisible(proactiveRadioButtons_, true);
        break;
    case FirstRunPage::Privacy:
        title = L"隐私说明";
        body =
            L"对话和 Memory 主要保存在本地。使用本机 AI 时，AI 推理可以留在本机；使用自己的 API 时，对话所需内容会发送给 DeepSeek。\r\n\r\nAPI Key 保存在 Windows Credential Manager。默认诊断不记录 API Key，也不上传完整对话正文。";
        nextText = L"我了解并继续";
        break;
    case FirstRunPage::Startup:
        title = L"开机启动";
        body = L"建议登录 Windows 时自动启动，让小棉随时都在。你也可以关闭此选项。";
        ShowWindow(startupCheckBox_, SW_SHOW);
        break;
    case FirstRunPage::Complete:
        title = L"准备好了";
        body = L"确认下面的选择。完成后会打开聊天输入框，你可以直接和小棉说话。";
        SetWindowTextW(summary_, BuildSummary().c_str());
        ShowWindow(summary_, SW_SHOW);
        nextText = L"完成并开始聊天";
        break;
    }

    SetWindowTextW(title_, title);
    std::wstring displayedBody(body);
    if (flow_.CanUseTextOnly())
        displayedBody += L"\r\n\r\n设置未完成，下次启动继续；可先用文字和工具。";
    SetWindowTextW(body_, displayedBody.c_str());
    SetWindowTextW(cancelButton_, flow_.CanUseTextOnly() ? L"先用文字和工具" : L"暂时退出");
    SetWindowTextW(nextButton_, nextText);
    RECT client{};
    if (GetClientRect(windowHandle_, &client))
        LayoutControls(client.right - client.left, client.bottom - client.top);
    InvalidateRect(windowHandle_, nullptr, FALSE);
    EnableWindow(backButton_, page != FirstRunPage::Welcome);
    UpdateControlsFromDraft();
    UpdateVoiceControls();
}

void FirstRunWindow::UpdateDraftFromControls()
{
    FirstRunDraft& draft = flow_.GetDraft();
    draft.settings.aiMode = IsChecked(aiRadioButtons_[1])
        ? ConsumerAiMode::Byok
        : ConsumerAiMode::Local;
    if (draft.settings.aiMode == ConsumerAiMode::Byok)
    {
        std::wstring value = ReadControlText(apiKeyEdit_);
        SecureClear(stagedApiKey_);
        stagedApiKey_ = std::move(value);
    }
    draft.settings.voiceMode = IsChecked(voiceRadioButtons_[0])
        ? ConsumerVoiceMode::Off
        : ConsumerVoiceMode::Default;
    draft.settings.displayMode = IsChecked(displayRadioButtons_[1])
        ? ConsumerDisplayMode::Desktop
        : ConsumerDisplayMode::Floating;
    if (IsChecked(proactiveRadioButtons_[0]))
        draft.settings.proactiveLevel = ConsumerProactiveLevel::Quiet;
    else if (IsChecked(proactiveRadioButtons_[2]))
        draft.settings.proactiveLevel = ConsumerProactiveLevel::Active;
    else
        draft.settings.proactiveLevel = ConsumerProactiveLevel::Normal;
    draft.settings.startupMode = IsChecked(startupCheckBox_)
        ? ConsumerStartupMode::Enabled
        : ConsumerStartupMode::Disabled;
}

void FirstRunWindow::UpdateControlsFromDraft() noexcept
{
    const ConsumerSettings& settings = flow_.GetDraft().settings;
    SelectRadioButton(
        aiRadioButtons_, settings.aiMode == ConsumerAiMode::Byok ? 1U : 0U);
    SelectRadioButton(
        voiceRadioButtons_, settings.voiceMode == ConsumerVoiceMode::Off ? 0U : 1U);
    SelectRadioButton(
        displayRadioButtons_,
        settings.displayMode == ConsumerDisplayMode::Desktop ? 1U : 0U);
    std::size_t proactiveIndex = 1;
    if (settings.proactiveLevel == ConsumerProactiveLevel::Quiet)
        proactiveIndex = 0;
    else if (settings.proactiveLevel == ConsumerProactiveLevel::Active)
        proactiveIndex = 2;
    SelectRadioButton(proactiveRadioButtons_, proactiveIndex);
    SendMessageW(
        startupCheckBox_,
        BM_SETCHECK,
        settings.startupMode == ConsumerStartupMode::Enabled
            ? BST_CHECKED
            : BST_UNCHECKED,
        0);
    if (apiKeyEdit_ != nullptr
        && GetWindowTextLengthW(apiKeyEdit_) == 0
        && !stagedApiKey_.empty())
    {
        SetWindowTextW(apiKeyEdit_, stagedApiKey_.c_str());
    }
}

void FirstRunWindow::HandleNext()
{
    UpdateDraftFromControls();
    FirstRunDraft& draft = flow_.GetDraft();
    if (flow_.GetPage() == FirstRunPage::Ai && aiValidationCallback_)
    {
        const std::optional<std::wstring> validationError =
            aiValidationCallback_(draft.settings.aiMode, stagedApiKey_);
        if (validationError.has_value())
        {
            MessageBoxW(
                windowHandle_,
                validationError->c_str(),
                L"无法继续",
                MB_OK | MB_ICONWARNING);
            return;
        }
    }
    if (flow_.GetPage() == FirstRunPage::Privacy)
    {
        draft.privacyAccepted = true;
    }
    if (flow_.GetPage() == FirstRunPage::Voice)
    {
        if (!draft.voicePreviewConfirmed)
        {
            MessageBoxW(
                windowHandle_,
                L"请先完成真实试听，并在听到小棉的声音后选择“我听到了”。如果当前无法试听，可以取消并稍后继续设置。",
                L"还没有确认声音",
                MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (voicePreparationState_ != FirstRunVoicePreparationState::Ready)
        {
            MessageBoxW(
                windowHandle_,
                L"本地声音当前不可用，请重新准备并试听后再继续。",
                L"声音不可用",
                MB_OK | MB_ICONWARNING);
            return;
        }
        CancelVoicePreview();
    }
    if (flow_.GetPage() != FirstRunPage::Complete)
    {
        static_cast<void>(flow_.MoveNext());
        UpdatePage();
        return;
    }
    if (!draft.privacyAccepted || !completeCallback_)
    {
        return;
    }

    const FirstRunCompletionResult result =
        completeCallback_(draft, stagedApiKey_);
    if (result == FirstRunCompletionResult::Success)
    {
        ClearApiKey();
        Hide();
        return;
    }

    const wchar_t* message = L"设置无法保存。请检查程序目录权限后重试。";
    switch (result)
    {
    case FirstRunCompletionResult::CredentialSaveFailed:
        message = L"API Key 无法安全保存到 Windows Credential Manager，请重试。";
        break;
    case FirstRunCompletionResult::StartupUpdateFailed:
        message = L"无法更新 Windows 开机启动项。请检查当前用户权限后重试，或返回关闭开机启动。";
        break;
    case FirstRunCompletionResult::DisplayUpdateFailed:
        message = L"无法切换到所选显示模式。请返回修改后重试。";
        break;
    case FirstRunCompletionResult::VoiceNotConfirmed:
        message = L"首次真实试听尚未确认，请返回声音页面完成试听。";
        break;
    case FirstRunCompletionResult::VoiceUnavailable:
        message = L"本地声音当前不可用，请返回声音页面重新准备并试听。";
        break;
    case FirstRunCompletionResult::ConfigSaveFailed:
    case FirstRunCompletionResult::Success:
        break;
    }
    MessageBoxW(
        windowHandle_, message, L"无法完成设置", MB_OK | MB_ICONERROR);
}

void FirstRunWindow::HandleBack()
{
    UpdateDraftFromControls();
    if (flow_.GetPage() == FirstRunPage::Voice)
    {
        CancelVoicePreview();
        flow_.GetDraft().voicePreviewConfirmed = false;
        voicePlaybackStarted_ = false;
    }
    if (flow_.MoveBack())
    {
        if (flow_.GetPage() == FirstRunPage::Voice)
        {
            CancelVoicePreview();
            flow_.GetDraft().voicePreviewConfirmed = false;
        }
        UpdatePage();
    }
}

void FirstRunWindow::ShowModelDownloadInstructions()
{
    const int answer = MessageBoxW(windowHandle_,
        L"推荐：Qwen/Qwen3-TTS-12Hz-1.7B-Base\r\n\r\n"
        L"从官方页面下载完整目录，包括配置、文本 tokenizer、权重或分片索引及所有分片、speech_tokenizer 子目录。\r\n"
        L"选择直接包含 config.json 和 model.safetensors（或其索引）的那一级，不选父目录或 speech_tokenizer。\r\n"
        L"请保存在安装目录和应用数据目录之外的自选位置，留足空间，之后不要随意移动。本地语音还需完整运行环境；如提示安装资源缺件，请修复安装。\r\n"
        L"下载完成不表示 GPU 兼容；当前 Alpha 运行依赖为 ROCm 构建，其他 GPU 待实测。已验收快照一致性待确认。\r\n\r\n"
        L"现在打开官方模型页面？", L"模型下载说明", MB_YESNO | MB_ICONINFORMATION);
    if (answer == IDYES && reinterpret_cast<INT_PTR>(ShellExecuteW(windowHandle_, L"open",
        L"https://huggingface.co/Qwen/Qwen3-TTS-12Hz-1.7B-Base", nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        MessageBoxW(windowHandle_, L"无法打开浏览器。官方地址：https://huggingface.co/Qwen/Qwen3-TTS-12Hz-1.7B-Base",
            L"模型下载", MB_OK | MB_ICONINFORMATION);
}

void FirstRunWindow::HandleModelFolder()
{
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
    {
        MessageBoxW(windowHandle_, L"无法打开文件夹选择窗口，请重试。", L"模型目录", MB_OK | MB_ICONWARNING);
        return;
    }
    DWORD options = 0;
    if (FAILED(dialog->GetOptions(&options))
        || FAILED(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST))) return;
    dialog->SetTitle(L"选择完整 Qwen3-TTS 模型文件夹（直接包含 config.json）");
    if (FAILED(dialog->Show(windowHandle_))) return;
    Microsoft::WRL::ComPtr<IShellItem> selected;
    PWSTR path = nullptr;
    if (FAILED(dialog->GetResult(&selected)) || FAILED(selected->GetDisplayName(SIGDN_FILESYSPATH, &path))) return;
    const std::filesystem::path modelDir(path);
    CoTaskMemFree(path);
    CancelVoicePreview();
    if (modelSelectedCallback_) modelSelectedCallback_(modelDir);
}

void FirstRunWindow::HandleModelLoad()
{
    CancelVoicePreview();
    flow_.GetDraft().voicePreviewConfirmed = false;
    voicePlaybackStarted_ = false;
    const auto preparationRevision = voicePreparationRevision_;
    if (!voiceRetryCallback_ || !voiceRetryCallback_())
    {
        // The host may already have supplied a specific missing-file recovery
        // message, including when a retry reports the same failure again.
        if (voicePreparationRevision_ == preparationRevision
            || voicePreparationState_ != FirstRunVoicePreparationState::Error)
        {
            if (flow_.GetDraft().modelDir.empty())
                UpdateVoicePreparationState(FirstRunVoicePreparationState::NotStarted,
                    L"请先选择模型文件夹。");
            else
                UpdateVoicePreparationState(FirstRunVoicePreparationState::Error,
                    L"未能开始检查和加载，请确认模型目录，或等待当前加载结束后重试。");
        }
    }
}

void FirstRunWindow::HandleVoicePreview()
{
    if (voicePreparationState_ == FirstRunVoicePreparationState::Error)
    {
        HandleModelLoad();
        return;
    }
    if (voicePreparationState_ != FirstRunVoicePreparationState::Ready
        || activeVoicePreviewRequestId_ != 0
        || !voicePreviewCallback_)
    {
        return;
    }

    flow_.GetDraft().voicePreviewConfirmed = false;
    voicePlaybackStarted_ = false;
    voiceDiagnostic_.clear();
    activeVoicePreviewRequestId_ = voicePreviewCallback_();
    if (activeVoicePreviewRequestId_ == 0)
    {
        lastVoicePreviewEvent_ = FirstRunVoicePreviewEvent::Failed;
        voiceDiagnostic_ = L"试听请求未能开始，请检查声音状态后重试。";
    }
    UpdateVoiceControls();
}

void FirstRunWindow::HandleVoiceHeard()
{
    if (!voicePlaybackStarted_ || voicePreparationState_ != FirstRunVoicePreparationState::Ready)
    {
        return;
    }
    flow_.GetDraft().voicePreviewConfirmed = true;
    UpdateVoiceControls();
}

void FirstRunWindow::HandleVoiceNotHeard()
{
    CancelVoicePreview();
    flow_.GetDraft().voicePreviewConfirmed = false;
    lastVoicePreviewEvent_ = FirstRunVoicePreviewEvent::Failed;
    voicePlaybackStarted_ = false;
    voiceDiagnostic_ = L"没有听到声音。请检查 Windows 输出设备和音量，然后再听一次。";
    UpdateVoiceControls();
}

void FirstRunWindow::CancelVoicePreview() noexcept
{
    activeVoicePreviewRequestId_ = 0;
    voicePlaybackStarted_ = false;
    lastVoicePreviewEvent_ = FirstRunVoicePreviewEvent::Cancelled;
    if (voiceCancelCallback_)
    {
        voiceCancelCallback_();
    }
}

void FirstRunWindow::UpdateVoiceControls()
{
    if (voiceStatus_ == nullptr || !IsWindow(voiceStatus_))
    {
        return;
    }

    std::wstring statusText;
    std::wstring previewButtonText = L"试听";
    bool previewEnabled = false;
    switch (voicePreparationState_)
    {
    case FirstRunVoicePreparationState::NotStarted:
        statusText = flow_.GetDraft().modelDir.empty() ? L"尚未配置语音模型。请先查看下载说明并选择文件夹。"
            : L"模型目录已选择，尚未检查和加载。";
        break;
    case FirstRunVoicePreparationState::Loading:
        statusText = voiceDiagnostic_.empty() ? L"模型正在加载…首次加载可能需要一些时间。" : voiceDiagnostic_;
        break;
    case FirstRunVoicePreparationState::Ready:
        previewEnabled = activeVoicePreviewRequestId_ == 0;
        statusText = L"模型加载成功。请进行真实试听。";
        if (activeVoicePreviewRequestId_ != 0)
        {
            statusText = voicePlaybackStarted_
                ? L"正在播放真实本地语音…"
                : L"正在生成试听语音…";
        }
        else if (flow_.GetDraft().voicePreviewConfirmed)
        {
            statusText = L"实际试听成功：已确认听到当前模型生成的小棉声音。";
            previewButtonText = L"再听一次";
        }
        else if (lastVoicePreviewEvent_ == FirstRunVoicePreviewEvent::PlaybackCompleted)
        {
            statusText = L"试听播放完成。请确认你是否听到了。";
            previewButtonText = L"再听一次";
        }
        else if (lastVoicePreviewEvent_ == FirstRunVoicePreviewEvent::Failed)
        {
            statusText = L"试听失败，请检查输出设备后再听一次。";
            if (!voiceDiagnostic_.empty())
            {
                statusText += L"\r\n";
                statusText += voiceDiagnostic_;
            }
            previewButtonText = L"再听一次";
        }
        break;
    case FirstRunVoicePreparationState::Error:
        statusText = L"小棉的声音准备失败，请重试。";
        if (!voiceDiagnostic_.empty())
        {
            statusText += L"\r\n";
            statusText += voiceDiagnostic_;
        }
        previewButtonText = L"重新准备";
        previewEnabled = true;
        break;
    }

    SetWindowTextW(voiceStatus_, statusText.c_str());
    EnableWindow(modelLoadButton_, !flow_.GetDraft().modelDir.empty()
        && voicePreparationState_ != FirstRunVoicePreparationState::Loading);
    SetWindowTextW(voicePreviewButton_, previewButtonText.c_str());
    EnableWindow(voicePreviewButton_, previewEnabled);
    EnableWindow(voiceStopButton_, activeVoicePreviewRequestId_ != 0);
    EnableWindow(
        voiceHeardButton_,
        voicePlaybackStarted_ && !flow_.GetDraft().voicePreviewConfirmed);
    EnableWindow(
        voiceNotHeardButton_,
        voicePlaybackStarted_
            || lastVoicePreviewEvent_ == FirstRunVoicePreviewEvent::PlaybackCompleted);
    if (flow_.GetPage() == FirstRunPage::Voice)
    {
        EnableWindow(
            nextButton_,
            flow_.GetDraft().voicePreviewConfirmed
                && voicePreparationState_ == FirstRunVoicePreparationState::Ready);
    }
}

void FirstRunWindow::HandleTextOnly() noexcept
{
    if (!flow_.PrepareTextOnlySession()) return;
    CancelVoicePreview();
    ClearApiKey();
    bool accepted = false;
    try
    {
        UpdateVoiceControls();
        accepted = textOnlyCallback_ && textOnlyCallback_(flow_.GetDraft());
    }
    catch (...) { }
    if (accepted)
    {
        Hide();
        return;
    }
    MessageBoxW(windowHandle_,
        L"暂时无法进入文字和工具，设置尚未完成，请重试；也可关闭窗口退出。",
        L"设置尚未完成", MB_OK | MB_ICONINFORMATION);
}

void FirstRunWindow::Cancel() noexcept
{
    CancelVoicePreview();
    flow_.GetDraft().voicePreviewConfirmed = false;
    ClearApiKey();
    Hide();
    if (cancelCallback_)
    {
        cancelCallback_();
    }
}

void FirstRunWindow::ClearApiKey() noexcept
{
    SecureClear(stagedApiKey_);
    if (apiKeyEdit_ != nullptr && IsWindow(apiKeyEdit_))
    {
        SetWindowTextW(apiKeyEdit_, L"");
    }
}

std::wstring FirstRunWindow::BuildSummary() const
{
    const ConsumerSettings& settings = flow_.GetDraft().settings;
    std::wstring summary = L"AI：";
    summary += settings.aiMode == ConsumerAiMode::Byok
        ? L"自己的 DeepSeek API"
        : L"本机 Ollama";
    summary += L"\r\n声音：";
    summary += VoiceName(settings.voiceMode);
    summary += L"（已完成真实试听）";
    summary += L"\r\n显示：";
    summary += DisplayName(settings.displayMode);
    summary += L"\r\n主动陪伴：";
    summary += ProactiveName(settings.proactiveLevel);
    summary += L"\r\n开机启动：";
    summary += settings.startupMode == ConsumerStartupMode::Enabled
        ? L"开启"
        : L"关闭";
    return summary;
}
