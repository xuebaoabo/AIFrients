#pragma once

#include "character/CharacterActionController.h"
#include "character/CharacterAssetAnimator.h"
#include "character/CharacterAutoSceneController.h"
#include "character/CompanionRoutineController.h"
#include "character/CompanionMomentController.h"
#include "character/RestCompanionController.h"
#include "character/FocusRestFlowController.h"
#include "character/CharacterPresentationStyle.h"
#include "platform/windows/RestCompanionWindow.h"
#include "character/CharacterBlinkAnimator.h"
#include "character/CharacterDefinition.h"
#include "character/CharacterResourceInspection.h"
#include "character/CharacterResourceSelection.h"
#include "character/DesktopLifeController.h"
#include "character/CharacterExpression.h"
#include "character/CharacterInteractionController.h"
#include "character/CharacterLifeAnimator.h"
#include "character/CharacterRoamController.h"
#include "character/CharacterRuntime.h"
#include "character/CharacterSpeechExpression.h"
#include "character/CharacterVisualController.h"
#include "character/ChibiEmotionPreviewController.h"
#include "chat/ConversationCoordinator.h"
#include "controlcenter/ControlCenterIpcServer.h"
#include "controlcenter/ControlCenterManagement.h"
#include "controlcenter/ControlCenterTuning.h"
#include "data/UserDataManager.h"
#include "diagnostics/DiagnosticSupportBundle.h"
#include "diagnostics/LocalProductEvents.h"
#include "platform/windows/ApplicationPaths.h"
#include "platform/windows/IsolatedSessionOptions.h"
#include "platform/windows/ChatWindow.h"
#include "platform/windows/FloatingMenuWindow.h"
#include "platform/windows/ChibiEmotionWindow.h"
#include "platform/windows/CharacterResourcesWindow.h"
#include "platform/windows/ReminderWindow.h"
#include "platform/windows/ReminderToastWindow.h"
#include "platform/windows/FocusWindow.h"
#include "platform/windows/LanguagePracticeWindow.h"
#include "practice/PracticeReviewStore.h"
#include "platform/windows/MemoWindow.h"
#include "platform/windows/ProjectSpaceWindow.h"
#include "platform/windows/LocalPlanWindow.h"
#include "platform/windows/RestrictedSkillPackagesWindow.h"
#include "platform/windows/ProductivityWorkspace.h"
#include "todo/TodoService.h"
#include "platform/windows/CharacterWindow.h"
#include "platform/windows/FirstRunWindow.h"
#include "platform/windows/ReplyBubbleWindow.h"
#include "platform/windows/TrayIcon.h"
#include "presentation/PresentationController.h"
#include "proactive/ProactiveCompanionService.h"
#include "proactive/ProactiveCompanionStateStore.h"
#include "recovery/StartupRecoveryManager.h"
#include "renderer/CharacterRenderer.h"
#include "renderer/SceneRenderer.h"
#include "platform/windows/DesktopLifeWindow.h"
#include "tts/TtsCoordinator.h"
#include "tuning/RuntimeModelDiscovery.h"
#include "tuning/RuntimeTuningConfig.h"

#include <Windows.h>

#include <exception>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>

class CharacterApplication final
{
public:
    CharacterApplication();
    ~CharacterApplication();

    int Run(HINSTANCE instance, int showCommand, const HostLaunchOptions& options = {},
        const std::optional<std::filesystem::path>& ordinaryDataRoot = {});

private:
    void RunIsolatedResourceCheck();
    void RunIsolatedDisplayCheck();
    static LRESULT CALLBACK ControlCenterSubclassProcedure(
        HWND window, UINT message, WPARAM wParam, LPARAM lParam,
        UINT_PTR subclassId, DWORD_PTR referenceData);
    static LRESULT CALLBACK DesktopLifeLifecycleProcedure(HWND window, UINT message,
        WPARAM wParam, LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData);
    void InitializeIsolatedCharacterSettings();
    [[nodiscard]] std::string HandleIsolatedCharacterSettingsCommand(std::string_view method, const MemoryJson::Value& parameters);
    void StartControlCenterIpc() noexcept;
    void StopControlCenterIpc() noexcept;
    void OpenControlCenter(std::wstring_view page) noexcept;
    [[nodiscard]] std::string HandleControlCenterCommand(
        std::string_view method, const MemoryJson::Value& parameters);
    [[nodiscard]] std::string HandleCompanionBoundaryCommand(
        std::string_view method, const MemoryJson::Value& parameters);
    void ApplyCompanionBoundary(const CompanionBoundaryOperation& operation);
    void ApplyControlCenterTuning(
        std::string_view page, const AIFriendsRuntimeConfig& config);

