#pragma once

#include "character/CharacterDefinition.h"
#include "character/CharacterExpression.h"
#include "character/CharacterMotion.h"
#include "character/CharacterVisualState.h"

#include <Windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class SceneRenderer;
class CharacterResourceInspectionSnapshot;

class GraphicsDeviceLostError final : public std::runtime_error
{
public:
    GraphicsDeviceLostError(std::string message, HRESULT result)
        : std::runtime_error(std::move(message)),
          result_(result)
    {
    }

    [[nodiscard]] HRESULT GetResult() const noexcept
    {
        return result_;
    }

private:
    HRESULT result_ = E_FAIL;
};

struct CharacterRenderPlacement final
{
    float anchorX = 0.0f;
    float anchorY = 0.0f;
    float scale = 1.0f;
};

class CharacterRenderer final
{
public:
    CharacterRenderer() = default;
    ~CharacterRenderer();

    CharacterRenderer(const CharacterRenderer&) = delete;
    CharacterRenderer& operator=(const CharacterRenderer&) = delete;

    void Initialize(HWND windowHandle, unsigned int widthPx, unsigned int heightPx);
    void LoadCharacterAssets(
        const CharacterDefinition& characterDefinition,
        const std::filesystem::path& assetRoot);
    // Uses only the inspected immutable image bytes, including later optional loads.
    // Unsafe sources or a broken default cannot replace the current appearance.
    void LoadCharacterAssetsChecked(
        std::shared_ptr<const CharacterResourceInspectionSnapshot> snapshot);
    [[nodiscard]] std::shared_ptr<const CharacterResourceInspectionSnapshot>
        GetCheckedInspectionSnapshot() const noexcept;
    void SetExpression(CharacterExpression expression);
    void SetVisualState(const CharacterVisualState& state) noexcept;
    [[nodiscard]] bool IsPoseAvailable(CharacterPose pose) const noexcept;
    [[nodiscard]] bool IsEffectAvailable(CharacterEffect effect) const noexcept;
    [[nodiscard]] bool IsAnimationClipAvailable(
        CharacterAnimationKind kind,
        CharacterExpression baseExpression) const noexcept;
    [[nodiscard]] bool SetAnimationFrame(
        CharacterAnimationKind kind,
        CharacterExpression baseExpression,
        std::size_t frameIndex, float sceneOpacity = 1.0f,
        bool sceneEyesOnly = false) noexcept;
    void ClearAnimationFrame() noexcept;
    void Render();
    void Render(const CharacterMotionTransform& motionTransform);
    [[nodiscard]] float GetFloatingImageScale() const noexcept;
    void Render(const CharacterRenderPlacement& placement);
    void Render(
        const CharacterRenderPlacement& placement,
        const CharacterMotionTransform& motionTransform);
    void DetachCompositionRoot();
    void AttachCompositionRoot();
    void ResetCompositionSurface(unsigned int widthPx, unsigned int heightPx);
    void Resize(unsigned int widthPx, unsigned int heightPx);
    void Shutdown() noexcept;
    [[nodiscard]] bool IsPresentationReady() const noexcept
    {
        return compositionRootAttached_ && characterSurface_.Get() != nullptr
            && currentCharacterBitmap_.Get() != nullptr;
    }
    [[nodiscard]] bool IsPointInCharacterBounds(POINT clientPoint) const noexcept;
    [[nodiscard]] RECT GetCharacterClientRectangle() const noexcept;

private:
    using DrawContentCallback = std::function<void(ID2D1DeviceContext& deviceContext)>;

    struct LoadedAnimationFrame final
    {
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
        std::optional<D2D1_RECT_F> sourceRectangle;
        std::optional<CharacterFrameDestination> destinationRegion;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> fixedLayer;
        // Checked assets retain authored metadata until this frame is selected.
        std::optional<CharacterAnimationFrame> deferredSource;
    };

    struct LoadedAnimationClip final
    {
        CharacterAnimationKind kind = CharacterAnimationKind::Blink;
        CharacterExpression baseExpression = CharacterExpression::Idle;
        std::vector<LoadedAnimationFrame> frames;
        bool unavailable = false;
    };

    struct RegisteredPose final
    {
        CharacterPose pose = CharacterPose::None;
        std::filesystem::path imagePath;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
        std::uint64_t lastUsed = 0;
        bool unavailable = false;
    };

    struct LoadedEffect final
    {
        CharacterEffect effect = CharacterEffect::None;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
        float left = 0.0f;
        float top = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
        std::optional<std::filesystem::path> deferredSource;
        bool unavailable = false;
    };

