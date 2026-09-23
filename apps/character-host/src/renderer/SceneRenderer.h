#pragma once

#include "renderer/CharacterRenderer.h"
#include "renderer/DesktopVideoPlayer.h"
#include "tuning/RuntimeTuningConfig.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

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
    void SetDesktopVideoPoster(const std::filesystem::path& posterPath);
    void SetDesktopVideoFrame(std::shared_ptr<const DesktopVideoPlayer::Frame> frame, float opacity = 1.0f);
    void ClearDesktopVideoPresentation() noexcept;
    void SetDesktopDialogue(std::wstring_view text, bool assistantSpeaker = true);
    void SetDesktopSpeechLevel(float level) noexcept;
    void ClearDesktopDialogue() noexcept;
    [[nodiscard]] bool IsDesktopDialogueVisible() const noexcept
    {
        return desktopVideoPresentationActive_ && !desktopDialogueText_.empty();
    }
    [[nodiscard]] bool IsDesktopVideoPresentationActive() const noexcept
    {
        return desktopVideoPresentationActive_;
    }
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
    friend struct SceneRendererTestAccess;
    void RenderDesktopVideo();
    void DrawDesktopDialogue(ID2D1RenderTarget& target, float viewportWidth, float viewportHeight);
    void EnsureDesktopDialogueLayout(float viewportWidth, float viewportHeight);
    void EnsureDesktopVideoDeviceResources();
    void ResetDesktopVideoDeviceResources() noexcept;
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
    std::filesystem::path desktopVideoPosterPath_;
    std::shared_ptr<const DesktopVideoPlayer::Frame> desktopVideoFrame_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> desktopVideoDeviceContext_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> desktopVideoPosterBitmap_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> desktopVideoFrameBitmap_;
    std::uint64_t uploadedVideoGeneration_ = 0;
    std::uint64_t uploadedVideoFrameIndex_ = 0;
    float desktopVideoFrameOpacity_ = 1.0f;
    bool desktopVideoPresentationActive_ = false;
    std::wstring desktopDialogueText_;
    bool desktopDialogueAssistant_ = true;
    float desktopSpeechLevel_ = 0.0f;
    float desktopDialogueViewportWidth_ = 0.0f;
    float desktopDialogueViewportHeight_ = 0.0f;
    float desktopDialogueFontSize_ = 0.0f;
    float desktopDialogueLayoutHeight_ = 0.0f;
    Microsoft::WRL::ComPtr<IDWriteFactory> desktopDialogueWriteFactory_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> desktopDialogueTextFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> desktopDialogueLayout_;
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> desktopDialogueTarget_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> desktopDialogueBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> desktopDialogueShadowBrush_;
};
