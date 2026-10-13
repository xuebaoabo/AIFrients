#include "tuning/RuntimeTuningConfig.h"
#include "character/DesktopLifeCatalog.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>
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

void MotionRuntimeConfig::Validate() noexcept
{
    const auto clampFinite = [](float value, float fallback, float minimum, float maximum)
    {
        return std::clamp(std::isfinite(value) ? value : fallback, minimum, maximum);
    };
    const MotionRuntimeConfig defaults;
    const auto validateLoop = [&clampFinite](
        LoopMotionRuntimeConfig& value,
        const LoopMotionRuntimeConfig& fallback)
    {
        value.horizontalAmplitudeRatio = clampFinite(
            value.horizontalAmplitudeRatio,
            fallback.horizontalAmplitudeRatio,
            LoopMotionRuntimeConfig::MinimumHorizontalAmplitudeRatio,
            LoopMotionRuntimeConfig::MaximumHorizontalAmplitudeRatio);
        value.verticalAmplitudeRatio = clampFinite(
            value.verticalAmplitudeRatio,
            fallback.verticalAmplitudeRatio,
            LoopMotionRuntimeConfig::MinimumVerticalAmplitudeRatio,
            LoopMotionRuntimeConfig::MaximumVerticalAmplitudeRatio);
        value.scaleAmplitude = clampFinite(
            value.scaleAmplitude,
            fallback.scaleAmplitude,
            LoopMotionRuntimeConfig::MinimumScaleAmplitude,
            LoopMotionRuntimeConfig::MaximumScaleAmplitude);
        value.periodSeconds = clampFinite(
            value.periodSeconds,
            fallback.periodSeconds,
            LoopMotionRuntimeConfig::MinimumPeriodSeconds,
            LoopMotionRuntimeConfig::MaximumPeriodSeconds);
    };
    validateLoop(idle, defaults.idle);
    validateLoop(thinking, defaults.thinking);
    reacting.liftRatio = clampFinite(
        reacting.liftRatio,
        defaults.reacting.liftRatio,
        ReactingMotionRuntimeConfig::MinimumLiftRatio,
        ReactingMotionRuntimeConfig::MaximumLiftRatio);
    reacting.scaleAmplitude = clampFinite(
        reacting.scaleAmplitude,
        defaults.reacting.scaleAmplitude,
        ReactingMotionRuntimeConfig::MinimumScaleAmplitude,
        ReactingMotionRuntimeConfig::MaximumScaleAmplitude);
    reacting.durationSeconds = clampFinite(
        reacting.durationSeconds,
        defaults.reacting.durationSeconds,
        ReactingMotionRuntimeConfig::MinimumDurationSeconds,
        ReactingMotionRuntimeConfig::MaximumDurationSeconds);
}

void CharacterLifeRuntimeConfig::Validate() noexcept
{
    const auto clampFinite = [](float value, float fallback, float minimum, float maximum)
    {
        return std::clamp(std::isfinite(value) ? value : fallback, minimum, maximum);
    };
    breathStrength = clampFinite(
        breathStrength,
        DefaultBreathStrength,
        MinimumStrength,
        MaximumStrength);
    breathMinPeriodSeconds = clampFinite(
        breathMinPeriodSeconds,
        DefaultBreathMinPeriodSeconds,
        MinimumBreathPeriodSeconds,
        MaximumBreathPeriodSeconds);
    breathMaxPeriodSeconds = clampFinite(
        breathMaxPeriodSeconds,
        DefaultBreathMaxPeriodSeconds,
        MinimumBreathPeriodSeconds,
        MaximumBreathPeriodSeconds);
    if (breathMinPeriodSeconds > breathMaxPeriodSeconds)
    {
        breathMinPeriodSeconds = DefaultBreathMinPeriodSeconds;
        breathMaxPeriodSeconds = DefaultBreathMaxPeriodSeconds;
    }
    idleMicroStrength = clampFinite(
        idleMicroStrength,
        DefaultIdleMicroStrength,
        MinimumStrength,
        MaximumStrength);
    idleMinIntervalSeconds = clampFinite(
        idleMinIntervalSeconds,
        DefaultIdleMinIntervalSeconds,
        MinimumIdleIntervalSeconds,
        MaximumIdleIntervalSeconds);
    idleMaxIntervalSeconds = clampFinite(
        idleMaxIntervalSeconds,
        DefaultIdleMaxIntervalSeconds,
        MinimumIdleIntervalSeconds,
        MaximumIdleIntervalSeconds);
    if (idleMinIntervalSeconds > idleMaxIntervalSeconds)
    {
        idleMinIntervalSeconds = DefaultIdleMinIntervalSeconds;
        idleMaxIntervalSeconds = DefaultIdleMaxIntervalSeconds;
    }
}

