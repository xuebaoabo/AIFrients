#include "renderer/SceneRenderer.h"
#include "renderer/DesktopVideoLayout.h"

#include <d2d1helper.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <new>
#include <sstream>
#include <stdexcept>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace
{
constexpr float SceneWidth = 2560.0f;
constexpr float SceneHeight = 1600.0f;
constexpr unsigned int SceneWidthPixels = 2560;
constexpr unsigned int SceneHeightPixels = 1600;
constexpr wchar_t BackgroundRelativePath[] =
    L"assets/scenes/companion_space_v1/background.png";
constexpr wchar_t ForegroundRelativePath[] =
    L"assets/scenes/companion_space_v1/foreground.png";

void LogSceneAssetIssue(const char* message) noexcept
{
    OutputDebugStringA(message);
    OutputDebugStringA("\n");
}

void CheckVideoBitmapResult(HRESULT result, const char* operation)
{
    if (SUCCEEDED(result)) return;
    std::ostringstream message;
    message << operation << " failed (HRESULT 0x" << std::hex
            << static_cast<unsigned long>(result) << ").";
    if (result == D2DERR_RECREATE_TARGET || result == DXGI_ERROR_DEVICE_REMOVED
        || result == DXGI_ERROR_DEVICE_RESET || result == DXGI_ERROR_DEVICE_HUNG
        || result == DXGI_ERROR_DRIVER_INTERNAL_ERROR)
    {
        throw GraphicsDeviceLostError(message.str(), result);
    }
    throw std::runtime_error(message.str());
}
}

SceneRenderer::SceneRenderer(
    CharacterRenderer& characterRenderer,
    const AIFriendsRuntimeConfig& tuningConfig) noexcept
    : characterRenderer_(characterRenderer),
      tuningConfig_(tuningConfig)
{
}

SceneRenderer::~SceneRenderer()
{
    Shutdown();
}

void SceneRenderer::LoadAssets(const std::filesystem::path& assetRoot)
{
    Shutdown();

    const std::filesystem::path backgroundPath = assetRoot / BackgroundRelativePath;
    try
    {
        if (!std::filesystem::exists(backgroundPath))
        {
            LogSceneAssetIssue(
                "Companion scene background is unavailable; Desktop will render the character on a transparent surface.");
        }
        else
        {
            ComPtr<ID2D1Bitmap1> backgroundBitmap =
                characterRenderer_.LoadBitmap(backgroundPath);
            ValidateBitmapGeometry(*backgroundBitmap.Get(), "background.png");
            backgroundBitmap_ = std::move(backgroundBitmap);
        }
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
        OutputDebugStringA(
            "Companion scene background could not be loaded; Desktop will render the character on a transparent surface: ");
        OutputDebugStringA(exception.what());
        OutputDebugStringA("\n");
        backgroundBitmap_.Reset();
    }
    catch (...)
    {
        LogSceneAssetIssue(
            "Companion scene background could not be loaded due to an unknown error; Desktop will render the character on a transparent surface.");
        backgroundBitmap_.Reset();
    }

    const std::filesystem::path foregroundPath = assetRoot / ForegroundRelativePath;
    try
    {
        if (std::filesystem::exists(foregroundPath))
        {
            ComPtr<ID2D1Bitmap1> foregroundBitmap =
                characterRenderer_.LoadBitmap(foregroundPath);
            ValidateBitmapGeometry(*foregroundBitmap.Get(), "foreground.png");
            foregroundBitmap_ = std::move(foregroundBitmap);
        }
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
        OutputDebugStringA(
            "Optional companion scene foreground could not be loaded and will be omitted: ");
        OutputDebugStringA(exception.what());
        OutputDebugStringA("\n");
        foregroundBitmap_.Reset();
    }
    catch (...)
    {
        LogSceneAssetIssue(
            "Optional companion scene foreground could not be loaded and will be omitted due to an unknown error.");
        foregroundBitmap_.Reset();
    }
}

void SceneRenderer::Render()
{
    Render(CharacterMotionTransform{});
}

