#include "tts/TtsModelRegistry.h"

#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace
{
constexpr wchar_t VerifiedModelDirectory[] =
    LR"(C:\AI\Qwen3-TTS\models\Qwen3-TTS-12Hz-1.7B-Base)";
constexpr wchar_t CompatibilityMarker[] =
    L"aifriends_qwen3_tts_base.supported";
constexpr std::uintmax_t MaximumConfigBytes = 4U * 1024U * 1024U;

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

std::optional<std::string> ReadTopLevelJsonStringMember(
    std::string_view json,
    std::string_view memberName)
{
    int depth = 0;
    std::size_t position = 0;
    while (position < json.size())
    {
        if (json[position] == '{')
        {
            ++depth;
            ++position;
            continue;
        }
        if (json[position] == '}')
        {
            --depth;
            ++position;
            continue;
        }
        if (json[position] != '"')
        {
            ++position;
            continue;
        }

        const std::size_t keyStart = ++position;
        while (position < json.size() && json[position] != '"')
        {
            if (json[position] == '\\')
            {
                position += 2;
            }
            else
            {
                ++position;
            }
        }
        if (position >= json.size())
        {
            return std::nullopt;
        }
        const std::string_view key = json.substr(keyStart, position - keyStart);
        ++position;
        if (depth != 1 || key != memberName)
        {
            continue;
        }
        while (position < json.size()
            && (json[position] == ' ' || json[position] == '\t'
                || json[position] == '\r' || json[position] == '\n'))
        {
            ++position;
        }
        if (position >= json.size() || json[position] != ':')
        {
            continue;
        }
        ++position;
        while (position < json.size()
            && (json[position] == ' ' || json[position] == '\t'
                || json[position] == '\r' || json[position] == '\n'))
        {
            ++position;
        }
        if (position >= json.size() || json[position] != '"')
        {
            return std::nullopt;
        }
        const std::size_t valueStart = ++position;
        while (position < json.size() && json[position] != '"')
        {
            if (json[position] == '\\')
            {
                return std::nullopt;
            }
            ++position;
        }
        if (position >= json.size())
        {
            return std::nullopt;
        }
        return std::string(json.substr(valueStart, position - valueStart));
    }
    return std::nullopt;
}

TtsModelKind ReadConfiguredModelKind(const std::filesystem::path& modelDir)
{
    const std::filesystem::path configPath = modelDir / L"config.json";
    if (!std::filesystem::is_regular_file(configPath)
        || std::filesystem::file_size(configPath) > MaximumConfigBytes)
    {
        return TtsModelKind::Unsupported;
    }

    std::ifstream input(configPath, std::ios::binary);
    if (!input)
    {
        return TtsModelKind::Unsupported;
    }
    const std::string json{
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()};
    const std::optional<std::string> modelType =
        ReadTopLevelJsonStringMember(json, "model_type");
    const std::optional<std::string> ttsModelType =
        ReadTopLevelJsonStringMember(json, "tts_model_type");
    if (modelType != "qwen3_tts" || !ttsModelType)
    {
        return TtsModelKind::Unsupported;
    }
    if (*ttsModelType == "base")
    {
        return TtsModelKind::BaseVoiceClone;
    }
    if (*ttsModelType == "custom_voice")
    {
        return TtsModelKind::CustomVoice;
    }
    return TtsModelKind::Unsupported;
}
}

bool TtsModelRegistry::IsSupported(
    const std::filesystem::path& modelDir) noexcept
{
    return GetModelKind(modelDir) != TtsModelKind::Unsupported;
}

TtsModelKind TtsModelRegistry::GetModelKind(
    const std::filesystem::path& modelDir) noexcept
{
    try
    {
        if (!std::filesystem::is_directory(modelDir))
        {
            return TtsModelKind::Unsupported;
        }
        if (std::filesystem::is_regular_file(modelDir / L"config.json"))
        {
            return ReadConfiguredModelKind(modelDir);
        }
        if (NormalizedLowerPath(modelDir)
            == NormalizedLowerPath(VerifiedModelDirectory))
        {
            return TtsModelKind::BaseVoiceClone;
        }
        if (std::filesystem::is_regular_file(modelDir / CompatibilityMarker))
        {
            return TtsModelKind::BaseVoiceClone;
        }
        return TtsModelKind::Unsupported;
    }
    catch (...)
    {
        return TtsModelKind::Unsupported;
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
        if (!entry.is_directory())
        {
            continue;
        }
        const TtsModelKind kind = GetModelKind(entry.path());
        if (kind == TtsModelKind::Unsupported)
        {
            continue;
        }
        models.push_back(SupportedTtsModel{
            entry.path().filename().wstring(),
            entry.path().lexically_normal(),
            kind});
    }
    std::sort(
        models.begin(), models.end(),
        [](const SupportedTtsModel& left, const SupportedTtsModel& right)
        {
            return left.displayName < right.displayName;
        });
    return models;
}
