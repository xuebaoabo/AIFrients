#include "app/CharacterApplication.h"

#include "character/AssistantExpressionInference.h"
#include "character/CharacterAppearanceCatalog.h"
#include "character/DesktopLifeRequests.h"
#include "character/CharacterMotion.h"
#include "chat/DialogueCredentialStore.h"
#include "controlcenter/ControlCenterLauncher.h"
#include "data/UserDataManager.h"
#include "diagnostics/RuntimeDiagnosticsService.h"
#include "platform/windows/ApplicationPaths.h"
#include "platform/windows/AutoStartup.h"
#include "platform/windows/DesktopPresentationDebugLog.h"
#include "platform/windows/DisplayMonitorInfo.h"
#include "platform/windows/LocalAppDataPaths.h"
#include "settings/FirstRunFlow.h"
#include "renderer/DesktopVideoLayout.h"
#include "tts/TtsModelRegistry.h"
#include "tuning/RuntimeTuningStore.h"
#include "usage/OnlineApiUsageService.h"

#include <Windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <wtsapi32.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <new>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
constexpr UINT ControlCenterCollectMessage = WM_APP + 0x160;
constexpr UINT RuntimeTickIntervalMilliseconds = 100;
constexpr UINT AnimationTickIntervalMilliseconds = 16;
constexpr UINT ProactiveTickIntervalMilliseconds = 30000;
constexpr UINT ReminderTickIntervalMilliseconds = 15000;
constexpr DWORD UserPresenceWindowMilliseconds = 5 * 60 * 1000;
constexpr auto ProactiveFailureBackoff = std::chrono::minutes(10);
constexpr auto ReturnGracePeriod = std::chrono::seconds(15);
constexpr auto ReturnOpportunityCheckInterval = std::chrono::seconds(1);
constexpr std::uint64_t FileTimeTicksPerMinute = 60ULL * 10000000ULL;
constexpr int PresentationToggleHotKeyId = 1;
constexpr int ForceRestoreFloatingHotKeyId = 2;
constexpr int ChatToggleHotKeyId = 3;
constexpr int TuningToggleHotKeyId = 4;
constexpr UINT PresentationToggleHotKeyModifiers = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
constexpr UINT ForceRestoreFloatingHotKeyModifiers = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
constexpr UINT DefaultChatToggleHotKeyModifiers =
    MOD_CONTROL | MOD_SHIFT | MOD_ALT | MOD_NOREPEAT;
constexpr UINT TuningToggleHotKeyModifiers =
    MOD_CONTROL | MOD_SHIFT | MOD_ALT | MOD_NOREPEAT;
constexpr UINT PresentationToggleVirtualKey = 'D';
constexpr UINT ForceRestoreFloatingVirtualKey = 'F';
constexpr UINT DefaultChatToggleVirtualKey = 'X';
constexpr UINT TuningToggleVirtualKey = 'P';
constexpr wchar_t ChatHotKeyEnvironmentVariable[] = L"AI_FRIENDS_CHAT_HOTKEY";
constexpr wchar_t FirstRunVoicePreviewText[] =
    L"你好，我是小棉。以后就在这里陪着你啦。";

FirstRunVoicePreparationState ToFirstRunVoicePreparationState(
    TtsRuntimeStatus status) noexcept
{
    switch (status)
    {
    case TtsRuntimeStatus::Loading:
        return FirstRunVoicePreparationState::Loading;
    case TtsRuntimeStatus::Ready:
        return FirstRunVoicePreparationState::Ready;
    case TtsRuntimeStatus::Error:
        return FirstRunVoicePreparationState::Error;
    case TtsRuntimeStatus::NotStarted:
    default:
        return FirstRunVoicePreparationState::NotStarted;
    }
}

FirstRunVoicePreviewEvent ToFirstRunVoicePreviewEvent(
    TtsSpeechEventType type) noexcept
{
    switch (type)
    {
    case TtsSpeechEventType::PlaybackStarted:
        return FirstRunVoicePreviewEvent::PlaybackStarted;
    case TtsSpeechEventType::PlaybackCompleted:
        return FirstRunVoicePreviewEvent::PlaybackCompleted;
    case TtsSpeechEventType::Cancelled:
        return FirstRunVoicePreviewEvent::Cancelled;
    case TtsSpeechEventType::Failed:
    default:
        return FirstRunVoicePreviewEvent::Failed;
    }
}

bool IsPointInNormalizedCharacterRegion(
    POINT clientPosition,
    const RECT& characterRectangle,
    const CharacterInteractionRegion& region) noexcept
{
    const LONG width = characterRectangle.right - characterRectangle.left;
    const LONG height = characterRectangle.bottom - characterRectangle.top;
    if (width <= 0 || height <= 0)
    {
        return false;
    }

    const double normalizedX = static_cast<double>(
        clientPosition.x - characterRectangle.left) / static_cast<double>(width);
    const double normalizedY = static_cast<double>(
        clientPosition.y - characterRectangle.top) / static_cast<double>(height);
    return normalizedX >= static_cast<double>(region.left)
        && normalizedX <= static_cast<double>(region.right)
        && normalizedY >= static_cast<double>(region.top)
        && normalizedY <= static_cast<double>(region.bottom);
}

void LogReturnProactiveDrop(std::wstring_view reason, ProductEventReason observedReason = ProductEventReason::None) noexcept
{
    const auto code = reason == L"expired" ? ProductEventReason::Expired
        : reason == L"consumed" ? ProductEventReason::Consumed
        : reason == L"disabled" ? ProductEventReason::Disabled
        : reason == L"interaction" ? ProductEventReason::StaleInteraction
        : reason == L"presence" ? ProductEventReason::Presence
        : reason == L"inflight" ? ProductEventReason::InFlight : ProductEventReason::Eligibility;
    LocalProductEvents::Instance().Record(ProductEventKind::ProactiveSuppressed,
        ProductEventSource::ProactiveReturn, ProductEventAction::Suppressed,
        observedReason == ProductEventReason::None ? code : observedReason);
    try
    {
        std::wstring message = L"Return proactive opportunity dropped: reason=";
        message += reason;
        message += L".";
        DesktopPresentationDebugLog::Write(message);
    }
    catch (...)
    {
    }
}

struct HotKeyBinding final
{
    UINT modifiers = 0;
    UINT virtualKey = 0;
};

struct ChatHotKeyResolution final
{
    HotKeyBinding binding{
        DefaultChatToggleHotKeyModifiers,
        DefaultChatToggleVirtualKey};
    bool hasInvalidOverride = false;
};

bool TokenEquals(std::wstring_view token, std::wstring_view expected) noexcept
{
    if (token.size() != expected.size())
    {
        return false;
    }

    for (std::size_t index = 0; index < token.size(); ++index)
    {
        if (std::towupper(token[index]) != std::towupper(expected[index]))
        {
            return false;
        }
    }
    return true;
}

std::wstring_view TrimToken(std::wstring_view token) noexcept
{
    while (!token.empty() && std::iswspace(token.front()))
    {
        token.remove_prefix(1);
    }
    while (!token.empty() && std::iswspace(token.back()))
    {
        token.remove_suffix(1);
    }
    return token;
}

bool TryAddModifierToken(std::wstring_view token, UINT& modifiers) noexcept
{
    UINT modifier = 0;
    if (TokenEquals(token, L"CTRL") || TokenEquals(token, L"CONTROL"))
    {
        modifier = MOD_CONTROL;
    }
    else if (TokenEquals(token, L"SHIFT"))
    {
        modifier = MOD_SHIFT;
    }
    else if (TokenEquals(token, L"ALT"))
    {
        modifier = MOD_ALT;
    }
    else if (TokenEquals(token, L"WIN") || TokenEquals(token, L"WINDOWS"))
    {
        modifier = MOD_WIN;
    }
    else
    {
        return false;
    }

    if ((modifiers & modifier) != 0)
    {
        return false;
    }
    modifiers |= modifier;
    return true;
}

ChatHotKeyResolution ResolveChatHotKey() noexcept
{
    wchar_t configuredHotKey[128]{};
    const DWORD configuredLength = GetEnvironmentVariableW(
        ChatHotKeyEnvironmentVariable,
        configuredHotKey,
        static_cast<DWORD>(_countof(configuredHotKey)));
    if (configuredLength == 0)
    {
        return {};
    }
    if (configuredLength >= _countof(configuredHotKey))
    {
        ChatHotKeyResolution resolution;
        resolution.hasInvalidOverride = true;
        return resolution;
    }

    UINT modifiers = MOD_NOREPEAT;
    UINT virtualKey = 0;
    std::wstring_view remaining(configuredHotKey, configuredLength);
    while (!remaining.empty())
    {
        const std::size_t separator = remaining.find(L'+');
        const std::wstring_view token = TrimToken(remaining.substr(0, separator));
        if (token.empty())
        {
            ChatHotKeyResolution resolution;
            resolution.hasInvalidOverride = true;
            return resolution;
        }

        if (!TryAddModifierToken(token, modifiers))
        {
            if (virtualKey != 0 || token.size() != 1)
            {
                ChatHotKeyResolution resolution;
                resolution.hasInvalidOverride = true;
                return resolution;
            }

            const wchar_t key = static_cast<wchar_t>(std::towupper(token.front()));
            if ((key < L'A' || key > L'Z') && (key < L'0' || key > L'9'))
            {
                ChatHotKeyResolution resolution;
                resolution.hasInvalidOverride = true;
                return resolution;
            }
            virtualKey = static_cast<UINT>(key);
        }

        if (separator == std::wstring_view::npos)
        {
            break;
        }
        if (separator + 1 >= remaining.size())
        {
            ChatHotKeyResolution resolution;
            resolution.hasInvalidOverride = true;
            return resolution;
        }
        remaining.remove_prefix(separator + 1);
    }

    if (virtualKey == 0)
    {
        ChatHotKeyResolution resolution;
        resolution.hasInvalidOverride = true;
        return resolution;
    }

    return ChatHotKeyResolution{HotKeyBinding{modifiers, virtualKey}, false};
}

void LogHotKeyRegistrationFailure(
    const wchar_t* hotKeyName,
    int hotKeyId,
    UINT modifiers,
    UINT virtualKey,
    DWORD error)
{
    std::wostringstream message;
    message << L"RegisterHotKey " << hotKeyName
            << L" failed; id=" << hotKeyId
            << L", modifiers=0x" << std::hex << std::uppercase << modifiers
            << L", virtualKey=0x" << virtualKey
            << std::dec << L", GetLastError=" << error << L".";
    DesktopPresentationDebugLog::Write(message.str());
}

void LogCurrentException(const wchar_t* stage) noexcept;

void LogOptionalStageDisabled(const wchar_t* stage) noexcept
{
    try
    {
        std::wstring message(stage);
        message += L" failed; feature disabled and application startup will continue.";
        DesktopPresentationDebugLog::Write(message);
    }
    catch (...)
    {
        OutputDebugStringW(
            L"Optional startup stage failed; feature disabled.\n");
    }
}

template <typename Action>
void RunRequiredStartupStage(const char* stage, Action&& action)
{
    try
    {
        std::forward<Action>(action)();
    }
    catch (const std::exception& exception)
    {
        const std::string message =
            std::string(stage) + " failed: " + exception.what();
        OutputDebugStringA(message.c_str());
        OutputDebugStringA("\n");
        throw std::runtime_error(message);
    }
    catch (...)
    {
        const std::string message =
            std::string(stage) + " failed with an unknown error.";
        OutputDebugStringA(message.c_str());
        OutputDebugStringA("\n");
        throw std::runtime_error(message);
    }
}

template <typename Action, typename Cleanup>
[[nodiscard]] bool RunOptionalStartupStage(
    const wchar_t* stage,
    Action&& action,
    Cleanup&& cleanup) noexcept
{
    try
    {
        std::forward<Action>(action)();
        return true;
    }
    catch (...)
    {
        LogCurrentException(stage);
        LogOptionalStageDisabled(stage);
        LocalProductEvents::Instance().Record(ProductEventKind::RuntimeError, ProductEventSource::Host,
            ProductEventAction::OptionalFailure, ProductEventReason::OptionalStartupFailure);
        try
        {
            std::forward<Cleanup>(cleanup)();
        }
        catch (...)
        {
            DesktopPresentationDebugLog::Write(
                L"Optional startup stage cleanup failed; application startup will continue.");
        }
        return false;
    }
}

enum class RecoveryPromptChoice
{
    SafeSettings,
    CurrentSettings,
    Exit,
};

[[nodiscard]] RecoveryPromptChoice ShowStartupRecoveryPrompt() noexcept
{
    const int choice = MessageBoxW(
        nullptr,
        L"AI Friends Next 连续未能完成启动。\n\n"
        L"你可以使用安全设置重新启动。原来的设置会保留备份，"
        L"对话、长期记忆和提醒不会被删除。\n\n"
        L"是 = 使用安全设置\n"
        L"否 = 继续尝试当前设置\n"
        L"取消 = 退出",
        L"AI Friends Next 启动恢复",
        MB_ICONWARNING | MB_YESNOCANCEL | MB_DEFBUTTON1
            | MB_SETFOREGROUND | MB_TASKMODAL);
    if (choice == IDYES)
    {
        return RecoveryPromptChoice::SafeSettings;
    }
    if (choice == IDNO)
    {
        return RecoveryPromptChoice::CurrentSettings;
    }
    return RecoveryPromptChoice::Exit;
}

class MessageLoopTimer final
{
public:
    explicit MessageLoopTimer(UINT intervalMilliseconds)
    {
        timerId_ = SetTimer(nullptr, 0, intervalMilliseconds, nullptr);
        if (timerId_ == 0)
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "SetTimer for CharacterRuntime tick failed");
        }
    }

    ~MessageLoopTimer()
    {
        Stop();
    }

    MessageLoopTimer(const MessageLoopTimer&) = delete;
    MessageLoopTimer& operator=(const MessageLoopTimer&) = delete;

    [[nodiscard]] bool Matches(const MSG& message) const noexcept
    {
        return message.hwnd == nullptr
            && message.message == WM_TIMER
            && message.wParam == timerId_;
    }

    void Stop() noexcept
    {
        if (timerId_ != 0)
        {
            KillTimer(nullptr, timerId_);
            timerId_ = 0;
        }
    }

private:
    UINT_PTR timerId_ = 0;
};

class DeepSeekCredentialBackup final
{
public:
    ~DeepSeekCredentialBackup()
    {
        Clear();
    }

    DeepSeekCredentialBackup(const DeepSeekCredentialBackup&) = delete;
    DeepSeekCredentialBackup& operator=(const DeepSeekCredentialBackup&) = delete;

    DeepSeekCredentialBackup() = default;

    [[nodiscard]] bool Capture()
    {
        existed_ = DialogueCredentialStore::HasDeepSeekApiKey();
        if (existed_)
        {
            apiKey_ = DialogueCredentialStore::ReadDeepSeekApiKey();
            if (!apiKey_.has_value())
            {
                return false;
            }
        }
        captured_ = true;
        return true;
    }

    [[nodiscard]] bool Restore() noexcept
    {
        if (!captured_)
        {
            return false;
        }
        return existed_
            ? DialogueCredentialStore::WriteDeepSeekApiKey(*apiKey_)
            : DialogueCredentialStore::DeleteDeepSeekApiKey();
    }

private:
    void Clear() noexcept
    {
        if (apiKey_.has_value() && !apiKey_->empty())
        {
            SecureZeroMemory(
                apiKey_->data(), apiKey_->size() * sizeof(wchar_t));
            apiKey_->clear();
        }
        apiKey_.reset();
    }

    std::optional<std::wstring> apiKey_;
    bool existed_ = false;
    bool captured_ = false;
};

std::optional<CharacterExpression> GetDebugExpressionFromKey(unsigned int virtualKey)
{
    switch (virtualKey)
    {
    case '1':
    case VK_NUMPAD1:
        return CharacterExpression::Idle;
    case '2':
    case VK_NUMPAD2:
        return CharacterExpression::Smile;
    case '3':
    case VK_NUMPAD3:
        return CharacterExpression::Happy;
    case '4':
    case VK_NUMPAD4:
        return CharacterExpression::Shy;
    case '5':
    case VK_NUMPAD5:
        return CharacterExpression::Thinking;
    case '6':
    case VK_NUMPAD6:
        return CharacterExpression::Surprised;
    default:
        return std::nullopt;
    }
}

std::optional<CharacterExpression> GetAssistantReplyExpressionFromKey(
    unsigned int virtualKey)
{
    switch (virtualKey)
    {
    case VK_F2:
        return CharacterExpression::Smile;
    case VK_F3:
        return CharacterExpression::Happy;
    case VK_F4:
        return CharacterExpression::Shy;
    case VK_F5:
        return CharacterExpression::Surprised;
    case VK_F6:
        return CharacterExpression::Idle;
    default:
        return std::nullopt;
    }
}

const wchar_t* GetExpressionName(CharacterExpression expression)
{
    const auto* info = FindCharacterExpression(expression);
    return info ? info->label.data() : L"Unknown";
}

void DebugExpressionChanged(CharacterExpression expression)
{
#if defined(_DEBUG)
    const std::wstring message =
        std::wstring(L"Expression changed: ") + GetExpressionName(expression) + L"\n";
    OutputDebugStringW(message.c_str());
#else
    static_cast<void>(expression);
#endif
}

const wchar_t* GetPresentationModeName(CharacterPresentationMode mode) noexcept
{
    return mode == CharacterPresentationMode::Desktop ? L"Desktop" : L"Floating";
}

std::string GetCurrentLocalDate()
{
    SYSTEMTIME localTime{};
    GetLocalTime(&localTime);
    char date[11]{};
    const int length = sprintf_s(
        date,
        "%04u-%02u-%02u",
        static_cast<unsigned int>(localTime.wYear),
        static_cast<unsigned int>(localTime.wMonth),
        static_cast<unsigned int>(localTime.wDay));
    return length == 10 ? std::string(date, 10) : std::string{};
}

std::uint64_t GetCurrentUtcFileTime() noexcept
{
    FILETIME fileTime{};
    GetSystemTimeAsFileTime(&fileTime);
    ULARGE_INTEGER value{};
    value.LowPart = fileTime.dwLowDateTime;
    value.HighPart = fileTime.dwHighDateTime;
    return value.QuadPart;
}

int GetCurrentLocalHour() noexcept
{
    SYSTEMTIME localTime{};
    GetLocalTime(&localTime);
    return static_cast<int>(localTime.wHour);
}

std::wstring GetCurrentLocalTimePeriod()
{
    const int hour = GetCurrentLocalHour();
    if (hour < 6)
    {
        return L"late night";
    }
    if (hour < 12)
    {
        return L"morning";
    }
    if (hour < 18)
    {
        return L"afternoon";
    }
    if (hour < 23)
    {
        return L"evening";
    }
    return L"late night";
}

std::wstring GetCurrentLocalTimeDetails()
{
    constexpr const wchar_t* Weekdays[]{
        L"Sunday", L"Monday", L"Tuesday", L"Wednesday",
        L"Thursday", L"Friday", L"Saturday"};
    SYSTEMTIME localTime{};
    GetLocalTime(&localTime);
    const wchar_t* weekday = localTime.wDayOfWeek < _countof(Weekdays)
        ? Weekdays[localTime.wDayOfWeek]
        : L"unknown weekday";
    wchar_t details[32]{};
    swprintf_s(
        details,
        L"%02u:%02u, %ls",
        static_cast<unsigned int>(localTime.wHour),
        static_cast<unsigned int>(localTime.wMinute),
        weekday);
    return details;
}

bool IsQuietHour(const ProactiveRuntimeConfig& config) noexcept
{
    if (!config.quietHoursEnabled
        || config.quietStartHour == config.quietEndHour)
    {
        return false;
    }
    const int hour = GetCurrentLocalHour();
    if (config.quietStartHour < config.quietEndHour)
    {
        return hour >= config.quietStartHour && hour < config.quietEndHour;
    }
    return hour >= config.quietStartHour || hour < config.quietEndHour;
}

bool IsUserRecentlyPresent() noexcept
{
    LASTINPUTINFO lastInput{};
    lastInput.cbSize = sizeof(lastInput);
    if (!GetLastInputInfo(&lastInput))
    {
        return false;
    }
    const DWORD elapsedMilliseconds = GetTickCount() - lastInput.dwTime;
    return elapsedMilliseconds <= UserPresenceWindowMilliseconds;
}

bool WindowsAcceptsCompanionNotifications() noexcept
{
    QUERY_USER_NOTIFICATION_STATE state = QUNS_NOT_PRESENT;
    const HRESULT result = SHQueryUserNotificationState(&state);
    return FAILED(result) || state == QUNS_ACCEPTS_NOTIFICATIONS;
}

void LogCurrentException(const wchar_t* stage) noexcept
{
    try
    {
        throw;
    }
    catch (const std::exception& exception)
    {
        wchar_t converted[2048]{};
        std::wstring message(stage);
        message += L" failed: ";
        if (MultiByteToWideChar(
                CP_ACP,
                0,
                exception.what(),
                -1,
                converted,
                static_cast<int>(_countof(converted))) != 0)
        {
            message += converted;
        }
        else
        {
            message += L"unknown standard exception";
        }
        DesktopPresentationDebugLog::Write(message);
    }
    catch (...)
    {
        std::wstring message(stage);
        message += L" failed with an unknown error.";
        DesktopPresentationDebugLog::Write(message);
    }
}
}

CharacterApplication::CharacterApplication()
    : characterDefinition_(CharacterDefinition::CreateXiaomian()),
      characterRuntime_(characterDefinition_.GetDefaultExpression()),
      presentationController_(
          characterDefinition_.GetViewportWidthDip(),
          characterDefinition_.GetViewportHeightDip()),
      sceneRenderer_(renderer_, runtimeConfig_),
      conversationCoordinator_(characterRuntime_, chatWindow_)
{
}

CharacterApplication::~CharacterApplication()
{
    practiceWindow_.Destroy();
    practiceSession_.Shutdown();
    characterWindow_.SetRightClickCallback({});
    characterWindow_.SetConsumeEscapeCallback({});
    characterWindow_.SetCloseRequestedCallback({});
    floatingMenuWindow_.Destroy();
    memoWindow_.Destroy();
    todoWindow_.Destroy();
    focusWindow_.Destroy();
    reminderWindow_.Destroy();
    reminderToastWindow_.Destroy();
    focusSession_.End();
    StopControlCenterIpc();
    if (trayIconAvailable_)
    {
        trayIcon_.Destroy();
        trayIconAvailable_ = false;
    }
    modelDiscovery_.Shutdown();
    modelDiscoveryAvailable_ = false;
    ++interactionEpoch_;
    proactiveCompanionService_.SetCompletionCallback({});
    proactiveCompanionService_.Shutdown();
    proactiveCompanionAvailable_ = false;
    ttsCoordinator_.SetStatusChangedCallback({});
    ttsCoordinator_.SetSpeechEventCallback({});
    ttsCoordinator_.SetSpeechTextCallback({});
    ttsCoordinator_.Shutdown();
    conversationCoordinator_.SetCompanionBoundaryCallback({});
    conversationCoordinator_.SetAssistantReplyCompletedCallback({});
    conversationCoordinator_.Shutdown();
    firstRunWindow_.SetAiValidationCallback({});
    firstRunWindow_.SetCompleteCallback({});
    firstRunWindow_.SetCancelCallback({});
    firstRunWindow_.Destroy();
    chatWindow_.SetSubmitCallback({});
    replyBubbleWindow_.SetClickCallback({});
    replyBubbleWindow_.Destroy();
    chatWindow_.Destroy();
    characterInteractionController_.Reset();
    characterRoamController_.Reset();
    characterActionController_.Reset();
    activeRoamWalkClip_.reset();
    characterRuntime_.Shutdown();
    if (characterWindow_.GetHwnd() != nullptr)
    {
        presentationController_.Exit(characterWindow_);
    }
    UnregisterGlobalHotKeys();
    characterWindow_.SetResizeCallback({});
    characterWindow_.SetDisplayChangedCallback({});
    characterWindow_.SetPositionChangedCallback({});
    characterWindow_.SetMoveDragStartedCallback({});
    characterWindow_.SetClientHitTestCallback({});
    characterWindow_.SetDoubleClickCallback({});
    characterWindow_.SetPointerSequenceCompletedCallback({});
    characterWindow_.SetKeyDownCallback({});
    DesktopPresentationDebugLog::Shutdown();
}

