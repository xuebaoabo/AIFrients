add_executable(AIFriendsCharacterHost WIN32
    src/main.cpp
    src/audio/PcmAudioProcessor.cpp
    src/audio/PcmAudioProcessor.h
    src/audio/PcmBufferingPolicy.h
    src/audio/PcmPlayer.cpp
    src/audio/PcmPlayer.h
    src/audio/PcmSpeechEnvelope.h
    src/audio/PcmSpeechTimeline.h
    src/app/CharacterApplication.cpp
    src/app/IsolatedCharacterSettings.cpp
    src/app/CharacterApplication.h
    src/chat/ChatClient.cpp
    src/chat/ChatClient.h
    src/chat/DeepSeekModelList.h
    src/chat/ChatProvider.h
    src/chat/DialogueCredentialStore.cpp
    src/chat/DialogueCredentialStore.h
    src/chat/DeepSeekBalanceClient.cpp
    src/chat/DeepSeekBalanceClient.h
    src/chat/ConversationHistoryStore.cpp
    src/chat/ConversationHistoryStore.h
    src/chat/ConversationCoordinator.cpp
    src/chat/ConversationCoordinator.h
    src/controlcenter/ControlCenterIpcServer.cpp
    src/controlcenter/ControlCenterIpcServer.h
    src/controlcenter/ControlCenterLauncher.cpp
    src/controlcenter/ControlCenterLauncher.h
    src/controlcenter/ControlCenterManagement.cpp
    src/controlcenter/ControlCenterManagement.h
    src/controlcenter/ControlCenterTuning.cpp
    src/controlcenter/ControlCenterTuning.h
    src/data/UserDataManager.cpp
    src/data/UserDataManager.h
    src/data/StoreLoadStatus.h
    src/focus/FocusSession.cpp
    src/focus/FocusSession.h
    src/practice/LanguagePracticeSession.cpp
    src/practice/LanguagePracticeSession.h
    src/practice/PracticeSpeechInput.cpp
    src/practice/PracticeSpeechInput.h
    src/practice/TranslationExercise.cpp
    src/practice/TranslationExercise.h
    src/practice/ReadingExercise.cpp
    src/practice/ReadingExercise.h
    src/practice/PracticePlayback.cpp
    src/practice/PracticePlayback.h
    src/diagnostics/RuntimeDiagnosticsService.cpp
    src/diagnostics/RuntimeDiagnosticsService.h
    src/diagnostics/LocalProductEvents.cpp
    src/diagnostics/LocalProductEvents.h
    src/diagnostics/DiagnosticSupportBundle.cpp
    src/diagnostics/DiagnosticSupportBundle.h
    src/context/PresenceTracker.cpp
    src/context/PresenceTracker.h
    src/character/AssistantExpressionInference.cpp
    src/character/AssistantExpressionInference.h
    src/character/CharacterActivityState.h
    src/character/CharacterActionController.cpp
    src/character/CharacterActionController.h
    src/character/CharacterAssetAnimator.h
    src/character/CharacterAutoSceneController.h
    src/character/ChibiNativeWalking.h
    src/character/CharacterAnimationClip.cpp
    src/character/CharacterAnimationClip.h
    src/character/CharacterBlinkAnimator.cpp
    src/character/CharacterBlinkAnimator.h
    src/character/CharacterDefinition.cpp
    src/character/CharacterDefinition.h
    src/character/CharacterAppearanceCatalog.h
    src/character/CharacterVisualState.h
    src/character/CharacterVisualController.cpp
    src/character/CharacterVisualController.h
    src/character/CharacterExpression.h
    src/character/CharacterInteractionController.cpp
    src/character/CharacterInteractionController.h
    src/character/CharacterLifeAnimator.cpp
    src/character/CharacterLifeAnimator.h
    src/character/CharacterMotion.cpp
    src/character/CharacterMotion.h
    src/character/CharacterRoamController.cpp
    src/character/CharacterRoamController.h
    src/character/CharacterRuntime.cpp
    src/character/CharacterRuntime.h
    src/character/CharacterSpeechExpression.h
    src/character/XiaomianPrompt.cpp
    src/character/XiaomianPrompt.h
    src/memory/LongTermMemoryItem.cpp
    src/memory/LongTermMemoryItem.h
    src/memory/LongTermMemoryService.cpp
    src/memory/LongTermMemoryService.h
    src/memory/LongTermMemoryStore.cpp
    src/memory/LongTermMemoryStore.h
    src/memory/MemoryJson.cpp
    src/memory/MemoryJson.h
    src/memo/MemoService.cpp
    src/memo/MemoItem.h
    src/memo/MemoService.h
    src/memo/MemoStore.cpp
    src/memo/MemoStore.h
    src/todo/TodoItem.h
    src/todo/TodoService.h
    src/todo/TodoService.cpp
    src/todo/TodoStore.h
    src/todo/TodoStore.cpp
    src/todo/MemoTodoCopy.h
    src/todo/MemoTodoCopy.cpp
    src/platform/windows/NotebookPageSource.h
    src/platform/windows/NotebookPageSource.cpp
    src/platform/windows/FloatingToolStyle.h
    src/platform/windows/FloatingPaperArt.h
    src/platform/windows/FloatingPaperArt.cpp
    src/platform/windows/FloatingToolVisuals.h
    src/platform/windows/FloatingToolVisuals.cpp
    src/platform/windows/FloatingToolDialog.cpp
    src/platform/windows/FloatingMenuWindow.cpp
    src/platform/windows/FloatingMenuWindow.h
    src/platform/windows/FocusWindow.cpp
    src/platform/windows/FocusWindow.h
    src/platform/windows/LanguagePracticeWindow.cpp
    src/platform/windows/LanguagePracticeWindow.h
    src/platform/windows/PracticeVoiceWindow.cpp
    src/platform/windows/PracticeVoiceWindow.h
    src/platform/windows/ReminderWindow.cpp
    src/platform/windows/ReminderWindow.h
    src/platform/windows/ReminderTimePicker.cpp
    src/platform/windows/ReminderTimePicker.h
    src/platform/windows/ReminderToastWindow.cpp
    src/platform/windows/ReminderToastWindow.h
    src/platform/windows/MemoWindow.cpp
    src/platform/windows/MemoWindow.h
    src/platform/windows/CharacterWindow.cpp
    src/platform/windows/CharacterWindow.h
    src/platform/windows/FloatingScaleGeometry.h
    src/platform/windows/ChatWindow.cpp
    src/platform/windows/ChatWindow.h
    src/platform/windows/CompanionUiPalette.h
    src/platform/windows/AutoStartup.cpp
    src/platform/windows/AutoStartup.h
    src/platform/windows/FirstRunWindow.cpp
    src/platform/windows/FirstRunWindow.h
    src/platform/windows/RuntimeUiTheme.h
    src/platform/windows/ApplicationPaths.cpp
    src/platform/windows/ApplicationPaths.h
    src/platform/windows/DesktopPresentationDebugLog.cpp
    src/platform/windows/DesktopPresentationDebugLog.h
    src/platform/windows/DisplayMonitorInfo.cpp
    src/platform/windows/DisplayMonitorInfo.h
    src/platform/windows/LocalAppDataPaths.cpp
    src/platform/windows/LocalAppDataPaths.h
    src/platform/windows/IsolatedSessionOptions.cpp
    src/platform/windows/IsolatedSessionOptions.h
    src/platform/windows/ProcessIsolationPolicy.h
    src/platform/windows/ReplyBubbleWindow.cpp
    src/platform/windows/ReplyBubbleWindow.h
    src/platform/windows/DesktopShellAdapter.cpp
    src/platform/windows/DesktopShellAdapter.h
    src/platform/windows/TrayIcon.cpp
    src/platform/windows/TrayIcon.h
    src/presentation/CharacterPresentation.h
    src/presentation/DesktopPresentation.cpp
    src/presentation/DesktopPresentation.h
    src/presentation/FloatingPresentation.cpp
    src/presentation/FloatingPresentation.h
    src/presentation/FloatingZOrderPolicy.h
    src/presentation/PresentationController.cpp
    src/presentation/PresentationController.h
    src/proactive/ProactiveCompanionService.cpp
    src/proactive/CompanionBoundaryService.cpp
    src/proactive/CompanionBoundaryService.h
    src/proactive/ProactiveCompanionService.h
    src/proactive/ProactiveCompanionStateStore.cpp
    src/proactive/ProactiveCompanionStateStore.h
    src/recovery/StartupRecoveryManager.cpp
    src/recovery/StartupRecoveryManager.h
    src/reminder/ReminderItem.cpp
    src/reminder/ReminderItem.h
    src/reminder/ReminderSchedule.cpp
    src/reminder/ReminderSchedule.h
    src/reminder/ReminderService.cpp
    src/reminder/ReminderService.h
    src/reminder/ReminderStore.cpp
    src/reminder/ReminderStore.h
    src/settings/ConsumerSettings.cpp
    src/settings/ConsumerSettings.h
    src/settings/FirstRunFlow.cpp
    src/settings/FirstRunFlow.h
    src/renderer/CharacterRenderer.cpp
    src/renderer/CharacterRenderer.h
    src/renderer/SceneRenderer.cpp
    src/renderer/SceneRenderer.h
    src/tts/TtsCoordinator.cpp
    src/tts/TtsCoordinator.h
    src/tts/TtsModelRegistry.cpp
    src/tts/TtsModelRegistry.h
    src/tts/TtsWorkerClient.cpp
    src/tts/TtsWorkerClient.h
    src/tuning/CharacterTuningConfig.cpp
    src/tuning/CharacterTuningConfig.h
    src/tuning/CharacterTuningStore.cpp
    src/tuning/CharacterTuningStore.h
    src/tuning/RuntimeModelDiscovery.cpp
    src/tuning/RuntimeModelDiscovery.h
    src/tuning/RuntimeTuningConfig.cpp
    src/tuning/RuntimeTuningConfig.h
    src/tuning/RuntimeTuningStore.cpp
    src/tuning/RuntimeTuningStore.h
    src/usage/DeepSeekPricing.cpp
    src/usage/DeepSeekPricing.h
    src/usage/OnlineApiUsage.h
    src/usage/OnlineApiUsageService.cpp
    src/usage/OnlineApiUsageService.h
    src/usage/OnlineApiUsageStore.cpp
    src/usage/OnlineApiUsageStore.h
)

