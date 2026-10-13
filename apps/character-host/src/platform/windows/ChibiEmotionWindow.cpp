#include "platform/windows/ChibiEmotionWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "character/CharacterDefinition.h"
#include "character/ChibiEmotionComposition.h"
#include "character/CharacterResourceInspection.h"

#include <wincodec.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace
{
constexpr int WindowWidth = 500;
constexpr int WindowHeight = 620;
constexpr int ExpressionId = 501;
constexpr int EffectId = 502;
constexpr int TryId = 503;
constexpr int HoldId = 504;
constexpr int RestoreId = 505;
constexpr int CloseId = 506;
constexpr std::array Effects{CharacterEffect::Blush, CharacterEffect::Sweat,
    CharacterEffect::Hearts, CharacterEffect::Anger, CharacterEffect::Sleep,
    CharacterEffect::Sparkle, CharacterEffect::Thought, CharacterEffect::Tears};
constexpr const wchar_t* EffectLabels[]{L"随表情", L"无符号", L"脸红", L"汗滴",
    L"爱心", L"生气", L"困意", L"闪光", L"思绪", L"泪花"};

struct Pixels final
{
    UINT width = 0;
    UINT height = 0;
    std::vector<std::uint8_t> bytes;
};

void Check(HRESULT result)
{
    if (FAILED(result)) throw std::runtime_error("Q emotion preview image could not be read");
}

Pixels ReadPixels(std::span<const std::uint8_t> bytes)
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(factory.GetAddressOf())));
    if (bytes.empty() || bytes.size() > std::numeric_limits<DWORD>::max())
        throw std::runtime_error("Q emotion preview checked bytes are unavailable");
    ComPtr<IWICStream> stream;
    Check(factory->CreateStream(stream.GetAddressOf()));
    Check(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size())));
    ComPtr<IWICBitmapDecoder> decoder;
    Check(factory->CreateDecoderFromStream(stream.Get(), nullptr,
        WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()));
    UINT frames = 0;
    Check(decoder->GetFrameCount(&frames));
    GUID container{};
    Check(decoder->GetContainerFormat(&container));
    if (frames != 1 || container != GUID_ContainerFormatPng)
        throw std::runtime_error("Q emotion preview requires one checked PNG frame");
    ComPtr<IWICBitmapFrameDecode> frame;
    Check(decoder->GetFrame(0, frame.GetAddressOf()));
    Pixels result;
    Check(frame->GetSize(&result.width, &result.height));
    if (!result.width || !result.height || result.width > 4096 || result.height > 4096
        || static_cast<std::uint64_t>(result.width) * result.height > 8'388'608)
        throw std::runtime_error("Q emotion preview image dimensions are unsupported");
    ComPtr<IWICFormatConverter> converter;
    Check(factory->CreateFormatConverter(converter.GetAddressOf()));
    Check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
        WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom));
    result.bytes.resize(static_cast<std::size_t>(result.width) * result.height * 4);
    Check(converter->CopyPixels(nullptr, result.width * 4,
        static_cast<UINT>(result.bytes.size()), result.bytes.data()));
    return result;
}

void Composite(Pixels& canvas, const Pixels& image, int left, int top, int width, int height)
{
    if (width <= 0 || height <= 0) return;
    const int right = std::min(static_cast<int>(canvas.width), left + width);
    const int bottom = std::min(static_cast<int>(canvas.height), top + height);
    for (int y = std::max(0, top); y < bottom; ++y)
    {
        const auto sourceY = static_cast<UINT>((static_cast<std::uint64_t>(y - top) * image.height) / height);
        for (int x = std::max(0, left); x < right; ++x)
        {
            const auto sourceX = static_cast<UINT>((static_cast<std::uint64_t>(x - left) * image.width) / width);
            const auto source = (static_cast<std::size_t>(sourceY) * image.width + sourceX) * 4;
            const auto destination = (static_cast<std::size_t>(y) * canvas.width + x) * 4;
            const unsigned inverse = 255U - image.bytes[source + 3];
            for (int channel = 0; channel < 3; ++channel)
                canvas.bytes[destination + channel] = static_cast<std::uint8_t>(std::min(255U,
                    image.bytes[source + channel] + (canvas.bytes[destination + channel] * inverse + 127U) / 255U));
        }
    }
}

