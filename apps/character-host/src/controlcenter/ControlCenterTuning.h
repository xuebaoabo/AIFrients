#pragma once

#include "memory/MemoryJson.h"
#include "tts/TtsCoordinator.h"
#include "tts/TtsModelRegistry.h"
#include "tuning/RuntimeTuningConfig.h"

#include <string>
#include <string_view>
#include <vector>

struct ControlCenterTuningContext final
{
    std::filesystem::path installRoot;
    std::vector<std::wstring> ollamaModels;
    std::vector<std::wstring> deepSeekModels{
        DialogueRuntimeConfig::DeepSeekConfig::DefaultModel, L"deepseek-v4-pro"};
    std::vector<SupportedTtsModel> ttsModels;
    std::wstring modelError;
    bool modelsLoading = false;
    bool isolatedCharacterOnly = false;
    std::string optionField;
    std::size_t optionOffset = 0;
    bool hasDeepSeekKey = false;
    TtsRuntimeStatus voiceStatus = TtsRuntimeStatus::NotStarted;
    std::filesystem::path effectiveVoiceModel;
    std::filesystem::path savedVoiceModel;
    bool voiceModelChecking = false;
    bool selectedVoiceModelReady = false;
    bool voicePreviewRunning = false;
    std::wstring voiceSelectionDiagnostic;
    std::wstring voiceDiagnostic;
    PcmPlayer::Capabilities playbackCapabilities;
    std::vector<std::string> desktopLifeAvailableActions;
    std::wstring desktopLifeStatus;
    bool desktopLifePaused = false;
    bool desktopLifeActive = false;
    std::string currentCompanionState;
    bool companionSchedulePaused = false;
    std::wstring companionShortcutDiagnostic;
    std::wstring chibiEmotionStatus;
};

// Native presentation metadata is deliberately separate from the persisted
// runtime schema. Both rendering and edit validation use the same field table.
namespace ControlCenterTuning
{
[[nodiscard]] std::string Serialize(
    std::string_view page, const AIFriendsRuntimeConfig& config,
    const ControlCenterTuningContext& context);
void ApplyValues(
    std::string_view page, const MemoryJson::Value& values,
    AIFriendsRuntimeConfig& config, const ControlCenterTuningContext& context);
void ApplyCompanionRoutineValues(const MemoryJson::Value& values,
    CompanionRoutineRuntimeConfig& config);
void RestoreVoiceBaseline(VoiceRuntimeConfig& voice) noexcept;
}
