#include "character/CharacterDefinition.h"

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
        {
            {CharacterExpression::Idle, L"assets/characters/xiaomian/chibi_v1/idle.png"},
            {CharacterExpression::Smile, L"assets/characters/xiaomian/chibi_v1/smile.png"},
            {CharacterExpression::Happy, L"assets/characters/xiaomian/chibi_v1/happy.png"},
            {CharacterExpression::Shy, L"assets/characters/xiaomian/chibi_v1/shy.png"},
            {CharacterExpression::Thinking, L"assets/characters/xiaomian/chibi_v1/thinking.png"},
            {CharacterExpression::Surprised, L"assets/characters/xiaomian/chibi_v1/surprised.png"}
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

const std::vector<CharacterExpressionAsset>& CharacterDefinition::GetExpressionAssets() const noexcept
{
    return expressionAssets_;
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
    std::vector<CharacterExpressionAsset> expressionAssets)
    : characterId_(std::move(characterId)),
      defaultExpression_(defaultExpression),
      viewportWidthDip_(viewportWidthDip),
      viewportHeightDip_(viewportHeightDip),
      imageGeometry_(imageGeometry),
      expressionAssets_(std::move(expressionAssets))
{
}
