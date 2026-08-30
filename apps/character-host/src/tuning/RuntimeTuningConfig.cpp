#include "tuning/RuntimeTuningConfig.h"

#include <Windows.h>

#include <vector>

namespace
{
std::wstring ReadEnvironmentValue(const wchar_t* name)
{
    const DWORD required = GetEnvironmentVariableW(name, nullptr, 0);
    if (required == 0)
    {
        return {};
    }
    std::vector<wchar_t> value(required);
    const DWORD written = GetEnvironmentVariableW(
        name, value.data(), static_cast<DWORD>(value.size()));
    if (written == 0 || written >= value.size())
    {
        return {};
    }
    return std::wstring(value.data(), written);
}

void ApplyEnvironmentPath(
    std::filesystem::path& target,
    const wchar_t* primaryName,
    const wchar_t* compatibilityName = nullptr)
{
    std::wstring value = ReadEnvironmentValue(primaryName);
    if (value.empty() && compatibilityName != nullptr)
    {
        value = ReadEnvironmentValue(compatibilityName);
    }
    if (!value.empty())
    {
        target = value;
    }
}
}

AIFriendsRuntimeConfig AIFriendsRuntimeConfig::StartupDefaults()
{
    AIFriendsRuntimeConfig config;

    const std::wstring endpoint =
        ReadEnvironmentValue(L"AI_FRIENDS_OLLAMA_ENDPOINT");
    const std::wstring model =
        ReadEnvironmentValue(L"AI_FRIENDS_OLLAMA_MODEL");
    if (!endpoint.empty())
    {
        config.dialogue.endpoint = endpoint;
    }
    if (!model.empty())
    {
        config.dialogue.model = model;
    }

    ApplyEnvironmentPath(
        config.voice.modelDir,
        L"AI_FRIENDS_TTS_MODEL_DIR");
    ApplyEnvironmentPath(
        config.voice.benchmarkDir,
        L"AI_FRIENDS_TTS_BENCHMARK_DIR",
        L"AIFRIENDS_TTS_BENCHMARK_DIR");
    ApplyEnvironmentPath(
        config.voice.voiceProfile.referenceWav,
        L"AI_FRIENDS_TTS_VOICE_WAV",
        L"AIFRIENDS_TTS_REF_AUDIO");
    if (!config.voice.modelDir.empty() && config.voice.modelDir.has_parent_path())
    {
        config.voice.modelsRoot = config.voice.modelDir.parent_path();
    }
    config.Validate();
    return config;
}

AIFriendsRuntimeConfig AIFriendsRuntimeConfig::BuiltInDefaults() noexcept
{
    return {};
}

void AIFriendsRuntimeConfig::Validate() noexcept
{
    character.Validate();
    if (dialogue.provider.empty())
    {
        dialogue.provider = DialogueRuntimeConfig::DefaultProvider;
    }
    if (dialogue.endpoint.empty())
    {
        dialogue.endpoint = DialogueRuntimeConfig::DefaultEndpoint;
    }
    if (dialogue.model.empty())
    {
        dialogue.model = DialogueRuntimeConfig::DefaultModel;
    }
    if (voice.engine.empty())
    {
        voice.engine = VoiceRuntimeConfig::DefaultEngine;
    }
    if (voice.modelsRoot.empty())
    {
        voice.modelsRoot = LR"(C:\AI\Qwen3-TTS\models)";
    }
    if (voice.modelDir.empty())
    {
        voice.modelDir = voice.modelsRoot / L"Qwen3-TTS-12Hz-1.7B-Base";
    }
    if (voice.benchmarkDir.empty())
    {
        voice.benchmarkDir = LR"(C:\AI\Qwen3-TTS\benchmark)";
    }
    if (voice.voiceProfile.id.empty())
    {
        voice.voiceProfile.id = VoiceProfile::DefaultId;
    }
    if (voice.voiceProfile.displayName.empty())
    {
        voice.voiceProfile.displayName = VoiceProfile::DefaultDisplayName;
    }
    if (voice.voiceProfile.referenceWav.empty())
    {
        voice.voiceProfile.referenceWav =
            voice.benchmarkDir / L"clone_2.wav";
    }
    if (voice.voiceProfile.referenceText.empty())
    {
        voice.voiceProfile.referenceText = VoiceProfile::DefaultReferenceText;
    }
}
