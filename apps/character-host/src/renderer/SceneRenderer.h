#pragma once

#include "renderer/CharacterRenderer.h"
#include "tuning/RuntimeTuningConfig.h"

#include <d2d1_1.h>
#include <wrl/client.h>

#include <filesystem>

struct SceneTransform final
{
    float scale = 1.0f;
    float offsetX = 0.0f;
    float offsetY = 0.0f;
};

class SceneRenderer final
{
public:
    SceneRenderer(
        CharacterRenderer& characterRenderer,
        const AIFriendsRuntimeConfig& tuningConfig) noexcept;
    ~SceneRenderer();

    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    void LoadAssets(const std::filesystem::path& assetRoot);
    void Render();
    void Render(const CharacterMotionTransform& motionTransform);
    void Shutdown() noexcept;
    [[nodiscard]] bool IsBackgroundLoaded() const noexcept
    {
        return backgroundBitmap_.Get() != nullptr;
    }
    [[nodiscard]] bool IsForegroundLoaded() const noexcept
    {
        return foregroundBitmap_.Get() != nullptr;
    }

private:
    [[nodiscard]] SceneTransform CalculateSceneTransform() const;
    [[nodiscard]] static D2D1_RECT_F TransformSceneRectangle(
        const SceneTransform& transform,
        float left,
        float top,
        float right,
        float bottom) noexcept;
    [[nodiscard]] static CharacterRenderPlacement TransformCharacterPlacement(
        const SceneTransform& transform,
        const CharacterPlacementTuning& placement) noexcept;
    static void ValidateBitmapGeometry(
        ID2D1Bitmap1& bitmap,
        const char* assetName);

    CharacterRenderer& characterRenderer_;
    const AIFriendsRuntimeConfig& tuningConfig_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> backgroundBitmap_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> foregroundBitmap_;
};
