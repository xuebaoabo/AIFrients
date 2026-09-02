#include "renderer/CharacterRenderer.h"

#include <d2d1helper.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <iomanip>
#include <map>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace
{
constexpr float FloatingMotionScaleHeadroom = 0.96f;

bool IsGraphicsDeviceLost(HRESULT result) noexcept
{
    return result == D2DERR_RECREATE_TARGET
        || result == DXGI_ERROR_DEVICE_REMOVED
        || result == DXGI_ERROR_DEVICE_RESET
        || result == DXGI_ERROR_DEVICE_HUNG
        || result == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

[[noreturn]] void ThrowHResult(const char* stage, HRESULT result)
{
    std::ostringstream message;
    message << stage << " failed (HRESULT 0x"
            << std::hex << std::uppercase << static_cast<unsigned long>(result) << ").";
    const std::string errorMessage = message.str();
    OutputDebugStringA(errorMessage.c_str());
    OutputDebugStringA("\n");
    if (IsGraphicsDeviceLost(result))
    {
        throw GraphicsDeviceLostError(errorMessage, result);
    }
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

void ValidateBitmapGeometry(
    ID2D1Bitmap1& bitmap,
    const CharacterImageGeometry& expectedGeometry,
    const std::filesystem::path& imagePath)
{
    const D2D1_SIZE_U size = bitmap.GetPixelSize();
    if (size.width == expectedGeometry.canvasWidthPx
        && size.height == expectedGeometry.canvasHeightPx)
    {
        return;
    }

    std::ostringstream message;
    message << "Character bitmap must match the configured canvas "
            << expectedGeometry.canvasWidthPx << " x "
            << expectedGeometry.canvasHeightPx << ", but "
            << imagePath.string() << " is " << size.width << " x "
            << size.height << ".";
    throw std::invalid_argument(message.str());
}

void LogExpressionAssetFallback(
    const std::filesystem::path& imagePath,
    const char* diagnostic) noexcept
{
    OutputDebugStringW(L"Character expression asset unavailable; using chibi_v1/idle.png: ");
    OutputDebugStringW(imagePath.c_str());
    OutputDebugStringW(L"\n");
    if (diagnostic != nullptr)
    {
        OutputDebugStringA(diagnostic);
        OutputDebugStringA("\n");
    }
}

void LogAnimationClipIgnored(
    const std::filesystem::path& imagePath,
    const char* diagnostic) noexcept
{
    OutputDebugStringW(L"Character animation clip unavailable; using base expression: ");
    OutputDebugStringW(imagePath.c_str());
    OutputDebugStringW(L"\n");
    if (diagnostic != nullptr)
    {
        OutputDebugStringA(diagnostic);
        OutputDebugStringA("\n");
    }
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

    const std::vector<CharacterExpressionAsset>& assets =
        characterDefinition.GetExpressionAssets();
    if (assets.empty())
    {
        throw std::invalid_argument("The character definition contains no expression assets.");
    }

    std::unordered_set<CharacterExpression> expressions;
    expressions.reserve(assets.size());
    const CharacterExpressionAsset* defaultAsset = nullptr;
    for (const CharacterExpressionAsset& asset : assets)
    {
        if (!expressions.emplace(asset.expression).second)
        {
            throw std::invalid_argument(
                "The character definition contains a duplicate expression asset.");
        }
        if (asset.expression == characterDefinition.GetDefaultExpression())
        {
            defaultAsset = &asset;
        }
    }

    if (defaultAsset == nullptr)
    {
        throw std::invalid_argument(
            "The character definition does not contain its default expression asset.");
    }

    const CharacterImageGeometry imageGeometry = characterDefinition.GetImageGeometry();
    if (imageGeometry.canvasWidthPx == 0 || imageGeometry.canvasHeightPx == 0
        || !std::isfinite(imageGeometry.anchorX)
        || !std::isfinite(imageGeometry.anchorY)
        || imageGeometry.anchorX < 0.0f
        || imageGeometry.anchorX > static_cast<float>(imageGeometry.canvasWidthPx)
        || imageGeometry.anchorY < 0.0f
        || imageGeometry.anchorY > static_cast<float>(imageGeometry.canvasHeightPx))
    {
        throw std::invalid_argument("The character definition has invalid image geometry.");
    }

    const std::filesystem::path defaultPath = assetRoot / defaultAsset->relativePath;
    ComPtr<ID2D1Bitmap1> defaultBitmap = LoadBitmap(defaultPath);
    ValidateBitmapGeometry(*defaultBitmap.Get(), imageGeometry, defaultPath);

    std::unordered_map<CharacterExpression, ComPtr<ID2D1Bitmap1>> loadedBitmaps;
    loadedBitmaps.reserve(assets.size());
    loadedBitmaps.emplace(defaultAsset->expression, defaultBitmap);

    for (const CharacterExpressionAsset& asset : assets)
    {
        if (asset.expression == defaultAsset->expression)
        {
            continue;
        }

        const std::filesystem::path imagePath = assetRoot / asset.relativePath;
        try
        {
            ComPtr<ID2D1Bitmap1> bitmap = LoadBitmap(imagePath);
            ValidateBitmapGeometry(*bitmap.Get(), imageGeometry, imagePath);
            loadedBitmaps.emplace(asset.expression, std::move(bitmap));
        }
        catch (const GraphicsDeviceLostError&)
        {
            throw;
        }
        catch (const std::bad_alloc&)
        {
            throw;
        }
        catch (const std::exception& exception)
        {
            LogExpressionAssetFallback(imagePath, exception.what());
            loadedBitmaps.emplace(asset.expression, defaultBitmap);
        }
        catch (...)
        {
            LogExpressionAssetFallback(imagePath, "Unknown character asset load failure.");
            loadedBitmaps.emplace(asset.expression, defaultBitmap);
        }
    }

    std::map<std::filesystem::path, ComPtr<ID2D1Bitmap1>>
        loadedAnimationFrameBitmaps;
    std::vector<LoadedAnimationClip> loadedAnimationClips;
    loadedAnimationClips.reserve(characterDefinition.GetAnimationClips().size());
    for (const CharacterAnimationClip& clip : characterDefinition.GetAnimationClips())
    {
        bool duplicateClip = false;
        for (const LoadedAnimationClip& loadedClip : loadedAnimationClips)
        {
            if (loadedClip.kind == clip.GetKind()
                && loadedClip.baseExpression == clip.GetBaseExpression())
            {
                duplicateClip = true;
                break;
            }
        }
        if (duplicateClip)
        {
            throw std::invalid_argument(
                "The character definition contains a duplicate animation clip.");
        }

        const auto baseBitmap = loadedBitmaps.find(clip.GetBaseExpression());
        if (baseBitmap == loadedBitmaps.end())
        {
            throw std::invalid_argument(
                "Character animation clip references an unknown base expression.");
        }

        LoadedAnimationClip loadedClip;
        loadedClip.kind = clip.GetKind();
        loadedClip.baseExpression = clip.GetBaseExpression();
        loadedClip.frames.reserve(clip.GetFrames().size());
        std::filesystem::path failedPath;
        try
        {
            for (const CharacterAnimationFrame& frame : clip.GetFrames())
            {
                if (!frame.relativePath.has_value())
                {
                    loadedClip.frames.push_back(baseBitmap->second);
                    continue;
                }

                failedPath = assetRoot / *frame.relativePath;
                const auto cachedBitmap = loadedAnimationFrameBitmaps.find(
                    *frame.relativePath);
                if (cachedBitmap != loadedAnimationFrameBitmaps.end())
                {
                    loadedClip.frames.push_back(cachedBitmap->second);
                    continue;
                }

                ComPtr<ID2D1Bitmap1> bitmap = LoadBitmap(failedPath);
                ValidateBitmapGeometry(*bitmap.Get(), imageGeometry, failedPath);
                loadedAnimationFrameBitmaps.emplace(*frame.relativePath, bitmap);
                loadedClip.frames.push_back(std::move(bitmap));
            }
            loadedAnimationClips.push_back(std::move(loadedClip));
        }
        catch (const GraphicsDeviceLostError&)
        {
            throw;
        }
        catch (const std::bad_alloc&)
        {
            throw;
        }
        catch (const std::exception& exception)
        {
            LogAnimationClipIgnored(failedPath, exception.what());
        }
        catch (...)
        {
            LogAnimationClipIgnored(
                failedPath,
                "Unknown character animation frame load failure.");
        }
    }

    currentCharacterBitmap_.Reset();
    currentAnimationBitmap_.Reset();
    currentExpression_.reset();
    characterBitmaps_ = std::move(loadedBitmaps);
    animationClips_ = std::move(loadedAnimationClips);
    characterImageGeometry_ = imageGeometry;
}

void CharacterRenderer::SetExpression(CharacterExpression expression)
{
    const auto bitmap = characterBitmaps_.find(expression);
    if (bitmap == characterBitmaps_.end())
    {
        throw std::invalid_argument("The requested expression bitmap is not loaded.");
    }

    currentCharacterBitmap_ = bitmap->second;
    currentExpression_ = expression;
    ClearAnimationFrame();
}

bool CharacterRenderer::IsAnimationClipAvailable(
    CharacterAnimationKind kind,
    CharacterExpression baseExpression) const noexcept
{
    for (const LoadedAnimationClip& clip : animationClips_)
    {
        if (clip.kind == kind && clip.baseExpression == baseExpression)
        {
            return true;
        }
    }

    return false;
}

bool CharacterRenderer::SetAnimationFrame(
    CharacterAnimationKind kind,
    CharacterExpression baseExpression,
    std::size_t frameIndex) noexcept
{
    if (!currentExpression_.has_value()
        || *currentExpression_ != baseExpression)
    {
        ClearAnimationFrame();
        return false;
    }

    for (const LoadedAnimationClip& clip : animationClips_)
    {
        if (clip.kind == kind
            && clip.baseExpression == baseExpression
            && frameIndex < clip.frames.size())
        {
            currentAnimationBitmap_ = clip.frames[frameIndex];
            return true;
        }
    }

    ClearAnimationFrame();
    return false;
}

void CharacterRenderer::ClearAnimationFrame() noexcept
{
    currentAnimationBitmap_.Reset();
}

void CharacterRenderer::Render()
{
    Render(CharacterMotionTransform{});
}

void CharacterRenderer::Render(const CharacterMotionTransform& motionTransform)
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
        viewportHeight / static_cast<float>(imageSize.height))
        * FloatingMotionScaleHeadroom;
    Render(
        CharacterRenderPlacement{
            viewportWidth * 0.5f,
            viewportHeight,
            scale},
        motionTransform);
}

void CharacterRenderer::Render(const CharacterRenderPlacement& placement)
{
    Render(placement, CharacterMotionTransform{});
}

void CharacterRenderer::Render(
    const CharacterRenderPlacement& placement,
    const CharacterMotionTransform& motionTransform)
{
    if (!std::isfinite(placement.anchorX)
        || !std::isfinite(placement.anchorY)
        || !std::isfinite(placement.scale)
        || placement.scale <= 0.0f)
    {
        throw std::invalid_argument(
            "Character render placement must contain finite coordinates and a positive scale.");
    }

    const CharacterMotionTransform sanitizedMotion =
        CharacterMotion::Sanitize(motionTransform);

    RenderContent(
        [this, &placement, &sanitizedMotion](ID2D1DeviceContext& deviceContext)
        {
            DrawCharacter(deviceContext, placement, sanitizedMotion);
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
    std::exception_ptr drawException;
    if (SUCCEEDED(targetResult))
    {
        d2dDeviceContext_->SetTarget(renderTarget.Get());
        d2dDeviceContext_->SetTransform(
            D2D1::Matrix3x2F::Translation(
                static_cast<float>(updateOffset.x),
                static_cast<float>(updateOffset.y)));
        d2dDeviceContext_->BeginDraw();
        d2dDeviceContext_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        d2dDeviceContext_->PushAxisAlignedClip(
            D2D1::RectF(
                0.0f,
                0.0f,
                static_cast<float>(viewportWidthPx_),
                static_cast<float>(viewportHeightPx_)),
            D2D1_ANTIALIAS_MODE_ALIASED);
        try
        {
            drawContent(*d2dDeviceContext_.Get());
        }
        catch (...)
        {
            drawException = std::current_exception();
        }
        d2dDeviceContext_->PopAxisAlignedClip();
        d2dEndResult = d2dDeviceContext_->EndDraw();
        d2dDeviceContext_->SetTarget(nullptr);
    }

    const HRESULT surfaceEndResult = characterSurface_->EndDraw();

    CheckHResult(targetResult, "Direct2D composition render target creation");
    CheckHResult(d2dEndResult, "Direct2D content drawing");
    CheckHResult(surfaceEndResult, "DirectComposition surface EndDraw");
    if (drawException)
    {
        std::rethrow_exception(drawException);
    }
    CheckHResult(compositionDevice_->Commit(), "DirectComposition commit");
}

void CharacterRenderer::DetachCompositionRoot()
{
    if (compositionTarget_ == nullptr || compositionDevice_ == nullptr)
    {
        throw std::logic_error(
            "CharacterRenderer must be initialized before detaching its composition root.");
    }
    if (!compositionRootAttached_)
    {
        return;
    }

    CheckHResult(
        compositionTarget_->SetRoot(nullptr),
        "DirectComposition root detachment");
    CheckHResult(
        compositionDevice_->Commit(),
        "DirectComposition root detachment commit");
    compositionRootAttached_ = false;
}

void CharacterRenderer::AttachCompositionRoot()
{
    if (compositionTarget_ == nullptr
        || compositionDevice_ == nullptr
        || rootVisual_ == nullptr)
    {
        throw std::logic_error(
            "CharacterRenderer must be initialized before attaching its composition root.");
    }
    if (compositionRootAttached_)
    {
        return;
    }

    CheckHResult(
        compositionTarget_->SetRoot(rootVisual_.Get()),
        "DirectComposition root attachment");
    CheckHResult(
        compositionDevice_->Commit(),
        "DirectComposition root attachment commit");
    compositionRootAttached_ = true;
}

void CharacterRenderer::ResetCompositionSurface(
    unsigned int widthPx,
    unsigned int heightPx)
{
    if (widthPx == 0 || heightPx == 0)
    {
        throw std::invalid_argument(
            "CharacterRenderer requires a non-empty presentation surface.");
    }
    CreateCharacterSurface(widthPx, heightPx);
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

bool CharacterRenderer::IsPointInCharacterBounds(POINT clientPoint) const noexcept
{
    const float x = static_cast<float>(clientPoint.x);
    const float y = static_cast<float>(clientPoint.y);
    return lastCharacterBounds_.right > lastCharacterBounds_.left
        && lastCharacterBounds_.bottom > lastCharacterBounds_.top
        && x >= lastCharacterBounds_.left
        && x < lastCharacterBounds_.right
        && y >= lastCharacterBounds_.top
        && y < lastCharacterBounds_.bottom;
}

RECT CharacterRenderer::GetCharacterClientRectangle() const noexcept
{
    if (lastCharacterBounds_.right <= lastCharacterBounds_.left
        || lastCharacterBounds_.bottom <= lastCharacterBounds_.top)
    {
        return RECT{};
    }

    return RECT{
        static_cast<LONG>(std::floor(lastCharacterBounds_.left)),
        static_cast<LONG>(std::floor(lastCharacterBounds_.top)),
        static_cast<LONG>(std::ceil(lastCharacterBounds_.right)),
        static_cast<LONG>(std::ceil(lastCharacterBounds_.bottom))};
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
    currentAnimationBitmap_.Reset();
    currentExpression_.reset();
    characterBitmaps_.clear();
    animationClips_.clear();
    characterImageGeometry_ = {};
    lastCharacterBounds_ = {};
    characterSurface_.Reset();
    characterVisual_.Reset();
    rootVisual_.Reset();
    compositionTarget_.Reset();
    compositionRootAttached_ = false;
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
    compositionRootAttached_ = true;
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
    const CharacterRenderPlacement& placement,
    const CharacterMotionTransform& motionTransform)
{
    const CharacterMotionTransform sanitizedMotion =
        CharacterMotion::Sanitize(motionTransform);
    ID2D1Bitmap1* const activeBitmap = currentAnimationBitmap_ != nullptr
        ? currentAnimationBitmap_.Get()
        : currentCharacterBitmap_.Get();
    const D2D1_SIZE_U imageSize = currentCharacterBitmap_->GetPixelSize();
    const float baseWidth = static_cast<float>(imageSize.width) * placement.scale;
    const float baseHeight = static_cast<float>(imageSize.height) * placement.scale;
    const float renderedScale = placement.scale * sanitizedMotion.scaleMultiplier;
    const float renderedWidth = static_cast<float>(imageSize.width) * renderedScale;
    const float renderedHeight = static_cast<float>(imageSize.height) * renderedScale;
    const float motionAnchorX = placement.anchorX
        + (baseWidth * sanitizedMotion.horizontalOffsetRatio);
    const float motionAnchorY = placement.anchorY
        + (baseHeight * sanitizedMotion.verticalOffsetRatio);
    const float left = motionAnchorX - (characterImageGeometry_.anchorX * renderedScale);
    const float top = motionAnchorY - (characterImageGeometry_.anchorY * renderedScale);
    const D2D1_RECT_F destination = D2D1::RectF(
        left,
        top,
        left + renderedWidth,
        top + renderedHeight);
    lastCharacterBounds_ = destination;

    deviceContext.DrawBitmap(
        activeBitmap,
        destination,
        1.0f,
        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}
