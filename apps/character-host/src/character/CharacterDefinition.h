#pragma once

#include "character/CharacterAnimationClip.h"
#include "character/CharacterExpression.h"
#include "character/CharacterVisualState.h"
#include "character/CharacterWalkingProfile.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct CharacterExpressionAsset final
{
    CharacterExpression expression;
    std::filesystem::path relativePath;
};

struct CharacterImageGeometry final
{
    unsigned int canvasWidthPx = 0;
    unsigned int canvasHeightPx = 0;
    float anchorX = 0.0f;
    float anchorY = 0.0f;
};

enum class CharacterImageInterpolation
{
    Linear,
    NearestNeighbor
};

struct CharacterInteractionRegion final
{
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

class CharacterDefinition final
{
public:
    static CharacterDefinition CreateXiaomian(
        std::wstring_view appearanceId = L"chibi_v1",
        bool includeExperimentalAnimations = false,
        bool includeDirectionalWalking = false);

    [[nodiscard]] const std::string& GetCharacterId() const noexcept;
    [[nodiscard]] const std::wstring& GetAppearanceId() const noexcept;
    [[nodiscard]] CharacterExpression GetDefaultExpression() const noexcept;
    [[nodiscard]] unsigned int GetViewportWidthDip() const noexcept;
    [[nodiscard]] unsigned int GetViewportHeightDip() const noexcept;
    [[nodiscard]] const CharacterImageGeometry& GetImageGeometry() const noexcept;
    [[nodiscard]] CharacterImageInterpolation GetImageInterpolation() const noexcept;
    [[nodiscard]] const CharacterInteractionRegion& GetHeadInteractionRegion() const noexcept;
    [[nodiscard]] const std::vector<CharacterExpressionAsset>& GetExpressionAssets() const noexcept;
    [[nodiscard]] const std::vector<CharacterPoseAsset>& GetPoseAssets() const noexcept;
    [[nodiscard]] const std::vector<CharacterEffectAsset>& GetEffectAssets() const noexcept;
    [[nodiscard]] const std::vector<CharacterAnimationClip>& GetAnimationClips() const noexcept;
    [[nodiscard]] const std::optional<CharacterWalkingProfile>& GetWalkingProfile() const noexcept;
    [[nodiscard]] CharacterWalkTimingPolicy GetWalkTimingPolicy() const noexcept;
    [[nodiscard]] const CharacterAnimationClip* FindAnimationClip(
        CharacterAnimationKind kind,
        CharacterExpression baseExpression) const noexcept;
    [[nodiscard]] const std::filesystem::path& GetAssetRelativePath(
        CharacterExpression expression) const;

private:
    CharacterDefinition(
        std::string characterId,
        CharacterExpression defaultExpression,
        unsigned int viewportWidthDip,
        unsigned int viewportHeightDip,
        CharacterImageGeometry imageGeometry,
        CharacterInteractionRegion headInteractionRegion,
        std::vector<CharacterExpressionAsset> expressionAssets,
        std::vector<CharacterAnimationClip> animationClips);

    std::string characterId_;
    std::wstring appearanceId_ = L"chibi_v1";
    CharacterExpression defaultExpression_ = CharacterExpression::Idle;
    unsigned int viewportWidthDip_ = 0;
    unsigned int viewportHeightDip_ = 0;
    CharacterImageGeometry imageGeometry_;
    CharacterImageInterpolation imageInterpolation_ = CharacterImageInterpolation::Linear;
    CharacterInteractionRegion headInteractionRegion_;
    std::vector<CharacterExpressionAsset> expressionAssets_;
    std::vector<CharacterPoseAsset> poseAssets_;
    std::vector<CharacterEffectAsset> effectAssets_;
    std::vector<CharacterAnimationClip> animationClips_;
    std::optional<CharacterWalkingProfile> walkingProfile_;
    CharacterWalkTimingPolicy walkTimingPolicy_ = CharacterWalkTimingPolicy::UniformFrameDuration;
};
