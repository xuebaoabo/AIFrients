#include "settings/ConsumerSettings.h"

#include <cmath>

namespace
{
constexpr float VoiceFloatComparisonTolerance = 0.0001f;

constexpr ProactiveRuntimeConfig MakeProactivePreset(
    int idleMinutes,
    int cooldownMinutes,
    int maxPerDay) noexcept
{
    ProactiveRuntimeConfig config;
    config.enabled = true;
    config.returnGreetingEnabled = true;
    config.voiceEnabled = false;
    config.idleMinutes = idleMinutes;
    config.cooldownMinutes = cooldownMinutes;
    config.maxPerDay = maxPerDay;
    config.quietHoursEnabled = true;
    config.quietStartHour = 23;
    config.quietEndHour = 8;
    return config;
}

constexpr ProactiveRuntimeConfig QuietProactivePreset =
    MakeProactivePreset(45, 240, 2);
constexpr ProactiveRuntimeConfig NormalProactivePreset =
    MakeProactivePreset(20, 90, 4);
constexpr ProactiveRuntimeConfig ActiveProactivePreset =
    MakeProactivePreset(10, 45, 8);

bool NearlyEqual(float left, float right) noexcept
{
    // This absorbs float round-trip noise while remaining well below persisted UI increments.
    return std::fabs(left - right) <= VoiceFloatComparisonTolerance;
}

bool MatchesDefaultVoice(const VoiceRuntimeConfig& voice)
{
    const auto matches = [&voice](const VoiceRuntimeConfig& defaults)
    {
        return voice.engine == defaults.engine
            && voice.benchmarkDir == defaults.benchmarkDir
            && voice.voiceProfile.id == defaults.voiceProfile.id
            && voice.voiceProfile.displayName == defaults.voiceProfile.displayName
            && voice.voiceProfile.referenceWav == defaults.voiceProfile.referenceWav
            && voice.voiceProfile.referenceText == defaults.voiceProfile.referenceText
            && voice.customVoiceSpeaker == defaults.customVoiceSpeaker
            && voice.customVoiceInstruct == defaults.customVoiceInstruct
            && NearlyEqual(voice.volume, defaults.volume)
            && NearlyEqual(voice.playbackRate, defaults.playbackRate)
            && NearlyEqual(voice.pitchSemitones, defaults.pitchSemitones)
            && NearlyEqual(voice.temperature, defaults.temperature)
            && voice.topK == defaults.topK
            && NearlyEqual(voice.topP, defaults.topP)
            && NearlyEqual(voice.repetitionPenalty, defaults.repetitionPenalty)
            && NearlyEqual(
                voice.subtalkerTemperature,
                defaults.subtalkerTemperature)
            && voice.subtalkerTopK == defaults.subtalkerTopK
            && NearlyEqual(voice.subtalkerTopP, defaults.subtalkerTopP)
            && voice.codecChunkFrames == defaults.codecChunkFrames
            && voice.playbackPrebufferMs == defaults.playbackPrebufferMs
            && voice.segmentationMinChars == defaults.segmentationMinChars
            && voice.segmentationTargetChars == defaults.segmentationTargetChars
            && voice.segmentationSoftMaxChars == defaults.segmentationSoftMaxChars
            && voice.segmentationTailMergeMaxChars
                == defaults.segmentationTailMergeMaxChars
            && voice.seedMode == defaults.seedMode
            && voice.seed == defaults.seed;
    };

    const VoiceRuntimeConfig defaults;
    if (matches(defaults))
    {
        return true;
    }

    VoiceRuntimeConfig legacyDefaults = defaults;
    legacyDefaults.modelsRoot = LR"(C:\AI\Qwen3-TTS\models)";
    legacyDefaults.modelDir =
        LR"(C:\AI\Qwen3-TTS\models\Qwen3-TTS-12Hz-1.7B-Base)";
    legacyDefaults.benchmarkDir = LR"(C:\AI\Qwen3-TTS\benchmark)";
    legacyDefaults.voiceProfile.referenceWav =
        LR"(C:\AI\Qwen3-TTS\benchmark\clone_2.wav)";
    return matches(legacyDefaults);
}

bool MatchesProactivePreset(
    const ProactiveRuntimeConfig& config,
    const ProactiveRuntimeConfig& preset) noexcept
{
    return config.enabled == preset.enabled
        && config.returnGreetingEnabled == preset.returnGreetingEnabled
        && config.voiceEnabled == preset.voiceEnabled
        && config.idleMinutes == preset.idleMinutes
        && config.cooldownMinutes == preset.cooldownMinutes
        && config.maxPerDay == preset.maxPerDay
        && config.quietHoursEnabled == preset.quietHoursEnabled
        && config.quietStartHour == preset.quietStartHour
        && config.quietEndHour == preset.quietEndHour;
}
}

ConsumerSettings ConsumerSettingsMapper::Read(
    const AIFriendsRuntimeConfig& config)
{
    return {
        ReadAiMode(config),
        ReadVoiceMode(config),
        ReadProactiveLevel(config),
        ReadDisplayMode(config),
        ReadStartupMode(config),
        ReadFloatingAlwaysOnTop(config),
    };
}