target_compile_features(AIFriendsCharacterHost PRIVATE cxx_std_20)
set(AIFRIENDS_CHARACTER_HOST_OUTPUT_NAME "" CACHE STRING "Optional isolated candidate executable name")
if(AIFRIENDS_CHARACTER_HOST_OUTPUT_NAME)
    set_target_properties(AIFriendsCharacterHost PROPERTIES OUTPUT_NAME "${AIFRIENDS_CHARACTER_HOST_OUTPUT_NAME}")
endif()
target_sources(AIFriendsCharacterHost PRIVATE src/app/CompanionMoments.cpp src/character/CompanionMomentController.h
    src/app/RestCompanion.cpp src/character/RestCompanionController.h
    src/platform/windows/RestCompanionWindow.cpp src/platform/windows/RestCompanionWindow.h)
target_sources(AIFriendsCharacterHost PRIVATE src/app/CharacterPresentationStyle.cpp src/character/CharacterPresentationStyle.h)

target_sources(AIFriendsCharacterHost PRIVATE src/skills/RestrictedSkillPackages.cpp src/skills/RestrictedSkillPackages.h
    src/platform/windows/RestrictedSkillPackagesWindow.cpp src/platform/windows/RestrictedSkillPackagesWindow.h)

install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/skill-packages/" DESTINATION "assets/skill-packages" FILES_MATCHING PATTERN "*.json")