int CharacterApplication::Run(HINSTANCE instance, int showCommand)
{
    StartupBeginResult startupBeginResult;
    RunRequiredStartupStage(
        "ApplicationPaths",
        [this, &startupBeginResult]
        {
            appDataLayout_ = GetAIFriendsAppDataLayout();
            applicationPaths_ = CreateApplicationPaths(
                GetApplicationExecutablePath(),
                appDataLayout_.rootDirectory);
            DesktopPresentationDebugLog::Initialize(
                applicationPaths_.desktopDebugLogPath);
            DesktopPresentationDebugLog::Write(L"STARTUP");
            startupRecoveryManager_.emplace(appDataLayout_);
            startupBeginResult = startupRecoveryManager_->BeginStartup();
            LocalProductEvents::Instance().Start(appDataLayout_, startupBeginResult);
        });
    lastMeaningfulInteraction_ = std::chrono::steady_clock::now();

    bool useSafeRecoverySettings = false;
    if (startupBeginResult.recoveryRequired)
    {
        DesktopPresentationDebugLog::Write(L"Recovery mode offered.");
        switch (ShowStartupRecoveryPrompt())
        {
        case RecoveryPromptChoice::SafeSettings:
            useSafeRecoverySettings = true;
            DesktopPresentationDebugLog::Write(
                L"User selected safe startup settings.");
            break;
        case RecoveryPromptChoice::CurrentSettings:
            DesktopPresentationDebugLog::Write(
                L"User selected the current startup settings.");
            break;
        case RecoveryPromptChoice::Exit:
            DesktopPresentationDebugLog::Write(
                L"User cancelled startup recovery and exited.");
            return EXIT_FAILURE;
        }
    }

    RunRequiredStartupStage(
        "RuntimeTuningStore::Load",
        [this, useSafeRecoverySettings]
        {
            const UserDataOperationReport migration =
                UserDataManager::MigrateLegacyData(
                    CreateAIFriendsLegacyDataLayout(
                        applicationPaths_.installRoot),
                    appDataLayout_);
            std::wostringstream migrationMessage;
            migrationMessage
                << L"Legacy user data migration: copied="
                << migration.completedFileCount
                << L" skipped=" << migration.skippedFileCount
                << L" failed=" << migration.failedFileCount
                << L" alreadyCompleted="
                << (migration.migrationAlreadyCompleted ? L"true" : L"false")
                << L".";
            DesktopPresentationDebugLog::Write(migrationMessage.str());
            try
            {
                OnlineApiUsageService::Instance().Configure(
                    appDataLayout_.onlineApiUsagePath);
            }
            catch (...)
            {
                OutputDebugStringW(
                    L"Online API usage storage is unavailable; chat remains enabled.\n");
            }
            conversationCoordinator_.SetHistoryPath(
                appDataLayout_.conversationHistoryPath);
            conversationCoordinator_.SetLongTermMemoryPath(
                appDataLayout_.longTermMemoryPath);
            conversationCoordinator_.SetReminderPath(
                appDataLayout_.remindersPath);
            proactiveStatePath_ = appDataLayout_.proactiveStatePath;
            proactiveState_ = ProactiveCompanionStateStore::Load(proactiveStatePath_);
            runtimeConfigPath_ = appDataLayout_.runtimeConfigPath;
            legacyCharacterConfigPath_ =
                appDataLayout_.compatibilityCharacterConfigPath;
            const RuntimeTuningLoadResult primaryLoad =
                RuntimeTuningStore::LoadWithStatus(
                    runtimeConfigPath_,
                    legacyCharacterConfigPath_,
                    AIFriendsRuntimeConfig::StartupDefaults());
            runtimeConfigRecoveryResult_ =
                startupRecoveryManager_->ResolveRuntimeConfig(
                    primaryLoad,
                    useSafeRecoverySettings);
            runtimeConfig_ = runtimeConfigRecoveryResult_.config;
            savedVoiceModel_ = runtimeConfig_.voice.modelDir;
            runtimeConfigWritesAllowed_ =
                runtimeConfigRecoveryResult_.persistentConfigWritesAllowed;
            autoStartupReconciliationAllowed_ =
                runtimeConfigRecoveryResult_.autoStartupReconciliationAllowed;
            firstRunActive_ = FirstRunFlow::ShouldShow(runtimeConfig_);
            presentationController_.SetDesktopTargetMonitorDevice(
                runtimeConfig_.desktop.targetMonitorDevice);
            presentationController_.SetFloatingAlwaysOnTop(
                runtimeConfig_.display.floatingAlwaysOnTop);
            presentationController_.SetFloatingScale(runtimeConfig_.character.floatingScale);
            if (!TtsModelRegistry::IsSupported(
                    CreateTtsStartOptions(runtimeConfig_.voice).modelDir))
            {
                DesktopPresentationDebugLog::Write(
                    L"Configured TTS model is unavailable; saved voice paths were preserved.");
            }
            conversationCoordinator_.SetRequestOptions(
                CreateChatRequestOptions(runtimeConfig_.dialogue));
        });

    static_cast<void>(RunOptionalStartupStage(
        L"Auto startup reconciliation",
        [this]
        {
            ReconcileAutoStartup();
        },
        []() noexcept
        {
        }));

    RunRequiredStartupStage(
        "CharacterWindow::Create",
        [this, instance]
        {
            characterWindow_.Create(
                instance,
                presentationController_.GetInitialWindowOptions());
        });
    RunRequiredStartupStage(
        "PresentationController::EnterInitial",
        [this]
        {
            presentationController_.EnterInitial(characterWindow_);
            if (firstRunActive_)
            {
                characterWindow_.SetVisible(false);
            }
        });
    RunRequiredStartupStage(
        "ChatWindow::Create",
        [this, instance]
        {
            chatWindow_.Create(instance);
        });
    RunRequiredStartupStage(
        "ReplyBubbleWindow::Create",
        [this, instance]
        {
            replyBubbleWindow_.Create(instance);
            replyBubbleWindow_.SetAvatarAsset(applicationPaths_.assetsDirectory / L"ui/character_pack_v03/avatar.png");
        });
    if (firstRunActive_)
    {
        RunRequiredStartupStage(
            "FirstRunWindow::Create",
            [this, instance]
            {
                firstRunWindow_.Create(instance);
                firstRunWindow_.SetIllustrationAssetsDirectory(applicationPaths_.assetsDirectory);
            });
    }

    RunRequiredStartupStage(
        "CharacterRenderer::Initialize",
        [this]
        {
            const SIZE clientSize = characterWindow_.GetClientSize();
            renderer_.Initialize(
                characterWindow_.GetHwnd(),
                static_cast<unsigned int>(clientSize.cx),
                static_cast<unsigned int>(clientSize.cy));
        });
    RunRequiredStartupStage(
        "Character asset load",
        [this]
        {
            try
            {
                auto selected = CharacterDefinition::CreateXiaomian(
                    runtimeConfig_.character.appearanceId, false, true);
                renderer_.LoadCharacterAssets(selected, applicationPaths_.installRoot);
                characterDefinition_ = std::move(selected);
            }
            catch (const GraphicsDeviceLostError&) { throw; }
            catch (const std::bad_alloc&) { throw; }
            catch (const std::exception&)
            {
                if (runtimeConfig_.character.appearanceId == L"chibi_v1") throw;
                DesktopPresentationDebugLog::Write(L"Selected appearance unavailable; starting the classic appearance.");
                renderer_.LoadCharacterAssets(characterDefinition_, applicationPaths_.installRoot);
                runtimeConfig_.character.appearanceId = characterDefinition_.GetAppearanceId();
            }
            renderer_.SetExpression(characterRuntime_.GetExpression());
            sceneRenderer_.LoadAssets(applicationPaths_.installRoot);
            RenderCurrentPresentation();
        });
    DebugExpressionChanged(characterRuntime_.GetExpression());
    rendererInitialized_ = true;
    if (!firstRunActive_)
        characterVisualController_.TriggerPose(CharacterPose::Welcome, std::chrono::seconds(3),
            CharacterRuntime::Clock::now());

    characterRuntime_.SetExpressionChangedCallback(
        [this](CharacterExpression expression)
        {
            HandleRuntimeExpressionChanged(expression);
        });

    characterWindow_.SetResizeCallback(
        [this](unsigned int widthPx, unsigned int heightPx)
        {
            HandleWindowResize(widthPx, heightPx);
        });
    characterWindow_.SetDisplayChangedCallback(
        [this]
        {
            HandleDisplayChanged();
        });
    characterWindow_.SetPositionChangedCallback(
        [this]
        {
            HandleFloatingWindowPositionChanged();
        });
    characterWindow_.SetMoveDragStartedCallback(
        [this]
        {
            HandleManualMoveDragStarted();
        });
    characterWindow_.SetClientHitTestCallback(
        [this](POINT clientPosition)
        {
            return rendererInitialized_
                && !presentationTransitionInProgress_
                && !presentationController_.IsDesktopActive()
                && renderer_.IsPointInCharacterBounds(clientPosition);
        });
    characterWindow_.SetDoubleClickCallback(
        [this](POINT clientPosition)
        {
            characterInteractionController_.CancelAndRollbackLastHeadTouch();
            headTouchBlockedForPointerSequence_ = false;
            if (rendererInitialized_
                && !presentationTransitionInProgress_
                && !presentationController_.IsDesktopActive()
                && renderer_.IsPointInCharacterBounds(clientPosition))
            {
                ShowChatComposerForInteraction();
            }
        });
    characterWindow_.SetRightClickCallback([this] { ToggleFloatingMenu(); });
    characterWindow_.SetConsumeEscapeCallback([this] { return ConsumeFloatingToolEscape(); });
    characterWindow_.SetCloseRequestedCallback([this] { return ConfirmFloatingToolExit(); });
    characterWindow_.SetPointerSequenceCompletedCallback(
        [this](
            POINT pressedClientPosition,
            POINT releasedClientPosition,
            bool windowMoved)
        {
            HandlePointerSequenceCompleted(
                pressedClientPosition,
                releasedClientPosition,
                windowMoved);
        });
    characterWindow_.SetKeyDownCallback(
        [this](unsigned int virtualKey)
        {
            HandleWindowKeyDown(virtualKey);
        });
    chatWindow_.SetSubmitCallback(
        [this](std::wstring message)
        {
            const auto requestedPose = CharacterVisualController::ParseInteractionRequest(message);
            const auto requestedExpression = CharacterVisualController::ParseExpressionRequest(message);
            const auto requestedDesktopAction = ParseDesktopLifeRequest(message);
            const auto desktopUserText = sceneRenderer_.IsDesktopVideoPresentationActive() ? message : std::wstring{};
            const bool submitted =
                conversationCoordinator_.SubmitUserMessage(std::move(message));
            if (submitted)
            {
                LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
                    ProductEventSource::Chat, ProductEventAction::Accepted);
                characterVisualController_.ClearTransient();
                speechReplyPose_.reset();
                speechReplyPoseRequestId_ = 0;
                pendingReplyPose_ = requestedPose;
                pendingReplyExpression_ = requestedExpression;
                pendingReplyDesktopAction_ = false;
                // The close-up's authored spoken line belongs to its explicit
                // button; ordinary chat must not silently replay it under TTS.
                if (sceneRenderer_.IsDesktopVideoPresentationActive() && requestedDesktopAction
                    && AllowsDesktopLifeChatAction(*requestedDesktopAction, runtimeConfig_.desktop.sceneId))
                    pendingReplyDesktopAction_ = desktopLifeController_.RequestAction(*requestedDesktopAction);
                previewExpressionOverride_.reset();
                NotifyMeaningfulInteraction();
                DismissReplyBubble();
                ttsCoordinator_.Interrupt();
                if (!desktopUserText.empty()) ShowReplyText(desktopUserText, true, false);
            }
            return submitted;
        });
    replyBubbleWindow_.SetClickCallback(
        [this]
        {
            ShowChatComposerForInteraction();
        });
    if (firstRunActive_)
    {
        firstRunWindow_.SetAiValidationCallback(
            [this](ConsumerAiMode mode, std::wstring_view apiKey)
            {
                return ValidateFirstRunAi(mode, apiKey);
            });
        firstRunWindow_.SetCompleteCallback(
            [this, showCommand](
                const FirstRunDraft& draft,
                std::wstring_view apiKey)
            {
                const FirstRunCompletionResult result =
                    CompleteFirstRun(draft, apiKey);
                if (result == FirstRunCompletionResult::Success)
                {
                    firstRunActive_ = false;
                    characterVisualController_.TriggerPose(CharacterPose::Welcome, std::chrono::seconds(3),
                        CharacterRuntime::Clock::now());
                    characterWindow_.Show(showCommand);
                    ShowChatComposerForInteraction();
                }
                return result;
            });
        firstRunWindow_.SetCancelCallback(
            [this]
            {
                characterWindow_.Close();
            });
        firstRunWindow_.SetVoicePreviewCallback(
            [this]
            {
                if (!IsSelectedVoiceModelReady()) return std::uint64_t{0};
                ttsCoordinator_.SetMuted(false);
                return SpeakWithExpression(FirstRunVoicePreviewText);
            });
        firstRunWindow_.SetVoiceRetryCallback(
            [this]
            {
                ttsCoordinator_.SetMuted(false);
                return ApplyVoiceModel();
            });
        firstRunWindow_.SetVoiceCancelCallback(
            [this]
            {
                CancelVoiceModelCheck();
                ttsCoordinator_.Interrupt();
            });
        firstRunWindow_.SetModelDirectory(runtimeConfig_.voice.modelDir);
        firstRunWindow_.SetModelSelectedCallback([this](const std::filesystem::path& directory)
        {
            auto voice = runtimeConfig_.voice;
            voice.modelDir = directory.lexically_normal();
            HandleVoiceChanged(voice);
            // Selecting the same path also invalidates the previous preview.
            firstRunWindow_.SetModelDirectory(voice.modelDir);
        });
    }
    conversationCoordinator_.SetCompanionBoundaryCallback(
        [this](const CompanionBoundaryOperation& operation) { ApplyCompanionBoundary(operation); });
    conversationCoordinator_.SetAssistantReplyCompletedCallback(
        [this](std::wstring_view completeReply)
        {
            NotifyMeaningfulInteraction();
            const auto requestedPose = std::exchange(pendingReplyPose_, std::nullopt);
            const auto directRequestedExpression = std::exchange(pendingReplyExpression_, std::nullopt);
            const bool desktopActionRequested = std::exchange(pendingReplyDesktopAction_, false);
            if (!presentationController_.IsDesktopActive())
            {
                CancelFloatingRoam(true);
                characterRoamController_.CancelAutoRoamSchedule();
            }
            const auto poseExpression = requestedPose
                && HasExpandedCharacterExpressions(characterDefinition_.GetAppearanceId())
                ? CharacterVisualController::ExpressionForPose(*requestedPose) : std::nullopt;
            const auto requestedExpression = runtimeConfig_.character.posesEnabled
                ? (directRequestedExpression ? directRequestedExpression : poseExpression) : std::nullopt;
            if (requestedExpression && *requestedExpression != CharacterExpression::Thinking)
                characterRuntime_.OnAssistantReplyCompleted(*requestedExpression);
            else if (requestedExpression)
                // A reading/thoughtful illustration is visual feedback, not a
                // new pending model request. Runtime reserves Thinking for that.
                characterVisualController_.TriggerPose(requestedPose.value_or(CharacterPose::Read), std::chrono::seconds(6),
                    CharacterRuntime::Clock::now());
            const auto speechId = SpeakWithExpression(completeReply, requestedExpression);
            if (sceneRenderer_.IsDesktopVideoPresentationActive()
                && !runtimeConfig_.desktop.IsCloseSofaScene())
            {
                if (!desktopActionRequested && !desktopLifeController_.IsPaused() && desktopLifeController_.PendingAction().empty()
                    && (desktopLifeController_.CurrentAction().empty()
                        || desktopLifeController_.CurrentAction() == "desktop.read"
                        || desktopLifeController_.CurrentAction() == "desktop.listen"))
                {
                    const auto emotion = requestedExpression.value_or(InferAssistantExpression(completeReply));
                    const bool smiling = emotion == CharacterExpression::Smile || emotion == CharacterExpression::Happy
                        || emotion == CharacterExpression::Laughing || emotion == CharacterExpression::Excited
                        || emotion == CharacterExpression::Touched || emotion == CharacterExpression::Relieved;
                    static_cast<void>(desktopLifeController_.RequestAction(
                        smiling ? "desktop.smile" : "desktop.listen"));
                }
            }
            if (!presentationController_.IsDesktopActive()
                || runtimeConfig_.desktop.IsVideoScene())
                PresentReplyBubble(completeReply, speechId);
            if (requestedPose && !requestedExpression)
            {
                if (speechId != 0)
                {
                    speechReplyPose_ = requestedPose;
                    speechReplyPoseRequestId_ = speechId;
                }
                else
                    characterVisualController_.TriggerPose(*requestedPose, std::chrono::seconds(5),
                        CharacterRuntime::Clock::now());
            }
        });
    RunRequiredStartupStage(
        "ConversationCoordinator::Start",
        [this]
        {
            conversationCoordinator_.Start(GetCurrentThreadId());
        });
    proactiveCompanionService_.SetCompletionCallback(
        [this](ProactiveGenerationResult result)
        {
            HandleProactiveGenerationCompleted(std::move(result));
        });
    proactiveCompanionAvailable_ = RunOptionalStartupStage(
        L"ProactiveCompanionService::Start",
        [this]
        {
            if (!proactiveCompanionService_.Start(GetCurrentThreadId()))
            {
                throw std::runtime_error(
                    "ProactiveCompanionService::Start returned false.");
            }
        },
        [this]() noexcept
        {
            proactiveCompanionService_.SetCompletionCallback({});
            proactiveCompanionService_.Shutdown();
        });
    ResetProactiveDailyStateIfNeeded();
    modelDiscoveryAvailable_ = RunOptionalStartupStage(
        L"RuntimeModelDiscovery::Start",
        [this]
        {
            modelDiscovery_.Start(GetCurrentThreadId());
        },
        [this]() noexcept
        {
            modelDiscovery_.Shutdown();
            localAiAvailable_ = false;
        });
    ttsCoordinator_.SetStatusChangedCallback(
        [this](
            TtsRuntimeStatus status,
            const std::filesystem::path& effectiveModel,
            std::wstring_view diagnostic)
        {
            controlCenterTuningContext_.voiceStatus = status;
            controlCenterTuningContext_.effectiveVoiceModel = effectiveModel;
            controlCenterTuningContext_.voiceDiagnostic = diagnostic;
            if (status == TtsRuntimeStatus::Error && !applyingVoiceModel_.empty())
            {
                voiceModelSelectionFailed_ = true;
                controlCenterTuningContext_.voiceSelectionDiagnostic = L"所选模型加载失败，已保存路径未更改；如恢复旧模型仍需重新选择并试听。";
            }
            if (status == TtsRuntimeStatus::Ready && !voiceModelSelectionFailed_)
                controlCenterTuningContext_.voiceSelectionDiagnostic = IsSelectedVoiceModelReady()
                    ? L"模型加载成功；实际试听尚未确认。" : L"请检查并加载当前选择的模型，再进行试听。";
            if (firstRunActive_)
            {
                firstRunWindow_.UpdateVoicePreparationState(
                    status == TtsRuntimeStatus::Ready && !IsSelectedVoiceModelReady()
                        ? FirstRunVoicePreparationState::Error : ToFirstRunVoicePreparationState(status),
                    diagnostic);
            }
        });
    ttsCoordinator_.SetSpeechEventCallback(
        [this](const TtsSpeechEvent& event)
        {
            practiceSession_.OnSpeechEvent(event);
            HandleSpeechReplyEvent(event);
            if (event.type == TtsSpeechEventType::PlaybackStarted)
            {
                characterVisualController_.BeginSpeech(event.requestId);
                characterSpeechExpression_.Begin(event.requestId);
            }
            else
            {
                characterVisualController_.EndSpeech(event.requestId);
                characterSpeechExpression_.End(event.requestId);
                if (event.requestId != 0 && event.requestId == speechReplyPoseRequestId_)
                {
                    if (speechReplyPose_ && event.type != TtsSpeechEventType::Cancelled)
                        characterVisualController_.TriggerPose(*speechReplyPose_, std::chrono::seconds(5),
                            CharacterRuntime::Clock::now());
                    speechReplyPose_.reset();
                    speechReplyPoseRequestId_ = 0;
                }
            }
            if (!firstRunActive_)
            {
                if (event.requestId == controlCenterVoicePreviewRequestId_ && event.requestId != 0)
                {
                    switch (event.type)
                    {
                    case TtsSpeechEventType::PlaybackStarted:
                        controlCenterTuningContext_.voiceSelectionDiagnostic = L"真实试听正在播放（已提交有效 PCM），请确认实际输出设备有声。";
                        break;
                    case TtsSpeechEventType::PlaybackCompleted:
                        controlCenterTuningContext_.voiceSelectionDiagnostic = L"真实试听 PCM 播放完成；是否听到请以实际输出为准。";
                        controlCenterVoicePreviewRequestId_ = 0;
                        break;
                    case TtsSpeechEventType::Failed:
                    case TtsSpeechEventType::Cancelled:
                        controlCenterTuningContext_.voiceSelectionDiagnostic = event.diagnostic.empty()
                            ? L"试听已取消，可以重试。" : event.diagnostic;
                        controlCenterVoicePreviewRequestId_ = 0;
                        break;
                    }
                }
                return;
            }
            firstRunWindow_.UpdateVoicePreviewEvent(
                event.requestId,
                ToFirstRunVoicePreviewEvent(event.type),
                event.diagnostic);
        });
    ttsCoordinator_.SetSpeechTextCallback(
        [this](std::uint64_t speechId, std::wstring_view text)
        {
            HandleSpeechReplyText(speechId, text);
        });
    ttsCoordinator_.SetVoiceTuning(runtimeConfig_.voice);
    ttsCoordinator_.SetMuted(!runtimeConfig_.voice.enabled);
    ttsCoordinator_.Start(
        GetCurrentThreadId(),
        applicationPaths_,
        CreateTtsStartOptions(runtimeConfig_.voice));
    RefreshDialogueModels();
    RefreshTtsModels();
    RegisterGlobalHotKeys();

    std::optional<MessageLoopTimer> runtimeTickTimer;
    std::optional<MessageLoopTimer> animationTickTimer;
    std::optional<MessageLoopTimer> proactiveTickTimer;
    std::optional<MessageLoopTimer> reminderTickTimer;
    RunRequiredStartupStage(
        "Character runtime timer",
        [&runtimeTickTimer]
        {
            runtimeTickTimer.emplace(RuntimeTickIntervalMilliseconds);
        });
    RunRequiredStartupStage(
        "Character animation timer",
        [&animationTickTimer]
        {
            animationTickTimer.emplace(AnimationTickIntervalMilliseconds);
        });
    if (proactiveCompanionAvailable_)
    {
        static_cast<void>(RunOptionalStartupStage(
            L"Proactive companion timer",
            [&proactiveTickTimer]
            {
                proactiveTickTimer.emplace(ProactiveTickIntervalMilliseconds);
            },
            [&proactiveTickTimer]() noexcept
            {
                proactiveTickTimer.reset();
            }));
    }
    static_cast<void>(RunOptionalStartupStage(
        L"Reminder timer",
        [&reminderTickTimer]
        {
            reminderTickTimer.emplace(ReminderTickIntervalMilliseconds);
        },
        [&reminderTickTimer]() noexcept
        {
            reminderTickTimer.reset();
        }));
    if (!firstRunActive_)
    {
        RunRequiredStartupStage(
            "CharacterWindow::Show",
            [this, showCommand]
            {
                characterWindow_.Show(showCommand);
            });
        static_cast<void>(RunOptionalStartupStage(
            L"Saved presentation initialization",
            [this]
            {
                if (!ApplyDisplayMode(
                        runtimeConfig_.display.mode, false, false))
                {
                    SynchronizeDisplayModeFromPresentation(false);
                    throw std::runtime_error(
                        "The saved presentation mode could not be applied.");
                }
            },
            []() noexcept
            {
            }));
    }
    trayIconAvailable_ = RunOptionalStartupStage(
        L"TrayIcon::Create",
        [this, instance]
        {
            trayIcon_.Create(
                instance,
                [this](TrayIconCommand command)
                {
                    HandleTrayIconCommand(command);
                });
        },
        [this]() noexcept
        {
            trayIcon_.Destroy();
        });
    RunRequiredStartupStage(
        "Visible startup entry",
        [this]
        {
            if (firstRunActive_)
            {
                firstRunWindow_.Show();
                if (!firstRunWindow_.IsVisible())
                {
                    throw std::runtime_error(
                        "First Run Window did not become visible.");
                }
                return;
            }
            if (!characterWindow_.IsVisible())
            {
                throw std::runtime_error(
                    "Character Window did not become visible.");
            }
        });

    if (startupRecoveryManager_.has_value())
    {
        static_cast<void>(startupRecoveryManager_->MarkHealthy());
        LocalProductEvents::Instance().Record(ProductEventKind::Session, ProductEventSource::Host, ProductEventAction::Healthy);
        static_cast<void>(startupRecoveryManager_->UpdateLastKnownGood(
            runtimeConfigRecoveryResult_));
    }

    // Optional subsystem: startup failure is logged by the server and does not
    // affect the companion. Runtime references are collected on this UI thread.
    StartControlCenterIpc();
    if (SetWindowSubclass(characterWindow_.GetHwnd(), DesktopLifeLifecycleProcedure,
            0xD35C, reinterpret_cast<DWORD_PTR>(this)))
        desktopLifeSessionNotifications_ = WTSRegisterSessionNotification(
            characterWindow_.GetHwnd(), NOTIFY_FOR_THIS_SESSION) != FALSE;

    MSG message{};
    int exitCode = EXIT_SUCCESS;

    while (true)
    {
        const BOOL messageResult = GetMessageW(&message, nullptr, 0, 0);
        if (messageResult == -1)
        {
            pendingException_ = std::make_exception_ptr(
                std::system_error(
                    static_cast<int>(GetLastError()),
                    std::system_category(),
                    "GetMessageW failed"));
            break;
        }

        if (messageResult == 0)
        {
            exitCode = static_cast<int>(message.wParam);
            break;
        }

        if (runtimeTickTimer->Matches(message))
        {
            HandleRuntimeTick();
            continue;
        }

        if (animationTickTimer->Matches(message))
        {
            HandleAnimationTick();
            continue;
        }

        if (proactiveTickTimer.has_value()
            && proactiveTickTimer->Matches(message))
        {
            HandleProactiveTick();
            continue;
        }

        if (reminderTickTimer.has_value()
            && reminderTickTimer->Matches(message))
        {
            HandleReminderTick();
            continue;
        }

        if (proactiveCompanionAvailable_
            && proactiveCompanionService_.HandleThreadMessage(message))
        {
            continue;
        }

        if (conversationCoordinator_.HandleThreadMessage(message))
        {
            continue;
        }

        if (modelDiscoveryAvailable_
            && modelDiscovery_.HandleThreadMessage(message))
        {
            continue;
        }

        if (ttsCoordinator_.HandleThreadMessage(message))
        {
            continue;
        }

        if (message.hwnd == nullptr && message.message == WM_HOTKEY)
        {
            HandleGlobalHotKey(static_cast<int>(message.wParam));
            continue;
        }

        if (message.message == WM_KEYUP && message.wParam == VK_ESCAPE)
            floatingToolEscapePendingRelease_ = false;
        if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
        {
            if ((message.lParam & (static_cast<LPARAM>(1) << 30)) == 0)
                floatingToolEscapePendingRelease_ = false;
            else if (floatingToolEscapePendingRelease_)
                continue; // Holding the tool's Esc must not repeat into host exit.
        }
        if (desktopLifeWindow_.PreTranslateMessage(message)
            || floatingMenuWindow_.PreTranslateMessage(message)
            || practiceWindow_.PreTranslateMessage(message)
            || memoWindow_.PreTranslateMessage(message)
            || todoWindow_.PreTranslateMessage(message)
            || focusWindow_.PreTranslateMessage(message)
            || reminderWindow_.PreTranslateMessage(message))
        {
            if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
                floatingToolEscapePendingRelease_ = true;
            continue;
        }
        if (chatWindow_.PreTranslateMessage(message))
        {
            continue;
        }
        if (firstRunActive_
            && firstRunWindow_.PreTranslateMessage(message))
        {
            continue;
        }

        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    practiceWindow_.Destroy();
    practiceSession_.Shutdown();
    StopControlCenterIpc();
    runtimeTickTimer->Stop();
    animationTickTimer->Stop();
    if (proactiveTickTimer.has_value())
    {
        proactiveTickTimer->Stop();
    }
    if (reminderTickTimer.has_value())
    {
        reminderTickTimer->Stop();
    }
    if (trayIconAvailable_)
    {
        trayIcon_.Destroy();
        trayIconAvailable_ = false;
    }
    modelDiscovery_.Shutdown();
    modelDiscoveryAvailable_ = false;
    ++interactionEpoch_;
    proactiveCompanionService_.SetCompletionCallback({});
    proactiveCompanionService_.Shutdown();
    proactiveCompanionAvailable_ = false;
    ttsCoordinator_.SetStatusChangedCallback({});
    ttsCoordinator_.SetSpeechEventCallback({});
    ttsCoordinator_.SetSpeechTextCallback({});
    ttsCoordinator_.Shutdown();
    conversationCoordinator_.SetCompanionBoundaryCallback({});
    conversationCoordinator_.SetAssistantReplyCompletedCallback({});
    conversationCoordinator_.Shutdown();
    firstRunWindow_.SetAiValidationCallback({});
    firstRunWindow_.SetCompleteCallback({});
    firstRunWindow_.SetCancelCallback({});
    firstRunWindow_.SetVoicePreviewCallback({});
    firstRunWindow_.SetVoiceRetryCallback({});
    firstRunWindow_.SetVoiceCancelCallback({});
    firstRunWindow_.SetModelSelectedCallback({});
    firstRunWindow_.Destroy();
    chatWindow_.SetSubmitCallback({});
    replyBubbleWindow_.SetClickCallback({});
    replyBubbleWindow_.Destroy();
    chatWindow_.Destroy();
    characterInteractionController_.Reset();
    characterRoamController_.Reset();
    characterActionController_.Reset();
    activeRoamWalkClip_.reset();
    characterRuntime_.Shutdown();
    UnregisterGlobalHotKeys();
    characterWindow_.SetResizeCallback({});
    characterWindow_.SetDisplayChangedCallback({});
    characterWindow_.SetPositionChangedCallback({});
    characterWindow_.SetMoveDragStartedCallback({});
    characterWindow_.SetClientHitTestCallback({});
    characterWindow_.SetDoubleClickCallback({});
    characterWindow_.SetPointerSequenceCompletedCallback({});
    characterWindow_.SetKeyDownCallback({});
    desktopLifeWindow_.Destroy();
    desktopLifeController_.Stop();
    if (desktopLifeSessionNotifications_)
    {
        WTSUnRegisterSessionNotification(characterWindow_.GetHwnd());
        desktopLifeSessionNotifications_ = false;
    }
    sceneRenderer_.ClearDesktopVideoPresentation();
    presentationController_.Exit(characterWindow_);
    rendererInitialized_ = false;
    sceneRenderer_.Shutdown();
    renderer_.Shutdown();
    characterWindow_.SetRightClickCallback({});
    characterWindow_.SetConsumeEscapeCallback({});
    characterWindow_.SetCloseRequestedCallback({});
    floatingMenuWindow_.Destroy();
    memoWindow_.Destroy();
    todoWindow_.Destroy();
    focusWindow_.Destroy();
    focusSession_.End();
    reminderWindow_.Destroy();
    reminderToastWindow_.Destroy();
    characterWindow_.Destroy();

    if (pendingException_)
    {
        std::rethrow_exception(pendingException_);
    }

    if (exitCode == EXIT_SUCCESS && startupRecoveryManager_.has_value())
    {
        static_cast<void>(startupRecoveryManager_->MarkClean());
    }

    return exitCode;
}

