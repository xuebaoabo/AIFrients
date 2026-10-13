#pragma once

#include "chat/ChatProvider.h"
#include "tuning/CharacterTuningConfig.h"

#include <cstdint>
#include <filesystem>
#include <string>

struct DialogueRuntimeConfig final
{
    struct OllamaConfig final
    {
        static constexpr wchar_t DefaultEndpoint[] = L"http://127.0.0.1:11434";
        static constexpr wchar_t DefaultModel[] = L"qwen3:30b-instruct";

        std::wstring endpoint = DefaultEndpoint;
        std::wstring model = DefaultModel;
    };

    struct DeepSeekConfig final
    {
        static constexpr wchar_t DefaultModel[] = L"deepseek-flash";

        std::wstring model = DefaultModel;
    };

    ChatProvider provider = ChatProvider::Ollama;
    OllamaConfig ollama;
    DeepSeekConfig deepSeek;
};

struct DesktopRuntimeConfig final
{
    static constexpr wchar_t StaticSceneId[] = L"static";
    static constexpr wchar_t RealisticReadingSceneId[] = L"realistic_reading_v1";
    static constexpr wchar_t RealisticSofaSceneId[] = L"realistic_sofa_v1";
    static constexpr wchar_t RealisticSofaCloseSceneId[] = L"realistic_sofa_close_v2";
    static constexpr wchar_t RealisticXiaomianSofaSceneId[] = L"realistic_xiaomian_sofa_v3";
    static constexpr wchar_t CartoonXiaomianSofaSceneId[] = L"cartoon_xiaomian_sofa_v1";

    std::wstring targetMonitorDevice;
    std::wstring sceneId = StaticSceneId;
    bool videoAutoplay = true;

    [[nodiscard]] bool IsRealisticScene() const noexcept;
    [[nodiscard]] bool IsVideoScene() const noexcept;
    [[nodiscard]] bool IsCloseSofaScene() const noexcept;
    void Validate() noexcept;
};

enum class DisplayMode
{
    Floating,
    Desktop,
};

struct DisplayRuntimeConfig final
{
    DisplayMode mode = DisplayMode::Floating;
    bool floatingAlwaysOnTop = false;
};

struct StartupRuntimeConfig final
{
    bool enabled = false;
};

struct ProactiveRuntimeConfig final
{
    static constexpr int MinimumIdleMinutes = 1;
    static constexpr int MaximumIdleMinutes = 240;
    static constexpr int MinimumCooldownMinutes = 1;
    static constexpr int MaximumCooldownMinutes = 720;
    static constexpr int MinimumMaxPerDay = 1;
    static constexpr int MaximumMaxPerDay = 12;
    static constexpr int MinimumQuietHour = 0;
    static constexpr int MaximumQuietHour = 23;

    bool enabled = true;
    bool returnGreetingEnabled = true;
    bool voiceEnabled = false;
    int idleMinutes = 20;
    int cooldownMinutes = 90;
    int maxPerDay = 4;
    bool quietHoursEnabled = true;
    int quietStartHour = 23;
    int quietEndHour = 8;

    void Validate() noexcept;
};

struct ReminderRuntimeConfig final
{
    bool voiceEnabled = false;
};

struct CompanionRoutineRuntimeConfig final
{
    static constexpr int MinutesPerDay = 24 * 60;
    static constexpr int MaximumFocusMinutes = 240;
    static constexpr int MaximumRestMinutes = 120;

    std::wstring mode = L"off";
    int workStartMinutes = 9 * 60;
    int studyStartMinutes = 19 * 60;
    int restStartMinutes = 22 * 60;
    std::wstring focusState = L"work";
    int focusMinutes = 25;
    int restMinutes = 5;

    [[nodiscard]] bool HasDistinctDailyStarts() const noexcept;
    void Validate() noexcept;
    [[nodiscard]] bool operator==(const CompanionRoutineRuntimeConfig&) const = default;
};

struct LoopMotionRuntimeConfig final
{
    static constexpr float MinimumHorizontalAmplitudeRatio = 0.0f;
    static constexpr float MaximumHorizontalAmplitudeRatio = 0.05f;
    static constexpr float MinimumVerticalAmplitudeRatio = 0.0f;
    static constexpr float MaximumVerticalAmplitudeRatio = 0.025f;
    static constexpr float MinimumScaleAmplitude = 0.0f;
    static constexpr float MaximumScaleAmplitude = 0.05f;
    static constexpr float MinimumPeriodSeconds = 0.25f;
    static constexpr float MaximumPeriodSeconds = 20.0f;

    float horizontalAmplitudeRatio = 0.0f;
    float verticalAmplitudeRatio = 0.0f;
    float scaleAmplitude = 0.0f;
    float periodSeconds = 1.0f;
};

