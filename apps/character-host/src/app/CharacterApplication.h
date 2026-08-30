#pragma once

#include "character/CharacterDefinition.h"
#include "character/CharacterExpression.h"
#include "character/CharacterRuntime.h"
#include "chat/ConversationCoordinator.h"
#include "platform/windows/ChatWindow.h"
#include "platform/windows/CharacterWindow.h"
#include "platform/windows/CharacterTuningWindow.h"
#include "presentation/PresentationController.h"
#include "renderer/CharacterRenderer.h"
#include "renderer/SceneRenderer.h"
#include "tts/TtsCoordinator.h"
#include "tuning/RuntimeModelDiscovery.h"
#include "tuning/RuntimeTuningConfig.h"

#include <Windows.h>

#include <exception>
#include <filesystem>
#include <optional>

class CharacterApplication final
{
public:
    CharacterApplication();
    ~CharacterApplication();

    int Run(HINSTANCE instance, int showCommand);

private:
    void RegisterGlobalHotKeys() noexcept;
    void UnregisterGlobalHotKeys() noexcept;
    void HandleGlobalHotKey(int hotKeyId) noexcept;
    void HandleWindowKeyDown(unsigned int virtualKey) noexcept;
    void HandleDebugExpressionRequest(CharacterExpression expression) noexcept;
    void HandleUserMessageStarted() noexcept;
    void HandleAssistantReplyCompleted(CharacterExpression expression) noexcept;
    void HandleRuntimeTick() noexcept;
    void HandleRuntimeExpressionChanged(CharacterExpression expression);
    void HandleTuningPlacementChanged(
        const CharacterPlacementTuning& placement) noexcept;
    void HandlePreviewExpression(CharacterExpression expression) noexcept;
    void HandleDialogueChanged(const DialogueRuntimeConfig& dialogue) noexcept;
    void HandleVoiceChanged(const VoiceRuntimeConfig& voice) noexcept;
    void RefreshOllamaModels() noexcept;
    void RefreshTtsModels() noexcept;
    void ApplyVoiceModel() noexcept;
    void ResumeRuntimeExpression() noexcept;
    void SaveCharacterTuning() noexcept;
    void ReloadCharacterTuning() noexcept;
    void ResetCharacterTuning() noexcept;
    void HandleWindowResize(unsigned int widthPx, unsigned int heightPx) noexcept;
    void RenderCurrentPresentation();
    void HandleCallbackFailure() noexcept;
    [[nodiscard]] TtsWorkerStartOptions CreateTtsStartOptions(
        const VoiceRuntimeConfig& voice) const;

    CharacterDefinition characterDefinition_;
    CharacterRuntime characterRuntime_;
    AIFriendsRuntimeConfig runtimeConfig_;
    std::filesystem::path runtimeConfigPath_;
    std::filesystem::path legacyCharacterConfigPath_;
    PresentationController presentationController_;
    CharacterWindow characterWindow_;
    ChatWindow chatWindow_;
    CharacterTuningWindow tuningWindow_;
    CharacterRenderer renderer_;
    SceneRenderer sceneRenderer_;
    ConversationCoordinator conversationCoordinator_;
    TtsCoordinator ttsCoordinator_;
    RuntimeModelDiscovery modelDiscovery_;
    std::exception_ptr pendingException_;
    std::optional<CharacterExpression> previewExpressionOverride_;
    bool rendererInitialized_ = false;
    bool presentationToggleHotKeyRegistered_ = false;
    bool forceRestoreHotKeyRegistered_ = false;
    bool chatToggleHotKeyRegistered_ = false;
    bool tuningToggleHotKeyRegistered_ = false;
    bool presentationTransitionInProgress_ = false;
};