HBITMAP MakeBitmap(const Pixels& pixels)
{
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = static_cast<LONG>(pixels.width);
    info.bmiHeader.biHeight = -static_cast<LONG>(pixels.height);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* data = nullptr;
    const auto bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    if (!bitmap || !data) throw std::runtime_error("Q emotion preview bitmap allocation failed");
    std::copy(pixels.bytes.begin(), pixels.bytes.end(), static_cast<std::uint8_t*>(data));
    return bitmap;
}
}

ChibiEmotionWindow::~ChibiEmotionWindow() { Destroy(); }

void ChibiEmotionWindow::Show(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost, const std::filesystem::path& assetsDirectory)
{
    dpi_ = dpi ? dpi : USER_DEFAULT_SCREEN_DPI;
    topmost_ = topmost;
    assetsDirectory_ = assetsDirectory;
    if (checkedResources_
        && (checkedResources_->GetAssetRoot() / L"assets/characters/xiaomian/cream_knit_chibi_pixel_v1").lexically_normal()
            != assetsDirectory_.lexically_normal())
        checkedResources_.reset();
    owner_ = owner;
    if (!window_)
    {
        WNDCLASSW type{};
        type.lpfnWndProc = Procedure;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = L"AIFriends.ChibiEmotion.F1";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Q emotion panel registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, type.lpszClassName,
            L"小棉 · 情绪组合", WS_POPUP | WS_CLIPCHILDREN, 0, 0, WindowWidth,
            WindowHeight, owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Q emotion panel creation failed");
        try { CreateControls(); }
        catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
    }
    if (work.right > work.left && work.bottom > work.top)
        FloatingToolStyle::Place(window_, anchor, work, dpi_, WindowWidth, WindowHeight, topmost_);
    Layout();
    RefreshPreview();
    RefreshAppliedStatus();
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false, 16);
    SetForegroundWindow(window_);
    SetFocus(expression_);
}