struct ReactingMotionRuntimeConfig final
{
    static constexpr float MinimumLiftRatio = 0.0f;
    static constexpr float MaximumLiftRatio = 0.05f;
    static constexpr float MinimumScaleAmplitude = 0.0f;
    static constexpr float MaximumScaleAmplitude = 0.15f;
    static constexpr float MinimumDurationSeconds = 0.1f;
    static constexpr float MaximumDurationSeconds = 5.0f;

    float liftRatio = 0.008f;
    float scaleAmplitude = 0.035f;
    float durationSeconds = 0.9f;
};

struct MotionRuntimeConfig final
{
    LoopMotionRuntimeConfig idle{0.002f, 0.0015f, 0.0025f, 3.2f};
    LoopMotionRuntimeConfig thinking{0.004f, 0.001f, 0.0015f, 4.0f};
    ReactingMotionRuntimeConfig reacting;

    void Validate() noexcept;
};

struct CharacterLifeRuntimeConfig final
{
    static constexpr float DefaultBreathStrength = 1.0f;
    static constexpr float DefaultBreathMinPeriodSeconds = 4.2f;
    static constexpr float DefaultBreathMaxPeriodSeconds = 5.8f;
    static constexpr float DefaultIdleMicroStrength = 1.0f;
    static constexpr float DefaultIdleMinIntervalSeconds = 9.0f;
    static constexpr float DefaultIdleMaxIntervalSeconds = 18.0f;
    static constexpr float MinimumStrength = 0.0f;
    static constexpr float MaximumStrength = 2.0f;
    static constexpr float MinimumBreathPeriodSeconds = 2.0f;
    static constexpr float MaximumBreathPeriodSeconds = 12.0f;
    static constexpr float MinimumIdleIntervalSeconds = 3.0f;
    static constexpr float MaximumIdleIntervalSeconds = 60.0f;

    bool enabled = true;
    float breathStrength = DefaultBreathStrength;
    float breathMinPeriodSeconds = DefaultBreathMinPeriodSeconds;
    float breathMaxPeriodSeconds = DefaultBreathMaxPeriodSeconds;
    float idleMicroStrength = DefaultIdleMicroStrength;
    float idleMinIntervalSeconds = DefaultIdleMinIntervalSeconds;
    float idleMaxIntervalSeconds = DefaultIdleMaxIntervalSeconds;

    void Validate() noexcept;
};

struct RoamRuntimeConfig final
{
    static constexpr int DefaultWalkFrameDurationMs = 120;
    static constexpr float DefaultSpeedMinDipPerSecond = 75.0f;
    static constexpr float DefaultSpeedMaxDipPerSecond = 95.0f;

    int walkFrameDurationMs = DefaultWalkFrameDurationMs;
    float speedMinDipPerSecond = DefaultSpeedMinDipPerSecond;
    float speedMaxDipPerSecond = DefaultSpeedMaxDipPerSecond;

    void Validate() noexcept;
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
        LR"(runtime\tts\voices\xiaomian\clone_2.wav)";
    std::wstring referenceText = DefaultReferenceText;
};

struct VoiceRuntimeConfig final
{
    static constexpr wchar_t DefaultEngine[] = L"Qwen3-TTS";
    static constexpr wchar_t DefaultCustomVoiceSpeaker[] = L"Serena";
    static constexpr float MinimumVolume = 0.0f;
    static constexpr float MaximumVolume = 1.5f;
    static constexpr float DefaultVolume = 1.0f;
    static constexpr float MinimumPlaybackRate = 0.75f;
    static constexpr float MaximumPlaybackRate = 1.25f;
    static constexpr float DefaultPlaybackRate = 1.0f;
    static constexpr float MinimumPitchSemitones = -4.0f;
    static constexpr float MaximumPitchSemitones = 4.0f;
    static constexpr float DefaultPitchSemitones = 0.0f;
    static constexpr float MinimumTemperature = 0.1f;
    static constexpr float MaximumTemperature = 2.0f;
    static constexpr float DefaultTemperature = 0.9f;
    static constexpr int MinimumTopK = 1;
    static constexpr int MaximumTopK = 200;
    static constexpr int DefaultTopK = 50;
    static constexpr float MinimumTopP = 0.05f;
    static constexpr float MaximumTopP = 1.0f;
    static constexpr float DefaultTopP = 1.0f;
    static constexpr float MinimumRepetitionPenalty = 0.8f;
    static constexpr float MaximumRepetitionPenalty = 1.5f;
    static constexpr float DefaultRepetitionPenalty = 1.05f;
    static constexpr float MinimumSubtalkerTemperature = 0.1f;
    static constexpr float MaximumSubtalkerTemperature = 2.0f;
    static constexpr float DefaultSubtalkerTemperature = 0.9f;
    static constexpr int MinimumSubtalkerTopK = 1;
    static constexpr int MaximumSubtalkerTopK = 200;
    static constexpr int DefaultSubtalkerTopK = 50;
    static constexpr float MinimumSubtalkerTopP = 0.05f;
    static constexpr float MaximumSubtalkerTopP = 1.0f;
    static constexpr float DefaultSubtalkerTopP = 1.0f;
    static constexpr int MinimumCodecChunkFrames = 4;
    static constexpr int MaximumCodecChunkFrames = 24;
    static constexpr int DefaultCodecChunkFrames = 8;
    static constexpr int MinimumPlaybackPrebufferMs = 0;
    static constexpr int MaximumPlaybackPrebufferMs = 3000;
    static constexpr int DefaultPlaybackPrebufferMs = 0;
    static constexpr int MinimumSegmentationMinChars = 20;
    static constexpr int MaximumSegmentationMinChars = 200;
    static constexpr int DefaultSegmentationMinChars = 60;
    static constexpr int MinimumSegmentationTargetChars = 20;
    static constexpr int MaximumSegmentationTargetChars = 250;
    static constexpr int DefaultSegmentationTargetChars = 90;
    static constexpr int MinimumSegmentationSoftMaxChars = 20;
    static constexpr int MaximumSegmentationSoftMaxChars = 300;
    static constexpr int DefaultSegmentationSoftMaxChars = 120;
    static constexpr int MinimumSegmentationTailMergeMaxChars = 20;
    static constexpr int MaximumSegmentationTailMergeMaxChars = 400;
    static constexpr int DefaultSegmentationTailMergeMaxChars = 140;
    static constexpr std::int64_t DefaultSeed = 1234;