    struct ReturnProactiveOpportunity final
    {
        RecentReturnSnapshot returnEvent;
        std::uint64_t interactionEpoch = 0;
    };

    struct CharacterVisualFrameSelection final
    {
        CharacterExpression expression = CharacterExpression::Idle;
        const CharacterAnimationClip* clip = nullptr;
        std::size_t frameIndex = 0;
        float sceneOpacity = 1.0f;
        bool sceneEyesOnly = false;
        bool emotionContinuity = false;
    };

    void RegisterGlobalHotKeys() noexcept;
    void UnregisterGlobalHotKeys() noexcept;
    void HandleGlobalHotKey(int hotKeyId) noexcept;
    void HandleCompanionAction(std::string_view action);
    [[nodiscard]] CharacterPresentationStylePolicy CurrentPresentationStylePolicy(CharacterRuntime::Clock::time_point now) const noexcept;
    void SelectPresentationStyle(CharacterPresentationStyle style) noexcept;
    void SynchronizePresentationStyle(bool restoreSaved = false) noexcept;
    void UpdatePresentationStyleMenu() noexcept;
    void SavePresentationStyleDefault() noexcept;
    void RestoreSavedPresentationStyle() noexcept;
    bool OpenRestCompanionWindow() noexcept;
    bool CanStartRestCompanion() const noexcept;
    void HandleRestCompanionAction(RestCompanionWindow::Action action) noexcept;
    void CancelRestCompanion(bool hideCard = true) noexcept;
    void UpdateRestCompanion(CharacterRuntime::Clock::time_point now) noexcept;
    bool CanStartFocusRestFlow() const noexcept;
    void RefreshRestCompanionCard(CharacterRuntime::Clock::time_point now) noexcept;
    void HandleFocusRestFlowAction(RestCompanionWindow::Action action) noexcept;
    void StopFocusRestFlow() noexcept;
    void StartCompanionMoment(std::string_view action);
    void CancelCompanionMoment(bool dismissOwnedBubble = true) noexcept;
    void UpdateCompanionMoment(CharacterRuntime::Clock::time_point now) noexcept;
    void ReportCompanionActionFailure(std::wstring_view message) noexcept;
    void UpdateCompanionRoutine(CharacterRuntime::Clock::time_point now);
    void ApplyCompanionRoutineState(bool announce, bool manual = false);
    [[nodiscard]] bool IsCompanionFocused() const noexcept;
    void HandleTrayIconCommand(TrayIconCommand command) noexcept;
    [[nodiscard]] bool HandleDesktopLifeAction(std::string_view action) noexcept;
    [[nodiscard]] bool UpdateDesktopLife(CharacterRuntime::Clock::time_point now);
    [[nodiscard]] RECT GetReplyAnchorRectangle() const noexcept;
    void ShowChatComposerForInteraction() noexcept;
    void ToggleFloatingMenu() noexcept;
    void OpenFloatingTool(FloatingMenuAction action) noexcept;
    [[nodiscard]] bool OpenChibiEmotionWindow() noexcept;
    [[nodiscard]] bool OpenCharacterResourcesWindow() noexcept;
    void CaptureCharacterResourceBase(bool userRequestedSafeSettings);
    [[nodiscard]] CharacterResourcesAppliedState ReadCharacterResourceState() const;
    [[nodiscard]] CharacterResourcesApplyResult ApplyCharacterResourceSnapshot(
        std::shared_ptr<const CharacterResourceInspectionSnapshot> snapshot,
        const CharacterResourcesAppliedState& expected, bool restoreDefault) noexcept;
    void ApplyCheckedCharacterAppearance(
        std::shared_ptr<const CharacterResourceInspectionSnapshot> snapshot);
    void SynchronizeCharacterResourceState() noexcept;
    bool ApplyChibiEmotionPreview(CharacterExpression expression,
        std::optional<CharacterEffect> effectOverride, bool hold,
        std::shared_ptr<const CharacterResourceInspectionSnapshot> previewResources) noexcept;
    void SynchronizeChibiEmotionState(CharacterRuntime::Clock::time_point now) noexcept;
    [[nodiscard]] bool OpenProductivityPanel(const ProductivityKey& key, std::wstring_view draft,
        const std::optional<ReminderEditorDraft>& timeDraft);
    [[nodiscard]] bool OpenProductivityCard(const ProductivityKey& key);
    void RestoreDesktopCards();
    void ShowDesktopNotes(std::optional<ProductivityKind> kind = std::nullopt) noexcept;
    void HandleProductivityFeedback(ProductivityKind kind, bool completed, std::wstring_view text, bool success = true);
    void HandleFocusSessionChanged(bool completed) noexcept;
    void ObserveChibiEmotionFeedback(CharacterExpression expression,
        CharacterRuntime::Clock::time_point now) noexcept;
    void HideFloatingTools() noexcept;
    void SynchronizeFloatingTools() noexcept;
    [[nodiscard]] bool ConsumeFloatingToolEscape() noexcept;
    [[nodiscard]] bool ConfirmFloatingToolExit() noexcept;
    [[nodiscard]] bool FloatingToolsVisible() const noexcept;
    [[nodiscard]] bool TryGetCharacterScreenPlacement(
        RECT& characterRectangle,
        RECT& workRectangle,
        unsigned int& dpi) const noexcept;
    void ShowFloatingPresentation() noexcept;
    void ShowDesktopPresentation() noexcept;
    void TogglePresentation() noexcept;
    [[nodiscard]] bool ApplyDisplayMode(
        DisplayMode mode,
        bool forceFloating,
        bool notifyInteraction) noexcept;
    void SynchronizeDisplayModeFromPresentation(bool persist) noexcept;
    [[nodiscard]] bool SaveRuntimeConfig(
        const AIFriendsRuntimeConfig& config) noexcept;
    void ReconcileAutoStartup() noexcept;
    [[nodiscard]] std::optional<std::wstring> ValidateFirstRunAi(
        ConsumerAiMode mode,
        std::wstring_view apiKey) const;
    [[nodiscard]] FirstRunCompletionResult CompleteFirstRun(
        const FirstRunDraft& draft,
        std::wstring_view apiKey) noexcept;
    void HandleWindowKeyDown(unsigned int virtualKey) noexcept;
    void HandleDebugExpressionRequest(CharacterExpression expression) noexcept;
    void HandleUserMessageStarted() noexcept;
    void HandleAssistantReplyCompleted(CharacterExpression expression) noexcept;
    void HandleRuntimeTick() noexcept;
    void HandleAnimationTick() noexcept;
    void HandleRuntimeExpressionChanged(CharacterExpression expression);
    void ApplyCharacterAppearance(std::wstring_view appearanceId);
    void HandleCharacterVisualAction(std::string_view action);
    [[nodiscard]] std::uint64_t SpeakWithExpression(std::wstring_view text,
        std::optional<CharacterExpression> expression = std::nullopt) noexcept;
    void PresentReplyBubble(std::wstring_view text, std::uint64_t speechId,
        std::function<void()> shownCallback = {}) noexcept;
    void HandleSpeechReplyText(std::uint64_t speechId, std::wstring_view text) noexcept;
    void HandleSpeechReplyEvent(const TtsSpeechEvent& event) noexcept;
    void NotifyReplyBubbleShown() noexcept;
    void DismissReplyBubble() noexcept;
    void ShowReplyText(std::wstring_view text, bool autoHide = true, bool assistantSpeaker = true) noexcept;
    void HideReplyTextAfter(unsigned int delayMs) noexcept;
    [[nodiscard]] bool IsReplyPresentationVisible() const noexcept;
    void HandleTuningPlacementChanged(
        const CharacterPlacementTuning& placement) noexcept;
    void HandleFloatingScaleChanged(float scale) noexcept;
    void HandleDesktopChanged(const DesktopRuntimeConfig& desktop) noexcept;
    void HandleMotionChanged(const MotionRuntimeConfig& motion) noexcept;
    void HandleLifeChanged(const CharacterLifeRuntimeConfig& life) noexcept;
    void HandleRoamChanged(const RoamRuntimeConfig& roam) noexcept;
    [[nodiscard]] bool HandlePreviewExpression(CharacterExpression expression) noexcept;
    void HandleDialogueChanged(const DialogueRuntimeConfig& dialogue) noexcept;
    void HandleProactiveChanged(const ProactiveRuntimeConfig& proactive) noexcept;
    void HandleReminderChanged(const ReminderRuntimeConfig& reminder) noexcept;
    void HandleVoiceChanged(const VoiceRuntimeConfig& voice) noexcept;
    void NotifyMeaningfulInteraction() noexcept;
    void HandleReturnProactiveTick() noexcept;
    void HandleProactiveTick() noexcept;
    [[nodiscard]] bool TryQueueProactiveGeneration(
        ProactiveTriggerType triggerType,
        std::optional<std::uint64_t> approximateAwayDurationMinutes =
            std::nullopt) noexcept;
    void HandleProactiveGenerationCompleted(
        ProactiveGenerationResult result) noexcept;
    void HandleReminderTick() noexcept;
    [[nodiscard]] bool IsProactiveEligible(
        ProactiveTriggerType triggerType,
        bool includeAttemptBackoff, ProductEventReason* rejection = nullptr) noexcept;
    void ResetProactiveDailyStateIfNeeded() noexcept;
    void RefreshDialogueModels() noexcept;
    void RefreshTtsModels() noexcept;
    [[nodiscard]] bool ApplyVoiceModel() noexcept;
    [[nodiscard]] TtsRuntimePathCheck CheckVoiceInstallation() const;
    [[nodiscard]] bool IsSelectedVoiceModelReady() const noexcept;
    void CancelVoiceModelCheck() noexcept;
    void ResumeRuntimeExpression() noexcept;
    [[nodiscard]] bool SaveConsumerSettings(
        const ConsumerSettings& settings) noexcept;
    [[nodiscard]] bool OpenUserDataFolder() noexcept;
    [[nodiscard]] UserDataOperationReport ExportUserData(
        const std::filesystem::path& exportDirectory) noexcept;
    [[nodiscard]] bool ClearConversationHistory() noexcept;
    [[nodiscard]] bool ClearLongTermMemory() noexcept;
    [[nodiscard]] std::optional<UserDataOperationReport>
        ResetUserData() noexcept;
    [[nodiscard]] bool SaveCharacterTuning() noexcept;
    void ReloadCharacterTuning() noexcept;
    void ResetCharacterTuning() noexcept;
    void HandleWindowResize(unsigned int widthPx, unsigned int heightPx) noexcept;
    void HandleDisplayChanged() noexcept;
    void HandleFloatingWindowPositionChanged() noexcept;
    void HandleManualMoveDragStarted() noexcept;
    void HandlePointerSequenceCompleted(
        POINT pressedClientPosition,
        POINT releasedClientPosition,
        bool windowMoved) noexcept;
    [[nodiscard]] bool BeginPresentationTransition() noexcept;
    void CompletePresentationTransition() noexcept;
    void RenderCurrentPresentation();
    void RenderCurrentPresentation(CharacterRuntime::Clock::time_point now);
    void RenderCurrentPresentationCore(CharacterRuntime::Clock::time_point now);
    [[nodiscard]] CharacterVisualState SampleCharacterVisualState(CharacterRuntime::Clock::time_point now) noexcept;
    [[nodiscard]] CharacterVisualFrameSelection ResolveCharacterVisual(
             CharacterRuntime::Clock::time_point now,
             CharacterActivityState activityState,
             CharacterRuntime::Clock::duration activityElapsed,
             bool isDesktopActive,
             CharacterExpression runtimeVisualExpression,
             CharacterPose visiblePose,
             std::optional<CharacterExpression> interactionExpressionOverride,
        bool visualEffectActive = false) noexcept;
    void UpdateInteractionLifecycle(
        bool isDesktopActive,
        CharacterActivityState activityState,
        CharacterRuntime::Clock::time_point now) noexcept;
    void UpdateFloatingActionPolicy(
        bool isDesktopActive,
        CharacterActivityState activityState) noexcept;
    void UpdateFloatingRootLifecycle(
        bool isDesktopActive,
        CharacterActivityState activityState,
        CharacterRuntime::Clock::time_point now) noexcept;
    void UpdateAutomaticFloatingRoam(
        CharacterRuntime::Clock::time_point now) noexcept;
    void ApplyFloatingRootMovement(CharacterRuntime::Clock::time_point now);
    void CancelFloatingRoam(bool capturePlacement) noexcept;
    void SynchronizeFloatingRootPosition(bool capturePlacement) noexcept;
    [[nodiscard]] bool TryStartAutomaticFloatingRoam(
        CharacterRuntime::Clock::time_point now) noexcept;
    [[nodiscard]] bool IsWalkDirectionAvailable(CharacterWalkDirection direction) const noexcept;
    [[nodiscard]] const CharacterAnimationClip* FindWalkStopClip(CharacterAnimationKind walkKind) const noexcept;
    void QueueNativeWalkStop(CharacterRuntime::Clock::time_point now) noexcept;
    [[nodiscard]] CharacterMotionTransform ResolveBaseMotionForPresentation(
        CharacterActivityState activityState,
        CharacterRuntime::Clock::duration activityElapsed,
        bool isDesktopActive, bool interactionActive) const noexcept;
    [[nodiscard]] CharacterMotionTransform ResolveLifeMotionForPresentation(
        CharacterRuntime::Clock::time_point now,
        CharacterActivityState activityState,
        CharacterRuntime::Clock::duration activityElapsed,
        bool isDesktopActive) noexcept;
    void RecreateRendererResources(CharacterRuntime::Clock::time_point now);
    void HandleCallbackFailure() noexcept;
    [[nodiscard]] TtsWorkerStartOptions CreateTtsStartOptions(
        const VoiceRuntimeConfig& voice) const;