void RoamRuntimeConfig::Validate() noexcept
{
    if (walkFrameDurationMs <= 0)
        walkFrameDurationMs = DefaultWalkFrameDurationMs;
    if (!std::isfinite(speedMinDipPerSecond)
        || speedMinDipPerSecond <= 0.0f)
    {
        speedMinDipPerSecond = DefaultSpeedMinDipPerSecond;
    }
    if (!std::isfinite(speedMaxDipPerSecond)
        || speedMaxDipPerSecond <= 0.0f)
    {
        speedMaxDipPerSecond = DefaultSpeedMaxDipPerSecond;
    }
    if (speedMinDipPerSecond > speedMaxDipPerSecond)
    {
        speedMinDipPerSecond = DefaultSpeedMinDipPerSecond;
        speedMaxDipPerSecond = DefaultSpeedMaxDipPerSecond;
    }
}

void ProactiveRuntimeConfig::Validate() noexcept
{
    idleMinutes = std::clamp(
        idleMinutes,
        MinimumIdleMinutes,
        MaximumIdleMinutes);
    cooldownMinutes = std::clamp(
        cooldownMinutes,
        MinimumCooldownMinutes,
        MaximumCooldownMinutes);
    maxPerDay = std::clamp(
        maxPerDay,
        MinimumMaxPerDay,
        MaximumMaxPerDay);
    quietStartHour = std::clamp(
        quietStartHour,
        MinimumQuietHour,
        MaximumQuietHour);
    quietEndHour = std::clamp(
        quietEndHour,
        MinimumQuietHour,
        MaximumQuietHour);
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
        config.dialogue.ollama.endpoint = endpoint;
    }
    if (!model.empty())
    {
        config.dialogue.ollama.model = model;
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

bool DesktopRuntimeConfig::IsRealisticScene() const noexcept
{
    return sceneId == RealisticReadingSceneId || sceneId == RealisticSofaSceneId
        || sceneId == RealisticSofaCloseSceneId || sceneId == RealisticXiaomianSofaSceneId;
}

bool DesktopRuntimeConfig::IsVideoScene() const noexcept
{
    return IsDesktopVideoScene(sceneId);
}

bool DesktopRuntimeConfig::IsCloseSofaScene() const noexcept
{
    return sceneId == RealisticSofaCloseSceneId || UsesSeatedSofaGreeting(sceneId);
}

void DesktopRuntimeConfig::Validate() noexcept
{
    if (sceneId != StaticSceneId && !IsVideoScene())
        sceneId = StaticSceneId;
}

void AIFriendsRuntimeConfig::Validate() noexcept
{
    switch (display.mode)
    {
    case DisplayMode::Floating:
    case DisplayMode::Desktop:
        break;
    default:
        display.mode = DisplayMode::Floating;
        break;
    }
    character.Validate();
    desktop.Validate();
    motion.Validate();
    life.Validate();
    roam.Validate();
    proactive.Validate();
    companionRoutine.Validate();
    if (dialogue.ollama.endpoint.empty())
    {
        dialogue.ollama.endpoint =
            DialogueRuntimeConfig::OllamaConfig::DefaultEndpoint;
    }
    if (dialogue.ollama.model.empty())
    {
        dialogue.ollama.model =
            DialogueRuntimeConfig::OllamaConfig::DefaultModel;
    }
    if (dialogue.deepSeek.model.empty())
    {
        dialogue.deepSeek.model =
            DialogueRuntimeConfig::DeepSeekConfig::DefaultModel;
    }
    if (voice.engine.empty())
    {
        voice.engine = VoiceRuntimeConfig::DefaultEngine;
    }
    if (voice.modelsRoot.empty())
    {
        voice.modelsRoot = LR"(runtime\tts\models)";
    }
    if (voice.benchmarkDir.empty())
    {
        voice.benchmarkDir = LR"(runtime\tts\benchmark)";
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
    if (voice.customVoiceSpeaker.empty())
    {
        voice.customVoiceSpeaker = VoiceRuntimeConfig::DefaultCustomVoiceSpeaker;
    }
    voice.volume = std::clamp(
        std::isfinite(voice.volume) ? voice.volume : VoiceRuntimeConfig::DefaultVolume,
        VoiceRuntimeConfig::MinimumVolume,
        VoiceRuntimeConfig::MaximumVolume);
    voice.playbackRate = std::clamp(
        std::isfinite(voice.playbackRate)
            ? voice.playbackRate
            : VoiceRuntimeConfig::DefaultPlaybackRate,
        VoiceRuntimeConfig::MinimumPlaybackRate,
        VoiceRuntimeConfig::MaximumPlaybackRate);
    voice.pitchSemitones = std::clamp(
        std::isfinite(voice.pitchSemitones)
            ? voice.pitchSemitones
            : VoiceRuntimeConfig::DefaultPitchSemitones,
        VoiceRuntimeConfig::MinimumPitchSemitones,
        VoiceRuntimeConfig::MaximumPitchSemitones);
    voice.temperature = std::clamp(
        std::isfinite(voice.temperature)
            ? voice.temperature
            : VoiceRuntimeConfig::DefaultTemperature,
        VoiceRuntimeConfig::MinimumTemperature,
        VoiceRuntimeConfig::MaximumTemperature);
    voice.topK = std::clamp(
        voice.topK,
        VoiceRuntimeConfig::MinimumTopK,
        VoiceRuntimeConfig::MaximumTopK);
    voice.topP = std::clamp(
        std::isfinite(voice.topP) ? voice.topP : VoiceRuntimeConfig::DefaultTopP,
        VoiceRuntimeConfig::MinimumTopP,
        VoiceRuntimeConfig::MaximumTopP);
    voice.repetitionPenalty = std::clamp(
        std::isfinite(voice.repetitionPenalty)
            ? voice.repetitionPenalty
            : VoiceRuntimeConfig::DefaultRepetitionPenalty,
        VoiceRuntimeConfig::MinimumRepetitionPenalty,
        VoiceRuntimeConfig::MaximumRepetitionPenalty);
    voice.subtalkerTemperature = std::clamp(
        std::isfinite(voice.subtalkerTemperature)
            ? voice.subtalkerTemperature
            : VoiceRuntimeConfig::DefaultSubtalkerTemperature,
        VoiceRuntimeConfig::MinimumSubtalkerTemperature,
        VoiceRuntimeConfig::MaximumSubtalkerTemperature);
    voice.subtalkerTopK = std::clamp(
        voice.subtalkerTopK,
        VoiceRuntimeConfig::MinimumSubtalkerTopK,
        VoiceRuntimeConfig::MaximumSubtalkerTopK);
    voice.subtalkerTopP = std::clamp(
        std::isfinite(voice.subtalkerTopP)
            ? voice.subtalkerTopP
            : VoiceRuntimeConfig::DefaultSubtalkerTopP,
        VoiceRuntimeConfig::MinimumSubtalkerTopP,
        VoiceRuntimeConfig::MaximumSubtalkerTopP);
    voice.codecChunkFrames = std::clamp(
        voice.codecChunkFrames,
        VoiceRuntimeConfig::MinimumCodecChunkFrames,
        VoiceRuntimeConfig::MaximumCodecChunkFrames);
    voice.playbackPrebufferMs = std::clamp(
        voice.playbackPrebufferMs,
        VoiceRuntimeConfig::MinimumPlaybackPrebufferMs,
        VoiceRuntimeConfig::MaximumPlaybackPrebufferMs);
    if (!VoiceRuntimeConfig::AreSegmentationSettingsValid(
            voice.segmentationMinChars,
            voice.segmentationTargetChars,
            voice.segmentationSoftMaxChars,
            voice.segmentationTailMergeMaxChars))
    {
        voice.segmentationMinChars =
            VoiceRuntimeConfig::DefaultSegmentationMinChars;
        voice.segmentationTargetChars =
            VoiceRuntimeConfig::DefaultSegmentationTargetChars;
        voice.segmentationSoftMaxChars =
            VoiceRuntimeConfig::DefaultSegmentationSoftMaxChars;
        voice.segmentationTailMergeMaxChars =
            VoiceRuntimeConfig::DefaultSegmentationTailMergeMaxChars;
    }
    if (voice.seed < 0)
    {
        voice.seed = VoiceRuntimeConfig::DefaultSeed;
    }
}

bool CompanionRoutineRuntimeConfig::HasDistinctDailyStarts() const noexcept
{
    return workStartMinutes != studyStartMinutes
        && workStartMinutes != restStartMinutes
        && studyStartMinutes != restStartMinutes;
}

void CompanionRoutineRuntimeConfig::Validate() noexcept
{
    if (mode != L"off" && mode != L"daily" && mode != L"cycle") mode = L"off";
    if (focusState != L"work" && focusState != L"study") focusState = L"work";
    const CompanionRoutineRuntimeConfig defaults;
    const auto validTime = [](int minutes)
    { return minutes >= 0 && minutes < MinutesPerDay; };
    if (!validTime(workStartMinutes)) workStartMinutes = defaults.workStartMinutes;
    if (!validTime(studyStartMinutes)) studyStartMinutes = defaults.studyStartMinutes;
    if (!validTime(restStartMinutes)) restStartMinutes = defaults.restStartMinutes;
    if (!HasDistinctDailyStarts())
    {
        workStartMinutes = defaults.workStartMinutes;
        studyStartMinutes = defaults.studyStartMinutes;
        restStartMinutes = defaults.restStartMinutes;
    }
    focusMinutes = std::clamp(focusMinutes, 1, MaximumFocusMinutes);
    restMinutes = std::clamp(restMinutes, 1, MaximumRestMinutes);
}
