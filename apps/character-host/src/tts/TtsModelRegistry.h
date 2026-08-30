#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct SupportedTtsModel final
{
    std::wstring displayName;
    std::filesystem::path modelDir;
};

class TtsModelRegistry final
{
public:
    [[nodiscard]] static std::vector<SupportedTtsModel> Discover(
        const std::filesystem::path& modelsRoot);
    [[nodiscard]] static bool IsSupported(
        const std::filesystem::path& modelDir) noexcept;
};