void ChibiEmotionWindow::CreateControls()
{
    const auto instance = GetModuleHandleW(nullptr);
    expression_ = CreateWindowExW(0, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ExpressionId)), instance, nullptr);
    effect_ = CreateWindowExW(0, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(EffectId)), instance, nullptr);
    const wchar_t* labels[]{L"试 8 秒", L"保持组合", L"恢复自动", L"关闭"};
    for (int index = 0; index < 4; ++index)
    {
        buttons_[index] = CreateWindowExW(0, L"BUTTON", labels[index],
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(TryId + index)),
            instance, nullptr);
        if (!buttons_[index]) throw std::runtime_error("Q emotion panel button creation failed");
        FloatingToolVisuals::StyleButton(buttons_[index]);
    }
    if (!expression_ || !effect_) throw std::runtime_error("Q emotion panel selection creation failed");
    for (const auto& info : CharacterExpressions)
    {
        const auto label = ChibiEmotionChoiceLabel(info);
        SendMessageW(expression_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
    for (const auto label : EffectLabels)
        SendMessageW(effect_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    SendMessageW(expression_, CB_SETCURSEL, 0, 0);
    SendMessageW(effect_, CB_SETCURSEL, 0, 0);
    inputBrush_ = CreateSolidBrush(FloatingToolStyle::Surface);
}

void ChibiEmotionWindow::Hide() noexcept
{
    if (window_) ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false, 16);
}

void ChibiEmotionWindow::Destroy() noexcept
{
    onApply = {};
    onRestore = {};
    shadow_.Destroy();
    if (window_) DestroyWindow(window_);
    if (font_) DeleteObject(font_);
    if (titleFont_) DeleteObject(titleFont_);
    if (inputBrush_) DeleteObject(inputBrush_);
    if (previewBitmap_) DeleteObject(previewBitmap_);
    font_ = titleFont_ = nullptr;
    inputBrush_ = nullptr;
    previewBitmap_ = nullptr;
    expression_ = effect_ = nullptr;
    buttons_ = {};
    previewReady_ = false;
    hasAppliedState_ = false;
    selectionEdited_ = false;
    statusKind_ = StatusKind::None;
    status_.clear();
    appliedState_ = {};
    appliedStatus_.clear();
    selectionStatus_.clear();
    checkedResources_.reset();
    assetsDirectory_.clear();
}

bool ChibiEmotionWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void ChibiEmotionWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void ChibiEmotionWindow::SetTopmost(bool topmost) noexcept
{
    topmost_ = topmost;
    if (!window_) return;
    SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    shadow_.Update(window_, dpi_, false, 16);
}

void ChibiEmotionWindow::SetEffectsEnabled(bool enabled) noexcept
{
    if (effectsEnabled_ == enabled) return;
    effectsEnabled_ = enabled;
    if (window_) RefreshPreview();
    RefreshAppliedStatus();
}

void ChibiEmotionWindow::SetCheckedResources(
    std::shared_ptr<const CharacterResourceInspectionSnapshot> resources) noexcept
{
    if (resources && (resources->GetDefinition().GetAppearanceId() != L"cream_knit_chibi_pixel_v1"
        || !resources->IsSafe() || !resources->CanApply()))
        resources.reset();
    if (checkedResources_ == resources) return;
    checkedResources_ = std::move(resources);
    if (window_) RefreshPreview();
}

std::shared_ptr<const CharacterResourceInspectionSnapshot>
ChibiEmotionWindow::GetCheckedResources() const noexcept
{
    return checkedResources_;
}

void ChibiEmotionWindow::SetAppliedState(
    const ChibiEmotionPreviewController::Snapshot& state) noexcept
{
    if (hasAppliedState_ && appliedState_ == state) return;
    appliedState_ = state;
    hasAppliedState_ = true;
    RefreshAppliedStatus();
}

void ChibiEmotionWindow::RefreshAppliedStatus() noexcept
{
    try
    {
        auto applied = hasAppliedState_
            ? ChibiEmotionPreviewController::DescribeSnapshot(appliedState_, effectsEnabled_)
            : std::wstring(L"当前小棉：等待状态同步。");
        std::wstring selection;
        const auto& active = appliedState_.applied;
        const bool differs = !active || active->expression != SelectedExpression()
            || active->effectOverride != SelectedEffect();
        if (selectionEdited_ && differs)
            selection = L"面板选择尚未应用；点击试用或保持。";
        else if (!active)
            selection = L"面板保留所选组合；点击试用或保持。";
        if (appliedStatus_ == applied && selectionStatus_ == selection) return;
        appliedStatus_ = std::move(applied);
        selectionStatus_ = std::move(selection);
        InvalidateStatus();
    }
    catch (...) { /* Preserve the last readable status if formatting fails. */ }
}

void ChibiEmotionWindow::InvalidateStatus() noexcept
{
    if (!window_) return;
    RECT bounds{};
    GetClientRect(window_, &bounds);
    bounds.left = RuntimeUiTheme::Scale(24, layoutDpi_);
    bounds.top = std::max(0L, bounds.bottom - RuntimeUiTheme::Scale(114, layoutDpi_));
    bounds.right -= RuntimeUiTheme::Scale(24, layoutDpi_);
    bounds.bottom -= RuntimeUiTheme::Scale(10, layoutDpi_);
    InvalidateRect(window_, &bounds, FALSE);
}

CharacterExpression ChibiEmotionWindow::SelectedExpression() const noexcept
{
    const auto index = SendMessageW(expression_, CB_GETCURSEL, 0, 0);
    return index >= 0 && static_cast<std::size_t>(index) < CharacterExpressions.size()
        ? CharacterExpressions[static_cast<std::size_t>(index)].expression : CharacterExpression::Idle;
}

std::optional<CharacterEffect> ChibiEmotionWindow::SelectedEffect() const noexcept
{
    const auto index = SendMessageW(effect_, CB_GETCURSEL, 0, 0);
    if (index == 1) return CharacterEffect::None;
    if (index >= 2 && static_cast<std::size_t>(index - 2) < Effects.size())
        return Effects[static_cast<std::size_t>(index - 2)];
    return std::nullopt;
}

void ChibiEmotionWindow::RefreshPreview() noexcept
{
    previewReady_ = false;
    if (previewBitmap_) DeleteObject(previewBitmap_);
    previewBitmap_ = nullptr;
    try
    {
        if (!checkedResources_)
        {
            // The legacy Show argument names the fixed Q pack; it supplies no
            // arbitrary image path, metadata-discovered file or read authority.
            const auto directory = assetsDirectory_.lexically_normal();
            auto root = directory;
            for (int level = 0; level < 4; ++level) root = root.parent_path();
            if (root.empty() || (root / L"assets/characters/xiaomian/cream_knit_chibi_pixel_v1").lexically_normal() != directory)
                throw std::runtime_error("Q emotion preview requires the fixed installed Q pack");
            checkedResources_ = InspectKnownCharacterResources(root,
                L"cream_knit_chibi_pixel_v1", {false, true});
        }
        const auto resources = checkedResources_;
        if (!resources || !resources->IsSafe() || !resources->CanApply()
            || resources->GetDefinition().GetAppearanceId() != L"cream_knit_chibi_pixel_v1")
            throw std::runtime_error("Q emotion checked resources are unavailable");
        const auto& definition = resources->GetDefinition();
        const auto expression = SelectedExpression();
        const auto& mappings = resources->GetMappings();
        const auto expressionMapping = std::find_if(mappings.begin(), mappings.end(),
            [expression](const auto& mapping)
            { return mapping.kind == CharacterResourceMappingKind::Expression && mapping.expression == expression; });
        if (expressionMapping == mappings.end() || !IsUsableCharacterResourceState(expressionMapping->state))
            throw std::runtime_error("Q emotion selected face is unavailable");
        const auto composition = GetChibiEmotionComposition(expression);
        const auto body = ReadPixels(resources->GetImageBytes(definition.GetAssetRelativePath(expression)));
        const auto& geometry = definition.GetImageGeometry();
        if (body.width != geometry.canvasWidthPx || body.height != geometry.canvasHeightPx)
            throw std::runtime_error("Q emotion checked face differs from the fixed source canvas");
        Pixels canvas;
        canvas.width = geometry.canvasWidthPx;
        canvas.height = geometry.canvasHeightPx;
        canvas.bytes.resize(static_cast<std::size_t>(canvas.width) * canvas.height * 4);
        const auto surface = FloatingToolStyle::Surface;
        for (std::size_t offset = 0; offset < canvas.bytes.size(); offset += 4)
        {
            canvas.bytes[offset] = GetBValue(surface);
            canvas.bytes[offset + 1] = static_cast<BYTE>((surface >> 8) & 0xffu);
            canvas.bytes[offset + 2] = GetRValue(surface);
            canvas.bytes[offset + 3] = 255;
        }
        Composite(canvas, body, 0, 0, static_cast<int>(canvas.width), static_cast<int>(canvas.height));
        const auto selected = SelectedEffect().value_or(composition.effect);
        if (effectsEnabled_ && selected != CharacterEffect::None)
        {
            const auto& effects = definition.GetEffectAssets();
            const auto asset = std::find_if(effects.begin(), effects.end(),
                [selected](const auto& candidate) { return candidate.effect == selected; });
            const auto effectMapping = std::find_if(mappings.begin(), mappings.end(),
                [selected](const auto& mapping)
                { return mapping.kind == CharacterResourceMappingKind::Effect && mapping.effect == selected; });
            if (asset == effects.end() || effectMapping == mappings.end()
                || !IsUsableCharacterResourceState(effectMapping->state))
                throw std::runtime_error("Q emotion selected symbol is unavailable");
            const auto symbol = ReadPixels(resources->GetImageBytes(asset->relativePath));
            Composite(canvas, symbol, static_cast<int>(asset->left), static_cast<int>(asset->top),
                static_cast<int>(asset->width), static_cast<int>(asset->height));
        }
        previewBitmap_ = MakeBitmap(canvas);
        previewWidth_ = static_cast<int>(canvas.width);
        previewHeight_ = static_cast<int>(canvas.height);
        previewReady_ = true;
        if (statusKind_ == StatusKind::Resources)
        {
            status_.clear();
            statusKind_ = StatusKind::None;
        }
    }
    catch (...)
    {
        status_ = L"\u8fd9\u7ec4\u56fe\u7247\u6682\u65f6\u4e0d\u53ef\u7528\uff0c\u8bf7\u5728\u5f62\u8c61\u8d44\u6e90\u9875\u91cd\u65b0\u68c0\u67e5\u5c0f\u68c9\u8d44\u6e90\u3002";
        statusKind_ = StatusKind::Resources;
    }
    if (buttons_[0]) EnableWindow(buttons_[0], previewReady_);
    if (buttons_[1]) EnableWindow(buttons_[1], previewReady_);
    if (window_) InvalidateRect(window_, nullptr, FALSE);
}

void ChibiEmotionWindow::Apply(bool hold) noexcept
{
    if (!previewReady_ || !onApply) return;
    try
    {
        if (!checkedResources_ || !RevalidateCharacterResourceInspection(*checkedResources_))
        {
            previewReady_ = false;
            statusKind_ = StatusKind::Resources;
            status_ = L"资源已变化，请在形象资源页重新检查并应用后再试。";
            if (buttons_[0]) EnableWindow(buttons_[0], FALSE);
            if (buttons_[1]) EnableWindow(buttons_[1], FALSE);
            if (window_) InvalidateRect(window_, nullptr, FALSE);
            return;
        }
        if (!onApply(SelectedExpression(), SelectedEffect(), hold))
        {
            status_ = L"组合暂时未能应用，请检查角色资源后重试。";
            statusKind_ = StatusKind::Apply;
            InvalidateStatus();
            return;
        }
        selectionEdited_ = false;
        if (statusKind_ != StatusKind::Resources)
        {
            status_.clear();
            statusKind_ = StatusKind::None;
        }
        // The application synchronizes the actual controller snapshot.
        RefreshAppliedStatus();
    }
    catch (...)
    {
        status_ = L"组合暂未应用，请稍后重试。";
        statusKind_ = StatusKind::Apply;
    }
    InvalidateStatus();
}

void ChibiEmotionWindow::Restore() noexcept
{
    try
    {
        if (!onRestore) return;
        onRestore();
        if (statusKind_ != StatusKind::Resources)
        {
            status_.clear();
            statusKind_ = StatusKind::None;
        }
        // Restoring the companion leaves both panel selections available.
        RefreshAppliedStatus();
    }
    catch (...)
    {
        status_ = L"暂未恢复自动，请稍后重试。";
        statusKind_ = StatusKind::Restore;
    }
    InvalidateStatus();
}

void ChibiEmotionWindow::Layout() noexcept
{
    if (!window_ || layingOut_ || !expression_) return;
    layingOut_ = true;
    const auto previous = font_;
    const auto previousTitle = titleFont_;
    RECT client{};
    GetClientRect(window_, &client);
    const int width = static_cast<int>(client.right);
    const int height = static_cast<int>(client.bottom);
    // A restricted work area still keeps every control reachable; reduce the
    // presentation density only when fewer than 360 logical pixels fit.
    layoutDpi_ = std::max(1U, std::min({dpi_,
        static_cast<UINT>(std::max(1, width) * USER_DEFAULT_SCREEN_DPI / 360),
        static_cast<UINT>(std::max(1, height) * USER_DEFAULT_SCREEN_DPI / 360)}));
    font_ = FloatingToolStyle::Font(layoutDpi_, 14);
    titleFont_ = FloatingToolStyle::Font(layoutDpi_, 20, FW_SEMIBOLD);
    const auto s = [this](int value) { return RuntimeUiTheme::Scale(value, layoutDpi_); };
    const int margin = std::min(s(24), std::max(4, width / 12));
    const int gap = s(12);
    const int content = std::max(1, width - margin * 2);
    const int first = std::max(1, (content - gap) * 3 / 5);
    const int selectionTop = s(92);
    const int dropHeight = std::min(s(350), std::max(s(80), height - selectionTop));
    MoveWindow(expression_, margin, selectionTop, first, dropHeight, TRUE);
    MoveWindow(effect_, margin + first + gap, selectionTop,
        std::max(1, content - first - gap), std::min(dropHeight, s(260)), TRUE);
    const int buttonHeight = std::min(s(38), std::max(18, height / 10));
    const int buttonTop = std::max(selectionTop + s(42), height - s(166));
    const int buttonWidth = std::max(1, (content - gap * 2) / 3);
    for (int index = 0; index < 3; ++index)
        MoveWindow(buttons_[index], margin + index * (buttonWidth + gap), buttonTop,
            index == 2 ? content - 2 * (buttonWidth + gap) : buttonWidth, buttonHeight, TRUE);
    MoveWindow(buttons_[3], std::max(margin, width - margin - s(56)), s(18), s(56), s(32), TRUE);
    previewBounds_ = {margin, selectionTop + s(44), width - margin, std::max(selectionTop + s(45), buttonTop - s(12))};
    for (const auto control : {expression_, effect_, buttons_[0], buttons_[1], buttons_[2], buttons_[3]})
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    RuntimeUiTheme::SetLayoutDpi(window_, layoutDpi_);
    if (previous) DeleteObject(previous);
    if (previousTitle) DeleteObject(previousTitle);
    FloatingToolVisuals::ShapeWindow(window_, dpi_, false, 16);
    layingOut_ = false;
    shadow_.Update(window_, dpi_, false, 16);
    InvalidateRect(window_, nullptr, FALSE);
}

void ChibiEmotionWindow::Paint(HDC dc, const RECT& bounds) noexcept
{
    const int saved = SaveDC(dc);
    if (!saved) return;
    const auto s = [this](int value) { return RuntimeUiTheme::Scale(value, layoutDpi_); };
    SetDCBrushColor(dc, FloatingToolStyle::Paper);
    FillRect(dc, &bounds, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, FloatingToolStyle::Ink);
    SelectObject(dc, titleFont_);
    RECT title{s(24), s(16), bounds.right - s(92), s(51)};
    DrawTextW(dc, L"小棉的情绪组合", -1, &title, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, font_);
    SetTextColor(dc, RuntimeUiTheme::MutedText);
    RECT caption{s(24), s(51), bounds.right - s(24), s(77)};
    DrawTextW(dc, effectsEnabled_ ? L"11 张原表情 · 17 种组合心情"
        : L"特效关闭 · 组合心情复用基础表情", -1, &caption,
        DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    // Runtime status invalidates only the footer, so it does not repaint the
    // unchanged image or load any artwork while counting down.
    if (RectVisible(dc, &previewBounds_))
    {
        SetDCBrushColor(dc, FloatingToolStyle::Surface);
        FillRect(dc, &previewBounds_, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        if (previewBitmap_ && previewWidth_ > 0 && previewHeight_ > 0)
        {
            const int padding = s(8);
            const int availableWidth = std::max(1L, previewBounds_.right - previewBounds_.left - padding * 2);
            const int availableHeight = std::max(1L, previewBounds_.bottom - previewBounds_.top - padding * 2);
            const double scale = std::min(availableWidth / static_cast<double>(previewWidth_),
                availableHeight / static_cast<double>(previewHeight_));
            const int width = std::max(1, static_cast<int>(previewWidth_ * scale));
            const int height = std::max(1, static_cast<int>(previewHeight_ * scale));
            const int left = previewBounds_.left + (previewBounds_.right - previewBounds_.left - width) / 2;
            const int top = previewBounds_.top + (previewBounds_.bottom - previewBounds_.top - height) / 2;
            const auto memory = CreateCompatibleDC(dc);
            if (memory)
            {
                const auto previous = SelectObject(memory, previewBitmap_);
                SetStretchBltMode(dc, COLORONCOLOR);
                StretchBlt(dc, left, top, width, height, memory, 0, 0, previewWidth_, previewHeight_, SRCCOPY);
                SelectObject(memory, previous);
                DeleteDC(memory);
            }
        }
        else
        {
            RECT text = previewBounds_;
            DrawTextW(dc, L"组合图片暂时不可用", -1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
    RECT applied{s(24), bounds.bottom - s(114), bounds.right - s(24), bounds.bottom - s(58)};
    SetTextColor(dc, FloatingToolStyle::Ink);
    DrawTextW(dc, appliedStatus_.c_str(), -1, &applied, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    RECT status{s(24), bounds.bottom - s(54), bounds.right - s(24), bounds.bottom - s(10)};
    SetTextColor(dc, RuntimeUiTheme::MutedText);
    const auto& local = status_.empty() ? selectionStatus_ : status_;
    DrawTextW(dc, local.c_str(), -1, &status, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    RestoreDC(dc, saved);
}

bool ChibiEmotionWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    {
        if (SendMessageW(expression_, CB_GETDROPPEDSTATE, 0, 0)) SendMessageW(expression_, CB_SHOWDROPDOWN, FALSE, 0);
        else if (SendMessageW(effect_, CB_GETDROPPEDSTATE, 0, 0)) SendMessageW(effect_, CB_SHOWDROPDOWN, FALSE, 0);
        else Hide();
        return true;
    }
    if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN
        && !SendMessageW(expression_, CB_GETDROPPEDSTATE, 0, 0)
        && !SendMessageW(effect_, CB_GETDROPPEDSTATE, 0, 0))
    {
        const auto focused = GetFocus();
        if (std::find(buttons_.begin(), buttons_.end(), focused) != buttons_.end())
            SendMessageW(focused, BM_CLICK, 0, 0);
        else Apply(false);
        return true;
    }
    return IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
}

LRESULT CALLBACK ChibiEmotionWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<ChibiEmotionWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<ChibiEmotionWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    const auto result = self->Handle(message, wParam, lParam);
    if (message == WM_NCDESTROY)
    {
        self->shadow_.Destroy();
        self->window_ = nullptr;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    }
    return result;
}

LRESULT ChibiEmotionWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: Hide(); return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_WINDOWPOSCHANGED: shadow_.Update(window_, dpi_, false, 16); break;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        {
            const auto& suggested = *reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(window_, nullptr, suggested.left, suggested.top,
                suggested.right - suggested.left, suggested.bottom - suggested.top,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ClampToWorkArea(); Layout(); return 0;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE: ClampToWorkArea(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wParam), FloatingToolStyle::Ink);
        SetBkColor(reinterpret_cast<HDC>(wParam), FloatingToolStyle::Surface);
        return reinterpret_cast<LRESULT>(inputBrush_);
    case WM_NCHITTEST:
        {
            POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(window_, &point);
            if (point.y >= 0 && point.y < RuntimeUiTheme::Scale(48, layoutDpi_)
                && ChildWindowFromPointEx(window_, point, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED) == window_)
                return HTCAPTION;
        }
        break;
    case WM_EXITSIZEMOVE: ClampToWorkArea(); return 0;
    case WM_PRINTCLIENT:
        {
            RECT bounds{}; GetClientRect(window_, &bounds);
            Paint(reinterpret_cast<HDC>(wParam), bounds);
        }
        return 0;
    case WM_PAINT:
        {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(window_, &paint);
            RECT bounds{}; GetClientRect(window_, &bounds);
            Paint(dc, bounds);
            EndPaint(window_, &paint);
        }
        return 0;
    case WM_DRAWITEM:
        if (wParam >= TryId && wParam <= CloseId)
        {
            FloatingToolVisuals::PaintUtilityButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), layoutDpi_, wParam == TryId);
            return TRUE;
        }
        break;
    case WM_COMMAND:
        if ((LOWORD(wParam) == ExpressionId || LOWORD(wParam) == EffectId) && HIWORD(wParam) == CBN_SELCHANGE)
        {
            selectionEdited_ = true;
            if (statusKind_ == StatusKind::Apply)
            {
                status_.clear();
                statusKind_ = StatusKind::None;
            }
            RefreshPreview();
            RefreshAppliedStatus();
            return 0;
        }
        if (HIWORD(wParam) == BN_CLICKED)
        {
            switch (LOWORD(wParam))
            {
            case TryId: Apply(false); return 0;
            case HoldId: Apply(true); return 0;
            case RestoreId: Restore(); return 0;
            case CloseId: Hide(); return 0;
            }
        }
        break;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