void SceneRenderer::Render(const CharacterMotionTransform& motionTransform)
{
    if (desktopVideoPresentationActive_)
    {
        RenderDesktopVideo();
        return;
    }
    const SceneTransform transform = CalculateSceneTransform();
    const D2D1_RECT_F sceneDestination = TransformSceneRectangle(
        transform,
        0.0f,
        0.0f,
        SceneWidth,
        SceneHeight);
    const CharacterRenderPlacement characterPlacement =
        TransformCharacterPlacement(transform, tuningConfig_.character.placement);

    characterRenderer_.RenderContent(
        [this, &sceneDestination, &characterPlacement, &motionTransform](
            ID2D1DeviceContext& deviceContext)
        {
            if (backgroundBitmap_ != nullptr)
            {
                deviceContext.DrawBitmap(
                    backgroundBitmap_.Get(),
                    sceneDestination,
                    1.0f,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            }

            characterRenderer_.DrawCharacter(
                deviceContext,
                characterPlacement,
                motionTransform);

            if (foregroundBitmap_ != nullptr)
            {
                deviceContext.DrawBitmap(
                    foregroundBitmap_.Get(),
                    sceneDestination,
                    1.0f,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            }
        });
}

void SceneRenderer::SetDesktopVideoPoster(const std::filesystem::path& posterPath)
{
    if (posterPath.empty())
    {
        throw std::invalid_argument("Desktop video poster path must not be empty.");
    }
    EnsureDesktopVideoDeviceResources();
    const bool posterChanged = desktopVideoPosterPath_ != posterPath;
    if (posterChanged || desktopVideoPosterBitmap_ == nullptr)
    {
        auto bitmap = characterRenderer_.LoadBitmap(posterPath);
        const auto size = bitmap->GetPixelSize();
        if (size.width == 0 || size.height == 0)
        {
            throw std::invalid_argument("Desktop video poster must have non-zero dimensions.");
        }
        desktopVideoPosterPath_ = posterPath;
        desktopVideoPosterBitmap_ = std::move(bitmap);
        if (posterChanged)
        {
            desktopVideoFrame_.reset();
            desktopVideoFrameBitmap_.Reset();
            desktopVideoFrameOpacity_ = 1.0f;
        }
    }
    desktopVideoPresentationActive_ = true;
}

void SceneRenderer::SetDesktopVideoFrame(std::shared_ptr<const DesktopVideoPlayer::Frame> frame, float opacity)
{
    if (frame)
    {
        const auto expectedStride = static_cast<std::uint64_t>(frame->width) * 4;
        const auto expectedBytes = expectedStride * frame->height;
        if (frame->width == 0 || frame->height == 0
            || expectedStride > std::numeric_limits<std::uint32_t>::max()
            || frame->stride != expectedStride
            || frame->bgra.size() != expectedBytes)
        {
            throw std::invalid_argument("Desktop video frame must contain tightly packed top-down BGRA pixels.");
        }
    }
    else
    {
        desktopVideoFrameBitmap_.Reset();
    }
    desktopVideoFrame_ = std::move(frame);
    desktopVideoFrameOpacity_ = std::isnan(opacity) ? 1.0f : std::clamp(opacity, 0.0f, 1.0f);
    desktopVideoPresentationActive_ = true;
}

void SceneRenderer::ClearDesktopVideoPresentation() noexcept
{
    desktopVideoPresentationActive_ = false;
    ClearDesktopDialogue();
    desktopVideoPosterPath_.clear();
    desktopVideoFrame_.reset();
    desktopVideoFrameOpacity_ = 1.0f;
    ResetDesktopVideoDeviceResources();
}

void SceneRenderer::SetDesktopDialogue(std::wstring_view text, bool assistantSpeaker)
{
    constexpr std::size_t MaximumCharacters = 2048;
    text = text.substr(0, MaximumCharacters);
    // Do not leave a split UTF-16 surrogate when bounding a long utterance.
    if (!text.empty() && text.back() >= 0xD800 && text.back() <= 0xDBFF)
        text.remove_suffix(1);
    if (text.find_first_not_of(L" \t\r\n") == std::wstring_view::npos)
    {
        ClearDesktopDialogue();
        return;
    }
    if (desktopDialogueText_ != text)
    {
        desktopDialogueText_.assign(text);
        desktopDialogueLayout_.Reset();
    }
    desktopDialogueAssistant_ = assistantSpeaker;
}

void SceneRenderer::SetDesktopSpeechLevel(float level) noexcept
{
    desktopSpeechLevel_ = std::isfinite(level) ? std::clamp(level, 0.0f, 1.0f) : 0.0f;
}

void SceneRenderer::ClearDesktopDialogue() noexcept
{
    desktopDialogueText_.clear();
    desktopDialogueLayout_.Reset();
    desktopDialogueLayoutHeight_ = 0.0f;
    desktopSpeechLevel_ = 0.0f;
}

void SceneRenderer::EnsureDesktopDialogueLayout(float viewportWidth, float viewportHeight)
{
    if (desktopDialogueLayout_ != nullptr && desktopDialogueViewportWidth_ == viewportWidth
        && desktopDialogueViewportHeight_ == viewportHeight) return;
    if (desktopDialogueWriteFactory_ == nullptr)
    {
        CheckVideoBitmapResult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(desktopDialogueWriteFactory_.GetAddressOf())),
            "Desktop dialogue text factory creation");
    }
    const float fontSize = std::clamp(viewportHeight * 0.032f, 20.0f, 56.0f);
    if (desktopDialogueTextFormat_ == nullptr || desktopDialogueFontSize_ != fontSize)
    {
        desktopDialogueTextFormat_.Reset();
        CheckVideoBitmapResult(desktopDialogueWriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr,
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            fontSize, L"zh-CN", desktopDialogueTextFormat_.GetAddressOf()), "Desktop dialogue text format creation");
        CheckVideoBitmapResult(desktopDialogueTextFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP),
            "Desktop dialogue word wrapping");
        CheckVideoBitmapResult(desktopDialogueTextFormat_->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
            fontSize * 1.45f, fontSize * 1.12f), "Desktop dialogue line spacing");
        desktopDialogueFontSize_ = fontSize;
    }
    const float width = viewportWidth * 0.29f;
    const float height = std::min(viewportHeight * 0.30f, fontSize * 6.4f);
    ComPtr<IDWriteTextLayout> layout;
    CheckVideoBitmapResult(desktopDialogueWriteFactory_->CreateTextLayout(desktopDialogueText_.data(),
        static_cast<UINT32>(desktopDialogueText_.size()), desktopDialogueTextFormat_.Get(), width, height,
        layout.GetAddressOf()), "Desktop dialogue text layout creation");
    ComPtr<IDWriteInlineObject> ellipsis;
    CheckVideoBitmapResult(desktopDialogueWriteFactory_->CreateEllipsisTrimmingSign(
        desktopDialogueTextFormat_.Get(), ellipsis.GetAddressOf()), "Desktop dialogue ellipsis creation");
    const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_WORD, 0, 0};
    CheckVideoBitmapResult(layout->SetTrimming(&trimming, ellipsis.Get()), "Desktop dialogue text trimming");
    DWRITE_TEXT_METRICS metrics{};
    CheckVideoBitmapResult(layout->GetMetrics(&metrics), "Desktop dialogue text metrics");
    desktopDialogueLayoutHeight_ = std::min(metrics.height, height);
    desktopDialogueLayout_ = std::move(layout);
    desktopDialogueViewportWidth_ = viewportWidth;
    desktopDialogueViewportHeight_ = viewportHeight;
}

