#include "renderer/SceneRenderer.h"

#include <d2d1helper.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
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

void SceneRenderer::Shutdown() noexcept
{
    foregroundBitmap_.Reset();
    backgroundBitmap_.Reset();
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
