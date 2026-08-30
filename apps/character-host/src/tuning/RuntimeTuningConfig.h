#pragma once

#include "tuning/CharacterTuningConfig.h"

#include <filesystem>
#include <string>

struct DialogueRuntimeConfig final
{
    static constexpr wchar_t DefaultProvider[] = L"Ollama";
    static constexpr wchar_t DefaultEndpoint[] = L"http://127.0.0.1:11434";
    static constexpr wchar_t DefaultModel[] = L"qwen3:30b-instruct";

    std::wstring provider = DefaultProvider;
    std::wstring endpoint = DefaultEndpoint;
    std::wstring model = DefaultModel;
};

struct VoiceProfile final
{
    static constexpr wchar_t DefaultId[] = L"xiaomian";
    static constexpr wchar_t DefaultDisplayName[] = L"Xiaomian / clone_2";
    static constexpr wchar_t DefaultReferenceText[] =
        L"Okay. Yeah. I resent you. I love you. I respect you. "
        L"But you know what? You blew it! And thanks to you.";

    std::wstring id = DefaultId;
    std::wstring displayName = DefaultDisplayName;
    std::filesystem::path referenceWav =
        LR"(C:\AI\Qwen3-TTS\benchmark\clone_2.wav)";
    std::wstring referenceText = DefaultReferenceText;
};

struct VoiceRuntimeConfig final
{
    static constexpr wchar_t DefaultEngine[] = L"Qwen3-TTS";

    bool enabled = true;
    std::wstring engine = DefaultEngine;
    std::filesystem::path modelsRoot = LR"(C:\AI\Qwen3-TTS\models)";
    std::filesystem::path modelDir =
        LR"(C:\AI\Qwen3-TTS\models\Qwen3-TTS-12Hz-1.7B-Base)";
    std::filesystem::path benchmarkDir = LR"(C:\AI\Qwen3-TTS\benchmark)";
    VoiceProfile voiceProfile;
};

struct AIFriendsRuntimeConfig final
{
    CharacterTuningConfig character;
    DialogueRuntimeConfig dialogue;
    VoiceRuntimeConfig voice;

    [[nodiscard]] static AIFriendsRuntimeConfig BuiltInDefaults() noexcept;
    [[nodiscard]] static AIFriendsRuntimeConfig StartupDefaults();
    void Validate() noexcept;
};
