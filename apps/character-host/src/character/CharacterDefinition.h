#pragma once

#include "character/CharacterExpression.h"

#include <filesystem>
#include <string>
#include <vector>

struct CharacterExpressionAsset final
{
    CharacterExpression expression;
    std::filesystem::path relativePath;
};

class CharacterDefinition final
{
public:
    static CharacterDefinition CreateXiaomian();

    [[nodiscard]] const std::string& GetCharacterId() const noexcept;
    [[nodiscard]] CharacterExpression GetDefaultExpression() const noexcept;
    [[nodiscard]] unsigned int GetViewportWidthDip() const noexcept;
    [[nodiscard]] unsigned int GetViewportHeightDip() const noexcept;
    [[nodiscard]] const std::vector<CharacterExpressionAsset>& GetExpressionAssets() const noexcept;
    [[nodiscard]] const std::filesystem::path& GetAssetRelativePath(
        CharacterExpression expression) const;

private:
    CharacterDefinition(
        std::string characterId,
        CharacterExpression defaultExpression,
        unsigned int viewportWidthDip,
        unsigned int viewportHeightDip,
        std::vector<CharacterExpressionAsset> expressionAssets);

    std::string characterId_;
    CharacterExpression defaultExpression_ = CharacterExpression::Idle;
    unsigned int viewportWidthDip_ = 0;
    unsigned int viewportHeightDip_ = 0;
    std::vector<CharacterExpressionAsset> expressionAssets_;
};
