#include "renderer/CharacterRenderer.h"

#include <d2d1helper.h>

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace
{
[[noreturn]] void ThrowHResult(const char* stage, HRESULT result)
{
    std::ostringstream message;
    message << stage << " failed (HRESULT 0x"
            << std::hex << std::uppercase << static_cast<unsigned long>(result) << ").";
    const std::string errorMessage = message.str();
    OutputDebugStringA(errorMessage.c_str());
    OutputDebugStringA("\n");
    throw std::runtime_error(errorMessage);
}

void CheckHResult(HRESULT result, const char* stage)
{
    if (FAILED(result))
    {
        ThrowHResult(stage, result);
    }
}

void LogHardwareFallback(HRESULT hardwareResult)
{
    std::ostringstream message;
    message << "D3D11 hardware device creation failed (HRESULT 0x"
            << std::hex << std::uppercase << static_cast<unsigned long>(hardwareResult)
            << "); retrying with the WARP device.\n";
    OutputDebugStringA(message.str().c_str());
}
}

CharacterRenderer::~CharacterRenderer()
{
    Shutdown();
}

void CharacterRenderer::Initialize(
    HWND windowHandle,
    unsigned int widthPx,
    unsigned int heightPx)
{
    if (windowHandle == nullptr || widthPx == 0 || heightPx == 0)
    {
        throw std::invalid_argument("CharacterRenderer requires a valid window and viewport.");
    }

    Shutdown();
    windowHandle_ = windowHandle;
    viewportWidthPx_ = widthPx;
    viewportHeightPx_ = heightPx;

    CreateGraphicsDevices();
    CreateCompositionObjects();
    CreateCharacterSurface(widthPx, heightPx);
}

void CharacterRenderer::LoadCharacterAssets(
    const CharacterDefinition& characterDefinition,
    const std::filesystem::path& assetRoot)
{
    if (wicFactory_ == nullptr || d2dDeviceContext_ == nullptr)
    {
        throw std::logic_error("CharacterRenderer must be initialized before loading character assets.");
    }

    std::unordered_map<CharacterExpression, ComPtr<ID2D1Bitmap1>> loadedBitmaps;
    loadedBitmaps.reserve(characterDefinition.GetExpressionAssets().size());

    for (const CharacterExpressionAsset& asset : characterDefinition.GetExpressionAssets())
    {
        ComPtr<ID2D1Bitmap1> bitmap = LoadBitmap(assetRoot / asset.relativePath);
        const bool inserted = loadedBitmaps.emplace(asset.expression, std::move(bitmap)).second;
        if (!inserted)
        {
            throw std::invalid_argument(
                "The character definition contains a duplicate expression asset.");
        }
    }

    if (loadedBitmaps.empty())
    {
        throw std::invalid_argument("The character definition contains no expression assets.");
    }

    currentCharacterBitmap_.Reset();
    characterBitmaps_ = std::move(loadedBitmaps);
}

void CharacterRenderer::SetExpression(CharacterExpression expression)
{
    const auto bitmap = characterBitmaps_.find(expression);
    if (bitmap == characterBitmaps_.end())
    {
        throw std::invalid_argument("The requested expression bitmap is not loaded.");
    }

    currentCharacterBitmap_ = bitmap->second;
}

void CharacterRenderer::Render()
{
    const D2D1_SIZE_U imageSize = currentCharacterBitmap_ != nullptr
        ? currentCharacterBitmap_->GetPixelSize()
        : D2D1_SIZE_U{};
    if (imageSize.width == 0 || imageSize.height == 0)
    {
        throw std::logic_error("CharacterRenderer needs a character image before rendering.");
    }

    const float viewportWidth = static_cast<float>(viewportWidthPx_);
    const float viewportHeight = static_cast<float>(viewportHeightPx_);
    const float scale = std::min(
        viewportWidth / static_cast<float>(imageSize.width),
        viewportHeight / static_cast<float>(imageSize.height));
    Render(CharacterRenderPlacement{
        viewportWidth * 0.5f,
        viewportHeight,
        scale});
}

void CharacterRenderer::Render(const CharacterRenderPlacement& placement)
{
    if (placement.scale <= 0.0f)
    {
        throw std::invalid_argument("Character render placement scale must be positive.");
    }

    RenderContent(
        [this, &placement](ID2D1DeviceContext& deviceContext)
        {
            DrawCharacter(deviceContext, placement);
        });
}