LRESULT CALLBACK CharacterApplication::DesktopLifeLifecycleProcedure(HWND window, UINT message,
    WPARAM wParam, LPARAM lParam, UINT_PTR subclassId, DWORD_PTR referenceData)
{
    auto* self = reinterpret_cast<CharacterApplication*>(referenceData);
    bool changed = false;
    if (message == WM_WTSSESSION_CHANGE)
    {
        if (wParam == WTS_SESSION_LOCK) { self->desktopLifeSessionLocked_ = true; changed = true; }
        else if (wParam == WTS_SESSION_UNLOCK) { self->desktopLifeSessionLocked_ = false; changed = true; }
    }
    else if (message == WM_POWERBROADCAST)
    {
        if (wParam == PBT_APMSUSPEND) { self->desktopLifeSystemSuspended_ = true; changed = true; }
        else if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND)
        { self->desktopLifeSystemSuspended_ = false; changed = true; }
    }
    if (changed)
    {
        if (self->desktopLifeSessionLocked_ || self->desktopLifeSystemSuspended_)
            self->DismissReplyBubble();
        try { self->desktopLifeController_.SetActive(false); }
        catch (...) { OutputDebugStringW(L"Desktop life suspension failed.\n"); }
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, DesktopLifeLifecycleProcedure, subclassId);
    return DefSubclassProc(window, message, wParam, lParam);
}

void CharacterApplication::StartControlCenterIpc() noexcept
{
    const HWND window = characterWindow_.GetHwnd();
    const auto subclassId = reinterpret_cast<UINT_PTR>(this);
    // A subclass also receives posted checks inside native modal/resize loops.
    if (!SetWindowSubclass(window, ControlCenterSubclassProcedure, subclassId,
            reinterpret_cast<DWORD_PTR>(this)))
    {
        DesktopPresentationDebugLog::Write(
            L"Control Center UI dispatch unavailable; CharacterHost continues running.");
        return;
    }
    if (!controlCenterIpcServer_.Start(window, ControlCenterCollectMessage,
            [this](std::string_view method, const MemoryJson::Value& parameters)
            {
                return HandleControlCenterCommand(method, parameters);
            }))
    {
        RemoveWindowSubclass(window, ControlCenterSubclassProcedure, subclassId);
    }
}

void CharacterApplication::StopControlCenterIpc() noexcept
{
    controlCenterIpcServer_.Stop();
    const HWND window = characterWindow_.GetHwnd();
    if (IsWindow(window))
    {
        RemoveWindowSubclass(window, ControlCenterSubclassProcedure,
            reinterpret_cast<UINT_PTR>(this));
    }
}

void CharacterApplication::OpenControlCenter(std::wstring_view page) noexcept
{
    if (!ControlCenterLauncher::Open(applicationPaths_, page))
    {
        MessageBoxW(characterWindow_.GetHwnd(),
            L"暂时无法打开控制中心。\n请确认控制中心已随 AI Friends Next 完整安装。",
            L"AI Friends Next", MB_OK | MB_ICONINFORMATION);
    }
}

std::string CharacterApplication::HandleControlCenterCommand(
    std::string_view method, const MemoryJson::Value& parameters)
{
    if (method == "diagnostics.export")
    {
        if (!parameters.HasExactlyMembers({"parentDirectory"}))
            throw std::invalid_argument("支持包导出只接受保存位置。");
        const auto* parent = parameters.FindMember("parentDirectory");
        if (parent->type != MemoryJson::ValueType::String || parent->stringValue.size() > 8192)
            throw std::invalid_argument("请选择有效的本机保存位置。");
        const RuntimeDiagnosticsContext context{applicationPaths_, appDataLayout_, runtimeConfig_,
            runtimeConfigRecoveryResult_, startupRecoveryManager_ ? &*startupRecoveryManager_ : nullptr,
            characterDefinition_, presentationController_, sceneRenderer_, conversationCoordinator_, ttsCoordinator_,
            presentationController_.IsEntered() && rendererInitialized_ && renderer_.IsPresentationReady()
                && IsWindow(characterWindow_.GetHwnd()) != FALSE};
        return diagnosticSupportBundle_.Begin(MemoryJson::Utf8ToWide(parent->stringValue), context);
    }
    if (method == "diagnostics.export-status")
    {
        if (!parameters.HasExactlyMembers({"jobId"})) throw std::invalid_argument("导出状态只接受本次操作标识。");
        const auto* id = parameters.FindMember("jobId");
        if (id->type != MemoryJson::ValueType::String || id->stringValue.size() != 32)
            throw std::invalid_argument("导出操作标识无效。");
        return diagnosticSupportBundle_.Status(id->stringValue);
    }
    const bool canSave = runtimeConfigWritesAllowed_
        && runtimeConfig_.schemaVersion == AIFriendsRuntimeConfig::CurrentSchemaVersion;
    if (firstRunActive_ && !method.ends_with(".get"))
        throw std::runtime_error("请先完成小棉的首次设置。");
    if (method.starts_with("boundaries."))
        return HandleCompanionBoundaryCommand(method, parameters);
    if (!method.starts_with("tuning."))
    {
        const ControlCenterManagementCallbacks callbacks{
            [this](const ConsumerSettings& settings) { return SaveConsumerSettings(settings); },
            [this] { return OpenUserDataFolder(); },
            [this](const std::filesystem::path& directory) { return ExportUserData(directory); },
            [this] { return ClearConversationHistory(); },
            [this] { return ClearLongTermMemory(); },
            [this] { return ResetUserData(); }};
        const bool busy = conversationCoordinator_.IsSending()
            || (proactiveCompanionAvailable_ && proactiveCompanionService_.IsGenerationInFlight());
        return controlCenterManagement_.Handle(method, parameters, runtimeConfig_,
            appDataLayout_, canSave, busy, callbacks);
    }

    const auto* pageValue = parameters.FindMember("page");
    if (!pageValue || pageValue->type != MemoryJson::ValueType::String)
        throw std::invalid_argument("Tuning page is required.");
    const std::string& page = pageValue->stringValue;
    if (page != "ai" && page != "voice" && page != "character")
        throw std::invalid_argument("Unsupported tuning page.");
    const auto updateContext = [this, &page, &method, &parameters]
    {
        controlCenterTuningContext_.optionField.clear();
        controlCenterTuningContext_.optionOffset = 0;
        if (method == "tuning.get")
        {
            const auto* field = parameters.FindMember("optionField");
            const auto* offset = parameters.FindMember("optionOffset");
            if (field || offset)
            {
                if (!field || field->type != MemoryJson::ValueType::String || field->stringValue.size() > 128
                    || !offset || offset->type != MemoryJson::ValueType::Integer
                    || offset->integerValue < 0 || offset->integerValue > 1000000)
                    throw std::invalid_argument("选项分页参数不正确。");
                controlCenterTuningContext_.optionField = field->stringValue;
                controlCenterTuningContext_.optionOffset = static_cast<std::size_t>(offset->integerValue);
            }
        }
        controlCenterTuningContext_.installRoot = applicationPaths_.installRoot;
        controlCenterTuningContext_.hasDeepSeekKey = DialogueCredentialStore::HasDeepSeekApiKey();
        controlCenterTuningContext_.playbackCapabilities = ttsCoordinator_.GetPlaybackCapabilities();
        controlCenterTuningContext_.modelError = page == "ai" ? dialogueModelError_ : ttsModelError_;
        controlCenterTuningContext_.modelsLoading = page == "ai" ? dialogueModelsLoading_ : ttsModelsLoading_;
        controlCenterTuningContext_.savedVoiceModel = savedVoiceModel_;
        controlCenterTuningContext_.voiceModelChecking = voiceModelChecking_;
        controlCenterTuningContext_.selectedVoiceModelReady = IsSelectedVoiceModelReady();
        controlCenterTuningContext_.voicePreviewRunning = controlCenterVoicePreviewRequestId_ != 0;
        desktopLifeController_.Configure(applicationPaths_.installRoot,
            runtimeConfig_.desktop.IsVideoScene(),
            runtimeConfig_.desktop.videoAutoplay, runtimeConfig_.desktop.sceneId);
        controlCenterTuningContext_.desktopLifeAvailableActions = desktopLifeController_.AvailableActions();
    };
    updateContext();
    bool resetDrafts = false;

    const auto applyValues = [this, &page, &parameters]
    {
        const auto* values = parameters.FindMember("values");
        if (!values) return;
        AIFriendsRuntimeConfig candidate = runtimeConfig_;
        ControlCenterTuning::ApplyValues(page, *values, candidate, controlCenterTuningContext_);
        ApplyControlCenterTuning(page, candidate);
    };
    if (method == "tuning.preview")
    {
        applyValues();
    }
    else if (method == "tuning.save")
    {
        if (!canSave) throw std::runtime_error("当前设置受到恢复保护，暂时无法保存。");
        applyValues();
        if (!runtimeConfig_.voice.modelDir.empty() && runtimeConfig_.voice.modelDir != savedVoiceModel_
            && !IsSelectedVoiceModelReady())
            throw std::runtime_error("新模型路径尚未成功加载，未保存；请在声音页检查并加载，或撤销更改。");
        const auto* values = parameters.FindMember("values");
        const auto* key = values ? values->FindMember("dialogue.deepSeek.apiKey") : nullptr;
        DeepSeekCredentialBackup credentialBackup;
        bool credentialChanged = false;
        if (key)
        {
            if (key->type != MemoryJson::ValueType::String)
                throw std::invalid_argument("API key must be a string.");
            if (!key->stringValue.empty())
            {
                if (!credentialBackup.Capture())
                    throw std::runtime_error("暂时无法备份现有密钥，本次更改尚未保存。");
                std::wstring secret = MemoryJson::Utf8ToWide(key->stringValue);
                const bool saved = DialogueCredentialStore::WriteDeepSeekApiKey(secret);
                SecureZeroMemory(secret.data(), secret.size() * sizeof(wchar_t));
                if (!saved) throw std::runtime_error("Windows 凭据管理器未能保存密钥。");
                credentialChanged = true;
            }
        }
        if (!SaveCharacterTuning())
        {
            if (credentialChanged && !credentialBackup.Restore())
                throw std::runtime_error("参数保存失败，密钥已更新但未能回退。请重试保存；当前预览仍然有效。");
            throw std::runtime_error("参数保存失败，密钥保持原值。当前预览仍然有效，请重试保存。");
        }
        if (credentialChanged && runtimeConfig_.dialogue.provider == ChatProvider::DeepSeek)
            RefreshDialogueModels();
    }
    else if (method == "tuning.reload")
    {
        ReloadCharacterTuning();
        resetDrafts = true;
    }
    else if (method == "tuning.defaults")
    {
        ResetCharacterTuning();
        resetDrafts = true;
    }
    else if (method == "tuning.models")
    {
        applyValues();
        if (!modelDiscoveryAvailable_) throw std::runtime_error("模型发现服务暂时不可用。");
        if (page == "ai") RefreshDialogueModels();
        else if (page == "voice") RefreshTtsModels();
    }
    else if (method == "tuning.action")
    {
        const auto* actionValue = parameters.FindMember("action");
        if (!actionValue || actionValue->type != MemoryJson::ValueType::String)
            throw std::invalid_argument("Tuning action is required.");
        const std::string& action = actionValue->stringValue;
        if (page == "ai" && action == "clearDeepSeekKey")
        {
            applyValues();
            if (!DialogueCredentialStore::DeleteDeepSeekApiKey())
                throw std::runtime_error("Windows 凭据管理器未能清除密钥。");
            resetDrafts = true;
        }
        else if (page == "voice" && action == "restoreBaseline")
        {
            applyValues();
            auto voice = runtimeConfig_.voice;
            ControlCenterTuning::RestoreVoiceBaseline(voice);
            HandleVoiceChanged(voice);
            resetDrafts = true;
        }
        else if (page == "voice" && action == "stopPreview")
        {
            if (controlCenterVoicePreviewRequestId_ != 0) ttsCoordinator_.Interrupt();
        }
        else if (page == "voice" && (action == "applyModel" || action == "previewVoice" || action == "selectModelFolder"))
        {
            applyValues();
            if (action == "applyModel")
            {
                if (!ApplyVoiceModel())
                    throw std::runtime_error(MemoryJson::WideToUtf8(controlCenterTuningContext_.voiceDiagnostic));
            }
            else if (action == "previewVoice")
            {
                if (!IsSelectedVoiceModelReady())
                    throw std::runtime_error("请先检查并加载当前草稿中的模型，再进行真实试听。");
                ttsCoordinator_.Interrupt();
                controlCenterVoicePreviewRequestId_ = SpeakWithExpression(L"晚上好呀，今天过得怎么样？");
                if (controlCenterVoicePreviewRequestId_ == 0)
                    throw std::runtime_error("试听未能开始，请检查声音状态与输出设备。");
                controlCenterTuningContext_.voiceSelectionDiagnostic = L"正在生成真实试听语音…";
            }
        }
        else if (page == "character")
        {
            applyValues();
            if (action == "resume") ResumeRuntimeExpression();
            else if (action.starts_with("desktop."))
            {
                if (!HandleDesktopLifeAction(action))
                    throw std::runtime_error("桌面互动暂不可用，请检查真人场景素材或选择其他动作。");
            }
            else if (const auto expression = ParseCharacterExpressionId(action))
                HandlePreviewExpression(*expression);
            else if (action.starts_with("pose.") || action.starts_with("effect.")
                || action.starts_with("animation:") || action.starts_with("mouth:"))
                HandleCharacterVisualAction(action);
            else throw std::invalid_argument("Unsupported character action.");
        }
        else throw std::invalid_argument("Unsupported tuning action.");
    }
    else if (method != "tuning.get")
    {
        throw std::invalid_argument("Unsupported tuning method.");
    }
    updateContext();
    std::string result = ControlCenterTuning::Serialize(page, runtimeConfig_, controlCenterTuningContext_);
    result.pop_back();
    result += runtimeConfigWritesAllowed_
        && runtimeConfig_.schemaVersion == AIFriendsRuntimeConfig::CurrentSchemaVersion
        ? ",\"canSave\":true" : ",\"canSave\":false";
    if (resetDrafts) result += ",\"resetDrafts\":true";
    if (method == "tuning.reload" || method == "tuning.defaults")
        result += ",\"resetScope\":\"all\"";
    return result + '}';
}

void CharacterApplication::ApplyControlCenterTuning(
    std::string_view page, const AIFriendsRuntimeConfig& config)
{
    if (page == "ai")
    {
        const auto& before = runtimeConfig_.dialogue;
        const auto& after = config.dialogue;
        if (before.provider != after.provider || before.ollama.endpoint != after.ollama.endpoint
            || before.ollama.model != after.ollama.model || before.deepSeek.model != after.deepSeek.model)
            HandleDialogueChanged(after);
        HandleProactiveChanged(config.proactive);
        HandleReminderChanged(config.reminder);
    }
    else if (page == "voice")
    {
        HandleVoiceChanged(config.voice);
    }
    else if (page == "character")
    {
        ApplyCharacterAppearance(config.character.appearanceId);
        runtimeConfig_.character.posesEnabled = config.character.posesEnabled;
        runtimeConfig_.character.effectsEnabled = config.character.effectsEnabled;
        runtimeConfig_.character.ambientMotionEnabled = config.character.ambientMotionEnabled;
        HandleTuningPlacementChanged(config.character.placement);
        HandleFloatingScaleChanged(config.character.floatingScale);
        if (runtimeConfig_.desktop.targetMonitorDevice != config.desktop.targetMonitorDevice
            || runtimeConfig_.desktop.sceneId != config.desktop.sceneId
            || runtimeConfig_.desktop.videoAutoplay != config.desktop.videoAutoplay)
            HandleDesktopChanged(config.desktop);
        HandleMotionChanged(config.motion);
        HandleLifeChanged(config.life);
        HandleRoamChanged(config.roam);
    }
}