    CharacterDefinition characterDefinition_;
    CharacterRuntime characterRuntime_;
    CharacterVisualController characterVisualController_;
    ChibiEmotionPreviewController chibiEmotionPreviewController_;
    CharacterAssetAnimator characterAssetAnimator_;
    CharacterAutoSceneController characterAutoSceneController_;
    CompanionRoutineController companionRoutineController_;
    bool companionRoutineConfigured_ = false;
    CharacterSpeechExpression characterSpeechExpression_;
    std::optional<CharacterPose> pendingReplyPose_;
    std::optional<CharacterExpression> pendingReplyExpression_;
    std::optional<CharacterPose> speechReplyPose_;
    std::uint64_t speechReplyPoseRequestId_ = 0;
    CharacterLifeAnimator characterLifeAnimator_;
    CharacterBlinkAnimator characterBlinkAnimator_;
    CharacterInteractionController characterInteractionController_;
    RestCompanionController restCompanionController_;
    RestCompanionWindow restCompanionWindow_;
    CompanionMomentController companionMomentController_;
    bool companionMomentBubbleOwned_ = false;
    std::optional<CharacterAnimationClip> activeRoamWalkClip_;
    struct PreparedNativeWalk final
    {
        CharacterRootPosition start;
        CharacterRootPosition target;
        CharacterRootSize size;
        CharacterRootWorkArea workArea;
        double pixelsPerSecond = 0.0;
        CharacterRuntime::Clock::time_point readyAt{};
    };
    std::optional<PreparedNativeWalk> preparedNativeWalk_;
    const CharacterAnimationClip* pendingNativeWalkStop_ = nullptr;
    std::optional<CharacterRuntime::Clock::time_point> nativeWalkLoopStartedAt_;
    std::optional<CharacterRuntime::Clock::time_point> pendingNativeWalkStopAt_;
    CharacterActionController characterActionController_;
    CharacterRoamController characterRoamController_;
    AIFriendsRuntimeConfig runtimeConfig_;
    ApplicationPaths applicationPaths_;
    std::filesystem::path runtimeConfigPath_;
    std::filesystem::path legacyCharacterConfigPath_;
    std::filesystem::path characterResourceChoicePath_;
    CharacterResourceSelection::Base characterResourceBase_;
    CharacterResourceSelection::Snapshot characterResourceChoice_;
    std::shared_ptr<const CharacterResourceInspectionSnapshot> characterResourceSnapshot_;
    std::wstring characterResourceDiagnostic_;
    bool characterResourcePersisted_ = false;
    bool characterResourceWritesEnabled_ = false;
    PresentationController presentationController_;
    CharacterWindow characterWindow_;
    TrayIcon trayIcon_;
    ChatWindow chatWindow_;
    MemoService memoService_;
    TodoService todoService_;
    ProjectSpaceStore projectSpaceStore_;
    ProjectSpaceWindow projectSpaceWindow_{projectSpaceStore_};
    LocalPlanService localPlanService_;
    LocalPlanWindow localPlanWindow_{localPlanService_};
    RestrictedSkillPackages restrictedSkillPackages_;
    RestrictedSkillPackagesWindow restrictedSkillWindow_{restrictedSkillPackages_};
    FloatingMenuWindow floatingMenuWindow_;
    ChibiEmotionWindow chibiEmotionWindow_;
    CharacterResourcesWindow characterResourcesWindow_;
    MemoWindow memoWindow_{memoService_};
    MemoWindow todoWindow_{todoService_};
    FocusSession focusSession_;
    FocusWindow focusWindow_{focusSession_};
    FocusRestFlowController focusRestFlowController_{focusSession_, restCompanionController_};
    ReplyBubbleWindow replyBubbleWindow_;
    std::uint64_t speechBubbleRequestId_ = 0;
    std::wstring speechBubbleFullText_;
    std::function<void()> replyBubbleShownCallback_;
    bool speechBubbleStarted_ = false;
    bool speechBubbleCueShown_ = false;
    ControlCenterIpcServer controlCenterIpcServer_;
    ControlCenterManagement controlCenterManagement_;
    DiagnosticSupportBundle diagnosticSupportBundle_;
    ControlCenterTuningContext controlCenterTuningContext_;
    std::wstring dialogueModelError_;
    std::wstring ttsModelError_;
    FirstRunWindow firstRunWindow_;
    CharacterRenderer renderer_;
    SceneRenderer sceneRenderer_;
    DesktopLifeController desktopLifeController_;
    DesktopLifeWindow desktopLifeWindow_;
    ConversationCoordinator conversationCoordinator_;
    ReminderWindow reminderWindow_{conversationCoordinator_.GetReminderService()};
    ReminderToastWindow reminderToastWindow_;
    ProductivityWorkspace productivity_{memoService_, todoService_, conversationCoordinator_.GetReminderService()};
    ProactiveCompanionService proactiveCompanionService_;
    ProactiveCompanionState proactiveState_;
    bool companionBoundaryPersisted_ = true;
    std::filesystem::path proactiveStatePath_;
    AIFriendsAppDataLayout appDataLayout_;
    std::optional<StartupRecoveryManager> startupRecoveryManager_;
    RuntimeConfigRecoveryResult runtimeConfigRecoveryResult_;
    TtsCoordinator ttsCoordinator_;
    LanguagePracticeSession practiceSession_{ttsCoordinator_};
    PracticeReviewStore practiceReviewStore_;
    LanguagePracticeWindow practiceWindow_{practiceSession_};
    std::filesystem::path savedVoiceModel_;
    std::filesystem::path applyingVoiceModel_;
    bool voiceModelChecking_ = false;
    bool voiceModelSelectionFailed_ = false;
    bool firstRunModelValidated_ = false;
    std::uint64_t controlCenterVoicePreviewRequestId_ = 0;
    RuntimeModelDiscovery modelDiscovery_;
    std::exception_ptr pendingException_;
    std::optional<CharacterExpression> previewExpressionOverride_;
    std::optional<bool> localAiAvailable_;
    std::chrono::steady_clock::time_point lastMeaningfulInteraction_{};
    std::chrono::steady_clock::time_point nextProactiveAttemptNotBefore_{};
    std::chrono::steady_clock::time_point nextReturnOpportunityCheck_{};
    std::optional<ReturnProactiveOpportunity> returnProactiveOpportunity_;
    std::optional<ProductEventReason> lastIdleSuppression_;
    std::uint64_t lastHandledReturnEventId_ = 0;
    std::uint64_t interactionEpoch_ = 1;
    bool rendererInitialized_ = false;
    bool dialogueModelsLoading_ = false;
    bool ttsModelsLoading_ = false;
    bool modelDiscoveryAvailable_ = false;
    bool proactiveCompanionAvailable_ = false;
    bool trayIconAvailable_ = false;
    bool runtimeConfigWritesAllowed_ = false;
    bool autoStartupReconciliationAllowed_ = false;
    bool presentationToggleHotKeyRegistered_ = false;
    bool forceRestoreHotKeyRegistered_ = false;
    bool chatToggleHotKeyRegistered_ = false;
    bool tuningToggleHotKeyRegistered_ = false;
    bool desktopNotesHotKeyRegistered_ = false;
    std::array<bool, 7> companionHotKeysRegistered_{};
    bool presentationTransitionInProgress_ = false;
    bool exitConfirmationInProgress_ = false;
    bool rendererRecoveryInProgress_ = false;
    bool desktopAmbientLifeActive_ = false;
    bool floatingActionPresentationActive_ = false;
    bool floatingRootPresentationActive_ = false;
    bool isApplyingRoamWindowPosition_ = false;
    bool headTouchBlockedForPointerSequence_ = false;
    std::optional<CharacterRuntime::Clock::time_point> pendingCompanionMenuAt_;
    bool firstRunActive_ = false;
    bool firstRunTextOnly_ = false;
    bool isolatedSession_ = false;
    bool isolatedCharacterSession_ = false;
    CharacterPresentationStyle presentationStyle_ = CharacterPresentationStyle::Configured;
    bool presentationStyleOnlyThisSession_ = false;
    bool presentationStyleInitialConfigMissing_ = false;
    std::wstring presentationStyleNotice_;
    CharacterMotionTransform lastRenderedMotion_;
    bool isolatedCompanionHub_ = false;
    std::wstring isolatedCharacterInstanceKey_;
    AIFriendsRuntimeConfig isolatedCharacterSavedConfig_;
    bool isolatedStartupCheck_ = false;
    bool desktopLifeSessionLocked_ = false;
    bool desktopLifeSystemSuspended_ = false;
    bool desktopLifeSessionNotifications_ = false;
    std::filesystem::path desktopLifeAvatarPath_;
    std::optional<CharacterRuntime::Clock::time_point> desktopDialogueDeadline_;
    std::uint64_t desktopClipCaptionGeneration_ = 0;
    bool desktopClipCaptionVisible_ = false;
    bool desktopClipAudioSuppressed_ = false;
    bool pendingReplyDesktopAction_ = false;
    bool floatingToolEscapePendingRelease_ = false;
};