target_sources(AIFriendsCharacterHost PRIVATE src/character/FocusRestFlowController.h)


target_compile_definitions(AIFriendsCharacterHost PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

target_include_directories(AIFriendsCharacterHost PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${PROJECT_SOURCE_DIR}/shared/protocol"
)

if(MSVC)
    target_compile_options(AIFriendsCharacterHost PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /EHsc
        /utf-8
    )
endif()

target_link_libraries(AIFriendsCharacterHost PRIVATE
    d3d11
    dxgi
    d2d1
    dwrite
    dcomp
    dwmapi
    windowscodecs
    ole32
    user32
    shell32
    uuid
    winhttp
    imm32
    comctl32
    winmm
    advapi32
)

# Resource-only updates must reach the launch directory even when no C++ file
# requires a relink. This dependency runs for the user's normal host target.
add_custom_target(AIFriendsCharacterAssets
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}/assets"
        "-DDESTINATION_DIR=$<TARGET_FILE_DIR:AIFriendsCharacterHost>/assets"
        -P "${PROJECT_SOURCE_DIR}/cmake/CopyChangedAssets.cmake"
    COMMENT "Synchronizing changed renderer assets beside AIFriendsCharacterHost"
    VERBATIM
)
add_dependencies(AIFriendsCharacterHost AIFriendsCharacterAssets)