    struct CachedOptionalBitmap final
    {
        std::filesystem::path relativePath;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
        std::uint64_t bytes = 0;
        std::uint64_t lastUsed = 0;
    };

    friend class SceneRenderer;
    friend struct CharacterRendererTestAccess;
    friend struct IsolatedDisplayCapture;
    // Empty except while the isolated Host reads its own completed draw surface.
    DrawContentCallback isolatedDrawObserver_;

    void CreateGraphicsDevices();
    void CreateCompositionObjects();
    void CreateCharacterSurface(unsigned int widthPx, unsigned int heightPx);
    void LoadCharacterAssetsImpl(const CharacterDefinition& characterDefinition,
        const std::filesystem::path& assetRoot,
        std::shared_ptr<const CharacterResourceInspectionSnapshot> checkedSnapshot);
    [[nodiscard]] Microsoft::WRL::ComPtr<ID2D1Bitmap1> LoadBitmap(
        const std::filesystem::path& imagePath);
    [[nodiscard]] Microsoft::WRL::ComPtr<ID2D1Bitmap1> LoadBitmapFromBytes(
        std::span<const std::uint8_t> bytes);
    [[nodiscard]] Microsoft::WRL::ComPtr<ID2D1Bitmap1> LoadCheckedOptionalBitmap(
        const std::filesystem::path& relativePath);
    [[nodiscard]] LoadedAnimationFrame ResolveAnimationFrame(
        const LoadedAnimationFrame& frame, CharacterExpression baseExpression);
    [[nodiscard]] Microsoft::WRL::ComPtr<ID2D1Bitmap1> CreateBitmapFromDecoder(
        IWICBitmapDecoder& decoder);
    void RenderContent(const DrawContentCallback& drawContent);
    void DrawCharacter(
        ID2D1DeviceContext& deviceContext,
        const CharacterRenderPlacement& placement,
        const CharacterMotionTransform& motionTransform);

    HWND windowHandle_ = nullptr;
    unsigned int viewportWidthPx_ = 0;
    unsigned int viewportHeightPx_ = 0;

    Microsoft::WRL::ComPtr<ID3D11Device> d3dDevice_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> d3dDeviceContext_;
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice_;
    Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory_;
    Microsoft::WRL::ComPtr<ID2D1Device> d2dDevice_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> d2dDeviceContext_;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory_;
    Microsoft::WRL::ComPtr<IDCompositionDevice> compositionDevice_;
    Microsoft::WRL::ComPtr<IDCompositionTarget> compositionTarget_;
    Microsoft::WRL::ComPtr<IDCompositionVisual> rootVisual_;
    Microsoft::WRL::ComPtr<IDCompositionVisual> characterVisual_;
    Microsoft::WRL::ComPtr<IDCompositionSurface> characterSurface_;
    std::unordered_map<CharacterExpression, Microsoft::WRL::ComPtr<ID2D1Bitmap1>>
        characterBitmaps_;
    std::vector<LoadedAnimationClip> animationClips_;
    std::vector<RegisteredPose> poseAssets_;
    std::vector<LoadedEffect> effectAssets_;
    // A 64 MiB / 12-image LRU for optional checked textures. Active draw
    // references, expressions, poses and immutable source bytes are separate.
    std::vector<CachedOptionalBitmap> optionalBitmapCache_;
    std::uint64_t optionalBitmapUseSequence_ = 0;
    std::shared_ptr<const CharacterResourceInspectionSnapshot> checkedSnapshot_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> currentCharacterBitmap_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> currentAnimationBitmap_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> currentAnimationFixedLayer_;
    std::optional<D2D1_RECT_F> currentAnimationSourceRectangle_;
    std::optional<CharacterFrameDestination> currentAnimationDestinationRegion_;
    std::optional<LoadedAnimationFrame> currentSceneBase_;
    std::optional<CharacterAnimationKind> currentSceneKind_;
    std::size_t currentSceneFrameIndex_ = 0;
    float currentSceneOpacity_ = 1.0f;
    bool currentSceneEyesOnly_ = false;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> currentPoseBitmap_;
    std::optional<CharacterExpression> currentExpression_;
    CharacterVisualState visualState_;
    bool chibiEmotionComposition_ = false;
    std::uint64_t poseUseSequence_ = 0;
    std::optional<HRESULT> deferredGraphicsFailure_;
    CharacterImageGeometry characterImageGeometry_;
    CharacterImageInterpolation imageInterpolation_ = CharacterImageInterpolation::Linear;
    D2D1_RECT_F lastCharacterBounds_{};
    bool compositionRootAttached_ = false;
};
