#pragma once

#include <filesystem>
#include <string>
#include <vector>

enum class TtsModelKind
{
    Unsupported,
    BaseVoiceClone,
    CustomVoice,
};

struct SupportedTtsModel final
{
    std::wstring displayName;
    std::filesystem::path modelDir;
    TtsModelKind kind = TtsModelKind::Unsupported;
};

class TtsModelRegistry final
{
public:
    [[nodiscard]] static std::vector<SupportedTtsModel> Discover(
        const std::filesystem::path& modelsRoot);
    [[nodiscard]] static bool IsSupported(
        const std::filesystem::path& modelDir) noexcept;
    [[nodiscard]] static TtsModelKind GetModelKind(
        const std::filesystem::path& modelDir) noexcept;
};
