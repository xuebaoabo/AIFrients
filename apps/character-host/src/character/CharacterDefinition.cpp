#include "character/CharacterDefinition.h"

#include <chrono>
#include <optional>
#include <stdexcept>
#include <utility>

CharacterDefinition CharacterDefinition::CreateXiaomian()
{
    return CharacterDefinition(
        "xiaomian",
        CharacterExpression::Idle,
        344,
        416,
        CharacterImageGeometry{1024, 1536, 522.0f, 1510.0f},
        CharacterInteractionRegion{0.20f, 0.015f, 0.80f, 0.38f},
        {
            {
                CharacterExpression::Idle,
                L"assets/characters/xiaomian/chibi_v1/idle.png"},
            {
                CharacterExpression::Smile,
                L"assets/characters/xiaomian/chibi_v1/smile.png"},
            {
                CharacterExpression::Happy,
                L"assets/characters/xiaomian/chibi_v1/happy.png"},
            {
                CharacterExpression::Shy,
                L"assets/characters/xiaomian/chibi_v1/shy.png"},
            {
                CharacterExpression::Thinking,
                L"assets/characters/xiaomian/chibi_v1/thinking.png"},
            {
                CharacterExpression::Surprised,
                L"assets/characters/xiaomian/chibi_v1/surprised.png"}
        },
        {
            CharacterAnimationClip(
                CharacterAnimationKind::Blink,
                CharacterExpression::Idle,
                {
                    {std::nullopt, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_03.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_04.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_06.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_01.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_02.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_05.png"}, std::chrono::milliseconds(32)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_01.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_06.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_04.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_03.png"}, std::chrono::milliseconds(16)},
                    {std::nullopt, std::chrono::milliseconds(18)}
                }),
            CharacterAnimationClip(
                CharacterAnimationKind::WalkRight,
                CharacterExpression::Idle,
                {
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_01.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_02.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_03.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_04.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_05.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_06.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_07.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_08.png"}, std::chrono::milliseconds(120)}
                }),
            CharacterAnimationClip(
                CharacterAnimationKind::WalkLeft,
                CharacterExpression::Idle,
                {
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_01.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_02.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_03.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_04.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_05.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_06.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_07.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_08.png"}, std::chrono::milliseconds(120)}
                })
        });
}

const std::string& CharacterDefinition::GetCharacterId() const noexcept
{
    return characterId_;
}

CharacterExpression CharacterDefinition::GetDefaultExpression() const noexcept
{
    return defaultExpression_;
}

unsigned int CharacterDefinition::GetViewportWidthDip() const noexcept
{
    return viewportWidthDip_;
}

unsigned int CharacterDefinition::GetViewportHeightDip() const noexcept
{
    return viewportHeightDip_;
}

const CharacterImageGeometry& CharacterDefinition::GetImageGeometry() const noexcept
{
    return imageGeometry_;
}

const CharacterInteractionRegion&
CharacterDefinition::GetHeadInteractionRegion() const noexcept
{
    return headInteractionRegion_;
}

const std::vector<CharacterExpressionAsset>& CharacterDefinition::GetExpressionAssets() const noexcept
{
    return expressionAssets_;
}

const std::vector<CharacterAnimationClip>& CharacterDefinition::GetAnimationClips() const noexcept
{
    return animationClips_;
}

const CharacterAnimationClip* CharacterDefinition::FindAnimationClip(
    CharacterAnimationKind kind,
    CharacterExpression baseExpression) const noexcept
{
    for (const CharacterAnimationClip& clip : animationClips_)
    {
        if (clip.GetKind() == kind
            && clip.GetBaseExpression() == baseExpression)
        {
            return &clip;
        }
    }

    return nullptr;
}

const std::filesystem::path& CharacterDefinition::GetAssetRelativePath(
    CharacterExpression expression) const
{
    for (const CharacterExpressionAsset& asset : expressionAssets_)
    {
        if (asset.expression == expression)
        {
            return asset.relativePath;
        }
    }

    throw std::out_of_range("The character definition does not contain the requested expression.");
}

CharacterDefinition::CharacterDefinition(
    std::string characterId,
    CharacterExpression defaultExpression,
    unsigned int viewportWidthDip,
    unsigned int viewportHeightDip,
    CharacterImageGeometry imageGeometry,
    CharacterInteractionRegion headInteractionRegion,
    std::vector<CharacterExpressionAsset> expressionAssets,
    std::vector<CharacterAnimationClip> animationClips)
    : characterId_(std::move(characterId)),
      defaultExpression_(defaultExpression),
      viewportWidthDip_(viewportWidthDip),
      viewportHeightDip_(viewportHeightDip),
      imageGeometry_(imageGeometry),
      headInteractionRegion_(headInteractionRegion),
      expressionAssets_(std::move(expressionAssets)),
      animationClips_(std::move(animationClips))
{
}
