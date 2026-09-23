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
    src/platform/windows/FloatingMenuWindow.cpp
    src/platform/windows/FloatingMenuWindow.h
    src/platform/windows/FocusWindow.cpp
    src/platform/windows/FocusWindow.h
    src/platform/windows/LanguagePracticeWindow.cpp
    src/platform/windows/LanguagePracticeWindow.h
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

add_executable(AIFriendsConsumerSettingsCoreTests
    tests/ConsumerSettingsTests.cpp
    src/controlcenter/ControlCenterTuning.cpp
    src/tts/TtsModelRegistry.cpp
    src/chat/DeepSeekModelList.h
    src/memory/MemoryJson.cpp
    src/memory/MemoryJson.h
    src/platform/windows/AutoStartup.cpp
    src/platform/windows/AutoStartup.h
    src/platform/windows/ApplicationPaths.cpp
    src/platform/windows/DisplayMonitorInfo.cpp
    src/platform/windows/DesktopPresentationDebugLog.cpp
    src/platform/windows/DesktopPresentationDebugLog.h
    src/presentation/FloatingZOrderPolicy.h
    src/settings/ConsumerSettings.cpp
    src/settings/ConsumerSettings.h
    src/tuning/CharacterTuningConfig.cpp
    src/tuning/CharacterTuningConfig.h
    src/tuning/CharacterTuningStore.cpp
    src/tuning/CharacterTuningStore.h
    src/tuning/RuntimeTuningConfig.cpp
    src/tuning/RuntimeTuningConfig.h
    src/tuning/RuntimeTuningStore.cpp
    src/tuning/RuntimeTuningStore.h
)

target_compile_features(AIFriendsConsumerSettingsCoreTests PRIVATE cxx_std_20)