void CharacterRenderer::RenderContent(const DrawContentCallback& drawContent)
{
    if (characterSurface_ == nullptr || currentCharacterBitmap_ == nullptr)
    {
        throw std::logic_error("CharacterRenderer needs a surface and character image before rendering.");
    }

    POINT updateOffset{};
    ComPtr<IDXGISurface> dxgiSurface;
    CheckHResult(
        characterSurface_->BeginDraw(
            nullptr,
            __uuidof(IDXGISurface),
            reinterpret_cast<void**>(dxgiSurface.GetAddressOf()),
            &updateOffset),
        "DirectComposition surface BeginDraw");

    const D2D1_BITMAP_PROPERTIES1 targetProperties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f);

    ComPtr<ID2D1Bitmap1> renderTarget;
    const HRESULT targetResult = d2dDeviceContext_->CreateBitmapFromDxgiSurface(
        dxgiSurface.Get(),
        &targetProperties,
        renderTarget.GetAddressOf());

    HRESULT d2dEndResult = S_OK;
    if (SUCCEEDED(targetResult))
    {
        d2dDeviceContext_->SetTarget(renderTarget.Get());
        d2dDeviceContext_->SetTransform(
            D2D1::Matrix3x2F::Translation(
                static_cast<float>(updateOffset.x),
                static_cast<float>(updateOffset.y)));
        d2dDeviceContext_->BeginDraw();
        d2dDeviceContext_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        drawContent(*d2dDeviceContext_.Get());
        d2dEndResult = d2dDeviceContext_->EndDraw();
        d2dDeviceContext_->SetTarget(nullptr);
    }

    const HRESULT surfaceEndResult = characterSurface_->EndDraw();

    CheckHResult(targetResult, "Direct2D composition render target creation");
    CheckHResult(d2dEndResult, "Direct2D content drawing");
    CheckHResult(surfaceEndResult, "DirectComposition surface EndDraw");
    CheckHResult(compositionDevice_->Commit(), "DirectComposition commit");
}

void CharacterRenderer::Resize(unsigned int widthPx, unsigned int heightPx)
{
    if (widthPx == 0 || heightPx == 0)
    {
        return;
    }

    if (widthPx == viewportWidthPx_ && heightPx == viewportHeightPx_)
    {
        return;
    }

    CreateCharacterSurface(widthPx, heightPx);
}

void CharacterRenderer::Shutdown() noexcept
{
    if (d2dDeviceContext_ != nullptr)
    {
        d2dDeviceContext_->SetTarget(nullptr);
    }

    if (characterVisual_ != nullptr)
    {
        characterVisual_->SetContent(nullptr);
    }

    if (rootVisual_ != nullptr)
    {
        rootVisual_->RemoveAllVisuals();
    }

    currentCharacterBitmap_.Reset();
    characterBitmaps_.clear();
    characterSurface_.Reset();
    characterVisual_.Reset();
    rootVisual_.Reset();
    compositionTarget_.Reset();
    compositionDevice_.Reset();
    wicFactory_.Reset();
    d2dDeviceContext_.Reset();
    d2dDevice_.Reset();
    d2dFactory_.Reset();
    dxgiDevice_.Reset();
    d3dDeviceContext_.Reset();
    d3dDevice_.Reset();

    viewportWidthPx_ = 0;
    viewportHeightPx_ = 0;
    windowHandle_ = nullptr;
}

void CharacterRenderer::CreateGraphicsDevices()
{
    constexpr UINT deviceFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL featureLevel{};

    HRESULT result = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        deviceFlags,
        nullptr,
        0,
        D3D11_SDK_VERSION,
        d3dDevice_.GetAddressOf(),
        &featureLevel,
        d3dDeviceContext_.GetAddressOf());

    if (FAILED(result))
    {
        LogHardwareFallback(result);
        result = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            deviceFlags,
            nullptr,
            0,
            D3D11_SDK_VERSION,
            d3dDevice_.GetAddressOf(),
            &featureLevel,
            d3dDeviceContext_.GetAddressOf());
        CheckHResult(result, "D3D11 WARP device creation after hardware fallback");
    }

    CheckHResult(
        d3dDevice_.As(&dxgiDevice_),
        "D3D11 to DXGI device interoperability");
    CheckHResult(
        D2D1CreateFactory(
            D2D1_FACTORY_TYPE_SINGLE_THREADED,
            d2dFactory_.GetAddressOf()),
        "Direct2D factory creation");
    CheckHResult(
        d2dFactory_->CreateDevice(dxgiDevice_.Get(), d2dDevice_.GetAddressOf()),
        "Direct2D device creation");
    CheckHResult(
        d2dDevice_->CreateDeviceContext(
            D2D1_DEVICE_CONTEXT_OPTIONS_NONE,
            d2dDeviceContext_.GetAddressOf()),
        "Direct2D device context creation");
    CheckHResult(
        CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wicFactory_.GetAddressOf())),
        "WIC imaging factory creation");
    CheckHResult(
        DCompositionCreateDevice(
            dxgiDevice_.Get(),
            __uuidof(IDCompositionDevice),
            reinterpret_cast<void**>(compositionDevice_.GetAddressOf())),
        "DirectComposition device creation");
}