    [[nodiscard]] static constexpr bool AreSegmentationSettingsValid(
        int minChars,
        int targetChars,
        int softMaxChars,
        int tailMergeMaxChars) noexcept
    {
        return minChars >= MinimumSegmentationMinChars
            && minChars <= MaximumSegmentationMinChars
            && targetChars >= MinimumSegmentationTargetChars
            && targetChars <= MaximumSegmentationTargetChars
            && softMaxChars >= MinimumSegmentationSoftMaxChars
            && softMaxChars <= MaximumSegmentationSoftMaxChars
            && tailMergeMaxChars >= MinimumSegmentationTailMergeMaxChars
            && tailMergeMaxChars <= MaximumSegmentationTailMergeMaxChars
            && minChars <= targetChars
            && targetChars <= softMaxChars
            && softMaxChars <= tailMergeMaxChars;
    }

    enum class SeedMode
    {
        Fixed,
        Random,
    };

    bool enabled = true;
    std::wstring engine = DefaultEngine;
    std::filesystem::path modelsRoot = LR"(runtime\tts\models)";
    // Empty on new installs; the user selects a complete, externally owned model.
    std::filesystem::path modelDir;
    std::filesystem::path benchmarkDir = LR"(runtime\tts\benchmark)";
    VoiceProfile voiceProfile;
    std::wstring customVoiceSpeaker = DefaultCustomVoiceSpeaker;
    std::wstring customVoiceInstruct;
    float volume = DefaultVolume;
    float playbackRate = DefaultPlaybackRate;
    float pitchSemitones = DefaultPitchSemitones;
    float temperature = DefaultTemperature;
    int topK = DefaultTopK;
    float topP = DefaultTopP;
    float repetitionPenalty = DefaultRepetitionPenalty;
    float subtalkerTemperature = DefaultSubtalkerTemperature;
    int subtalkerTopK = DefaultSubtalkerTopK;
    float subtalkerTopP = DefaultSubtalkerTopP;
    int codecChunkFrames = DefaultCodecChunkFrames;
    int playbackPrebufferMs = DefaultPlaybackPrebufferMs;
    int segmentationMinChars = DefaultSegmentationMinChars;
    int segmentationTargetChars = DefaultSegmentationTargetChars;
    int segmentationSoftMaxChars = DefaultSegmentationSoftMaxChars;
    int segmentationTailMergeMaxChars = DefaultSegmentationTailMergeMaxChars;
    SeedMode seedMode = SeedMode::Fixed;
    std::int64_t seed = DefaultSeed;
};

struct AIFriendsRuntimeConfig final
{
    static constexpr int CurrentSchemaVersion = 2;

    int schemaVersion = CurrentSchemaVersion;
    bool onboardingCompleted = false;
    CharacterTuningConfig character;
    DesktopRuntimeConfig desktop;
    DisplayRuntimeConfig display;
    StartupRuntimeConfig startup;
    MotionRuntimeConfig motion;
    CharacterLifeRuntimeConfig life;
    RoamRuntimeConfig roam;
    DialogueRuntimeConfig dialogue;
    ProactiveRuntimeConfig proactive;
    ReminderRuntimeConfig reminder;
    CompanionRoutineRuntimeConfig companionRoutine;
    VoiceRuntimeConfig voice;

    [[nodiscard]] static AIFriendsRuntimeConfig BuiltInDefaults() noexcept;
    [[nodiscard]] static AIFriendsRuntimeConfig StartupDefaults();
    void Validate() noexcept;
};