target_include_directories(AIFriendsConsumerSettingsCoreTests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(AIFriendsConsumerSettingsCoreTests PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(AIFriendsConsumerSettingsCoreTests PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /EHsc
        /utf-8
    )
endif()

target_link_libraries(AIFriendsConsumerSettingsCoreTests PRIVATE
    advapi32
    user32
)

add_executable(AIFriendsFirstRunTests
    tests/FirstRunTests.cpp
    src/platform/windows/DesktopPresentationDebugLog.cpp
    src/platform/windows/DesktopPresentationDebugLog.h
    src/settings/ConsumerSettings.cpp
    src/settings/ConsumerSettings.h
    src/settings/FirstRunFlow.cpp
    src/settings/FirstRunFlow.h
    src/tuning/CharacterTuningConfig.cpp
    src/tuning/CharacterTuningConfig.h
    src/tuning/CharacterTuningStore.cpp
    src/tuning/CharacterTuningStore.h
    src/tuning/RuntimeTuningConfig.cpp
    src/tuning/RuntimeTuningConfig.h
    src/tuning/RuntimeTuningStore.cpp
    src/tuning/RuntimeTuningStore.h
)

target_compile_features(AIFriendsFirstRunTests PRIVATE cxx_std_20)

target_include_directories(AIFriendsFirstRunTests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(AIFriendsFirstRunTests PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(AIFriendsFirstRunTests PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /EHsc
        /utf-8
    )
endif()

target_link_libraries(AIFriendsFirstRunTests PRIVATE
    user32
)

add_executable(AIFriendsStartupRecoveryTests
    tests/StartupRecoveryTests.cpp
    src/memory/MemoryJson.cpp
    src/memory/MemoryJson.h
    src/platform/windows/DesktopPresentationDebugLog.cpp
    src/platform/windows/DesktopPresentationDebugLog.h
    src/platform/windows/LocalAppDataPaths.cpp
    src/platform/windows/LocalAppDataPaths.h
    src/recovery/StartupRecoveryManager.cpp
    src/recovery/StartupRecoveryManager.h
    src/settings/ConsumerSettings.cpp
    src/settings/ConsumerSettings.h
    src/settings/FirstRunFlow.cpp
    src/settings/FirstRunFlow.h
    src/tuning/CharacterTuningConfig.cpp
    src/tuning/CharacterTuningConfig.h
    src/tuning/CharacterTuningStore.cpp
    src/tuning/CharacterTuningStore.h
    src/tuning/RuntimeTuningConfig.cpp
    src/tuning/RuntimeTuningConfig.h
    src/tuning/RuntimeTuningStore.cpp
    src/tuning/RuntimeTuningStore.h
)

target_compile_features(AIFriendsStartupRecoveryTests PRIVATE cxx_std_20)

target_include_directories(AIFriendsStartupRecoveryTests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(AIFriendsStartupRecoveryTests PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(AIFriendsStartupRecoveryTests PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /EHsc
        /utf-8
    )
endif()

target_link_libraries(AIFriendsStartupRecoveryTests PRIVATE
    ole32
    shell32
    user32
)

add_executable(AIFriendsDataManagementTests
    tests/DataManagementTests.cpp
    src/chat/ConversationHistoryStore.cpp
    src/chat/ConversationHistoryStore.h
    src/data/UserDataManager.cpp
    src/data/UserDataManager.h
    src/memory/LongTermMemoryItem.cpp
    src/memory/LongTermMemoryItem.h
    src/memory/LongTermMemoryStore.cpp
    src/memory/LongTermMemoryStore.h
    src/memory/MemoryJson.cpp
    src/memory/MemoryJson.h
    src/platform/windows/DesktopPresentationDebugLog.cpp
    src/platform/windows/DesktopPresentationDebugLog.h
    src/platform/windows/LocalAppDataPaths.cpp
    src/platform/windows/LocalAppDataPaths.h
)

target_compile_features(AIFriendsDataManagementTests PRIVATE cxx_std_20)

target_include_directories(AIFriendsDataManagementTests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(AIFriendsDataManagementTests PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(AIFriendsDataManagementTests PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /EHsc
        /utf-8
    )
endif()

target_link_libraries(AIFriendsDataManagementTests PRIVATE
    ole32
    shell32
    user32
)

add_executable(AIFriendsDistributionTests
    tests/DistributionTests.cpp
    src/platform/windows/ApplicationPaths.cpp
    src/platform/windows/ApplicationPaths.h
    src/platform/windows/DesktopPresentationDebugLog.cpp
    src/platform/windows/DesktopPresentationDebugLog.h
    src/platform/windows/LocalAppDataPaths.cpp
    src/platform/windows/LocalAppDataPaths.h
    src/settings/ConsumerSettings.cpp
    src/settings/ConsumerSettings.h
    src/tuning/CharacterTuningConfig.cpp
    src/tuning/CharacterTuningConfig.h
    src/tuning/CharacterTuningStore.cpp
    src/tuning/CharacterTuningStore.h
    src/tuning/RuntimeTuningConfig.cpp
    src/tuning/RuntimeTuningConfig.h
    src/tuning/RuntimeTuningStore.cpp
    src/tuning/RuntimeTuningStore.h
)

target_compile_features(AIFriendsDistributionTests PRIVATE cxx_std_20)

target_include_directories(AIFriendsDistributionTests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(AIFriendsDistributionTests PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(AIFriendsDistributionTests PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /EHsc
        /utf-8
    )
endif()

target_link_libraries(AIFriendsDistributionTests PRIVATE
    ole32
    shell32
    user32
)

# Character-pack behavior and real Direct2D/DirectComposition resource smoke tests.
add_executable(AIFriendsCharacterVisualTests
    tests/CharacterVisualTests.cpp
    src/character/CharacterVisualController.cpp
)
add_executable(AIFriendsCharacterPackRenderTests
    tests/CharacterPackRenderTests.cpp
    src/renderer/CharacterRenderer.cpp
    src/renderer/SceneRenderer.cpp
    src/character/CharacterDefinition.cpp
    src/character/CharacterAnimationClip.cpp
    src/character/CharacterMotion.cpp
    src/tuning/RuntimeTuningConfig.cpp
    src/tuning/CharacterTuningConfig.cpp
)
add_executable(AIFriendsCharacterAssetAnimatorTests
    tests/CharacterAssetAnimatorTests.cpp
    src/character/CharacterDefinition.cpp
    src/character/CharacterAnimationClip.cpp
    src/character/CharacterRoamController.cpp
)
add_executable(AIFriendsPcmSpeechEnvelopeTests tests/PcmSpeechEnvelopeTests.cpp)
add_executable(AIFriendsPcmBufferingPolicyTests tests/PcmBufferingPolicyTests.cpp)
add_executable(AIFriendsPcmSpeechTimelineTests tests/PcmSpeechTimelineTests.cpp)
add_executable(AIFriendsPcmPlayerContinuityTests
    tests/PcmPlayerContinuityTests.cpp
    src/audio/PcmPlayer.cpp
    src/audio/PcmAudioProcessor.cpp
)
# The test supplies an in-memory WinMM device; it never opens real audio output.
target_compile_definitions(AIFriendsPcmPlayerContinuityTests PRIVATE _WINMM_)
target_link_libraries(AIFriendsPcmPlayerContinuityTests PRIVATE user32)
add_executable(AIFriendsTtsWorkerRetirementTests
    tests/TtsWorkerRetirementTests.cpp
    src/tts/TtsModelRegistry.cpp
    src/memory/MemoryJson.cpp
    src/platform/windows/ApplicationPaths.cpp
)
# The test includes the real worker implementation for queue access but never
# starts a worker process or opens a pipe/audio device.
target_include_directories(AIFriendsTtsWorkerRetirementTests PRIVATE "${PROJECT_SOURCE_DIR}/shared/protocol")
target_link_libraries(AIFriendsTtsWorkerRetirementTests PRIVATE user32)
add_executable(AIFriendsAssistantExpressionInferenceTests
    tests/AssistantExpressionInferenceTests.cpp
    src/character/AssistantExpressionInference.cpp
    src/character/CharacterRuntime.cpp
)
add_executable(AIFriendsCharacterExpressionPresentationTests
    tests/CharacterExpressionPresentationTests.cpp
    src/character/CharacterVisualController.cpp
    src/character/CharacterRuntime.cpp
)
add_executable(AIFriendsCharacterDirectionalWalkTests
    tests/CharacterDirectionalWalkTests.cpp
    src/character/CharacterRoamController.cpp
)
foreach(character_test IN ITEMS AIFriendsCharacterVisualTests AIFriendsCharacterPackRenderTests
    AIFriendsCharacterAssetAnimatorTests AIFriendsPcmSpeechEnvelopeTests AIFriendsPcmBufferingPolicyTests
    AIFriendsPcmSpeechTimelineTests AIFriendsPcmPlayerContinuityTests AIFriendsTtsWorkerRetirementTests
    AIFriendsAssistantExpressionInferenceTests AIFriendsCharacterExpressionPresentationTests
    AIFriendsCharacterDirectionalWalkTests)
    target_compile_features(${character_test} PRIVATE cxx_std_20)
    target_include_directories(${character_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(${character_test} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    if(MSVC)
        target_compile_options(${character_test} PRIVATE /W4 /permissive- /Zc:__cplusplus /EHsc /utf-8)
    endif()
endforeach()
target_link_libraries(AIFriendsCharacterPackRenderTests PRIVATE
    d3d11 dxgi d2d1 dcomp windowscodecs ole32 user32 uuid dwrite
)

add_executable(AIFriendsFloatingReminderTests
    tests/FloatingReminderTests.cpp
    src/diagnostics/LocalProductEvents.cpp
    src/memo/MemoService.cpp
    src/memo/MemoStore.cpp
    src/todo/TodoService.cpp
    src/todo/TodoStore.cpp
    src/todo/MemoTodoCopy.cpp
    src/memory/LongTermMemoryItem.cpp
    src/platform/windows/MemoWindow.cpp
    src/platform/windows/NotebookPageSource.cpp
    src/reminder/ReminderItem.cpp
    src/reminder/ReminderSchedule.cpp
    src/reminder/ReminderService.cpp
    src/reminder/ReminderStore.cpp
    src/memory/MemoryJson.cpp
    src/platform/windows/ReminderWindow.cpp
    src/platform/windows/ReminderTimePicker.cpp
    src/platform/windows/ReminderToastWindow.cpp
    src/platform/windows/FloatingMenuWindow.cpp
    src/platform/windows/FloatingToolVisuals.cpp
    src/platform/windows/FloatingPaperArt.cpp
    src/platform/windows/ApplicationPaths.cpp
    src/platform/windows/DesktopPresentationDebugLog.cpp
)
target_compile_features(AIFriendsFloatingReminderTests PRIVATE cxx_std_20)
target_include_directories(AIFriendsFloatingReminderTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(AIFriendsFloatingReminderTests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(AIFriendsFloatingReminderTests PRIVATE /W4 /permissive- /Zc:__cplusplus /EHsc /utf-8)
endif()
target_link_libraries(AIFriendsFloatingReminderTests PRIVATE
    d2d1 dwrite dwmapi windowscodecs ole32 user32 gdi32 shell32 uuid imm32 comctl32
)
add_custom_command(TARGET AIFriendsFloatingReminderTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${PROJECT_SOURCE_DIR}/assets/ui" "$<TARGET_FILE_DIR:AIFriendsFloatingReminderTests>/assets/ui"
)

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

add_executable(AIFriendsDesktopVideoPlayerTests
    tests/DesktopVideoPlayerTests.cpp
    src/renderer/DesktopVideoPlayer.cpp
    src/renderer/DesktopMediaAudioClock.cpp
)
target_compile_features(AIFriendsDesktopVideoPlayerTests PRIVATE cxx_std_20)
target_include_directories(AIFriendsDesktopVideoPlayerTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(AIFriendsDesktopVideoPlayerTests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(AIFriendsDesktopVideoPlayerTests PRIVATE mfplat mfreadwrite mfuuid ole32 oleaut32)
if(MSVC)
    target_compile_options(AIFriendsDesktopVideoPlayerTests PRIVATE /W4 /permissive- /Zc:__cplusplus /EHsc /utf-8)
endif()

add_executable(AIFriendsDesktopLifeControllerTests
    tests/DesktopLifeControllerTests.cpp
    src/character/DesktopLifeController.cpp
    src/renderer/DesktopVideoPlayer.cpp
    src/renderer/DesktopMediaAudioClock.cpp
    src/memory/MemoryJson.cpp
)
target_compile_features(AIFriendsDesktopLifeControllerTests PRIVATE cxx_std_20)
target_include_directories(AIFriendsDesktopLifeControllerTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(AIFriendsDesktopLifeControllerTests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(AIFriendsDesktopLifeControllerTests PRIVATE mfplat mfreadwrite mfuuid ole32 oleaut32)
if(MSVC)
    target_compile_options(AIFriendsDesktopLifeControllerTests PRIVATE /W4 /permissive- /Zc:__cplusplus /EHsc /utf-8)
endif()

add_executable(AIFriendsDesktopLifeInstalledSmoke
    tests/DesktopLifeInstalledSmoke.cpp
    src/character/DesktopLifeController.cpp
    src/renderer/DesktopVideoPlayer.cpp
    src/renderer/DesktopMediaAudioClock.cpp
    src/memory/MemoryJson.cpp
)
target_compile_features(AIFriendsDesktopLifeInstalledSmoke PRIVATE cxx_std_20)
target_include_directories(AIFriendsDesktopLifeInstalledSmoke PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(AIFriendsDesktopLifeInstalledSmoke PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(AIFriendsDesktopLifeInstalledSmoke PRIVATE mfplat mfreadwrite mfuuid ole32 oleaut32)
if(MSVC)
    target_compile_options(AIFriendsDesktopLifeInstalledSmoke PRIVATE /W4 /permissive- /Zc:__cplusplus /EHsc /utf-8)
endif()

add_executable(AIFriendsDesktopMediaAudioClockTests
    tests/DesktopMediaAudioClockTests.cpp
    src/renderer/DesktopMediaAudioClock.cpp
)
add_executable(AIFriendsDesktopVideoAudioTests
    tests/DesktopVideoAudioTests.cpp
    src/renderer/DesktopVideoPlayer.cpp
    src/renderer/DesktopMediaAudioClock.cpp
)
foreach(desktop_audio_test IN ITEMS AIFriendsDesktopMediaAudioClockTests AIFriendsDesktopVideoAudioTests)
    target_compile_features(${desktop_audio_test} PRIVATE cxx_std_20)
    target_include_directories(${desktop_audio_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(${desktop_audio_test} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(${desktop_audio_test} PRIVATE mfplat mfreadwrite mfuuid ole32 oleaut32)
    if(MSVC)
        target_compile_options(${desktop_audio_test} PRIVATE /W4 /permissive- /Zc:__cplusplus /EHsc /utf-8)
    endif()
endforeach()

add_executable(AIFriendsDesktopLifeRequestsTests
    tests/DesktopLifeRequestsTests.cpp
    src/character/DesktopLifeRequests.cpp
)
target_compile_features(AIFriendsDesktopLifeRequestsTests PRIVATE cxx_std_20)
target_include_directories(AIFriendsDesktopLifeRequestsTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(MSVC)
    target_compile_options(AIFriendsDesktopLifeRequestsTests PRIVATE /W4 /permissive- /Zc:__cplusplus /EHsc /utf-8)
endif()
