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

struct TtsModelValidation final
{
    bool valid = false;
    TtsModelKind kind = TtsModelKind::Unsupported;
    std::wstring diagnostic;
    bool isRecommendedBase = false;
};

class TtsModelRegistry final
{
public:
    // Reads only bounded metadata/weight headers in this exact folder. No discovery.
    [[nodiscard]] static TtsModelValidation ValidateDirectory(
        const std::filesystem::path& modelDir,
        const std::vector<std::filesystem::path>& ownedRoots = {}) noexcept;
    [[nodiscard]] static std::vector<SupportedTtsModel> Discover(
        const std::filesystem::path& modelsRoot);
    [[nodiscard]] static bool IsSupported(
        const std::filesystem::path& modelDir) noexcept;
    [[nodiscard]] static TtsModelKind GetModelKind(
        const std::filesystem::path& modelDir) noexcept;
    [[nodiscard]] static bool SupportsCustomVoiceInstruction(
        const std::filesystem::path& modelDir) noexcept;
};