void CharacterRenderer::CreateCompositionObjects()
{
    CheckHResult(
        compositionDevice_->CreateTargetForHwnd(
            windowHandle_,
            TRUE,
            compositionTarget_.GetAddressOf()),
        "DirectComposition HWND target creation");
    CheckHResult(
        compositionDevice_->CreateVisual(rootVisual_.GetAddressOf()),
        "DirectComposition root visual creation");
    CheckHResult(
        compositionDevice_->CreateVisual(characterVisual_.GetAddressOf()),
        "DirectComposition character visual creation");
    CheckHResult(
        rootVisual_->AddVisual(characterVisual_.Get(), FALSE, nullptr),
        "DirectComposition visual tree creation");
    CheckHResult(
        compositionTarget_->SetRoot(rootVisual_.Get()),
        "DirectComposition root assignment");
}

void CharacterRenderer::CreateCharacterSurface(
    unsigned int widthPx,
    unsigned int heightPx)
{
    ComPtr<IDCompositionSurface> newSurface;
    CheckHResult(
        compositionDevice_->CreateSurface(
            widthPx,
            heightPx,
            DXGI_FORMAT_B8G8R8A8_UNORM,
            DXGI_ALPHA_MODE_PREMULTIPLIED,
            newSurface.GetAddressOf()),
        "DirectComposition character surface creation");
    CheckHResult(
        characterVisual_->SetContent(newSurface.Get()),
        "DirectComposition character surface assignment");

    characterSurface_ = std::move(newSurface);
    viewportWidthPx_ = widthPx;
    viewportHeightPx_ = heightPx;
}

ComPtr<ID2D1Bitmap1> CharacterRenderer::LoadBitmap(
    const std::filesystem::path& imagePath)
{
    ComPtr<IWICBitmapDecoder> decoder;
    CheckHResult(
        wicFactory_->CreateDecoderFromFilename(
            imagePath.c_str(),
            nullptr,
            GENERIC_READ,
            WICDecodeMetadataCacheOnLoad,
            decoder.GetAddressOf()),
        "WIC image decoder creation");

    ComPtr<IWICBitmapFrameDecode> frame;
    CheckHResult(decoder->GetFrame(0, frame.GetAddressOf()), "WIC frame decode");

    ComPtr<IWICFormatConverter> converter;
    CheckHResult(
        wicFactory_->CreateFormatConverter(converter.GetAddressOf()),
        "WIC format converter creation");
    CheckHResult(
        converter->Initialize(
            frame.Get(),
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom),
        "WIC conversion to premultiplied BGRA");

    ComPtr<ID2D1Bitmap1> bitmap;
    CheckHResult(
        d2dDeviceContext_->CreateBitmapFromWicBitmap(
            converter.Get(),
            nullptr,
            bitmap.GetAddressOf()),
        "Direct2D bitmap creation");
    return bitmap;
}

void CharacterRenderer::DrawCharacter(
    ID2D1DeviceContext& deviceContext,
    const CharacterRenderPlacement& placement) const
{
    const D2D1_SIZE_U imageSize = currentCharacterBitmap_->GetPixelSize();
    const float renderedWidth = static_cast<float>(imageSize.width) * placement.scale;
    const float renderedHeight = static_cast<float>(imageSize.height) * placement.scale;
    const float left = placement.anchorX - (renderedWidth * 0.5f);
    const float top = placement.anchorY - renderedHeight;
    const D2D1_RECT_F destination = D2D1::RectF(
        left,
        top,
        left + renderedWidth,
        top + renderedHeight);

    deviceContext.DrawBitmap(
        currentCharacterBitmap_.Get(),
        destination,
        1.0f,
        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}
