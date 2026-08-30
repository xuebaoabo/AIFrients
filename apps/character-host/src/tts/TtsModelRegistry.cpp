#include "tts/TtsModelRegistry.h"

#include <algorithm>
#include <cwctype>
#include <stdexcept>

namespace
{
constexpr wchar_t VerifiedModelDirectory[] =
    LR"(C:\AI\Qwen3-TTS\models\Qwen3-TTS-12Hz-1.7B-Base)";
constexpr wchar_t CompatibilityMarker[] =
    L"aifriends_qwen3_tts_base.supported";

std::wstring NormalizedLowerPath(const std::filesystem::path& path)
{
    std::wstring value = path.lexically_normal().wstring();
    std::transform(
        value.begin(), value.end(), value.begin(),
        [](wchar_t character)
        {
            return static_cast<wchar_t>(std::towlower(character));
        });
    return value;
}
}

bool TtsModelRegistry::IsSupported(
    const std::filesystem::path& modelDir) noexcept
{
    try
    {
        if (!std::filesystem::is_directory(modelDir))
        {
            return false;
        }
        if (NormalizedLowerPath(modelDir)
            == NormalizedLowerPath(VerifiedModelDirectory))
        {
            return true;
        }
        return std::filesystem::is_regular_file(
            modelDir / CompatibilityMarker);
    }
    catch (...)
    {
        return false;
    }
}

std::vector<SupportedTtsModel> TtsModelRegistry::Discover(
    const std::filesystem::path& modelsRoot)
{
    std::vector<SupportedTtsModel> models;
    if (!std::filesystem::is_directory(modelsRoot))
    {
        throw std::invalid_argument("TTS models root does not exist.");
    }
    for (const std::filesystem::directory_entry& entry
         : std::filesystem::directory_iterator(modelsRoot))
    {
        if (!entry.is_directory() || !IsSupported(entry.path()))
        {
            continue;
        }
        models.push_back(SupportedTtsModel{
            entry.path().filename().wstring(),
            entry.path().lexically_normal()});
    }
    std::sort(
        models.begin(), models.end(),
        [](const SupportedTtsModel& left, const SupportedTtsModel& right)
        {
            return left.displayName < right.displayName;
        });
    return models;
}