LRESULT CALLBACK CharacterApplication::ControlCenterSubclassProcedure(
    HWND window, UINT message, WPARAM wParam, LPARAM lParam,
    UINT_PTR subclassId, DWORD_PTR referenceData)
{
    if (message == ControlCenterCollectMessage)
    {
        auto* self = reinterpret_cast<CharacterApplication*>(referenceData);
        self->controlCenterIpcServer_.ProcessPendingCollection({
            self->applicationPaths_, self->appDataLayout_, self->runtimeConfig_,
            self->runtimeConfigRecoveryResult_,
            self->startupRecoveryManager_ ? &*self->startupRecoveryManager_ : nullptr,
            self->characterDefinition_, self->presentationController_, self->sceneRenderer_,
            self->conversationCoordinator_, self->ttsCoordinator_,
            self->presentationController_.IsEntered() && self->rendererInitialized_
                && self->renderer_.IsPresentationReady() && IsWindow(window) != FALSE,
            &self->practiceSession_});
        return 0;
    }
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(window, ControlCenterSubclassProcedure, subclassId);
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

void CharacterApplication::RegisterGlobalHotKeys() noexcept
{
    SetLastError(ERROR_SUCCESS);
    presentationToggleHotKeyRegistered_ = RegisterHotKey(
        nullptr,
        PresentationToggleHotKeyId,
        PresentationToggleHotKeyModifiers,
        PresentationToggleVirtualKey) != FALSE;
    if (presentationToggleHotKeyRegistered_)
    {
        DesktopPresentationDebugLog::Write(
            L"RegisterHotKey Ctrl+Alt+D succeeded for the UI thread message queue.");
    }
    else
    {
        const DWORD error = GetLastError();
        LogHotKeyRegistrationFailure(
            L"Ctrl+Alt+D",
            PresentationToggleHotKeyId,
            PresentationToggleHotKeyModifiers,
            PresentationToggleVirtualKey,
            error);
    }

    SetLastError(ERROR_SUCCESS);
    forceRestoreHotKeyRegistered_ = RegisterHotKey(
        nullptr,
        ForceRestoreFloatingHotKeyId,
        ForceRestoreFloatingHotKeyModifiers,
        ForceRestoreFloatingVirtualKey) != FALSE;
    if (forceRestoreHotKeyRegistered_)
    {
        DesktopPresentationDebugLog::Write(
            L"RegisterHotKey Ctrl+Alt+F succeeded for the UI thread message queue.");
    }
    else
    {
        const DWORD error = GetLastError();
        LogHotKeyRegistrationFailure(
            L"Ctrl+Alt+F",
            ForceRestoreFloatingHotKeyId,
            ForceRestoreFloatingHotKeyModifiers,
            ForceRestoreFloatingVirtualKey,
            error);
    }

    const ChatHotKeyResolution chatHotKeyResolution = ResolveChatHotKey();
    if (chatHotKeyResolution.hasInvalidOverride)
    {
        DesktopPresentationDebugLog::Write(
            L"AI_FRIENDS_CHAT_HOTKEY is invalid; using Ctrl+Shift+Alt+X.");
    }
    const HotKeyBinding chatHotKey = chatHotKeyResolution.binding;
    SetLastError(ERROR_SUCCESS);
    chatToggleHotKeyRegistered_ = RegisterHotKey(
        nullptr,
        ChatToggleHotKeyId,
        chatHotKey.modifiers,
        chatHotKey.virtualKey) != FALSE;
    if (chatToggleHotKeyRegistered_)
    {
        std::wostringstream message;
        message << L"RegisterHotKey Chat Overlay succeeded; id=" << ChatToggleHotKeyId
                << L", modifiers=0x" << std::hex << std::uppercase
                << chatHotKey.modifiers
                << L", virtualKey=0x" << chatHotKey.virtualKey << L".";
        DesktopPresentationDebugLog::Write(message.str());
    }
    else
    {
        const DWORD error = GetLastError();
        LogHotKeyRegistrationFailure(
            L"Chat Overlay",
            ChatToggleHotKeyId,
            chatHotKey.modifiers,
            chatHotKey.virtualKey,
            error);
    }

    {
        SetLastError(ERROR_SUCCESS);
        tuningToggleHotKeyRegistered_ = RegisterHotKey(
            nullptr,
            TuningToggleHotKeyId,
            TuningToggleHotKeyModifiers,
            TuningToggleVirtualKey) != FALSE;
        if (tuningToggleHotKeyRegistered_)
        {
            DesktopPresentationDebugLog::Write(
                L"RegisterHotKey Ctrl+Shift+Alt+P succeeded for Runtime Tuning Panel.");
        }
        else
        {
            LogHotKeyRegistrationFailure(
                L"Runtime Tuning Panel Ctrl+Shift+Alt+P",
                TuningToggleHotKeyId,
                TuningToggleHotKeyModifiers,
                TuningToggleVirtualKey,
                GetLastError());
        }
    }
}

void CharacterApplication::UnregisterGlobalHotKeys() noexcept
{
    if (presentationToggleHotKeyRegistered_)
    {
        if (!UnregisterHotKey(nullptr, PresentationToggleHotKeyId))
        {
            DesktopPresentationDebugLog::WriteWin32Failure(
                L"UnregisterHotKey Ctrl+Alt+D",
                GetLastError());
        }
        presentationToggleHotKeyRegistered_ = false;
    }

    if (forceRestoreHotKeyRegistered_)
    {
        if (!UnregisterHotKey(nullptr, ForceRestoreFloatingHotKeyId))
        {
            DesktopPresentationDebugLog::WriteWin32Failure(
                L"UnregisterHotKey Ctrl+Alt+F",
                GetLastError());
        }
        forceRestoreHotKeyRegistered_ = false;
    }

    if (chatToggleHotKeyRegistered_)
    {
        if (!UnregisterHotKey(nullptr, ChatToggleHotKeyId))
        {
            DesktopPresentationDebugLog::WriteWin32Failure(
                L"UnregisterHotKey Chat Overlay",
                GetLastError());
        }
        chatToggleHotKeyRegistered_ = false;
    }

    if (tuningToggleHotKeyRegistered_)
    {
        if (!UnregisterHotKey(nullptr, TuningToggleHotKeyId))
        {
            DesktopPresentationDebugLog::WriteWin32Failure(
                L"UnregisterHotKey Runtime Tuning Panel",
                GetLastError());
        }
        tuningToggleHotKeyRegistered_ = false;
    }
}

void CharacterApplication::HandleGlobalHotKey(int hotKeyId) noexcept
{
    if (firstRunActive_)
    {
        firstRunWindow_.Show();
        return;
    }
    std::wostringstream event;
    event << L"WM_HOTKEY id=" << hotKeyId
          << L" controllerState="
          << GetPresentationModeName(presentationController_.GetMode())
          << L" desktopActive=" << presentationController_.IsDesktopActive()
          << L" characterHwnd=0x" << std::hex << std::uppercase
          << reinterpret_cast<std::uintptr_t>(characterWindow_.GetHwnd())
          << std::dec;
    DesktopPresentationDebugLog::Write(event.str());

    if (hotKeyId == ChatToggleHotKeyId && chatToggleHotKeyRegistered_)
    {
        if (chatWindow_.IsVisible())
        {
            chatWindow_.Hide();
        }
        else
        {
            ShowChatComposerForInteraction();
        }
        return;
    }

    if (hotKeyId == TuningToggleHotKeyId
        && tuningToggleHotKeyRegistered_)
    {
        OpenControlCenter(L"general");
        return;
    }

    if (hotKeyId == ForceRestoreFloatingHotKeyId
        && forceRestoreHotKeyRegistered_)
    {
        ShowFloatingPresentation();
        return;
    }

    if (hotKeyId != PresentationToggleHotKeyId
        || !presentationToggleHotKeyRegistered_)
    {
        return;
    }

    TogglePresentation();
}

void CharacterApplication::HandleTrayIconCommand(
    TrayIconCommand command) noexcept
{
    if (firstRunActive_ && command != TrayIconCommand::Exit)
    {
        firstRunWindow_.Show();
        return;
    }
    switch (command)
    {
    case TrayIconCommand::Chat:
        ShowChatComposerForInteraction();
        break;
    case TrayIconCommand::Settings:
        OpenControlCenter(L"general");
        break;
    case TrayIconCommand::OnlineApiUsage:
        OpenControlCenter(L"usage");
        break;
    case TrayIconCommand::Floating:
        ShowFloatingPresentation();
        break;
    case TrayIconCommand::Desktop:
        ShowDesktopPresentation();
        break;
    case TrayIconCommand::DesktopLife:
        static_cast<void>(HandleDesktopLifeAction("desktop.openControls"));
        break;
    case TrayIconCommand::Exit:
        characterWindow_.Close();
        break;
    }
}

void CharacterApplication::ShowChatComposerForInteraction() noexcept
{
    desktopClipAudioSuppressed_ = true;
    desktopLifeController_.SetAudioOptions(false, 0);
    HideFloatingTools();
    characterInteractionController_.Cancel();
    headTouchBlockedForPointerSequence_ = false;
    NotifyMeaningfulInteraction();
    DismissReplyBubble();
    if (!presentationController_.IsDesktopActive())
    {
        CancelFloatingRoam(true);
        characterRoamController_.ScheduleNextAutoRoam(
            CharacterRuntime::Clock::now());
    }
    if (!chatWindow_.IsVisible())
    {
        RECT characterRectangle{};
        RECT workRectangle{};
        unsigned int dpi = USER_DEFAULT_SCREEN_DPI;
        if (TryGetCharacterScreenPlacement(
                characterRectangle,
                workRectangle,
                dpi))
        {
            chatWindow_.PositionNearRectangle(
                characterRectangle,
                workRectangle,
                dpi);
        }
    }
    chatWindow_.Show();
}

bool CharacterApplication::FloatingToolsVisible() const noexcept
{
    return floatingMenuWindow_.IsVisible() || memoWindow_.IsVisible() || todoWindow_.IsVisible()
        || practiceWindow_.IsVisible()
        || focusWindow_.IsVisible() || reminderWindow_.IsVisible() || reminderToastWindow_.IsVisible();
}

void CharacterApplication::HideFloatingTools() noexcept
{
    practiceWindow_.Hide(); // Hidden practice pauses; its draft/context remain in memory.
    floatingMenuWindow_.Hide();
    memoWindow_.Hide(); // In-process draft stays in the single editor instance.
    todoWindow_.Hide(); // Its independent draft is retained as well.
    focusWindow_.Hide(); // The countdown continues while its bar is hidden.
    reminderWindow_.Hide();
    reminderToastWindow_.Hide();
}

bool CharacterApplication::ConsumeFloatingToolEscape() noexcept
{
    if (practiceWindow_.IsVisible())
    {
        practiceWindow_.Hide();
        floatingToolEscapePendingRelease_ = true;
        return true;
    }
    if (reminderWindow_.IsVisible() || reminderToastWindow_.IsVisible())
    {
        reminderWindow_.Hide();
        reminderToastWindow_.Hide();
        floatingToolEscapePendingRelease_ = true;
        return true;
    }
    if (floatingMenuWindow_.IsVisible())
    {
        floatingMenuWindow_.Hide();
        floatingToolEscapePendingRelease_ = true;
        return true;
    }
    if (memoWindow_.IsVisible())
    {
        memoWindow_.Hide();
        floatingToolEscapePendingRelease_ = true;
        return true;
    }
    if (todoWindow_.IsVisible())
    {
        todoWindow_.Hide();
        floatingToolEscapePendingRelease_ = true;
        return true;
    }
    if (focusWindow_.IsVisible())
    {
        focusWindow_.Hide();
        floatingToolEscapePendingRelease_ = true;
        return true;
    }
    return false;
}

bool CharacterApplication::ConfirmFloatingToolExit() noexcept
{
    if (memoWindow_.IsBusy() || todoWindow_.IsBusy()) return false;
    if (!practiceWindow_.ConfirmExit()) return false;
    focusWindow_.Hide(); // Do not end the session if a notebook cancels exit.
    reminderWindow_.Hide();
    reminderToastWindow_.Hide();
    // Prompt one notebook at a time. Cancel/save failure leaves that page open;
    // the other page retains its own in-process draft until the next attempt.
    todoWindow_.Hide();
    if (!memoWindow_.ConfirmExit()) return false;
    memoWindow_.Hide();
    return todoWindow_.ConfirmExit();
}

void CharacterApplication::SynchronizeFloatingTools() noexcept
{
    if (presentationController_.IsDesktopActive()) HideFloatingTools();
    practiceWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    practiceWindow_.ClampToWorkArea();
    floatingMenuWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    memoWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    todoWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    focusWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    reminderWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    reminderToastWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    floatingMenuWindow_.ClampToWorkArea();
    memoWindow_.ClampToWorkArea();
    todoWindow_.ClampToWorkArea();
    focusWindow_.ClampToWorkArea();
    reminderWindow_.ClampToWorkArea();
    reminderToastWindow_.ClampToWorkArea();
}

void CharacterApplication::ToggleFloatingMenu() noexcept
{
    if (firstRunActive_ || memoService_.IsStopped() || todoService_.IsStopped()
        || memoWindow_.IsBusy() || todoWindow_.IsBusy()
        || !rendererInitialized_ || presentationTransitionInProgress_
        || presentationController_.IsDesktopActive()) return;
    if (floatingMenuWindow_.IsVisible()) { floatingMenuWindow_.Hide(); return; }
    try
    {
        CancelFloatingRoam(true);
        characterRoamController_.ScheduleNextAutoRoam(CharacterRuntime::Clock::now());
        RECT anchor{}, work{};
        UINT dpi = USER_DEFAULT_SCREEN_DPI;
        if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return;
        floatingMenuWindow_.onAction = [this](FloatingMenuAction action) { OpenFloatingTool(action); };
        floatingMenuWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
            runtimeConfig_.display.floatingAlwaysOnTop);
        NotifyMeaningfulInteraction();
    }
    catch (...)
    {
        floatingMenuWindow_.Hide();
        MessageBoxW(characterWindow_.GetHwnd(), L"轻量菜单暂时无法打开，请稍后重试。",
            L"小棉", MB_OK | MB_ICONWARNING);
    }
}

void CharacterApplication::OpenFloatingTool(FloatingMenuAction action) noexcept
{
    if (memoService_.IsStopped() || todoService_.IsStopped() || memoWindow_.IsBusy()
        || todoWindow_.IsBusy() || presentationTransitionInProgress_
        || presentationController_.IsDesktopActive()) return;
    if (action == FloatingMenuAction::Tools)
    {
        floatingMenuWindow_.ShowTools();
        return;
    }
    floatingMenuWindow_.Hide();
    if (action != FloatingMenuAction::Practice) practiceWindow_.Hide();
    if (action == FloatingMenuAction::GeneralSettings
        || action == FloatingMenuAction::CharacterSettings
        || action == FloatingMenuAction::ChatSettings
        || action == FloatingMenuAction::DataSettings
        || action == FloatingMenuAction::PrivacySettings
        || action == FloatingMenuAction::VoiceSettings)
    {
        HideFloatingTools();
        chatWindow_.Hide();
        const std::wstring_view page = action == FloatingMenuAction::CharacterSettings ? L"character"
            : action == FloatingMenuAction::ChatSettings ? L"ai"
            : action == FloatingMenuAction::DataSettings ? L"data"
            : action == FloatingMenuAction::PrivacySettings ? L"privacy"
            : action == FloatingMenuAction::VoiceSettings ? L"voice" : L"general";
        OpenControlCenter(page);
        return;
    }
    if (action == FloatingMenuAction::Chat) { ShowChatComposerForInteraction(); return; }
    if (action == FloatingMenuAction::More)
    {
        HideFloatingTools();
        chatWindow_.Hide();
        OpenControlCenter(L"general");
        return;
    }
    try
    {
        CancelFloatingRoam(true);
        characterRoamController_.ScheduleNextAutoRoam(CharacterRuntime::Clock::now());
        RECT anchor{}, work{};
        UINT dpi = USER_DEFAULT_SCREEN_DPI;
        if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return;
        if (action != FloatingMenuAction::Reminder) reminderWindow_.Hide();
        if (action == FloatingMenuAction::Practice)
        {
            practiceWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop, conversationCoordinator_.GetRequestOptions());
            memoWindow_.Hide(); todoWindow_.Hide(); focusWindow_.Hide();
        }
        else if (action == FloatingMenuAction::Reminder)
        {
            reminderWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop);
            memoWindow_.Hide();
            todoWindow_.Hide();
            focusWindow_.Hide();
        }
        else if (action == FloatingMenuAction::Focus)
        {
            focusWindow_.onSessionChanged = [this](bool completed) noexcept
            {
                HandleFocusSessionChanged(completed);
            };
            focusWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop);
            memoWindow_.Hide();
            todoWindow_.Hide();
        }
        else if (action == FloatingMenuAction::Todo)
        {
            todoService_.Initialize(appDataLayout_.todosPath);
            todoWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop);
            memoWindow_.Hide();
            focusWindow_.Hide();
        }
        else
        {
            memoService_.Initialize(appDataLayout_.memosPath);
            memoWindow_.onCopyToTodo = [this](std::wstring_view id, std::wstring_view text)
            {
                todoService_.Initialize(appDataLayout_.todosPath);
                return CopyMemoToTodo(memoService_, todoService_, id, text);
            };
            memoWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop);
            todoWindow_.Hide();
            focusWindow_.Hide();
        }
        chatWindow_.Hide(); // ChatWindow::Hide preserves its own input text.
        NotifyMeaningfulInteraction();
    }
    catch (...)
    {
        MessageBoxW(characterWindow_.GetHwnd(), action == FloatingMenuAction::Practice
            ? L"外语练习暂时无法打开，请稍后重试。" : action == FloatingMenuAction::Focus
            ? L"专注条暂时无法打开，请稍后重试。" : action == FloatingMenuAction::Reminder
            ? L"提醒页暂时无法打开，请稍后重试。" : action == FloatingMenuAction::Todo
            ? L"待办窗口暂时无法打开，请稍后重试。" : L"备忘录窗口暂时无法打开，请稍后重试。",
            L"小棉", MB_OK | MB_ICONWARNING);
    }
}

void CharacterApplication::HandleFocusSessionChanged(bool completed) noexcept
{
    // A temporary eligibility gate, separate from the user's persisted quiet
    // hours / Companion Pause / roam settings. Manual chat and reminders keep
    // their existing paths; starting a timer never interrupts current speech.
    NotifyMeaningfulInteraction();
    returnProactiveOpportunity_.reset();
    CancelFloatingRoam(true);
    characterRoamController_.ScheduleNextAutoRoam(CharacterRuntime::Clock::now());
    if (completed && trayIconAvailable_) trayIcon_.NotifyFocusCompleted();
}

bool CharacterApplication::TryGetCharacterScreenPlacement(
    RECT& characterRectangle,
    RECT& workRectangle,
    unsigned int& dpi) const noexcept
{
    const HWND characterWindow = characterWindow_.GetHwnd();
    if (!rendererInitialized_ || characterWindow == nullptr)
    {
        return false;
    }

    const RECT characterClientRectangle = GetReplyAnchorRectangle();
    if (characterClientRectangle.right <= characterClientRectangle.left
        || characterClientRectangle.bottom <= characterClientRectangle.top)
    {
        return false;
    }

    POINT topLeft{
        characterClientRectangle.left,
        characterClientRectangle.top};
    POINT bottomRight{
        characterClientRectangle.right,
        characterClientRectangle.bottom};
    if (!ClientToScreen(characterWindow, &topLeft)
        || !ClientToScreen(characterWindow, &bottomRight))
    {
        return false;
    }

    characterRectangle = RECT{
        topLeft.x,
        topLeft.y,
        bottomRight.x,
        bottomRight.y};
    const HMONITOR targetMonitor = MonitorFromRect(
        &characterRectangle,
        MONITOR_DEFAULTTONEAREST);
    for (const DisplayMonitorInfo& monitor : EnumerateDisplayMonitorInfo())
    {
        if (monitor.handle == targetMonitor)
        {
            workRectangle = monitor.workRectangle;
            dpi = GetDpiForWindow(characterWindow);
            return dpi != 0;
        }
    }

    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(targetMonitor, &monitorInfo))
    {
        return false;
    }
    workRectangle = monitorInfo.rcWork;
    dpi = GetDpiForWindow(characterWindow);
    return dpi != 0;
}

void CharacterApplication::ShowFloatingPresentation() noexcept
{
    if (ApplyDisplayMode(DisplayMode::Floating, true, true))
    {
        SynchronizeDisplayModeFromPresentation(true);
    }
}

void CharacterApplication::ShowDesktopPresentation() noexcept
{
    if (ApplyDisplayMode(DisplayMode::Desktop, false, true))
    {
        SynchronizeDisplayModeFromPresentation(true);
    }
}

void CharacterApplication::TogglePresentation() noexcept
{
    if (!presentationController_.IsDesktopActive()) HideFloatingTools();
    DesktopPresentationDebugLog::LogWindowState(
        L"Presentation toggle BEFORE",
        characterWindow_.GetHwnd());
    if (!BeginPresentationTransition())
    {
        return;
    }

    NotifyMeaningfulInteraction();
    if (!presentationController_.IsDesktopActive())
    {
        DismissReplyBubble();
    }

    DesktopPresentationDebugLog::Write(
        presentationController_.IsDesktopActive()
            ? L"Presentation toggle target: Floating."
            : L"Presentation toggle target: Desktop.");
    const bool switched = presentationController_.Toggle(characterWindow_);
    CompletePresentationTransition();
    DesktopPresentationDebugLog::LogWindowState(
        switched
            ? L"Presentation toggle AFTER success"
            : L"Presentation toggle AFTER failure",
        characterWindow_.GetHwnd());
    if (switched)
    {
        SynchronizeDisplayModeFromPresentation(true);
    }
}

bool CharacterApplication::ApplyDisplayMode(
    DisplayMode mode,
    bool forceFloating,
    bool notifyInteraction) noexcept
{
    if (mode == DisplayMode::Desktop) HideFloatingTools();
    const bool desktopActive = presentationController_.IsDesktopActive();
    if ((mode == DisplayMode::Desktop && desktopActive)
        || (mode == DisplayMode::Floating && !desktopActive && !forceFloating))
    {
        return true;
    }
    if (!BeginPresentationTransition())
    {
        return false;
    }

    if (notifyInteraction)
    {
        NotifyMeaningfulInteraction();
    }
    if (mode == DisplayMode::Desktop)
    {
        DismissReplyBubble();
    }

    const bool applied = mode == DisplayMode::Desktop
        ? presentationController_.EnterDesktop(characterWindow_)
        : presentationController_.ForceRestoreFloating(characterWindow_);
    CompletePresentationTransition();
    const bool requestedModeIsActive = mode == DisplayMode::Desktop
        ? presentationController_.IsDesktopActive()
        : !presentationController_.IsDesktopActive();
    DesktopPresentationDebugLog::Write(
        applied && requestedModeIsActive
            ? L"Saved display mode was applied."
            : L"Saved display mode could not be applied; a valid presentation remains active.");
    return applied && requestedModeIsActive;
}

void CharacterApplication::SynchronizeDisplayModeFromPresentation(
    bool persist) noexcept
{
    runtimeConfig_.display.mode = presentationController_.IsDesktopActive()
        ? DisplayMode::Desktop
        : DisplayMode::Floating;
    if (persist && !SaveRuntimeConfig(runtimeConfig_))
    {
        DesktopPresentationDebugLog::Write(
            L"Display mode changed in the running application but could not be persisted.");
    }
}

bool CharacterApplication::SaveRuntimeConfig(
    const AIFriendsRuntimeConfig& config) noexcept
{
    if (!runtimeConfigWritesAllowed_)
    {
        DesktopPresentationDebugLog::Write(
            L"Runtime config save was blocked to preserve an unreadable or unsupported source file.");
        return false;
    }
    if (!config.voice.modelDir.empty() && config.voice.modelDir != savedVoiceModel_
        && (config.voice.modelDir != runtimeConfig_.voice.modelDir || !IsSelectedVoiceModelReady()))
    {
        controlCenterTuningContext_.voiceSelectionDiagnostic = L"新模型路径尚未成功加载，未保存；请检查并加载，或撤销更改。";
        return false;
    }
    const bool saved = RuntimeTuningStore::Save(runtimeConfigPath_, config);
    if (saved) savedVoiceModel_ = config.voice.modelDir;
    return saved;
}

void CharacterApplication::ReconcileAutoStartup() noexcept
{
    if (!autoStartupReconciliationAllowed_)
    {
        DesktopPresentationDebugLog::Write(
            L"Auto startup reconciliation was skipped because the runtime config was not safely loaded or recovered.");
        return;
    }
    if (!runtimeConfig_.onboardingCompleted)
    {
        return;
    }
    if (runtimeConfig_.schemaVersion
        != AIFriendsRuntimeConfig::CurrentSchemaVersion)
    {
        DesktopPresentationDebugLog::Write(
            L"Auto startup reconciliation was skipped because the runtime config schema is newer than this application supports.");
        return;
    }
    try
    {
        static_cast<void>(AutoStartup::Reconcile(
            runtimeConfig_.startup.enabled,
            applicationPaths_.executablePath));
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Auto startup reconciliation could not resolve the current executable path.");
    }
}

std::optional<std::wstring> CharacterApplication::ValidateFirstRunAi(
    ConsumerAiMode mode,
    std::wstring_view apiKey) const
{
    if (mode == ConsumerAiMode::Byok)
    {
        const bool hasVisibleCharacter = std::any_of(
            apiKey.begin(),
            apiKey.end(),
            [](wchar_t character)
            {
                return !std::iswspace(character);
            });
        return hasVisibleCharacter
            ? std::nullopt
            : std::optional<std::wstring>(
                L"请输入 DeepSeek API Key 后再继续。");
    }
    if (!localAiAvailable_.has_value())
    {
        return std::wstring(
            L"正在检查本机 Ollama，请稍后重试。");
    }
    if (!*localAiAvailable_)
    {
        return std::wstring(
            L"未检测到可用的本机 Ollama 模型。请先启动 Ollama 并安装所需模型，或选择使用自己的 API。");
    }
    return std::nullopt;
}

FirstRunCompletionResult CharacterApplication::CompleteFirstRun(
    const FirstRunDraft& draft,
    std::wstring_view apiKey) noexcept
{
    if (!firstRunActive_ || !draft.privacyAccepted
        || runtimeConfig_.schemaVersion
            != AIFriendsRuntimeConfig::CurrentSchemaVersion)
    {
        return FirstRunCompletionResult::ConfigSaveFailed;
    }
    if (!draft.voicePreviewConfirmed)
    {
        return FirstRunCompletionResult::VoiceNotConfirmed;
    }
    if (!IsSelectedVoiceModelReady() || draft.modelDir != runtimeConfig_.voice.modelDir)
    {
        return FirstRunCompletionResult::VoiceUnavailable;
    }

    try
    {
        AIFriendsRuntimeConfig candidate =
            FirstRunFlow::BuildCompletedConfig(runtimeConfig_, draft);
        const std::filesystem::path& executablePath =
            applicationPaths_.executablePath;
        const bool previousStartupEnabled = runtimeConfig_.startup.enabled;
        DisplayRuntimeConfig previousDisplay = runtimeConfig_.display;
        previousDisplay.mode = presentationController_.IsDesktopActive()
            ? DisplayMode::Desktop
            : DisplayMode::Floating;
        const bool usesByok =
            draft.settings.aiMode == ConsumerAiMode::Byok;
        DeepSeekCredentialBackup credentialBackup;
        if (usesByok && !credentialBackup.Capture())
        {
            return FirstRunCompletionResult::CredentialSaveFailed;
        }

        bool credentialTouched = false;
        const auto rollback = [this, &credentialBackup, &credentialTouched,
                               previousStartupEnabled, previousDisplay,
                               &executablePath]() noexcept
        {
            if (credentialTouched && !credentialBackup.Restore())
            {
                DesktopPresentationDebugLog::Write(
                    L"First Run rollback could not restore the prior Credential Manager state.");
            }
            if (!AutoStartup::Apply(previousStartupEnabled, executablePath))
            {
                DesktopPresentationDebugLog::Write(
                    L"First Run rollback could not restore the prior auto startup state.");
            }
            presentationController_.SetFloatingAlwaysOnTop(
                previousDisplay.floatingAlwaysOnTop);
            if (!ApplyDisplayMode(previousDisplay.mode, false, false))
            {
                DesktopPresentationDebugLog::Write(
                    L"First Run rollback could not restore the prior display mode.");
            }
            if (!presentationController_.ApplyFloatingZOrder(characterWindow_))
            {
                DesktopPresentationDebugLog::Write(
                    L"First Run rollback could not restore the prior Floating z-order.");
            }
            characterWindow_.SetVisible(false);
        };

        if (!AutoStartup::Apply(candidate.startup.enabled, executablePath))
        {
            rollback();
            return FirstRunCompletionResult::StartupUpdateFailed;
        }
        presentationController_.SetFloatingAlwaysOnTop(
            candidate.display.floatingAlwaysOnTop);
        if (!ApplyDisplayMode(candidate.display.mode, false, false)
            || !presentationController_.ApplyFloatingZOrder(characterWindow_))
        {
            rollback();
            return FirstRunCompletionResult::DisplayUpdateFailed;
        }
        if (usesByok)
        {
            credentialTouched = true;
            if (!DialogueCredentialStore::WriteDeepSeekApiKey(apiKey))
            {
                rollback();
                return FirstRunCompletionResult::CredentialSaveFailed;
            }
        }
        if (!SaveRuntimeConfig(candidate))
        {
            rollback();
            return FirstRunCompletionResult::ConfigSaveFailed;
        }

        runtimeConfig_.onboardingCompleted = true;
        runtimeConfig_.display = candidate.display;
        SynchronizeFloatingTools();
        runtimeConfig_.startup = candidate.startup;
        HandleDialogueChanged(candidate.dialogue);
        HandleProactiveChanged(candidate.proactive);
        HandleVoiceChanged(candidate.voice);
        return FirstRunCompletionResult::Success;
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"First Run could not commit the staged settings.");
        characterWindow_.SetVisible(false);
        return FirstRunCompletionResult::ConfigSaveFailed;
    }
}