void SceneRenderer::DrawDesktopDialogue(ID2D1RenderTarget& target, float viewportWidth, float viewportHeight)
{
    if (!IsDesktopDialogueVisible() || viewportWidth <= 0.0f || viewportHeight <= 0.0f) return;
    EnsureDesktopDialogueLayout(viewportWidth, viewportHeight);
    if (desktopDialogueTarget_.Get() != &target)
    {
        desktopDialogueBrush_.Reset();
        desktopDialogueShadowBrush_.Reset();
        desktopDialogueTarget_ = &target;
    }
    if (desktopDialogueBrush_ == nullptr)
        CheckVideoBitmapResult(target.CreateSolidColorBrush(D2D1::ColorF(1, 1, 1),
            desktopDialogueBrush_.GetAddressOf()), "Desktop dialogue brush creation");
    if (desktopDialogueShadowBrush_ == nullptr)
        CheckVideoBitmapResult(target.CreateSolidColorBrush(D2D1::ColorF(0.04f, 0.035f, 0.075f, 0.60f),
            desktopDialogueShadowBrush_.GetAddressOf()), "Desktop dialogue shadow creation");
    desktopDialogueBrush_->SetColor(desktopDialogueAssistant_
        ? D2D1::ColorF(0.88f, 0.82f, 1.0f, 0.98f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.98f));
    const float left = viewportWidth * 0.08f;
    const float top = viewportHeight * 0.40f;
    const float shadow = std::max(1.0f, desktopDialogueFontSize_ * 0.045f);
    const auto textAntialias = target.GetTextAntialiasMode();
    target.SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    target.DrawTextLayout(D2D1::Point2F(left + shadow, top + shadow), desktopDialogueLayout_.Get(),
        desktopDialogueShadowBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    target.DrawTextLayout(D2D1::Point2F(left, top), desktopDialogueLayout_.Get(),
        desktopDialogueBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    target.SetTextAntialiasMode(textAntialias);

    const float width = std::min(viewportWidth * 0.16f, desktopDialogueFontSize_ * 6.0f);
    const float centerY = top + desktopDialogueLayoutHeight_ + desktopDialogueFontSize_ * 1.15f;
    const float stroke = std::max(1.0f, desktopDialogueFontSize_ * 0.038f);
    desktopDialogueBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.88f));
    // A quiet baseline at zero. This is a level envelope, not an invented
    // audio waveform: shape is fixed; only the caller's measured level moves it.
    target.DrawLine(D2D1::Point2F(left, centerY), D2D1::Point2F(left + width, centerY),
        desktopDialogueBrush_.Get(), stroke * 0.55f);
    constexpr int Bars = 31;
    for (int index = 0; index < Bars; ++index)
    {
        const float position = static_cast<float>(index) / (Bars - 1);
        const float envelope = 1.0f - std::abs(position * 2.0f - 1.0f);
        const float halfHeight = desktopSpeechLevel_ * desktopDialogueFontSize_ * 0.30f
            * (0.20f + 0.80f * envelope);
        const float x = left + width * position;
        target.DrawLine(D2D1::Point2F(x, centerY - halfHeight), D2D1::Point2F(x, centerY + halfHeight),
            desktopDialogueBrush_.Get(), stroke);
    }
}