# Record the local Qwen environment for direct launches from the build tree.
# This file is deliberately absent from the install rules below.
find_program(AIFRIENDS_DEVELOPMENT_TTS_PYTHON
    NAMES python.exe
    PATHS "C:/AI/Qwen3-TTS/.venv/Scripts"
    NO_DEFAULT_PATH
    DOC "Local Qwen Python for build-tree launches; empty disables discovery"
)
set(development_tts_python "")
if(AIFRIENDS_DEVELOPMENT_TTS_PYTHON)
    get_filename_component(development_tts_python
        "${AIFRIENDS_DEVELOPMENT_TTS_PYTHON}" ABSOLUTE)
endif()
file(GENERATE
    OUTPUT "$<TARGET_FILE_DIR:AIFriendsCharacterHost>/tts-python.development.txt"
    CONTENT "${development_tts_python}\n"
)

add_custom_command(TARGET AIFriendsCharacterHost POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${PROJECT_SOURCE_DIR}/workers/tts"
        "$<TARGET_FILE_DIR:AIFriendsCharacterHost>/workers/tts"
    COMMENT "Copying the Qwen3-TTS worker beside AIFriendsCharacterHost"
)

install(TARGETS AIFriendsCharacterHost
    RUNTIME DESTINATION "."
)

install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/"
    DESTINATION "assets"
    FILES_MATCHING
        PATTERN "*.png"
        PATTERN "manifest.json"
)

install(DIRECTORY "${PROJECT_SOURCE_DIR}/workers/tts/"
    DESTINATION "workers/tts"
    FILES_MATCHING
        PATTERN "*.py"
        PATTERN "__pycache__" EXCLUDE
        PATTERN "*.pyc" EXCLUDE
        PATTERN "*.pyo" EXCLUDE
)

set(aifriends_productivity_sources
    src/productivity/ProductivityService.h
    src/productivity/ProductivityService.cpp
    src/productivity/DesktopCardStore.h
    src/productivity/DesktopCardStore.cpp
    src/productivity/ProductivityDraftStore.h
    src/productivity/ProductivityDraftStore.cpp
    src/platform/windows/ProductivityCardWindow.h
    src/platform/windows/ProductivityCardWindow.cpp
    src/platform/windows/ProductivityWorkspace.h
    src/platform/windows/ProductivityWorkspace.cpp
    src/platform/windows/ProductivitySummaryWindow.h
    src/platform/windows/ProductivitySummaryWindow.cpp
)
target_sources(AIFriendsCharacterHost PRIVATE ${aifriends_productivity_sources})
target_sources(AIFriendsCharacterHost PRIVATE
    src/productivity/ProjectSpaceStore.h
    src/productivity/ProjectSpaceStore.cpp
    src/productivity/ProjectSpaceSource.h
    src/productivity/ProjectFactReview.h
    src/productivity/ProjectFactReview.cpp
    src/platform/windows/HostWriteProtection.h
    src/platform/windows/HostWriteProtection.cpp
    src/platform/windows/ProjectSpaceWindow.h
    src/platform/windows/ProjectSpaceWindow.cpp
    src/platform/windows/ProjectSpaceSourceReader.h
    src/platform/windows/ProjectSpaceSourceReader.cpp)
