#include "renderer/SceneRenderer.h"

#include <d2d1helper.h>

#include <algorithm>
#include <filesystem>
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
    L"assets/scenes/bedroom_night/background.png";
constexpr wchar_t ForegroundRelativePath[] =
    L"assets/scenes/bedroom_night/foreground.png";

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

void SceneRenderer::LoadAssets(const std::filesystem::path& assetRoot) noexcept
{
    Shutdown();

    try
    {
        const std::filesystem::path backgroundPath = assetRoot / BackgroundRelativePath;
        const std::filesystem::path foregroundPath = assetRoot / ForegroundRelativePath;
        if (!std::filesystem::exists(backgroundPath)
            || !std::filesystem::exists(foregroundPath))
        {
            LogSceneAssetIssue(
                "Bedroom scene assets are unavailable; Desktop will render the character without scene images.");
            return;
        }

        ComPtr<ID2D1Bitmap1> backgroundBitmap =
            characterRenderer_.LoadBitmap(backgroundPath);
        ComPtr<ID2D1Bitmap1> foregroundBitmap =
            characterRenderer_.LoadBitmap(foregroundPath);
        ValidateBitmapSize(*backgroundBitmap.Get(), "background.png");
        ValidateBitmapSize(*foregroundBitmap.Get(), "foreground.png");

        backgroundBitmap_ = std::move(backgroundBitmap);
        foregroundBitmap_ = std::move(foregroundBitmap);
    }
    catch (const std::exception& exception)
    {
        OutputDebugStringA(
            "Bedroom scene assets could not be loaded; Desktop will render the character without scene images: ");
        OutputDebugStringA(exception.what());
        OutputDebugStringA("\n");
        Shutdown();
    }
    catch (...)
    {
        LogSceneAssetIssue(
            "Bedroom scene assets could not be loaded; Desktop will render the character without scene images due to an unknown error.");
        Shutdown();
    }
}

void SceneRenderer::Render()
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
        [this, &sceneDestination, &characterPlacement](ID2D1DeviceContext& deviceContext)
        {
            if (backgroundBitmap_ != nullptr)
            {
                deviceContext.DrawBitmap(
                    backgroundBitmap_.Get(),
                    sceneDestination,
                    1.0f,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            }

            characterRenderer_.DrawCharacter(deviceContext, characterPlacement);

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

void SceneRenderer::ValidateBitmapSize(
    ID2D1Bitmap1& bitmap,
    const char* assetName)
{
    const D2D1_SIZE_U bitmapSize = bitmap.GetPixelSize();
    if (bitmapSize.width == SceneWidthPixels
        && bitmapSize.height == SceneHeightPixels)
    {
        return;
    }

    std::ostringstream message;
    message << assetName << " must be " << SceneWidthPixels << " x "
            << SceneHeightPixels << " pixels, but is " << bitmapSize.width
            << " x " << bitmapSize.height << ".";
    throw std::invalid_argument(message.str());
}