void ConsumerSettingsMapper::Apply(
    const ConsumerSettings& settings,
    AIFriendsRuntimeConfig& config)
{
    ApplyAiMode(settings.aiMode, config);
    ApplyVoiceMode(settings.voiceMode, config);
    ApplyProactiveLevel(settings.proactiveLevel, config);
    ApplyDisplayMode(settings.displayMode, config);
    ApplyStartupMode(settings.startupMode, config);
    ApplyFloatingAlwaysOnTop(settings.floatingAlwaysOnTop, config);
}

ConsumerAiMode ConsumerSettingsMapper::ReadAiMode(
    const AIFriendsRuntimeConfig& config) noexcept
{
    return config.dialogue.provider == ChatProvider::DeepSeek
        ? ConsumerAiMode::Byok
        : ConsumerAiMode::Local;
}

void ConsumerSettingsMapper::ApplyAiMode(
    ConsumerAiMode mode,
    AIFriendsRuntimeConfig& config) noexcept
{
    switch (mode)
    {
    case ConsumerAiMode::Local:
        config.dialogue.provider = ChatProvider::Ollama;
        break;
    case ConsumerAiMode::Byok:
        config.dialogue.provider = ChatProvider::DeepSeek;
        break;
    }
}

ConsumerVoiceMode ConsumerSettingsMapper::ReadVoiceMode(
    const AIFriendsRuntimeConfig& config)
{
    if (!config.voice.enabled)
    {
        return ConsumerVoiceMode::Off;
    }
    return MatchesDefaultVoice(config.voice)
        ? ConsumerVoiceMode::Default
        : ConsumerVoiceMode::Custom;
}

void ConsumerSettingsMapper::ApplyVoiceMode(
    ConsumerVoiceMode mode,
    AIFriendsRuntimeConfig& config)
{
    switch (mode)
    {
    case ConsumerVoiceMode::Off:
        config.voice.enabled = false;
        break;
    case ConsumerVoiceMode::Default:
    {
        const auto modelDir = config.voice.modelDir;
        const auto modelsRoot = config.voice.modelsRoot;
        config.voice = VoiceRuntimeConfig{};
        config.voice.modelDir = modelDir;
        config.voice.modelsRoot = modelsRoot;
        break;
    }
    case ConsumerVoiceMode::Custom:
        config.voice.enabled = true;
        break;
    }
}

ConsumerProactiveLevel ConsumerSettingsMapper::ReadProactiveLevel(
    const AIFriendsRuntimeConfig& config) noexcept
{
    if (MatchesProactivePreset(config.proactive, QuietProactivePreset))
    {
        return ConsumerProactiveLevel::Quiet;
    }
    if (MatchesProactivePreset(config.proactive, NormalProactivePreset))
    {
        return ConsumerProactiveLevel::Normal;
    }
    if (MatchesProactivePreset(config.proactive, ActiveProactivePreset))
    {
        return ConsumerProactiveLevel::Active;
    }
    return ConsumerProactiveLevel::Custom;
}

void ConsumerSettingsMapper::ApplyProactiveLevel(
    ConsumerProactiveLevel level,
    AIFriendsRuntimeConfig& config) noexcept
{
    switch (level)
    {
    case ConsumerProactiveLevel::Quiet:
        config.proactive = QuietProactivePreset;
        break;
    case ConsumerProactiveLevel::Normal:
        config.proactive = NormalProactivePreset;
        break;
    case ConsumerProactiveLevel::Active:
        config.proactive = ActiveProactivePreset;
        break;
    case ConsumerProactiveLevel::Custom:
        break;
    }
}

ConsumerDisplayMode ConsumerSettingsMapper::ReadDisplayMode(
    const AIFriendsRuntimeConfig& config) noexcept
{
    return config.display.mode == DisplayMode::Desktop
        ? ConsumerDisplayMode::Desktop
        : ConsumerDisplayMode::Floating;
}

void ConsumerSettingsMapper::ApplyDisplayMode(
    ConsumerDisplayMode mode,
    AIFriendsRuntimeConfig& config) noexcept
{
    config.display.mode = mode == ConsumerDisplayMode::Desktop
        ? DisplayMode::Desktop
        : DisplayMode::Floating;
}

bool ConsumerSettingsMapper::ReadFloatingAlwaysOnTop(
    const AIFriendsRuntimeConfig& config) noexcept
{
    return config.display.floatingAlwaysOnTop;
}

void ConsumerSettingsMapper::ApplyFloatingAlwaysOnTop(
    bool enabled,
    AIFriendsRuntimeConfig& config) noexcept
{
    config.display.floatingAlwaysOnTop = enabled;
}

ConsumerStartupMode ConsumerSettingsMapper::ReadStartupMode(
    const AIFriendsRuntimeConfig& config) noexcept
{
    return config.startup.enabled
        ? ConsumerStartupMode::Enabled
        : ConsumerStartupMode::Disabled;
}

void ConsumerSettingsMapper::ApplyStartupMode(
    ConsumerStartupMode mode,
    AIFriendsRuntimeConfig& config) noexcept
{
    config.startup.enabled = mode == ConsumerStartupMode::Enabled;
}