void CharacterApplication::HandleWindowKeyDown(unsigned int virtualKey) noexcept
{
    const std::optional<CharacterExpression> debugExpression =
        GetDebugExpressionFromKey(virtualKey);
    if (debugExpression)
    {
        HandleDebugExpressionRequest(*debugExpression);
        return;
    }

    if (virtualKey == 'T')
    {
        HandleUserMessageStarted();
        return;
    }

    const std::optional<CharacterExpression> assistantExpression =
        GetAssistantReplyExpressionFromKey(virtualKey);
    if (assistantExpression)
    {
        HandleAssistantReplyCompleted(*assistantExpression);
    }
}

void CharacterApplication::HandleDebugExpressionRequest(
    CharacterExpression expression) noexcept
{
    if (!rendererInitialized_)
    {
        return;
    }

    try
    {
        characterRuntime_.SetExpressionForDebug(expression);
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::HandleUserMessageStarted() noexcept
{
    characterAssetAnimator_.StopPreview();
    if (!rendererInitialized_)
    {
        return;
    }

    try
    {
        characterInteractionController_.Cancel();
        characterRuntime_.OnUserMessageStarted();
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::HandleAssistantReplyCompleted(
    CharacterExpression expression) noexcept
{
    if (!rendererInitialized_)
    {
        return;
    }

    try
    {
        characterInteractionController_.Cancel();
        characterRuntime_.OnAssistantReplyCompleted(expression);
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::HandleRuntimeTick() noexcept
{
    if (!rendererInitialized_)
    {
        return;
    }

    try
    {
        const auto now = CharacterRuntime::Clock::now();
        conversationCoordinator_.ProcessPendingCompletion();
        practiceSession_.Tick();
        practiceWindow_.Refresh();
        characterRuntime_.Tick(now);
        if (now >= nextReturnOpportunityCheck_)
        {
            nextReturnOpportunityCheck_ =
                now + ReturnOpportunityCheckInterval;
            HandleReturnProactiveTick();
        }
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::HandleAnimationTick() noexcept
{
    if (!rendererInitialized_ || presentationTransitionInProgress_)
    {
        return;
    }

    try
    {
        const CharacterRuntime::Clock::time_point now =
            CharacterRuntime::Clock::now();
        const bool isDesktopActive = presentationController_.IsDesktopActive();
        const CharacterActivityState activityState =
            characterRuntime_.GetActivityState();
        UpdateInteractionLifecycle(isDesktopActive, activityState, now);
        UpdateFloatingRootLifecycle(
            isDesktopActive,
            activityState,
            now);
        UpdateAutomaticFloatingRoam(now);
        ApplyFloatingRootMovement(now);
        RenderCurrentPresentation(now);
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::ApplyCharacterAppearance(std::wstring_view appearanceId)
{
    if (appearanceId == characterDefinition_.GetAppearanceId())
    {
        runtimeConfig_.character.appearanceId = appearanceId;
        return;
    }
    auto candidate = CharacterDefinition::CreateXiaomian(appearanceId, false, true);
    // Loading is transactional: a missing default image leaves the current theme intact.
    if (rendererInitialized_)
        renderer_.LoadCharacterAssets(candidate, applicationPaths_.installRoot);
    CancelFloatingRoam(true);
    characterActionController_.Reset();
    activeRoamWalkClip_.reset();
    characterInteractionController_.Reset();
    characterBlinkAnimator_ = CharacterBlinkAnimator{};
    characterLifeAnimator_.Reset();
    characterVisualController_.ClearTransient();
    previewExpressionOverride_.reset();
    characterAssetAnimator_.Reset();
    characterDefinition_ = std::move(candidate);
    runtimeConfig_.character.appearanceId = characterDefinition_.GetAppearanceId();
    if (rendererInitialized_)
        renderer_.SetExpression(characterRuntime_.GetExpression());
}

void CharacterApplication::HandleCharacterVisualAction(std::string_view action)
{
    if (!rendererInitialized_) throw std::runtime_error("角色正在准备，请稍后重试。");
    const auto now = CharacterRuntime::Clock::now();
    if (action == "animation:stop")
    {
        ResumeRuntimeExpression();
        return;
    }
    const auto animation = CharacterAssetAnimator::ParseAnimation(action);
    const auto mouth = CharacterAssetAnimator::ParseMouth(action);
    if (animation || mouth)
    {
        const auto kind = animation.value_or(CharacterAnimationKind::Speaking);
        if (!renderer_.IsAnimationClipAvailable(kind, CharacterExpression::Idle))
            throw std::runtime_error("当前外观没有完整的这组动画，请检查该外观的图片资源。");
        CancelFloatingRoam(true);
        characterInteractionController_.Cancel();
        characterVisualController_.ClearTransient();
        previewExpressionOverride_.reset();
        characterAssetAnimator_.StartPreview(kind, now, mouth);
        RenderCurrentPresentation(now);
        return;
    }
    if (const auto pose = CharacterVisualController::ParsePoseAction(action))
    {
        if (!runtimeConfig_.character.posesEnabled)
            throw std::runtime_error("请先开启状态与交互姿势。");
        if (!renderer_.IsPoseAvailable(*pose))
            throw std::runtime_error("当前外观没有这个姿势。日常针织支持完整姿势预览，其他服装保持自己的立绘。");
        CancelFloatingRoam(true);
        characterAssetAnimator_.StopPreview();
        previewExpressionOverride_.reset();
        characterVisualController_.TriggerPose(*pose, std::chrono::seconds(5), now, true);
    }
    else if (const auto effect = CharacterVisualController::ParseEffectAction(action))
    {
        if (!runtimeConfig_.character.effectsEnabled)
            throw std::runtime_error("请先开启装饰特效。");
        if (!renderer_.IsEffectAvailable(*effect))
            throw std::runtime_error("这个特效资源暂时不可用，请检查安装资源。");
        characterVisualController_.TriggerEffect(*effect, std::chrono::seconds(4), now);
    }
    else throw std::invalid_argument("Unsupported character visual action.");
    RenderCurrentPresentation(now);
    if (const auto pose = CharacterVisualController::ParsePoseAction(action);
        pose && !renderer_.IsPoseAvailable(*pose))
        throw std::runtime_error("姿势图片无法读取，当前外观已保持原状。请检查安装资源后重试。");
}

std::uint64_t CharacterApplication::SpeakWithExpression(std::wstring_view text,
    std::optional<CharacterExpression> expression) noexcept
{
    desktopClipAudioSuppressed_ = true;
    desktopLifeController_.SetAudioOptions(false, 0);
    practiceSession_.BeforeOtherSpeech();
    const auto id = ttsCoordinator_.Speak(text);
    characterSpeechExpression_.Prepare(id, expression.value_or(InferAssistantExpression(text)));
    return id;
}

void CharacterApplication::PresentReplyBubble(std::wstring_view text,
    std::uint64_t speechId, std::function<void()> shownCallback) noexcept
{
    DismissReplyBubble();
    if (text.empty() || chatWindow_.IsVisible())
    {
        return;
    }
    try
    {
        speechBubbleFullText_.assign(text);
        speechBubbleRequestId_ = speechId;
        replyBubbleShownCallback_ = std::move(shownCallback);
        if (speechId == 0)
        {
            ShowReplyText(text);
            NotifyReplyBubbleShown();
            speechBubbleFullText_.clear();
            replyBubbleShownCallback_ = {};
        }
    }
    catch (...)
    {
        DismissReplyBubble();
        DesktopPresentationDebugLog::Write(L"Reply bubble preparation failed.");
    }
}

void CharacterApplication::HandleSpeechReplyText(
    std::uint64_t speechId, std::wstring_view text) noexcept
{
    if (speechId == 0 || speechId != speechBubbleRequestId_ || text.empty())
    {
        return;
    }
    // The cue is emitted from the playback cursor, so the visible sentence
    // follows audible audio even when synthesis runs ahead or buffers drain.
    ShowReplyText(text, false);
    if (IsReplyPresentationVisible())
    {
        speechBubbleStarted_ = true;
        speechBubbleCueShown_ = true;
        NotifyReplyBubbleShown();
    }
}

void CharacterApplication::HandleSpeechReplyEvent(const TtsSpeechEvent& event) noexcept
{
    if (event.requestId == 0 || event.requestId != speechBubbleRequestId_)
    {
        return;
    }
    switch (event.type)
    {
    case TtsSpeechEventType::PlaybackStarted:
        speechBubbleStarted_ = true;
        return;
    case TtsSpeechEventType::Cancelled:
        DismissReplyBubble();
        return;
    case TtsSpeechEventType::PlaybackCompleted:
        if (speechBubbleStarted_ && speechBubbleCueShown_)
        {
            HideReplyTextAfter(1500);
            break;
        }
        // A stream without usable cues still has a readable text fallback.
        [[fallthrough]];
    case TtsSpeechEventType::Failed:
        ShowReplyText(speechBubbleFullText_);
        NotifyReplyBubbleShown();
        break;
    }
    speechBubbleRequestId_ = 0;
    speechBubbleFullText_.clear();
    replyBubbleShownCallback_ = {};
    speechBubbleStarted_ = false;
    speechBubbleCueShown_ = false;
}

void CharacterApplication::NotifyReplyBubbleShown() noexcept
{
    if (!IsReplyPresentationVisible() || !replyBubbleShownCallback_)
    {
        return;
    }
    auto callback = std::move(replyBubbleShownCallback_);
    replyBubbleShownCallback_ = {};
    try
    {
        callback();
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(L"Reply bubble delivery bookkeeping failed.");
    }
}

void CharacterApplication::DismissReplyBubble() noexcept
{
    desktopClipCaptionVisible_ = false;
    speechBubbleRequestId_ = 0;
    speechBubbleFullText_.clear();
    replyBubbleShownCallback_ = {};
    speechBubbleStarted_ = false;
    speechBubbleCueShown_ = false;
    replyBubbleWindow_.Hide();
    sceneRenderer_.ClearDesktopDialogue();
    desktopDialogueDeadline_.reset();
}

bool CharacterApplication::IsReplyPresentationVisible() const noexcept
{
    if (firstRunActive_ || desktopLifeSessionLocked_ || desktopLifeSystemSuspended_) return false;
    return replyBubbleWindow_.IsVisible() || sceneRenderer_.IsDesktopDialogueVisible();
}

void CharacterApplication::ShowReplyText(std::wstring_view text, bool autoHide, bool assistantSpeaker) noexcept
{
    desktopClipCaptionVisible_ = false;
    if (firstRunActive_ || desktopLifeSessionLocked_ || desktopLifeSystemSuspended_) return;
    try
    {
        if (presentationController_.IsDesktopActive() && sceneRenderer_.IsDesktopVideoPresentationActive())
        {
            sceneRenderer_.SetDesktopDialogue(text, assistantSpeaker);
            replyBubbleWindow_.Hide();
            if (autoHide)
                desktopDialogueDeadline_ = CharacterRuntime::Clock::now() + std::chrono::milliseconds(
                    4000 + 70 * std::min<std::size_t>(text.size(), 114));
            else desktopDialogueDeadline_.reset();
            return;
        }
    }
    catch (...) { DesktopPresentationDebugLog::Write(L"Desktop dialogue fell back to the reply bubble."); }
    sceneRenderer_.ClearDesktopDialogue();
    desktopDialogueDeadline_.reset();
    replyBubbleWindow_.Show(text, characterWindow_.GetHwnd(), GetReplyAnchorRectangle(), autoHide);
}

void CharacterApplication::HideReplyTextAfter(unsigned int delayMs) noexcept
{
    if (sceneRenderer_.IsDesktopDialogueVisible())
        desktopDialogueDeadline_ = CharacterRuntime::Clock::now() + std::chrono::milliseconds(delayMs);
    else replyBubbleWindow_.HideAfter(delayMs);
}

void CharacterApplication::HandleRuntimeExpressionChanged(CharacterExpression expression)
{
    const auto now = CharacterRuntime::Clock::now();
    characterVisualController_.OnExpression(expression, now);
    if (characterRuntime_.GetActivityState() == CharacterActivityState::Idle)
    {
        pendingReplyPose_.reset();
        pendingReplyExpression_.reset();
        pendingReplyDesktopAction_ = false;
    }
    if (characterRuntime_.GetActivityState() != CharacterActivityState::Idle)
    {
        characterInteractionController_.Cancel();
    }

    std::wostringstream message;
    message << L"Runtime expression callback; expression="
            << GetExpressionName(expression)
            << L" controllerMode="
            << GetPresentationModeName(presentationController_.GetMode())
            << L" desktopActive=" << presentationController_.IsDesktopActive();
    DesktopPresentationDebugLog::Write(message.str());

    if (previewExpressionOverride_)
    {
        DesktopPresentationDebugLog::Write(
            L"Runtime expression retained while Character Tuning preview override is active.");
        DebugExpressionChanged(expression);
        return;
    }

    renderer_.SetExpression(expression);
    RenderCurrentPresentation();
    DesktopPresentationDebugLog::Write(
        presentationController_.IsDesktopActive()
            ? L"Runtime expression rendered through SceneRenderer."
            : L"Runtime expression rendered through CharacterRenderer.");
    DebugExpressionChanged(expression);
}

void CharacterApplication::HandleTuningPlacementChanged(
    const CharacterPlacementTuning& placement) noexcept
{
    runtimeConfig_.character.placement = placement;
    runtimeConfig_.Validate();
    if (!rendererInitialized_)
    {
        return;
    }

    try
    {
        RenderCurrentPresentation();
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::HandleFloatingScaleChanged(float scale) noexcept
{
    const float previous = runtimeConfig_.character.floatingScale;
    runtimeConfig_.character.floatingScale = scale;
    runtimeConfig_.character.Validate();
    if (previous == runtimeConfig_.character.floatingScale) return;
    presentationController_.SetFloatingScale(runtimeConfig_.character.floatingScale);
    if (!rendererInitialized_ || presentationTransitionInProgress_ || presentationController_.IsDesktopActive()) return;
    try
    {
        CancelFloatingRoam(true);
        if (!presentationController_.ApplyFloatingScale(characterWindow_))
            throw std::runtime_error("Floating character size could not be applied.");
        SynchronizeFloatingRootPosition(true);
        characterRoamController_.ScheduleAfterManualMove(CharacterRuntime::Clock::now());
        replyBubbleWindow_.Reposition(characterWindow_.GetHwnd(), renderer_.GetCharacterClientRectangle());
        SynchronizeFloatingTools();
    }
    catch (...) { HandleCallbackFailure(); }
}

void CharacterApplication::HandleDesktopChanged(
    const DesktopRuntimeConfig& desktop) noexcept
{
    const bool monitorChanged = runtimeConfig_.desktop.targetMonitorDevice != desktop.targetMonitorDevice;
    runtimeConfig_.desktop = desktop;
    runtimeConfig_.desktop.Validate();
    presentationController_.SetDesktopTargetMonitorDevice(
        runtimeConfig_.desktop.targetMonitorDevice);
    if (presentationController_.IsDesktopActive() && monitorChanged) HandleDisplayChanged();
    else if (rendererInitialized_)
    {
        try { RenderCurrentPresentation(); }
        catch (...) { HandleCallbackFailure(); }
    }
}

bool CharacterApplication::HandleDesktopLifeAction(std::string_view action) noexcept
{
    try
    {
        if (firstRunActive_ || !rendererInitialized_) return false;
        if (action != "desktop.openControls" && action != "desktop.pause"
            && action != "desktop.resume" && action != "desktop.chat"
            && FindDesktopLifeAction(action) == nullptr) return false;
        if (!runtimeConfig_.desktop.IsVideoScene())
        {
            if (action != "desktop.openControls") return false;
            // The settings page owns the editable scene choice. A tray entry
            // must not silently change an untracked draft or save other drafts.
            OpenControlCenter(L"character");
            return true;
        }
        if (!presentationController_.IsDesktopActive())
        {
            if (!ApplyDisplayMode(DisplayMode::Desktop, false, true)) return false;
            // These controls preview a scene. Persist only through the existing
            // settings Save flow, without saving unrelated live voice drafts.
            SynchronizeDisplayModeFromPresentation(false);
        }
        const auto now = CharacterRuntime::Clock::now();
        static_cast<void>(UpdateDesktopLife(now));
        if (action == "desktop.openControls")
        {
            desktopLifeWindow_.SetActionHandler([this](std::string_view requested)
            {
                if (!HandleDesktopLifeAction(requested))
                    desktopLifeWindow_.SetState(L"这段互动暂不可用，可以选择其他动作。", desktopLifeController_.IsPaused(),
                        desktopLifeController_.AvailableActions(), runtimeConfig_.desktop.sceneId);
            });
            desktopLifeWindow_.SetState(controlCenterTuningContext_.desktopLifeStatus,
                desktopLifeController_.IsPaused(), desktopLifeController_.AvailableActions(), runtimeConfig_.desktop.sceneId);
            desktopLifeWindow_.Show();
        }
        else if (action == "desktop.pause") desktopLifeController_.Pause(now);
        else if (action == "desktop.resume")
        {
            ttsCoordinator_.Interrupt();
            desktopClipAudioSuppressed_ = false;
            DismissReplyBubble();
            // A chat composer may have dismissed this same load's caption.
            // Explicit resume restores its fixed line together with its audio.
            desktopClipCaptionGeneration_ = 0;
            desktopLifeController_.Resume(now);
        }
        else if (action == "desktop.chat")
        {
            static_cast<void>(desktopLifeController_.RequestAction("desktop.listen", now));
            ShowChatComposerForInteraction();
        }
        else
        {
            if (!desktopLifeController_.RequestAction(action, now)) return false;
            ttsCoordinator_.Interrupt();
            desktopClipAudioSuppressed_ = false;
            DismissReplyBubble();
        }
        NotifyMeaningfulInteraction();
        RenderCurrentPresentation(now);
        return true;
    }
    catch (const std::exception& error)
    {
        OutputDebugStringA(error.what());
        OutputDebugStringA("\nDesktop life action failed; the main application remains available.\n");
        return false;
    }
    catch (...) { return false; }
}

bool CharacterApplication::UpdateDesktopLife(CharacterRuntime::Clock::time_point now)
{
    const bool desktopActive = presentationController_.IsDesktopActive();
    desktopLifeController_.Configure(applicationPaths_.installRoot,
        runtimeConfig_.desktop.IsVideoScene(),
        runtimeConfig_.desktop.videoAutoplay, runtimeConfig_.desktop.sceneId);
    desktopLifeController_.SetActive(desktopActive && !firstRunActive_
        && !desktopLifeSessionLocked_ && !desktopLifeSystemSuspended_);
    desktopLifeController_.SetAmbientAllowed(!chatWindow_.IsVisible()
        && !IsReplyPresentationVisible() && !conversationCoordinator_.IsSending()
        && !characterVisualController_.IsSpeaking()
        && focusSession_.State() != FocusSessionState::Running);
    if (conversationCoordinator_.IsSending() || ttsCoordinator_.HasSpeechRequest())
        desktopClipAudioSuppressed_ = true;
    desktopLifeController_.SetAudioOptions(runtimeConfig_.voice.enabled && !desktopClipAudioSuppressed_,
        runtimeConfig_.voice.volume);
    const auto view = desktopLifeController_.Sample(now);
    if (view.mediaPlaying && !view.caption.empty() && view.mediaGeneration != desktopClipCaptionGeneration_)
    {
        desktopClipCaptionGeneration_ = view.mediaGeneration;
        if (!desktopClipAudioSuppressed_)
        {
            sceneRenderer_.SetDesktopDialogue(view.caption, true);
            desktopClipCaptionVisible_ = true;
            desktopDialogueDeadline_.reset();
        }
    }
    if (desktopClipCaptionVisible_ && !view.paused && view.caption.empty() && !desktopDialogueDeadline_)
        desktopDialogueDeadline_ = now + std::chrono::milliseconds(1500);
    if (desktopDialogueDeadline_ && now >= *desktopDialogueDeadline_)
    {
        sceneRenderer_.ClearDesktopDialogue();
        desktopClipCaptionVisible_ = false;
        desktopDialogueDeadline_.reset();
    }
    const float clipSpeechLevel = desktopClipCaptionVisible_ && !desktopClipAudioSuppressed_ && runtimeConfig_.voice.enabled
        ? view.speechLevel * std::clamp(runtimeConfig_.voice.volume, 0.0f, 1.0f) : 0.0f;
    sceneRenderer_.SetDesktopSpeechLevel(speechBubbleRequestId_ != 0
        && ttsCoordinator_.CurrentSpeechRequestId() == speechBubbleRequestId_ && ttsCoordinator_.IsSpeechPlaying()
        ? ttsCoordinator_.GetSpeechLevel() : clipSpeechLevel);
    controlCenterTuningContext_.desktopLifeStatus = view.status;
    controlCenterTuningContext_.desktopLifePaused = view.paused;
    controlCenterTuningContext_.desktopLifeActive = view.enabled;
    controlCenterTuningContext_.desktopLifeAvailableActions = desktopLifeController_.AvailableActions();
    const auto avatar = view.enabled
        ? DesktopLifeFolder(applicationPaths_.installRoot, runtimeConfig_.desktop.sceneId) / L"avatar.png"
        : applicationPaths_.assetsDirectory / L"ui/character_pack_v03/avatar.png";
    if (desktopLifeAvatarPath_ != avatar)
    {
        desktopLifeAvatarPath_ = avatar;
        replyBubbleWindow_.SetAvatarAsset(avatar);
    }
    if ((!desktopActive || !runtimeConfig_.desktop.IsVideoScene())
        && desktopLifeWindow_.IsVisible()) desktopLifeWindow_.Hide();
    if (desktopLifeWindow_.IsVisible())
        desktopLifeWindow_.SetState(view.status, view.paused, desktopLifeController_.AvailableActions(), runtimeConfig_.desktop.sceneId);
    if (view.enabled)
    {
        sceneRenderer_.SetDesktopVideoPoster(desktopLifeController_.PosterPath());
        sceneRenderer_.SetDesktopVideoFrame(view.frame, view.opacity);
    }
    else if (sceneRenderer_.IsDesktopVideoPresentationActive())
    {
        // Cancel this presentation's cue/callback tracking as well as pixels;
        // a late speech cue must not resurrect it in the scene just entered.
        DismissReplyBubble();
        sceneRenderer_.ClearDesktopVideoPresentation();
    }
    return view.enabled;
}

RECT CharacterApplication::GetReplyAnchorRectangle() const noexcept
{
    if (!presentationController_.IsDesktopActive() || !sceneRenderer_.IsDesktopVideoPresentationActive())
        return renderer_.GetCharacterClientRectangle();
    const auto client = characterWindow_.GetClientSize();
    if (client.cx <= 0 || client.cy <= 0) return {};
    const bool sofa = runtimeConfig_.desktop.sceneId == DesktopRuntimeConfig::RealisticSofaSceneId;
    const auto layout = CalculateDesktopVideoCoverLayout(1024.0f, sofa ? 640.0f : 576.0f,
        static_cast<float>(client.cx), static_cast<float>(client.cy));
    const auto x = [&](float value) { return std::clamp(static_cast<LONG>(std::lround(
        layout.offsetX + value * layout.scale)), 0L, client.cx); };
    const auto y = [&](float value) { return std::clamp(static_cast<LONG>(std::lround(
        layout.offsetY + value * layout.scale)), 0L, client.cy); };
    return sofa ? RECT{x(568.0f), y(135.0f), x(795.0f), y(598.0f)}
        : runtimeConfig_.desktop.sceneId == DesktopRuntimeConfig::CartoonXiaomianSofaSceneId
            ? RECT{x(485.0f), y(8.0f), x(870.0f), y(576.0f)}
        : runtimeConfig_.desktop.IsCloseSofaScene() ? RECT{x(535.0f), y(20.0f), x(880.0f), y(576.0f)}
        : RECT{x(555.0f), y(40.0f), x(925.0f), y(535.0f)};
}

void CharacterApplication::HandleMotionChanged(
    const MotionRuntimeConfig& motion) noexcept
{
    runtimeConfig_.motion = motion;
    runtimeConfig_.motion.Validate();
    if (!rendererInitialized_)
    {
        return;
    }
    try
    {
        RenderCurrentPresentation();
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::HandleLifeChanged(
    const CharacterLifeRuntimeConfig& life) noexcept
{
    runtimeConfig_.life = life;
    runtimeConfig_.life.Validate();
    if (!rendererInitialized_)
    {
        return;
    }
    try
    {
        RenderCurrentPresentation();
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::HandleRoamChanged(
    const RoamRuntimeConfig& roam) noexcept
{
    runtimeConfig_.roam = roam;
    runtimeConfig_.roam.Validate();
}

void CharacterApplication::HandleDialogueChanged(
    const DialogueRuntimeConfig& dialogue) noexcept
{
    try
    {
        runtimeConfig_.dialogue = dialogue;
        runtimeConfig_.Validate();
        conversationCoordinator_.SetRequestOptions(
            CreateChatRequestOptions(runtimeConfig_.dialogue));
        RefreshDialogueModels();
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Dialogue runtime selection could not be applied.");
    }
}

void CharacterApplication::HandleProactiveChanged(
    const ProactiveRuntimeConfig& proactive) noexcept
{
    const bool wasEnabled = runtimeConfig_.proactive.enabled;
    runtimeConfig_.proactive = proactive;
    runtimeConfig_.proactive.Validate();
    if (wasEnabled && !runtimeConfig_.proactive.enabled)
    {
        LocalProductEvents::Instance().Record(ProductEventKind::PauseOrMute, ProductEventSource::ProactiveSettings,
            ProductEventAction::Disabled, ProductEventReason::SettingChanged);
        ++interactionEpoch_;
        DesktopPresentationDebugLog::Write(L"Proactive companion disabled.");
    }
    else if (!wasEnabled && runtimeConfig_.proactive.enabled)
    {
        LocalProductEvents::Instance().Record(ProductEventKind::PauseOrMute, ProductEventSource::ProactiveSettings,
            ProductEventAction::Enabled, ProductEventReason::SettingChanged);
        NotifyMeaningfulInteraction();
        DesktopPresentationDebugLog::Write(L"Proactive companion enabled.");
    }
}

void CharacterApplication::HandleReminderChanged(
    const ReminderRuntimeConfig& reminder) noexcept
{
    runtimeConfig_.reminder = reminder;
}

void CharacterApplication::ApplyCompanionBoundary(const CompanionBoundaryOperation& operation)
{
    const std::uint64_t until = CompanionBoundaryService::CalculatePauseUntil(operation, GetCurrentUtcFileTime());
    const bool changed = proactiveState_.companionPauseUntilFileTime != until;
    // Apply before any persistence work. A disk failure must never undo a pause.
    proactiveState_.companionPauseUntilFileTime = until;
    if (changed) LocalProductEvents::Instance().Record(ProductEventKind::PauseOrMute, ProductEventSource::CompanionBoundary,
        operation.kind == CompanionBoundaryKind::Resume ? ProductEventAction::Resumed : ProductEventAction::Paused,
        operation.kind == CompanionBoundaryKind::Today ? ProductEventReason::Today
            : operation.kind == CompanionBoundaryKind::Tonight ? ProductEventReason::Tonight
            : operation.kind == CompanionBoundaryKind::Duration ? ProductEventReason::Duration : ProductEventReason::None);
    NotifyMeaningfulInteraction();
    companionBoundaryPersisted_ = false;
    try
    {
        const std::string today = GetCurrentLocalDate();
        if (!today.empty() && proactiveState_.localDate != today)
        {
            proactiveState_.localDate = today;
            proactiveState_.dailyCount = 0;
        }
        companionBoundaryPersisted_ = ProactiveCompanionStateStore::Save(proactiveStatePath_, proactiveState_);
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(L"Companion boundary persistence failed; in-process state remains active.");
    }
}

std::string CharacterApplication::HandleCompanionBoundaryCommand(
    std::string_view method, const MemoryJson::Value& parameters)
{
    if (method == "boundaries.pause")
    {
        if (!parameters.HasExactlyMembers({"mode"}))
            throw std::invalid_argument("暂停操作只接受 mode 参数。");
        const auto* mode = parameters.FindMember("mode");
        if (mode->type != MemoryJson::ValueType::String)
            throw std::invalid_argument("暂停模式必须是字符串。");
        CompanionBoundaryOperation operation;
        if (mode->stringValue == "oneHour") operation = {CompanionBoundaryKind::Duration, 60};
        else if (mode->stringValue == "twoHours") operation = {CompanionBoundaryKind::Duration, 120};
        else if (mode->stringValue == "today") operation = {CompanionBoundaryKind::Today};
        else if (mode->stringValue == "tonight") operation = {CompanionBoundaryKind::Tonight};
        else throw std::invalid_argument("不支持此暂停模式。");
        ApplyCompanionBoundary(operation);
    }
    else if (method == "boundaries.resume" || method == "boundaries.get")
    {
        if (!parameters.HasExactlyMembers({}))
            throw std::invalid_argument("此边界操作不接受额外参数。");
        if (method == "boundaries.resume") ApplyCompanionBoundary({CompanionBoundaryKind::Resume});
    }
    else throw std::invalid_argument("不支持此陪伴边界操作。");

    const bool active = proactiveState_.companionPauseUntilFileTime > GetCurrentUtcFileTime();
    std::string result = "{\"provider\":";
    MemoryJson::AppendEscapedString(result,
        runtimeConfig_.dialogue.provider == ChatProvider::DeepSeek ? "deepseek" : "ollama");
    result += ",\"pauseActive\":";
    result += active ? "true" : "false";
    result += ",\"pauseUntil\":";
    MemoryJson::AppendEscapedString(result, ProactiveCompanionStateStore::FormatUtcTimestamp(
        proactiveState_.companionPauseUntilFileTime));
    result += ",\"proactiveEnabled\":";
    result += runtimeConfig_.proactive.enabled ? "true" : "false";
    result += ",\"returnGreetingEnabled\":";
    result += runtimeConfig_.proactive.returnGreetingEnabled ? "true" : "false";
    result += ",\"persisted\":";
    result += companionBoundaryPersisted_ ? "true" : "false";
    result += '}';
    return result;
}

void CharacterApplication::NotifyMeaningfulInteraction() noexcept
{
    static_cast<void>(conversationCoordinator_.RefreshPresenceNow());
    lastMeaningfulInteraction_ = std::chrono::steady_clock::now();
    characterVisualController_.NotifyInteraction(lastMeaningfulInteraction_);
    ++interactionEpoch_;
}

void CharacterApplication::HandleReturnProactiveTick() noexcept
{
    if (!proactiveCompanionAvailable_)
    {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    const std::optional<RecentReturnSnapshot> recentReturn =
        conversationCoordinator_.PeekRecentReturn();
    if (!recentReturn)
    {
        if (returnProactiveOpportunity_)
        {
            const bool expired =
                now - returnProactiveOpportunity_->returnEvent.detectedAt
                > PresenceTracker::RecentReturnWindow;
            LogReturnProactiveDrop(expired ? L"expired" : L"consumed");
            lastHandledReturnEventId_ =
                returnProactiveOpportunity_->returnEvent.eventId;
            returnProactiveOpportunity_.reset();
        }
        return;
    }

    if (recentReturn->eventId == lastHandledReturnEventId_)
    {
        return;
    }

    const ProactiveRuntimeConfig& proactive = runtimeConfig_.proactive;
    if (!proactive.enabled || !proactive.returnGreetingEnabled)
    {
        lastHandledReturnEventId_ = recentReturn->eventId;
        returnProactiveOpportunity_.reset();
        LogReturnProactiveDrop(L"disabled");
        return;
    }

    if (lastMeaningfulInteraction_ >= recentReturn->detectedAt)
    {
        lastHandledReturnEventId_ = recentReturn->eventId;
        returnProactiveOpportunity_.reset();
        LogReturnProactiveDrop(L"interaction");
        return;
    }

    if (!returnProactiveOpportunity_
        || returnProactiveOpportunity_->returnEvent.eventId
            != recentReturn->eventId)
    {
        returnProactiveOpportunity_ = ReturnProactiveOpportunity{
            *recentReturn,
            interactionEpoch_};
        DesktopPresentationDebugLog::Write(
            L"Return proactive opportunity created.");
    }

    const ReturnProactiveOpportunity opportunity =
        *returnProactiveOpportunity_;
    if (opportunity.interactionEpoch != interactionEpoch_)
    {
        lastHandledReturnEventId_ = opportunity.returnEvent.eventId;
        returnProactiveOpportunity_.reset();
        LogReturnProactiveDrop(L"interaction");
        return;
    }
    if (now - opportunity.returnEvent.detectedAt
        > PresenceTracker::RecentReturnWindow)
    {
        lastHandledReturnEventId_ = opportunity.returnEvent.eventId;
        returnProactiveOpportunity_.reset();
        LogReturnProactiveDrop(L"expired");
        return;
    }
    if (now < opportunity.returnEvent.detectedAt + ReturnGracePeriod)
    {
        return;
    }

    if (conversationCoordinator_.RefreshPresenceNow()
        != InputPresence::Present)
    {
        lastHandledReturnEventId_ = opportunity.returnEvent.eventId;
        returnProactiveOpportunity_.reset();
        LogReturnProactiveDrop(L"presence");
        return;
    }
    ProductEventReason returnRejection = ProductEventReason::None;
    if (!IsProactiveEligible(
            ProactiveTriggerType::ReturnedRecently,
            true, &returnRejection))
    {
        lastHandledReturnEventId_ = opportunity.returnEvent.eventId;
        returnProactiveOpportunity_.reset();
        LogReturnProactiveDrop(
            proactiveCompanionService_.IsGenerationInFlight()
                ? L"inflight"
                : L"eligibility", returnRejection);
        return;
    }

    lastHandledReturnEventId_ = opportunity.returnEvent.eventId;
    returnProactiveOpportunity_.reset();
    if (!conversationCoordinator_.TryConsumeRecentReturn(
            opportunity.returnEvent.eventId))
    {
        LogReturnProactiveDrop(L"consumed");
        return;
    }
    DesktopPresentationDebugLog::Write(
        L"Return proactive event consumed.");
    if (TryQueueProactiveGeneration(
            ProactiveTriggerType::ReturnedRecently,
            opportunity.returnEvent.approximateAwayDurationMinutes))
    {
        DesktopPresentationDebugLog::Write(
            L"Return proactive request queued.");
    }
}

void CharacterApplication::HandleProactiveTick() noexcept
{
    if (!proactiveCompanionAvailable_ || firstRunActive_)
    {
        return;
    }
    HandleReturnProactiveTick();
    if (returnProactiveOpportunity_) return;
    ProductEventReason rejection = ProductEventReason::None;
    if (!IsProactiveEligible(ProactiveTriggerType::Idle, true, &rejection))
    {
        // Eligibility is polled, but only a changed blocker after an idle
        // opportunity is due is an event. Polls are not suppression counts.
        const bool due = std::chrono::steady_clock::now() - lastMeaningfulInteraction_
            >= std::chrono::minutes(runtimeConfig_.proactive.idleMinutes);
        if (due && rejection != ProductEventReason::None && lastIdleSuppression_ != rejection)
            LocalProductEvents::Instance().Record(ProductEventKind::ProactiveSuppressed,
                ProductEventSource::ProactiveIdle, ProductEventAction::Suppressed, rejection);
        if (due && rejection != ProductEventReason::None) lastIdleSuppression_ = rejection;
        else lastIdleSuppression_.reset();
        return;
    }
    lastIdleSuppression_.reset();
    static_cast<void>(
        TryQueueProactiveGeneration(ProactiveTriggerType::Idle));
}

bool CharacterApplication::TryQueueProactiveGeneration(
    ProactiveTriggerType triggerType,
    std::optional<std::uint64_t> approximateAwayDurationMinutes) noexcept
{
    if (!proactiveCompanionAvailable_)
    {
        return false;
    }

    try
    {
        ProactiveGenerationRequest request;
        request.interactionEpoch = interactionEpoch_;
        request.triggerType = triggerType;
        request.approximateAwayDurationMinutes =
            approximateAwayDurationMinutes;
        request.requestOptions = conversationCoordinator_.GetRequestOptions();
        request.localTimePeriod = GetCurrentLocalTimePeriod();
        request.localTimeDetails = GetCurrentLocalTimeDetails();
        request.recentHistory = conversationCoordinator_.GetRecentHistory(4);
        request.longTermMemory =
            conversationCoordinator_.GetLongTermMemorySnapshot();
        const bool queued = proactiveCompanionService_.TryGenerate(std::move(request));
        if (!queued) LocalProductEvents::Instance().Record(ProductEventKind::ProactiveSuppressed,
            triggerType == ProactiveTriggerType::Idle ? ProductEventSource::ProactiveIdle : ProductEventSource::ProactiveReturn,
            ProductEventAction::Suppressed, ProductEventReason::QueueRejected);
        return queued;
    }
    catch (...)
    {
        nextProactiveAttemptNotBefore_ =
            std::chrono::steady_clock::now() + ProactiveFailureBackoff;
        DesktopPresentationDebugLog::Write(
            L"Proactive generation preparation failed.");
        LocalProductEvents::Instance().Record(ProductEventKind::ProactiveSuppressed,
            triggerType == ProactiveTriggerType::Idle ? ProductEventSource::ProactiveIdle : ProductEventSource::ProactiveReturn,
            ProductEventAction::Suppressed, ProductEventReason::PreparationFailed);
        return false;
    }
}

void CharacterApplication::HandleProactiveGenerationCompleted(
    ProactiveGenerationResult result) noexcept
{
    const auto eventSource = result.triggerType == ProactiveTriggerType::Idle
        ? ProductEventSource::ProactiveIdle : ProductEventSource::ProactiveReturn;
    if (!proactiveCompanionAvailable_)
    {
        return;
    }

    if (!result.text)
    {
        LocalProductEvents::Instance().Record(ProductEventKind::ProactiveSuppressed, eventSource,
            ProductEventAction::Suppressed, ProductEventReason::NoOutput);
        nextProactiveAttemptNotBefore_ =
            std::chrono::steady_clock::now() + ProactiveFailureBackoff;
        return;
    }
    if (result.triggerType == ProactiveTriggerType::ReturnedRecently
        && conversationCoordinator_.RefreshPresenceNow()
            != InputPresence::Present)
    {
        DesktopPresentationDebugLog::Write(
            L"Proactive generation discarded: stale return presence.");
        LocalProductEvents::Instance().Record(ProductEventKind::ProactiveSuppressed, eventSource,
            ProductEventAction::Suppressed, ProductEventReason::Presence);
        return;
    }
    ProductEventReason rejection = ProductEventReason::StaleInteraction;
    if (result.interactionEpoch != interactionEpoch_
        || !IsProactiveEligible(result.triggerType, false, &rejection))
    {
        LocalProductEvents::Instance().Record(ProductEventKind::ProactiveSuppressed, eventSource,
            ProductEventAction::Suppressed, rejection);
        DesktopPresentationDebugLog::Write(
            L"Proactive generation discarded: stale.");
        return;
    }

    try
    {
        const CharacterExpression expression =
            InferAssistantExpression(*result.text);
        characterRuntime_.OnAssistantReplyCompleted(expression);
        CancelFloatingRoam(true);
        characterRoamController_.CancelAutoRoamSchedule();
        const auto speechId = runtimeConfig_.proactive.voiceEnabled
            ? SpeakWithExpression(*result.text) : 0;
        PresentReplyBubble(*result.text, speechId,
            [this, text = *result.text, triggerType = result.triggerType]
            {
                LocalProductEvents::Instance().Record(ProductEventKind::ProactiveShown,
                    triggerType == ProactiveTriggerType::Idle ? ProductEventSource::ProactiveIdle : ProductEventSource::ProactiveReturn,
                    ProductEventAction::Shown);
                static_cast<void>(
                    conversationCoordinator_.RecordProactiveAssistantMessage(text));
                proactiveCompanionService_.RecordShownMessage(text);
                ResetProactiveDailyStateIfNeeded();
                ++proactiveState_.dailyCount;
                proactiveState_.lastShownFileTime = GetCurrentUtcFileTime();
                static_cast<void>(ProactiveCompanionStateStore::Save(
                    proactiveStatePath_, proactiveState_));
                NotifyMeaningfulInteraction();

                std::wostringstream message;
                message << L"Proactive message shown; dailyCount="
                        << proactiveState_.dailyCount << L".";
                DesktopPresentationDebugLog::Write(message.str());
                if (triggerType == ProactiveTriggerType::ReturnedRecently)
                {
                    characterVisualController_.TriggerPose(CharacterPose::Welcome,
                        std::chrono::seconds(4), CharacterRuntime::Clock::now());
                    DesktopPresentationDebugLog::Write(L"Return proactive displayed.");
                }
            });
        if (speechBubbleRequestId_ == 0 && !IsReplyPresentationVisible())
        {
            nextProactiveAttemptNotBefore_ =
                std::chrono::steady_clock::now() + ProactiveFailureBackoff;
            DesktopPresentationDebugLog::Write(
                L"Proactive generation discarded because the reply bubble did not show.");
            LocalProductEvents::Instance().Record(ProductEventKind::ProactiveSuppressed, eventSource,
                ProductEventAction::Suppressed, ProductEventReason::ShowFailed);
        }
    }
    catch (...)
    {
        nextProactiveAttemptNotBefore_ =
            std::chrono::steady_clock::now() + ProactiveFailureBackoff;
        DesktopPresentationDebugLog::Write(
            L"Proactive message could not be shown.");
        // This catch may also follow a display callback failure. It proves an
        // error, not necessarily that the user never saw the message.
        LocalProductEvents::Instance().Record(ProductEventKind::RuntimeError, eventSource,
            ProductEventAction::OptionalFailure, ProductEventReason::ShowFailed);
    }
}

void CharacterApplication::HandleReminderTick() noexcept
{
    if (firstRunActive_ || desktopLifeSessionLocked_ || desktopLifeSystemSuspended_
        || reminderToastWindow_.IsVisible())
    {
        return;
    }
    const std::optional<ReminderItem> reminder =
        conversationCoordinator_.GetDueReminder(
            GetCurrentReminderUtcFileTime());
    if (!reminder
        || !rendererInitialized_
        || presentationTransitionInProgress_
        || IsReplyPresentationVisible()
        || speechBubbleRequestId_ != 0
        || chatWindow_.IsVisible()
        || conversationCoordinator_.IsSending()
        || !IsUserRecentlyPresent()
        || !WindowsAcceptsCompanionNotifications())
    {
        return;
    }

    const RECT characterRectangle = GetReplyAnchorRectangle();
    if (characterRectangle.right <= characterRectangle.left
        || characterRectangle.bottom <= characterRectangle.top)
    {
        return;
    }

    try
    {
        const std::wstring& deliveryText = reminder->text;
        const CharacterExpression expression =
            InferAssistantExpression(deliveryText);
        characterRuntime_.OnAssistantReplyCompleted(expression);
        if (!presentationController_.IsDesktopActive())
        {
            CancelFloatingRoam(true);
            characterRoamController_.CancelAutoRoamSchedule();
        }
        if (!presentationController_.IsDesktopActive())
        {
            RECT anchor{}, work{};
            UINT dpi = USER_DEFAULT_SCREEN_DPI;
            if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return;
            RECT page{};
            if (reminderWindow_.IsVisible() && reminderWindow_.GetBounds(page))
            {
                anchor = page;
                anchor.left -= MulDiv(12, dpi, USER_DEFAULT_SCREEN_DPI);
                anchor.right += MulDiv(12, dpi, USER_DEFAULT_SCREEN_DPI);
                anchor.bottom = page.top + (page.bottom - page.top) * 65 / 100;
            }
            reminderToastWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop, *reminder);
            if (!conversationCoordinator_.MarkReminderDelivered(reminder->id))
            {
                reminderToastWindow_.Hide();
                return;
            }
            NotifyMeaningfulInteraction();
            characterVisualController_.TriggerPose(CharacterPose::Remind,
                std::chrono::seconds(5), CharacterRuntime::Clock::now());
            static_cast<void>(conversationCoordinator_.RecordLocalAssistantMessage(deliveryText));
            reminderWindow_.Refresh();
            if (runtimeConfig_.reminder.voiceEnabled) static_cast<void>(SpeakWithExpression(deliveryText));
            return;
        }
        const auto speechId = runtimeConfig_.reminder.voiceEnabled
            ? SpeakWithExpression(deliveryText) : 0;
        PresentReplyBubble(deliveryText, speechId,
            [this, text = deliveryText, reminderId = reminder->id]
            {
                NotifyMeaningfulInteraction();
                if (!conversationCoordinator_.MarkReminderDelivered(reminderId))
                {
                    return;
                }
                characterVisualController_.TriggerPose(CharacterPose::Remind,
                    std::chrono::seconds(5), CharacterRuntime::Clock::now());
                static_cast<void>(conversationCoordinator_.RecordLocalAssistantMessage(text));
            });
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Reminder could not be displayed; it remains pending.");
    }
}

bool CharacterApplication::IsProactiveEligible(
    ProactiveTriggerType triggerType,
    bool includeAttemptBackoff, ProductEventReason* rejection) noexcept
{
    if (rejection) *rejection = ProductEventReason::None;
    const auto reject = [rejection](ProductEventReason reason)
    { if (rejection) *rejection = reason; return false; };
    // Shared by Idle, Return Greeting and the final generation display check.
    // Expiry is inactive naturally; no timer or periodic writes are needed.
    if (focusSession_.IsActive()
        || proactiveState_.companionPauseUntilFileTime > GetCurrentUtcFileTime())
    {
        return reject(focusSession_.IsActive() ? ProductEventReason::FocusActive : ProductEventReason::CompanionPaused);
    }
    if (!proactiveCompanionAvailable_)
    {
        return reject(ProductEventReason::ServiceUnavailable);
    }

    ResetProactiveDailyStateIfNeeded();
    const ProactiveRuntimeConfig& proactive = runtimeConfig_.proactive;
    const bool isReturnTrigger =
        triggerType == ProactiveTriggerType::ReturnedRecently;
    if (!proactive.enabled
        || (isReturnTrigger && !proactive.returnGreetingEnabled)) return reject(ProductEventReason::Disabled);
    if (!rendererInitialized_
        || presentationTransitionInProgress_
        || presentationController_.IsDesktopActive()) return reject(ProductEventReason::RuntimeNotReady);
    if (speechBubbleRequestId_ != 0
        || practiceWindow_.IsVisible()
        || (practiceSession_.Active() && !practiceSession_.Paused())
        || chatWindow_.IsVisible()
        || conversationCoordinator_.IsSending()
        || (isReturnTrigger
            && (IsReplyPresentationVisible()
                || ControlCenterLauncher::IsVisible())))
    {
        return reject(ProductEventReason::UiBusy);
    }
    if (includeAttemptBackoff && proactiveCompanionService_.IsGenerationInFlight()) return reject(ProductEventReason::InFlight);

    const auto now = std::chrono::steady_clock::now();
    if (includeAttemptBackoff && now < nextProactiveAttemptNotBefore_) return reject(ProductEventReason::Backoff);
    if (!isReturnTrigger && now - lastMeaningfulInteraction_ < std::chrono::minutes(proactive.idleMinutes))
    {
        return false;
    }
    if (IsQuietHour(proactive))
    {
        return reject(ProductEventReason::QuietHours);
    }
    if (proactiveState_.dailyCount >= proactive.maxPerDay) return reject(ProductEventReason::DailyLimit);
    if (!IsUserRecentlyPresent()) return reject(ProductEventReason::Presence);
    if (!WindowsAcceptsCompanionNotifications()) return reject(ProductEventReason::WindowsNotifications);

    if (proactiveState_.lastShownFileTime != 0)
    {
        const std::uint64_t nowFileTime = GetCurrentUtcFileTime();
        const std::uint64_t requiredTicks =
            static_cast<std::uint64_t>(proactive.cooldownMinutes)
            * FileTimeTicksPerMinute;
        if (nowFileTime <= proactiveState_.lastShownFileTime
            || nowFileTime - proactiveState_.lastShownFileTime < requiredTicks)
        {
            return reject(ProductEventReason::Cooldown);
        }
    }
    return true;
}

void CharacterApplication::ResetProactiveDailyStateIfNeeded() noexcept
{
    try
    {
        const std::string today = GetCurrentLocalDate();
        if (!today.empty() && proactiveState_.localDate != today)
        {
            proactiveState_.localDate = today;
            proactiveState_.dailyCount = 0;
            static_cast<void>(ProactiveCompanionStateStore::Save(
                proactiveStatePath_, proactiveState_));
        }
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Proactive daily state reset failed; normal chat remains available.");
    }
}

void CharacterApplication::HandleVoiceChanged(
    const VoiceRuntimeConfig& voice) noexcept
{
    const bool wasEnabled = runtimeConfig_.voice.enabled;
    if (runtimeConfig_.voice.modelDir != voice.modelDir)
    {
        CancelVoiceModelCheck();
        controlCenterVoicePreviewRequestId_ = 0;
        ttsCoordinator_.Interrupt();
        voiceModelSelectionFailed_ = false;
        firstRunModelValidated_ = false;
        applyingVoiceModel_.clear();
        controlCenterTuningContext_.voiceSelectionDiagnostic = L"模型目录已选择，尚未检查和加载。";
        if (firstRunActive_) firstRunWindow_.SetModelDirectory(voice.modelDir);
    }
    runtimeConfig_.voice = voice;
    runtimeConfig_.Validate();
    ttsCoordinator_.SetVoiceTuning(runtimeConfig_.voice);
    ttsCoordinator_.SetMuted(!runtimeConfig_.voice.enabled);
    if (wasEnabled != runtimeConfig_.voice.enabled)
        LocalProductEvents::Instance().Record(ProductEventKind::PauseOrMute, ProductEventSource::VoiceSettings,
            runtimeConfig_.voice.enabled ? ProductEventAction::Unmuted : ProductEventAction::Muted,
            ProductEventReason::SettingChanged);
}

void CharacterApplication::RefreshDialogueModels() noexcept
{
    if (!modelDiscoveryAvailable_)
    {
        return;
    }
    localAiAvailable_.reset();
    dialogueModelsLoading_ = true;
    dialogueModelError_.clear();
    const ChatProvider provider = runtimeConfig_.dialogue.provider;
    const std::wstring expectedModel = runtimeConfig_.dialogue.ollama.model;
    modelDiscovery_.RefreshDialogue(
        provider,
        runtimeConfig_.dialogue.ollama.endpoint,
        [this, provider, expectedModel](
            std::vector<std::wstring> models,
            std::wstring error)
        {
            if (provider != runtimeConfig_.dialogue.provider) return;
            if (provider == ChatProvider::Ollama)
                localAiAvailable_ = error.empty()
                    && std::find(models.begin(), models.end(), expectedModel) != models.end();
            if (error.empty())
            {
                auto& availableModels = provider == ChatProvider::DeepSeek
                    ? controlCenterTuningContext_.deepSeekModels : controlCenterTuningContext_.ollamaModels;
                availableModels = std::move(models);
            }
            dialogueModelError_ = std::move(error);
            dialogueModelsLoading_ = false;
        });
}

void CharacterApplication::RefreshTtsModels() noexcept
{
    if (!modelDiscoveryAvailable_)
    {
        return;
    }
    ttsModelsLoading_ = true;
    ttsModelError_.clear();
    modelDiscovery_.RefreshTts(
        ResolveInstallRelativePath(
            applicationPaths_.installRoot,
            runtimeConfig_.voice.modelsRoot),
        [this](std::vector<SupportedTtsModel> models, std::wstring error)
        {
            controlCenterTuningContext_.ttsModels = std::move(models);
            ttsModelError_ = std::move(error);
            ttsModelsLoading_ = false;
        });
}

bool CharacterApplication::ApplyVoiceModel() noexcept
{
    try
    {
        if (!modelDiscoveryAvailable_ || voiceModelChecking_
            || ttsCoordinator_.GetRuntimeStatus() == TtsRuntimeStatus::Loading
            || runtimeConfig_.voice.modelDir.empty())
        {
            controlCenterTuningContext_.voiceDiagnostic = L"请先选择模型文件夹，或等待当前加载结束。";
            return false;
        }
        controlCenterVoicePreviewRequestId_ = 0;
        ttsCoordinator_.Interrupt();
        voiceModelChecking_ = true;
        voiceModelSelectionFailed_ = false;
        firstRunModelValidated_ = false;
        const auto selected = runtimeConfig_.voice.modelDir;
        applyingVoiceModel_ = ResolveInstallRelativePath(applicationPaths_.installRoot, selected);
        controlCenterTuningContext_.voiceSelectionDiagnostic = L"正在检查所选模型文件结构…";
        if (firstRunActive_)
            firstRunWindow_.UpdateVoicePreparationState(FirstRunVoicePreparationState::Loading,
                controlCenterTuningContext_.voiceSelectionDiagnostic);
        // Previously saved installed paths remain compatible. New external choices
        // must be outside product-owned trees; this check runs on the background thread.
        const bool isPreviouslySaved = applyingVoiceModel_.lexically_normal()
            == ResolveInstallRelativePath(applicationPaths_.installRoot, savedVoiceModel_).lexically_normal();
        const auto ownedRoots = isPreviouslySaved
            ? std::vector<std::filesystem::path>{}
            : std::vector<std::filesystem::path>{applicationPaths_.installRoot, appDataLayout_.rootDirectory};
        modelDiscovery_.ValidateTts(applyingVoiceModel_, ownedRoots, [this, selected](TtsModelValidation result)
        {
            voiceModelChecking_ = false;
            if (runtimeConfig_.voice.modelDir != selected) return;
            if (firstRunActive_ && result.valid && !result.isRecommendedBase)
            {
                result.valid = false;
                result.diagnostic = L"首次设置请使用推荐的 Qwen3-TTS-12Hz-1.7B-Base，以生成小棉默认声线；高级模型能力仍保留在声音页。";
            }
            controlCenterTuningContext_.voiceSelectionDiagnostic = result.diagnostic;
            if (result.valid)
            {
                firstRunModelValidated_ = result.isRecommendedBase;
                const auto options = CreateTtsStartOptions(runtimeConfig_.voice);
                if (ttsCoordinator_.ApplyVoiceModel(options))
                {
                    controlCenterTuningContext_.voiceSelectionDiagnostic = result.diagnostic + L" 模型正在加载…";
                    return;
                }
                controlCenterTuningContext_.voiceSelectionDiagnostic = L"文件结构检查通过，但加载未能开始，请稍后重试。";
            }
            voiceModelSelectionFailed_ = true;
            if (firstRunActive_)
                firstRunWindow_.UpdateVoicePreparationState(FirstRunVoicePreparationState::Error,
                    controlCenterTuningContext_.voiceSelectionDiagnostic);
        });
        return true;
    }
    catch (...)
    {
        voiceModelChecking_ = false;
        voiceModelSelectionFailed_ = true;
        controlCenterTuningContext_.voiceDiagnostic = L"语音模型校验失败。";
        return false;
    }
}

bool CharacterApplication::IsSelectedVoiceModelReady() const noexcept
{
    return (!firstRunActive_ || firstRunModelValidated_)
        && !voiceModelChecking_ && !voiceModelSelectionFailed_ && ttsCoordinator_.IsReady()
        && !runtimeConfig_.voice.modelDir.empty()
        && ResolveInstallRelativePath(applicationPaths_.installRoot, runtimeConfig_.voice.modelDir).lexically_normal()
            == controlCenterTuningContext_.effectiveVoiceModel.lexically_normal();
}

void CharacterApplication::CancelVoiceModelCheck() noexcept
{
    modelDiscovery_.CancelTtsValidation();
    if (voiceModelChecking_)
    {
        controlCenterTuningContext_.voiceSelectionDiagnostic = L"模型目录检查已取消，请重新检查并加载。";
        if (firstRunActive_)
            firstRunWindow_.UpdateVoicePreparationState(FirstRunVoicePreparationState::NotStarted,
                controlCenterTuningContext_.voiceSelectionDiagnostic);
    }
    voiceModelChecking_ = false;
}

void CharacterApplication::HandlePreviewExpression(
    CharacterExpression expression) noexcept
{
    if (!rendererInitialized_)
    {
        return;
    }

    try
    {
        characterAssetAnimator_.StopPreview();
        CancelFloatingRoam(true);
        characterInteractionController_.Cancel();
        characterVisualController_.ClearTransient();
        previewExpressionOverride_ = expression;
        renderer_.SetExpression(expression);
        RenderCurrentPresentation();
        DesktopPresentationDebugLog::Write(
            std::wstring(L"Character Tuning preview override: ")
            + GetExpressionName(expression) + L".");
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::ResumeRuntimeExpression() noexcept
{
    characterAssetAnimator_.StopPreview();
    characterVisualController_.ClearTransient();
    if (!rendererInitialized_)
    {
        previewExpressionOverride_.reset();
        return;
    }

    try
    {
        previewExpressionOverride_.reset();
        renderer_.SetExpression(characterRuntime_.GetExpression());
        RenderCurrentPresentation();
        DesktopPresentationDebugLog::Write(
            L"Character Tuning preview override cleared; runtime control resumed.");
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

bool CharacterApplication::OpenUserDataFolder() noexcept
{
    try
    {
        std::error_code error;
        std::filesystem::create_directories(
            appDataLayout_.rootDirectory, error);
        if (error)
        {
            return false;
        }
        const HINSTANCE result = ShellExecuteW(
            nullptr,
            L"open",
            appDataLayout_.rootDirectory.c_str(),
            nullptr,
            nullptr,
            SW_SHOWNORMAL);
        return reinterpret_cast<INT_PTR>(result) > 32;
    }
    catch (...)
    {
        return false;
    }
}

UserDataOperationReport CharacterApplication::ExportUserData(
    const std::filesystem::path& exportDirectory) noexcept
{
    return UserDataManager::ExportToDirectory(
        appDataLayout_, exportDirectory);
}

bool CharacterApplication::ClearConversationHistory() noexcept
{
    if (proactiveCompanionAvailable_
        && proactiveCompanionService_.IsGenerationInFlight())
    {
        return false;
    }
    const bool cleared = conversationCoordinator_.ClearConversationHistory();
    if (cleared)
    {
        DismissReplyBubble();
        DesktopPresentationDebugLog::Write(
            L"Recent conversation history cleared by the user.");
    }
    return cleared;
}

bool CharacterApplication::ClearLongTermMemory() noexcept
{
    if (proactiveCompanionAvailable_
        && proactiveCompanionService_.IsGenerationInFlight())
    {
        return false;
    }
    const bool cleared = conversationCoordinator_.ClearLongTermMemory();
    if (cleared)
    {
        DesktopPresentationDebugLog::Write(
            L"Long-term memory cleared by the user.");
    }
    return cleared;
}

std::optional<UserDataOperationReport>
CharacterApplication::ResetUserData() noexcept
{
    if (memoWindow_.IsBusy() || todoWindow_.IsBusy() || conversationCoordinator_.IsSending()
        || practiceSession_.HasPendingRequest()
        || (proactiveCompanionAvailable_
            && proactiveCompanionService_.IsGenerationInFlight()))
    {
        return std::nullopt;
    }

    // The response is delivered before quitting. Position/presentation messages
    // in that short interval must not recreate the configuration just removed.
    practiceWindow_.Destroy();
    practiceSession_.Shutdown();
    practiceSession_.SetDraft({});
    floatingMenuWindow_.Hide();
    memoWindow_.DiscardForReset();
    todoWindow_.DiscardForReset();
    focusWindow_.Destroy();
    reminderWindow_.Destroy();
    reminderToastWindow_.Destroy();
    focusSession_.End();
    runtimeConfigWritesAllowed_ = false;
    autoStartupReconciliationAllowed_ = false;
    ++interactionEpoch_;
    proactiveCompanionService_.SetCompletionCallback({});
    proactiveCompanionService_.Shutdown();
    proactiveCompanionAvailable_ = false;
    conversationCoordinator_.SetCompanionBoundaryCallback({});
    conversationCoordinator_.SetAssistantReplyCompletedCallback({});
    conversationCoordinator_.Shutdown();
    try
    {
        OnlineApiUsageService::Instance().Configure({});
    }
    catch (...)
    {
    }

    if (startupRecoveryManager_.has_value())
    {
        startupRecoveryManager_->DisableTracking();
    }
    UserDataOperationReport report = UserDataManager::Reset(appDataLayout_);
    try
    {
        if (!AutoStartup::Apply(false, applicationPaths_.executablePath))
        {
            ++report.failedFileCount;
        }
    }
    catch (...)
    {
        ++report.failedFileCount;
    }
    DesktopPresentationDebugLog::Write(
        report.Succeeded()
            ? L"User requested AI Friends reset completed."
            : L"User requested AI Friends reset was only partially completed.");
    return report;
}

bool CharacterApplication::SaveConsumerSettings(
    const ConsumerSettings& settings) noexcept
{
    try
    {
        if (!runtimeConfigWritesAllowed_)
        {
            DesktopPresentationDebugLog::Write(
                L"Consumer settings save was blocked to preserve the existing runtime config.");
            return false;
        }
        if (runtimeConfig_.schemaVersion
            != AIFriendsRuntimeConfig::CurrentSchemaVersion)
        {
            DesktopPresentationDebugLog::Write(
                L"Consumer settings save was blocked because the runtime config schema is unsupported.");
            return false;
        }
        AIFriendsRuntimeConfig candidate = runtimeConfig_;
        ConsumerSettingsMapper::Apply(settings, candidate);
        const std::filesystem::path& executablePath =
            applicationPaths_.executablePath;
        const bool previousStartupEnabled = runtimeConfig_.startup.enabled;
        DisplayRuntimeConfig previousDisplay = runtimeConfig_.display;
        previousDisplay.mode = presentationController_.IsDesktopActive()
            ? DisplayMode::Desktop
            : DisplayMode::Floating;

        const auto rollbackSystemState = [this, previousStartupEnabled,
                                          previousDisplay, &executablePath]() noexcept
        {
            if (!AutoStartup::Apply(previousStartupEnabled, executablePath))
            {
                DesktopPresentationDebugLog::Write(
                    L"Consumer settings rollback could not restore the prior auto startup state.");
            }
            presentationController_.SetFloatingAlwaysOnTop(
                previousDisplay.floatingAlwaysOnTop);
            if (!ApplyDisplayMode(previousDisplay.mode, false, false))
            {
                DesktopPresentationDebugLog::Write(
                    L"Consumer settings rollback could not restore the prior display mode.");
            }
            if (!presentationController_.ApplyFloatingZOrder(characterWindow_))
            {
                DesktopPresentationDebugLog::Write(
                    L"Consumer settings rollback could not restore the prior Floating z-order.");
            }
        };

        if (!AutoStartup::Apply(candidate.startup.enabled, executablePath))
        {
            rollbackSystemState();
            return false;
        }
        presentationController_.SetFloatingAlwaysOnTop(
            candidate.display.floatingAlwaysOnTop);
        if (!ApplyDisplayMode(candidate.display.mode, false, false)
            || !presentationController_.ApplyFloatingZOrder(characterWindow_))
        {
            rollbackSystemState();
            return false;
        }
        if (!SaveRuntimeConfig(candidate))
        {
            rollbackSystemState();
            return false;
        }

        runtimeConfig_.display = candidate.display;
        SynchronizeFloatingTools();
        runtimeConfig_.startup = candidate.startup;
        HandleDialogueChanged(candidate.dialogue);
        HandleProactiveChanged(candidate.proactive);
        HandleVoiceChanged(candidate.voice);
        return true;
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Consumer settings could not be applied; existing runtime values remain active.");
        return false;
    }
}

bool CharacterApplication::SaveCharacterTuning() noexcept
{
    return SaveRuntimeConfig(runtimeConfig_);
}

void CharacterApplication::ReloadCharacterTuning() noexcept
{
    CancelVoiceModelCheck();
    const ProactiveRuntimeConfig previousProactive = runtimeConfig_.proactive;
    const RuntimeTuningLoadResult primaryLoad =
        RuntimeTuningStore::LoadWithStatus(
            runtimeConfigPath_,
            legacyCharacterConfigPath_,
            AIFriendsRuntimeConfig::StartupDefaults());
    runtimeConfigRecoveryResult_ =
        startupRecoveryManager_->ResolveRuntimeConfig(primaryLoad, false);
    runtimeConfig_ = runtimeConfigRecoveryResult_.config;
    try { ApplyCharacterAppearance(runtimeConfig_.character.appearanceId); }
    catch (...)
    {
        runtimeConfig_.character.appearanceId = characterDefinition_.GetAppearanceId();
        DesktopPresentationDebugLog::Write(L"Reload retained the current appearance because selected resources could not load.");
    }
    characterVisualController_.ClearTransient();
    previewExpressionOverride_.reset();
    savedVoiceModel_ = runtimeConfig_.voice.modelDir;
    voiceModelSelectionFailed_ = false;
    runtimeConfigWritesAllowed_ =
        runtimeConfigRecoveryResult_.persistentConfigWritesAllowed;
    autoStartupReconciliationAllowed_ =
        runtimeConfigRecoveryResult_.autoStartupReconciliationAllowed;
    const ProactiveRuntimeConfig loadedProactive = runtimeConfig_.proactive;
    runtimeConfig_.proactive = previousProactive;
    HandleProactiveChanged(loadedProactive);
    presentationController_.SetDesktopTargetMonitorDevice(
        runtimeConfig_.desktop.targetMonitorDevice);
    presentationController_.SetFloatingAlwaysOnTop(
        runtimeConfig_.display.floatingAlwaysOnTop);
    presentationController_.SetFloatingScale(runtimeConfig_.character.floatingScale);
    ReconcileAutoStartup();
    if (!ApplyDisplayMode(runtimeConfig_.display.mode, false, false))
    {
        SynchronizeDisplayModeFromPresentation(false);
    }
    else if (!presentationController_.ApplyFloatingZOrder(characterWindow_))
    {
        DesktopPresentationDebugLog::Write(
            L"Runtime tuning reload could not apply the Floating z-order.");
    }
    HandleDialogueChanged(runtimeConfig_.dialogue);
    HandleVoiceChanged(runtimeConfig_.voice);
    RefreshTtsModels();
    HandleDisplayChanged();
    if (!rendererInitialized_)
    {
        return;
    }

    try
    {
        RenderCurrentPresentation();
        DesktopPresentationDebugLog::Write(
            L"Runtime tuning reloaded; voice model selection awaits explicit Apply.");
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::ResetCharacterTuning() noexcept
{
    CancelVoiceModelCheck();
    const bool previousOnboardingCompleted =
        runtimeConfig_.onboardingCompleted;
    const ProactiveRuntimeConfig previousProactive = runtimeConfig_.proactive;
    const DisplayRuntimeConfig previousDisplay = runtimeConfig_.display;
    const StartupRuntimeConfig previousStartup = runtimeConfig_.startup;
    runtimeConfig_ = AIFriendsRuntimeConfig::BuiltInDefaults();
    try { ApplyCharacterAppearance(runtimeConfig_.character.appearanceId); }
    catch (...)
    {
        runtimeConfig_.character.appearanceId = characterDefinition_.GetAppearanceId();
        DesktopPresentationDebugLog::Write(L"Defaults retained the current appearance because classic resources could not load.");
    }
    characterVisualController_.ClearTransient();
    previewExpressionOverride_.reset();
    runtimeConfig_.onboardingCompleted = previousOnboardingCompleted;
    const ProactiveRuntimeConfig defaultProactive = runtimeConfig_.proactive;
    runtimeConfig_.proactive = previousProactive;
    runtimeConfig_.display = previousDisplay;
    runtimeConfig_.startup = previousStartup;
    HandleProactiveChanged(defaultProactive);
    presentationController_.SetFloatingScale(runtimeConfig_.character.floatingScale);
    presentationController_.SetDesktopTargetMonitorDevice(
        runtimeConfig_.desktop.targetMonitorDevice);
    HandleDialogueChanged(runtimeConfig_.dialogue);
    HandleVoiceChanged(runtimeConfig_.voice);
    RefreshTtsModels();
    HandleDisplayChanged();
    if (!rendererInitialized_)
    {
        return;
    }

    try
    {
        RenderCurrentPresentation();
        DesktopPresentationDebugLog::Write(
            L"Runtime tuning reset to built-in defaults; voice model awaits explicit Apply and disk config was not changed.");
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

TtsWorkerStartOptions CharacterApplication::CreateTtsStartOptions(
    const VoiceRuntimeConfig& voice) const
{
    const std::filesystem::path modelDirectory = ResolveInstallRelativePath(
        applicationPaths_.installRoot,
        voice.modelDir);
    const std::filesystem::path benchmarkDirectory = ResolveInstallRelativePath(
        applicationPaths_.installRoot,
        voice.benchmarkDir);
    if (TtsModelRegistry::GetModelKind(modelDirectory)
        == TtsModelKind::CustomVoice)
    {
        return TtsWorkerStartOptions{
            modelDirectory,
            benchmarkDirectory,
            {},
            {}};
    }
    return TtsWorkerStartOptions{
        modelDirectory,
        benchmarkDirectory,
        ResolveInstallRelativePath(
            applicationPaths_.installRoot,
            voice.voiceProfile.referenceWav),
        voice.voiceProfile.referenceText};
}

void CharacterApplication::HandleWindowResize(
    unsigned int widthPx,
    unsigned int heightPx) noexcept
{
    if (!rendererInitialized_
        || presentationTransitionInProgress_
        || widthPx == 0
        || heightPx == 0)
    {
        return;
    }

    try
    {
        if (!presentationController_.IsDesktopActive()
            && !isApplyingRoamWindowPosition_)
        {
            CancelFloatingRoam(true);
            characterRoamController_.ScheduleAfterManualMove(
                CharacterRuntime::Clock::now());
        }
        renderer_.Resize(widthPx, heightPx);
        RenderCurrentPresentation();
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::HandleFloatingWindowPositionChanged() noexcept
{
    if (presentationController_.IsDesktopActive())
    {
        return;
    }

    if (!presentationTransitionInProgress_
        && !isApplyingRoamWindowPosition_)
    {
        CancelFloatingRoam(true);
        characterRoamController_.ScheduleAfterManualMove(
            CharacterRuntime::Clock::now());
    }

    if (rendererInitialized_)
    {
        replyBubbleWindow_.Reposition(
            characterWindow_.GetHwnd(),
            renderer_.GetCharacterClientRectangle());
    }
}

void CharacterApplication::HandleManualMoveDragStarted() noexcept
{
    floatingMenuWindow_.Hide();
    if (presentationTransitionInProgress_
        || presentationController_.IsDesktopActive())
    {
        return;
    }

    const bool roamWalkIsActive = characterRoamController_.IsMoving()
        && activeRoamWalkClip_.has_value()
        && characterActionController_.IsPlaying(*activeRoamWalkClip_);
    headTouchBlockedForPointerSequence_ =
        characterActionController_.HasActiveAction() && !roamWalkIsActive;
    characterInteractionController_.Cancel();
    CancelFloatingRoam(true);
    characterRoamController_.ScheduleAfterManualMove(
        CharacterRuntime::Clock::now());
}

void CharacterApplication::HandlePointerSequenceCompleted(
    POINT pressedClientPosition,
    POINT releasedClientPosition,
    bool windowMoved) noexcept
{
    const bool blockedByAction = headTouchBlockedForPointerSequence_;
    headTouchBlockedForPointerSequence_ = false;
    if (windowMoved
        || blockedByAction
        || !rendererInitialized_
        || presentationTransitionInProgress_
        || presentationController_.IsDesktopActive()
        || characterRuntime_.GetActivityState() != CharacterActivityState::Idle
        || characterActionController_.HasActiveAction())
    {
        return;
    }

    const RECT characterRectangle = renderer_.GetCharacterClientRectangle();
    const CharacterInteractionRegion& headRegion =
        characterDefinition_.GetHeadInteractionRegion();
    if (!IsPointInNormalizedCharacterRegion(
            pressedClientPosition,
            characterRectangle,
            headRegion)
        || !IsPointInNormalizedCharacterRegion(
            releasedClientPosition,
            characterRectangle,
            headRegion))
    {
        return;
    }

    const CharacterRuntime::Clock::time_point now =
        CharacterRuntime::Clock::now();
    CancelFloatingRoam(true);
    characterRoamController_.CancelAutoRoamSchedule();
    characterInteractionController_.BeginHeadTouch(now);
    LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
        ProductEventSource::Character, ProductEventAction::Accepted);
    NotifyMeaningfulInteraction();
    characterVisualController_.TriggerEffect(CharacterEffect::Hearts, std::chrono::seconds(2), now);
    try
    {
        RenderCurrentPresentation(now);
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::HandleDisplayChanged() noexcept
{
    if (presentationTransitionInProgress_)
    {
        return;
    }

    DesktopPresentationDebugLog::Write(
        L"WM_DISPLAYCHANGE received; refreshing the active presentation placement.");
    if (!BeginPresentationTransition())
    {
        return;
    }

    const bool refreshed = presentationController_.IsDesktopActive()
        ? presentationController_.RefreshDesktopTargetMonitor(characterWindow_)
        : presentationController_.RefreshFloatingPlacement(characterWindow_);
    CompletePresentationTransition();
    SynchronizeDisplayModeFromPresentation(false);
    DesktopPresentationDebugLog::Write(
        refreshed
            ? L"Active presentation placement refresh completed."
            : L"Active presentation placement refresh could not complete; a valid fallback presentation remains active.");
}

bool CharacterApplication::BeginPresentationTransition() noexcept
{
    if (presentationTransitionInProgress_)
    {
        DesktopPresentationDebugLog::Write(
            L"Presentation transition request ignored because another transition is in progress.");
        return false;
    }

    characterRoamController_.Reset();
    characterActionController_.Reset();
    characterInteractionController_.Reset();
    activeRoamWalkClip_.reset();
    floatingRootPresentationActive_ = false;
    floatingActionPresentationActive_ = false;
    headTouchBlockedForPointerSequence_ = false;
    presentationTransitionInProgress_ = true;
    if (!rendererInitialized_)
    {
        return true;
    }

    try
    {
        renderer_.DetachCompositionRoot();
        return true;
    }
    catch (...)
    {
        LogCurrentException(L"Presentation transition composition root detach");
    }

    try
    {
        RecreateRendererResources(CharacterRuntime::Clock::now());
        renderer_.DetachCompositionRoot();
        return true;
    }
    catch (...)
    {
        LogCurrentException(
            L"Presentation transition renderer recovery before HWND transition");
        presentationTransitionInProgress_ = false;
        HandleCallbackFailure();
        return false;
    }
}

void CharacterApplication::CompletePresentationTransition() noexcept
{
    if (!presentationTransitionInProgress_)
    {
        return;
    }

    if (rendererInitialized_)
    {
        try
        {
            const SIZE clientSize = characterWindow_.GetClientSize();
            if (clientSize.cx <= 0 || clientSize.cy <= 0)
            {
                throw std::runtime_error(
                    "Presentation transition requires a non-empty final client area.");
            }

            renderer_.ResetCompositionSurface(
                static_cast<unsigned int>(clientSize.cx),
                static_cast<unsigned int>(clientSize.cy));
            RenderCurrentPresentation();
            renderer_.AttachCompositionRoot();
        }
        catch (...)
        {
            LogCurrentException(
                L"Presentation transition final surface render and root attachment");
            try
            {
                RecreateRendererResources(CharacterRuntime::Clock::now());
            }
            catch (...)
            {
                LogCurrentException(
                    L"Presentation transition final renderer recovery");
                presentationTransitionInProgress_ = false;
                HandleCallbackFailure();
                return;
            }
        }
    }

    characterWindow_.SetVisible(true);
    presentationTransitionInProgress_ = false;
    SynchronizeFloatingTools();
    if (!presentationController_.IsDesktopActive())
    {
        replyBubbleWindow_.Reposition(
            characterWindow_.GetHwnd(),
            renderer_.GetCharacterClientRectangle());
    }
    DesktopPresentationDebugLog::Write(
        presentationController_.IsDesktopActive()
            ? L"Presentation invariant committed: Desktop host and SceneRenderer active."
            : L"Presentation invariant committed: Floating HWND and CharacterRenderer active.");
}

void CharacterApplication::RenderCurrentPresentation()
{
    RenderCurrentPresentation(CharacterRuntime::Clock::now());
}

void CharacterApplication::RenderCurrentPresentation(
    CharacterRuntime::Clock::time_point now)
{
    try
    {
        RenderCurrentPresentationCore(now);
    }
    catch (const GraphicsDeviceLostError& error)
    {
        std::wostringstream message;
        message << L"Graphics device loss detected; rebuilding renderer resources once. HRESULT=0x"
                << std::hex << std::uppercase
                << static_cast<unsigned long>(error.GetResult()) << L".";
        DesktopPresentationDebugLog::Write(message.str());
        RecreateRendererResources(now);
    }
}

void CharacterApplication::RenderCurrentPresentationCore(
    CharacterRuntime::Clock::time_point now)
{
    const bool desktopLife = UpdateDesktopLife(now);
    if (desktopLifeSessionLocked_ || desktopLifeSystemSuspended_) return;
    if (desktopLife)
    {
        sceneRenderer_.Render();
        return;
    }
    const CharacterActivityState activityState = characterRuntime_.GetActivityState();
    const CharacterRuntime::Clock::duration activityElapsed =
        characterRuntime_.GetActivityElapsed(now);
    const bool isDesktopActive = presentationController_.IsDesktopActive();
    UpdateInteractionLifecycle(isDesktopActive, activityState, now);
    UpdateFloatingRootLifecycle(isDesktopActive, activityState, now);
    const CharacterMotionTransform baseMotionTransform =
        ResolveBaseMotionForPresentation(
            activityState,
            activityElapsed,
            isDesktopActive);
    const CharacterMotionTransform lifeMotionTransform =
        ResolveLifeMotionForPresentation(
            now,
            activityState,
            activityElapsed,
            isDesktopActive);
    const std::optional<CharacterInteractionSample> interactionSample =
        characterInteractionController_.Sample(now);
    const CharacterMotionTransform interactionMotionTransform =
        interactionSample.has_value()
            ? interactionSample->motionTransform
            : CharacterMotionTransform{};
    auto visualState = SampleCharacterVisualState(now);
    const CharacterExpression runtimeVisualExpression = previewExpressionOverride_.value_or(
        visualState.expressionOverride.value_or(
            HasExpandedCharacterExpressions(characterDefinition_.GetAppearanceId())
                ? characterSpeechExpression_.Resolve(characterRuntime_.GetExpression())
                : characterRuntime_.GetExpression()));
    const CharacterVisualFrameSelection visualSelection =
        ResolveCharacterVisual(
            now,
            activityState,
            activityElapsed,
            isDesktopActive,
            runtimeVisualExpression,
            visualState.pose,
            interactionSample.has_value()
                ? interactionSample->expressionOverride
                : std::nullopt);
    // The imported assets are complete character images, not face overlays.
    // Do not let the static Speaking/Welcome pose cover a selected frame.
    if (visualSelection.clip != nullptr) visualState.pose = CharacterPose::None;
    renderer_.SetVisualState(visualState);
    renderer_.SetExpression(visualSelection.expression);
    if (visualSelection.clip != nullptr)
    {
        if (!renderer_.SetAnimationFrame(
                visualSelection.clip->GetKind(),
                visualSelection.clip->GetBaseExpression(),
                visualSelection.frameIndex))
        {
            renderer_.ClearAnimationFrame();
        }
    }
    else
    {
        renderer_.ClearAnimationFrame();
    }
    const CharacterMotionTransform motionTransform = CharacterMotion::Sanitize({
        baseMotionTransform.horizontalOffsetRatio
            + lifeMotionTransform.horizontalOffsetRatio
            + interactionMotionTransform.horizontalOffsetRatio,
        baseMotionTransform.verticalOffsetRatio
            + lifeMotionTransform.verticalOffsetRatio
            + interactionMotionTransform.verticalOffsetRatio,
        baseMotionTransform.scaleMultiplier
            * lifeMotionTransform.scaleMultiplier
            * interactionMotionTransform.scaleMultiplier});
    const bool controllerModeIsDesktop =
        presentationController_.GetMode() == CharacterPresentationMode::Desktop;
    if (controllerModeIsDesktop != isDesktopActive)
    {
        DesktopPresentationDebugLog::Write(
            L"Presentation mode mismatch detected; render routing follows DesktopPresentation active state.");
    }

    if (isDesktopActive)
    {
        sceneRenderer_.Render(motionTransform);
        return;
    }

    renderer_.Render(motionTransform);
}

CharacterVisualState CharacterApplication::SampleCharacterVisualState(
    CharacterRuntime::Clock::time_point now) noexcept
{
    const bool quietRest = IsQuietHour(runtimeConfig_.proactive)
        || proactiveState_.companionPauseUntilFileTime > GetCurrentUtcFileTime()
        || !IsUserRecentlyPresent();
    CharacterVisualController::Inputs inputs;
    inputs.activity = characterRuntime_.GetActivityState();
    inputs.composerVisible = chatWindow_.IsVisible();
    inputs.modelLoading = ttsCoordinator_.GetRuntimeStatus() == TtsRuntimeStatus::Loading;
    inputs.resting = quietRest && now - lastMeaningfulInteraction_ >= std::chrono::minutes(5)
        && !IsReplyPresentationVisible();
    inputs.posesEnabled = runtimeConfig_.character.posesEnabled && !previewExpressionOverride_;
    inputs.effectsEnabled = runtimeConfig_.character.effectsEnabled;
    inputs.expressionFirst = HasExpandedCharacterExpressions(characterDefinition_.GetAppearanceId());
    return characterVisualController_.Sample(now, inputs);
}

CharacterApplication::CharacterVisualFrameSelection
CharacterApplication::ResolveCharacterVisual(
    CharacterRuntime::Clock::time_point now,
    CharacterActivityState activityState,
    CharacterRuntime::Clock::duration activityElapsed,
    bool isDesktopActive,
    CharacterExpression runtimeVisualExpression,
    CharacterPose visiblePose,
    std::optional<CharacterExpression> interactionExpressionOverride) noexcept
{
    UpdateFloatingActionPolicy(isDesktopActive, activityState);

    if (const auto preview = characterAssetAnimator_.SamplePreview(characterDefinition_, now);
        preview && renderer_.IsAnimationClipAvailable(preview->clip->GetKind(), CharacterExpression::Idle))
    {
        return {CharacterExpression::Idle, preview->clip, preview->index};
    }
    const bool speaking = characterVisualController_.IsSpeaking()
        && !characterVisualController_.IsPosePreviewActive(now)
        && visiblePose == CharacterPose::Speaking && !previewExpressionOverride_;
    const auto speech = characterAssetAnimator_.SampleSpeech(characterDefinition_, now, speaking,
        ttsCoordinator_.GetSpeechLevel());
    if (speech && renderer_.IsAnimationClipAvailable(CharacterAnimationKind::Speaking,
        CharacterExpression::Idle))
    {
        return {CharacterExpression::Idle, speech->clip, speech->index};
    }

    if (visiblePose != CharacterPose::None)
        return {runtimeVisualExpression, nullptr, 0};

    std::optional<CharacterActionVisualFrame> actionFrame;
    if (!isDesktopActive && activityState == CharacterActivityState::Idle)
    {
        actionFrame = characterActionController_.ResolveCurrentFrame(now);
        if (actionFrame.has_value()
            && (actionFrame->clip == nullptr
                || actionFrame->clip->GetBaseExpression()
                    != runtimeVisualExpression
                || !renderer_.IsAnimationClipAvailable(
                    actionFrame->clip->GetKind(),
                    actionFrame->clip->GetBaseExpression())))
        {
            if (characterRoamController_.IsMoving())
            {
                CancelFloatingRoam(true);
                characterRoamController_.ScheduleNextAutoRoam(now);
            }
            else
            {
                characterActionController_.Cancel();
                activeRoamWalkClip_.reset();
            }
            actionFrame.reset();
        }
    }

    const CharacterExpression resolvedExpression = actionFrame.has_value() || previewExpressionOverride_.has_value()
        ? runtimeVisualExpression
        : interactionExpressionOverride.value_or(runtimeVisualExpression);

    const CharacterAnimationClip* const blinkClip =
        characterDefinition_.FindAnimationClip(
            CharacterAnimationKind::Blink,
            resolvedExpression);
    const bool blinkClipAvailable = blinkClip != nullptr
        && renderer_.IsAnimationClipAvailable(
            CharacterAnimationKind::Blink,
            resolvedExpression);
    const CharacterAnimationClip::Duration blinkClipDuration = blinkClip != nullptr
        ? blinkClip->GetTotalDuration()
        : CharacterAnimationClip::Duration::zero();
    const bool blinkAllowed = !actionFrame.has_value()
        && !interactionExpressionOverride.has_value()
        && visiblePose == CharacterPose::None
        && blinkClipAvailable;
    const std::optional<CharacterRuntime::Clock::time_point> blinkClipStartedAt =
        characterBlinkAnimator_.Sample(
            now,
            activityState,
            activityElapsed,
            runtimeConfig_.motion.reacting.durationSeconds,
            blinkAllowed,
            blinkClipDuration);

    if (actionFrame.has_value())
    {
        return CharacterVisualFrameSelection{
            resolvedExpression,
            actionFrame->clip,
            actionFrame->frameIndex};
    }

    if (interactionExpressionOverride.has_value()
        || !blinkClipStartedAt.has_value())
    {
        return CharacterVisualFrameSelection{resolvedExpression, nullptr, 0};
    }

    const std::optional<std::size_t> blinkFrameIndex = blinkClip->GetFrameIndex(
        now - *blinkClipStartedAt);
    if (!blinkFrameIndex.has_value())
    {
        return CharacterVisualFrameSelection{resolvedExpression, nullptr, 0};
    }

    return CharacterVisualFrameSelection{
        resolvedExpression,
        blinkClip,
        *blinkFrameIndex};
}

void CharacterApplication::UpdateInteractionLifecycle(
    bool isDesktopActive,
    CharacterActivityState activityState,
    CharacterRuntime::Clock::time_point now) noexcept
{
    if (isDesktopActive
        || activityState != CharacterActivityState::Idle
        || characterAssetAnimator_.IsPreviewActive()
        || characterActionController_.HasActiveAction())
    {
        characterInteractionController_.Cancel();
        return;
    }

    static_cast<void>(characterInteractionController_.IsActive(now));
    if (characterInteractionController_.ConsumeCompleted())
    {
        characterRoamController_.ScheduleNextAutoRoam(now);
    }
}

void CharacterApplication::UpdateFloatingActionPolicy(
    bool isDesktopActive,
    CharacterActivityState activityState) noexcept
{
    if (isDesktopActive)
    {
        characterActionController_.Reset();
        activeRoamWalkClip_.reset();
        floatingActionPresentationActive_ = false;
        return;
    }

    if (!floatingActionPresentationActive_)
    {
        characterActionController_.Reset();
        activeRoamWalkClip_.reset();
        floatingActionPresentationActive_ = true;
    }

    if (activityState != CharacterActivityState::Idle)
    {
        characterActionController_.Cancel();
        activeRoamWalkClip_.reset();
    }
}

void CharacterApplication::UpdateFloatingRootLifecycle(
    bool isDesktopActive,
    CharacterActivityState activityState,
    CharacterRuntime::Clock::time_point now) noexcept
{
    if (isDesktopActive)
    {
        characterRoamController_.Reset();
        characterActionController_.Reset();
        activeRoamWalkClip_.reset();
        floatingRootPresentationActive_ = false;
        return;
    }

    if (!floatingRootPresentationActive_)
    {
        characterRoamController_.Reset();
        SynchronizeFloatingRootPosition(false);
        characterRoamController_.ScheduleInitialAutoRoam(now);
        floatingRootPresentationActive_ = true;
    }

    if (activityState != CharacterActivityState::Idle
        && (characterRoamController_.IsMoving()
            || characterActionController_.HasActiveAction()))
    {
        CancelFloatingRoam(true);
        characterRoamController_.CancelAutoRoamSchedule();
    }
}

void CharacterApplication::UpdateAutomaticFloatingRoam(
    CharacterRuntime::Clock::time_point now) noexcept
{
    if (presentationTransitionInProgress_
        || presentationController_.IsDesktopActive())
    {
        return;
    }

    const bool walkAvailable = std::any_of(CharacterWalkDirections.begin(), CharacterWalkDirections.end(),
        [this](CharacterWalkDirection direction)
        {
            return renderer_.IsAnimationClipAvailable(
                GetCharacterWalkAnimationKind(direction), CharacterExpression::Idle);
        });
    const CharacterExpression visualExpression =
        previewExpressionOverride_.value_or(characterRuntime_.GetExpression());
    const auto visualState = SampleCharacterVisualState(now);
    const bool semanticRoamAllowed =
        characterRuntime_.GetActivityState() == CharacterActivityState::Idle
        && !previewExpressionOverride_.has_value()
        && visualExpression == CharacterExpression::Idle
        && visualState.pose == CharacterPose::None
        && !visualState.expressionOverride.has_value()
        && !characterVisualController_.IsPosePreviewActive(now);
    const bool interactionSuppressesRoam =
        characterInteractionController_.IsActive(now);
    const bool uiSuppressesRoam = IsReplyPresentationVisible()
        || FloatingToolsVisible()
        || focusSession_.IsActive()
        || chatWindow_.IsVisible() || characterVisualController_.IsSpeaking()
        || characterAssetAnimator_.IsPreviewActive();

    if (characterRoamController_.IsMoving())
    {
        const bool matchingWalkPlaying = activeRoamWalkClip_.has_value()
            && renderer_.IsAnimationClipAvailable(
                activeRoamWalkClip_->GetKind(),
                activeRoamWalkClip_->GetBaseExpression())
            && characterActionController_.IsPlaying(*activeRoamWalkClip_);
        if (!walkAvailable
            || !semanticRoamAllowed
            || interactionSuppressesRoam
            || uiSuppressesRoam
            || !matchingWalkPlaying)
        {
            CancelFloatingRoam(true);
            if (walkAvailable && semanticRoamAllowed)
            {
                characterRoamController_.ScheduleNextAutoRoam(now);
            }
            else
            {
                characterRoamController_.CancelAutoRoamSchedule();
            }
        }
        return;
    }

    if (activeRoamWalkClip_.has_value()
        && characterActionController_.IsPlaying(*activeRoamWalkClip_))
    {
        characterActionController_.Cancel();
    }
    if (!characterActionController_.HasActiveAction())
    {
        activeRoamWalkClip_.reset();
    }
    if (!walkAvailable || !semanticRoamAllowed)
    {
        characterRoamController_.CancelAutoRoamSchedule();
        return;
    }
    if (interactionSuppressesRoam)
    {
        return;
    }
    if (uiSuppressesRoam)
    {
        if (characterRoamController_.IsAutoRoamDue(now))
        {
            characterRoamController_.ScheduleNextAutoRoam(now);
        }
        return;
    }
    if (characterActionController_.HasActiveAction())
    {
        return;
    }
    if (!characterRoamController_.HasScheduledAutoRoam())
    {
        characterRoamController_.ScheduleNextAutoRoam(now);
        return;
    }
    if (!characterRoamController_.IsAutoRoamDue(now))
    {
        return;
    }
    if (!TryStartAutomaticFloatingRoam(now))
    {
        characterRoamController_.ScheduleNextAutoRoam(now);
    }
}

void CharacterApplication::ApplyFloatingRootMovement(
    CharacterRuntime::Clock::time_point now)
{
    if (presentationController_.IsDesktopActive()
        || characterRuntime_.GetActivityState() != CharacterActivityState::Idle
        || !characterRoamController_.IsMoving())
    {
        return;
    }

    const std::optional<CharacterRootMovementSample> sample =
        characterRoamController_.Sample(now);
    if (!sample.has_value())
    {
        return;
    }

    const RECT currentBounds = characterWindow_.GetWindowRectangle();
    const LONG widthPx = currentBounds.right - currentBounds.left;
    const LONG heightPx = currentBounds.bottom - currentBounds.top;
    const LONG leftPx = static_cast<LONG>(std::lround(sample->position.xPx));
    const LONG topPx = static_cast<LONG>(std::lround(sample->position.yPx));
    const RECT resolvedBounds{
        leftPx,
        topPx,
        leftPx + widthPx,
        topPx + heightPx};

    isApplyingRoamWindowPosition_ = true;
    try
    {
        characterWindow_.SetWindowPosition(
            nullptr,
            resolvedBounds,
            SWP_NOACTIVATE | SWP_NOZORDER);
    }
    catch (...)
    {
        isApplyingRoamWindowPosition_ = false;
        characterRoamController_.Cancel();
        characterActionController_.Cancel();
        activeRoamWalkClip_.reset();
        throw;
    }
    isApplyingRoamWindowPosition_ = false;

    if (sample->completed)
    {
        characterActionController_.Cancel();
        activeRoamWalkClip_.reset();
        SynchronizeFloatingRootPosition(true);
        characterRoamController_.ScheduleNextAutoRoam(now);
    }
}

void CharacterApplication::CancelFloatingRoam(bool capturePlacement) noexcept
{
    characterRoamController_.Cancel();
    characterActionController_.Cancel();
    activeRoamWalkClip_.reset();
    if (capturePlacement)
    {
        SynchronizeFloatingRootPosition(true);
    }
}

void CharacterApplication::SynchronizeFloatingRootPosition(
    bool capturePlacement) noexcept
{
    if (characterWindow_.GetHwnd() == nullptr
        || presentationController_.IsDesktopActive())
    {
        characterRoamController_.Reset();
        return;
    }

    try
    {
        const RECT bounds = characterWindow_.GetWindowRectangle();
        characterRoamController_.SyncRootPosition(CharacterRootPosition{
            static_cast<double>(bounds.left),
            static_cast<double>(bounds.top)});
        if (capturePlacement)
        {
            presentationController_.CaptureFloatingPlacement(characterWindow_);
        }
    }
    catch (...)
    {
        characterRoamController_.Reset();
        DesktopPresentationDebugLog::Write(
            L"Floating root position could not be synchronized from the CharacterWindow rectangle.");
    }
}

bool CharacterApplication::TryStartAutomaticFloatingRoam(
    CharacterRuntime::Clock::time_point now) noexcept
{
    if (presentationTransitionInProgress_
        || presentationController_.IsDesktopActive()
        || characterRuntime_.GetActivityState() != CharacterActivityState::Idle
        || characterInteractionController_.IsActive(now)
        || characterActionController_.HasActiveAction()
        || characterAssetAnimator_.IsPreviewActive()
        || previewExpressionOverride_.has_value()
        || characterVisualController_.IsSpeaking()
        || characterVisualController_.IsPosePreviewActive(now)
        || IsReplyPresentationVisible()
        || chatWindow_.IsVisible()
        || FloatingToolsVisible()
        || focusSession_.IsActive())
    {
        return false;
    }

    try
    {
        const RECT windowBounds = characterWindow_.GetWindowRectangle();
        const HMONITOR movementMonitor = MonitorFromRect(
            &windowBounds,
            MONITOR_DEFAULTTONEAREST);
        MONITORINFO monitorInfo{};
        monitorInfo.cbSize = sizeof(monitorInfo);
        if (movementMonitor == nullptr
            || !GetMonitorInfoW(movementMonitor, &monitorInfo))
        {
            return false;
        }

        const CharacterRootPosition startPosition{
            static_cast<double>(windowBounds.left),
            static_cast<double>(windowBounds.top)};
        const CharacterRootSize windowSize{
            static_cast<double>(windowBounds.right - windowBounds.left),
            static_cast<double>(windowBounds.bottom - windowBounds.top)};
        const CharacterRootWorkArea workArea{
            static_cast<double>(monitorInfo.rcWork.left),
            static_cast<double>(monitorInfo.rcWork.top),
            static_cast<double>(monitorInfo.rcWork.right),
            static_cast<double>(monitorInfo.rcWork.bottom)};
        const UINT windowDpi = GetDpiForWindow(characterWindow_.GetHwnd());
        std::array<CharacterWalkDirection, CharacterWalkDirections.size()> availableDirections{};
        std::size_t directionCount = 0;
        for (const auto direction : CharacterWalkDirections)
        {
            if (renderer_.IsAnimationClipAvailable(
                    GetCharacterWalkAnimationKind(direction), CharacterExpression::Idle))
                availableDirections[directionCount++] = direction;
        }
        const std::optional<CharacterAutoRoamPlan> plan =
            characterRoamController_.TryCreateAutoRoamPlan(
                startPosition,
                windowSize,
                workArea,
                windowDpi,
                static_cast<double>(
                    runtimeConfig_.roam.speedMinDipPerSecond),
                static_cast<double>(
                    runtimeConfig_.roam.speedMaxDipPerSecond),
                std::span<const CharacterWalkDirection>(availableDirections.data(), directionCount));
        if (!plan.has_value())
        {
            return false;
        }

        const CharacterAnimationKind walkKind = GetCharacterWalkAnimationKind(plan->direction);
        const CharacterAnimationClip* const walkAssetClip =
            characterDefinition_.FindAnimationClip(
                walkKind,
                CharacterExpression::Idle);
        if (walkAssetClip == nullptr
            || !renderer_.IsAnimationClipAvailable(
                walkKind,
                CharacterExpression::Idle))
        {
            return false;
        }

        const auto& walkingProfile = characterDefinition_.GetWalkingProfile();
        activeRoamWalkClip_.emplace(CreateCharacterRoamPlaybackClip(
            *walkAssetClip, walkingProfile,
            std::chrono::milliseconds(runtimeConfig_.roam.walkFrameDurationMs),
            characterDefinition_.GetWalkTimingPolicy()));
        double pixelsPerSecond = plan->pixelsPerSecond;
        if (walkingProfile)
        {
            const auto calibratedSpeed = walkingProfile->CalculatePixelsPerSecond(
                renderer_.GetFloatingImageScale(), activeRoamWalkClip_->GetTotalDuration());
            if (!calibratedSpeed)
            {
                activeRoamWalkClip_.reset();
                return false;
            }
            pixelsPerSecond = *calibratedSpeed;
        }

        if (!characterRoamController_.BeginMove(
                startPosition,
                plan->targetPosition,
                windowSize,
                workArea,
                pixelsPerSecond,
                now))
        {
            activeRoamWalkClip_.reset();
            return false;
        }

        if (!characterActionController_.StartAnimationAction(
                *activeRoamWalkClip_,
                CharacterAnimationPlayback::Loop,
                now))
        {
            characterRoamController_.Cancel();
            activeRoamWalkClip_.reset();
            SynchronizeFloatingRootPosition(false);
            return false;
        }
        return true;
    }
    catch (...)
    {
        characterRoamController_.Reset();
        characterActionController_.Cancel();
        activeRoamWalkClip_.reset();
        return false;
    }
}

CharacterMotionTransform CharacterApplication::ResolveBaseMotionForPresentation(
    CharacterActivityState activityState,
    CharacterRuntime::Clock::duration activityElapsed,
    bool isDesktopActive) const noexcept
{
    if (!isDesktopActive && activityState == CharacterActivityState::Idle)
    {
        return {};
    }

    return CharacterMotion::Sample(
        activityState,
        activityElapsed,
        runtimeConfig_.motion);
}

CharacterMotionTransform CharacterApplication::ResolveLifeMotionForPresentation(
    CharacterRuntime::Clock::time_point now,
    CharacterActivityState activityState,
    CharacterRuntime::Clock::duration activityElapsed,
    bool isDesktopActive) noexcept
{
    if (!runtimeConfig_.character.ambientMotionEnabled
        || (!isDesktopActive && characterRoamController_.IsMoving()))
    {
        if (desktopAmbientLifeActive_)
        {
            characterLifeAnimator_.Reset();
            desktopAmbientLifeActive_ = false;
        }
        return {};
    }

    if (!desktopAmbientLifeActive_)
    {
        characterLifeAnimator_.Reset();
        desktopAmbientLifeActive_ = true;
    }

    return characterLifeAnimator_.Sample(
        now,
        activityState,
        activityElapsed,
        runtimeConfig_.motion.reacting.durationSeconds,
        runtimeConfig_.life);
}

void CharacterApplication::RecreateRendererResources(
    CharacterRuntime::Clock::time_point now)
{
    if (rendererRecoveryInProgress_)
    {
        throw std::logic_error("Renderer resource recovery is already in progress.");
    }

    rendererRecoveryInProgress_ = true;
    rendererInitialized_ = false;
    try
    {
        sceneRenderer_.Shutdown();
        renderer_.Shutdown();

        const SIZE clientSize = characterWindow_.GetClientSize();
        if (clientSize.cx <= 0 || clientSize.cy <= 0)
        {
            throw std::runtime_error(
                "Renderer resource recovery requires a non-empty client area.");
        }

        renderer_.Initialize(
            characterWindow_.GetHwnd(),
            static_cast<unsigned int>(clientSize.cx),
            static_cast<unsigned int>(clientSize.cy));
        renderer_.LoadCharacterAssets(
            characterDefinition_,
            applicationPaths_.installRoot);
        renderer_.SetExpression(
            previewExpressionOverride_.value_or(characterRuntime_.GetExpression()));
        sceneRenderer_.LoadAssets(applicationPaths_.installRoot);

        RenderCurrentPresentationCore(now);
        rendererInitialized_ = true;
        rendererRecoveryInProgress_ = false;
        DesktopPresentationDebugLog::Write(
            L"Graphics renderer resources rebuilt and committed successfully.");
    }
    catch (...)
    {
        sceneRenderer_.Shutdown();
        renderer_.Shutdown();
        rendererRecoveryInProgress_ = false;
        rendererInitialized_ = false;
        DesktopPresentationDebugLog::Write(
            L"Graphics renderer resource rebuild failed.");
        throw;
    }
}

void CharacterApplication::HandleCallbackFailure() noexcept
{
    if (!pendingException_)
    {
        pendingException_ = std::current_exception();
    }
    rendererInitialized_ = false;
    characterWindow_.Close();
}