target_link_libraries(AIFriendsCharacterHost PRIVATE bcrypt)
target_sources(AIFriendsCharacterHost PRIVATE
    src/productivity/LocalCreateOperation.h
    src/productivity/LocalPlanService.h
    src/productivity/LocalPlanService.cpp
    src/platform/windows/LocalPlanWindow.h
    src/platform/windows/LocalPlanWindow.cpp)

set(aifriends_productivity_sources
    src/productivity/ProductivityService.h
    src/productivity/ProductivityService.cpp
    src/productivity/DesktopCardStore.h
    src/productivity/DesktopCardStore.cpp
    src/platform/windows/ProductivityCardWindow.h
    src/platform/windows/ProductivityCardWindow.cpp
    src/platform/windows/ProductivityWorkspace.h
    src/platform/windows/ProductivityWorkspace.cpp
    src/platform/windows/ProductivitySummaryWindow.h
    src/platform/windows/ProductivitySummaryWindow.cpp
)
target_sources(AIFriendsCharacterHost PRIVATE ${aifriends_productivity_sources})

target_sources(AIFriendsCharacterHost PRIVATE
    src/character/DesktopLifeCatalog.h
    src/character/DesktopLifeController.h
    src/character/DesktopLifeController.cpp
    src/character/DesktopLifeRequests.h
    src/character/DesktopLifeRequests.cpp
    src/renderer/DesktopVideoPlayer.h
    src/renderer/DesktopVideoPlayer.cpp
    src/renderer/DesktopMediaAudioClock.h
    src/renderer/DesktopMediaAudioClock.cpp
    src/renderer/DesktopVideoLayout.h
    src/platform/windows/DesktopLifeWindow.h
    src/platform/windows/DesktopLifeWindow.cpp
)
target_link_libraries(AIFriendsCharacterHost PRIVATE mfplat mfreadwrite mfuuid oleaut32 wtsapi32)

# Explicit local learning records; no model, audio or real-world tool execution.
target_sources(AIFriendsCharacterHost PRIVATE
    src/practice/PracticeLearningPath.h
    src/practice/PracticeLearningPath.cpp
    src/practice/PracticeReviewItem.h
    src/practice/PracticeReviewItem.cpp
    src/practice/PracticeReviewStore.h
    src/practice/PracticeReviewStore.cpp
    src/platform/windows/PracticeReviewWindow.h
    src/platform/windows/PracticeReviewWindow.cpp)

target_sources(AIFriendsCharacterHost PRIVATE src/practice/PracticeAbilityReference.cpp)

target_sources(AIFriendsCharacterHost PRIVATE src/character/CompanionRoutineController.h)
target_sources(AIFriendsCharacterHost PRIVATE
    src/character/ChibiEmotionPreviewController.h
    src/platform/windows/ChibiEmotionWindow.cpp
    src/platform/windows/ChibiEmotionWindow.h
)

# Existing character resources: a checked snapshot and a narrow appearance choice.
target_sources(AIFriendsCharacterHost PRIVATE
    src/character/CharacterResourceInspection.h
    src/character/CharacterResourceInspection.cpp
    src/character/CharacterResourceSelection.h
    src/character/CharacterResourceSelection.cpp
    src/platform/windows/CharacterResourcesWindow.h
    src/platform/windows/CharacterResourcesWindow.cpp)

# Shared attachment metadata is required by the three business stores.
get_property(aifriends_attachment_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(attachment_target IN LISTS aifriends_attachment_targets)
    get_target_property(attachment_sources ${attachment_target} SOURCES)
    if(attachment_sources MATCHES "src/(memo/MemoStore|todo/TodoStore|reminder/ReminderStore|productivity/ProductivityDraftStore)\\.cpp")
        target_sources(${attachment_target} PRIVATE src/attachments/LocalAttachment.cpp)
    endif()
    if(attachment_sources MATCHES "src/platform/windows/(MemoWindow|ReminderWindow|ProductivityCardWindow)\\.cpp")
        target_sources(${attachment_target} PRIVATE src/attachments/LocalAttachmentStore.cpp src/platform/windows/LocalAttachmentWindow.cpp)
        target_link_libraries(${attachment_target} PRIVATE bcrypt ole32 shell32 windowscodecs winmm)
    endif()
endforeach()