void SceneRenderer::EnsureDesktopVideoDeviceResources()
{
    if (characterRenderer_.d2dDeviceContext_ == nullptr)
    {
        throw std::logic_error("Desktop video presentation requires an initialized renderer.");
    }
    if (desktopVideoDeviceContext_.Get() != characterRenderer_.d2dDeviceContext_.Get())
    {
        ResetDesktopVideoDeviceResources();
        desktopVideoDeviceContext_ = characterRenderer_.d2dDeviceContext_;
    }
}

void SceneRenderer::ResetDesktopVideoDeviceResources() noexcept
{
    desktopDialogueTarget_.Reset();
    desktopDialogueBrush_.Reset();
    desktopDialogueShadowBrush_.Reset();
    desktopDialogueLayout_.Reset();
    desktopVideoFrameBitmap_.Reset();
    desktopVideoPosterBitmap_.Reset();
    desktopVideoDeviceContext_.Reset();
    uploadedVideoGeneration_ = 0;
    uploadedVideoFrameIndex_ = 0;
}

void SceneRenderer::RenderDesktopVideo()
{
    try
    {
        EnsureDesktopVideoDeviceResources();
        if (desktopVideoFrame_)
        {
            const auto& frame = *desktopVideoFrame_;
            const auto size = desktopVideoFrameBitmap_ != nullptr
                ? desktopVideoFrameBitmap_->GetPixelSize() : D2D1_SIZE_U{};
            if (size.width != frame.width || size.height != frame.height)
            {
                desktopVideoFrameBitmap_.Reset();
                const auto properties = D2D1::BitmapProperties1(
                    D2D1_BITMAP_OPTIONS_NONE,
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                    96.0f, 96.0f);
                CheckVideoBitmapResult(
                    desktopVideoDeviceContext_->CreateBitmap(
                        D2D1::SizeU(frame.width, frame.height), frame.bgra.data(), frame.stride,
                        &properties, desktopVideoFrameBitmap_.GetAddressOf()),
                    "Desktop video bitmap creation");
                uploadedVideoGeneration_ = frame.generation;
                uploadedVideoFrameIndex_ = frame.index;
            }
            else if (uploadedVideoGeneration_ != frame.generation || uploadedVideoFrameIndex_ != frame.index)
            {
                CheckVideoBitmapResult(
                    desktopVideoFrameBitmap_->CopyFromMemory(nullptr, frame.bgra.data(), frame.stride),
                    "Desktop video frame upload");
                uploadedVideoGeneration_ = frame.generation;
                uploadedVideoFrameIndex_ = frame.index;
            }
        }
        if (desktopVideoPosterBitmap_ == nullptr && !desktopVideoPosterPath_.empty())
        {
            desktopVideoPosterBitmap_ = characterRenderer_.LoadBitmap(desktopVideoPosterPath_);
        }

        characterRenderer_.RenderContent([this](ID2D1DeviceContext& deviceContext)
        {
            deviceContext.Clear(D2D1::ColorF(D2D1::ColorF::Black));
            characterRenderer_.lastCharacterBounds_ = {};
            const auto draw = [&](ID2D1Bitmap1* bitmap, float opacity)
            {
                if (bitmap == nullptr || opacity <= 0.0f) return;
                const auto size = bitmap->GetPixelSize();
                const float viewportWidth = static_cast<float>(characterRenderer_.viewportWidthPx_);
                const float viewportHeight = static_cast<float>(characterRenderer_.viewportHeightPx_);
                const float sourceWidth = static_cast<float>(size.width);
                const float sourceHeight = static_cast<float>(size.height);
                const auto layout = CalculateDesktopVideoCoverLayout(
                    sourceWidth, sourceHeight, viewportWidth, viewportHeight);
                const float right = layout.offsetX + sourceWidth * layout.scale;
                const float bottom = layout.offsetY + sourceHeight * layout.scale;
                deviceContext.DrawBitmap(bitmap,
                    D2D1::RectF(layout.offsetX, layout.offsetY, right, bottom),
                    opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            };
            draw(desktopVideoPosterBitmap_.Get(), 1.0f);
            draw(desktopVideoFrameBitmap_.Get(), desktopVideoFrameOpacity_);
            DrawDesktopDialogue(deviceContext, static_cast<float>(characterRenderer_.viewportWidthPx_),
                static_cast<float>(characterRenderer_.viewportHeightPx_));
        });
    }
    catch (const GraphicsDeviceLostError&)
    {
        ResetDesktopVideoDeviceResources();
        throw;
    }
}

void SceneRenderer::Shutdown() noexcept
{
    foregroundBitmap_.Reset();
    backgroundBitmap_.Reset();
    // Keep the selected poster and current CPU frame across the app's existing
    // device-recovery Shutdown/LoadAssets sequence. Clear explicitly exits video.
    ResetDesktopVideoDeviceResources();
}

SceneTransform SceneRenderer::CalculateSceneTransform() const
{
    const float viewportWidth =
        static_cast<float>(characterRenderer_.viewportWidthPx_);
    const float viewportHeight =
        static_cast<float>(characterRenderer_.viewportHeightPx_);
    if (viewportWidth <= 0.0f || viewportHeight <= 0.0f)
    {
        throw std::logic_error("SceneRenderer requires a non-empty render viewport.");
    }

    const float scale = std::max(
        viewportWidth / SceneWidth,
        viewportHeight / SceneHeight);
    return SceneTransform{
        scale,
        (viewportWidth - (SceneWidth * scale)) * 0.5f,
        (viewportHeight - (SceneHeight * scale)) * 0.5f};
}

D2D1_RECT_F SceneRenderer::TransformSceneRectangle(
    const SceneTransform& transform,
    float left,
    float top,
    float right,
    float bottom) noexcept
{
    return D2D1::RectF(
        (left * transform.scale) + transform.offsetX,
        (top * transform.scale) + transform.offsetY,
        (right * transform.scale) + transform.offsetX,
        (bottom * transform.scale) + transform.offsetY);
}

CharacterRenderPlacement SceneRenderer::TransformCharacterPlacement(
    const SceneTransform& transform,
    const CharacterPlacementTuning& placement) noexcept
{
    return CharacterRenderPlacement{
        (placement.x * transform.scale) + transform.offsetX,
        (placement.y * transform.scale) + transform.offsetY,
        placement.scale * transform.scale};
}

void SceneRenderer::ValidateBitmapGeometry(
    ID2D1Bitmap1& bitmap,
    const char* assetName)
{
    const D2D1_SIZE_U bitmapSize = bitmap.GetPixelSize();
    if (bitmapSize.width == 0 || bitmapSize.height == 0)
    {
        throw std::invalid_argument("Scene bitmaps must have non-zero dimensions.");
    }

    constexpr double MaximumAspectRatioError = 0.01;
    const double actualAspectRatio =
        static_cast<double>(bitmapSize.width) / static_cast<double>(bitmapSize.height);
    const double expectedAspectRatio =
        static_cast<double>(SceneWidthPixels) / static_cast<double>(SceneHeightPixels);
    const double relativeError =
        std::abs(actualAspectRatio - expectedAspectRatio) / expectedAspectRatio;
    if (relativeError <= MaximumAspectRatioError)
    {
        return;
    }

    std::ostringstream message;
    message << assetName << " must use the logical " << SceneWidthPixels << " x "
            << SceneHeightPixels << " scene aspect ratio within one percent, but is "
            << bitmapSize.width << " x " << bitmapSize.height << ".";
    throw std::invalid_argument(message.str());
}
