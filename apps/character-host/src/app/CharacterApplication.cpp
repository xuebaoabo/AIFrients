#include "app/CharacterApplication.h"

#include "character/AssistantExpressionInference.h"
#include "character/CharacterAppearanceCatalog.h"
#include "character/ChibiNativeWalking.h"
#include "character/DesktopLifeRequests.h"
#include "character/CharacterMotion.h"
#include "chat/DialogueCredentialStore.h"
#include "controlcenter/ControlCenterLauncher.h"
#include "data/UserDataManager.h"
#include "platform/windows/ProjectSpaceSourceReader.h"
#include "diagnostics/RuntimeDiagnosticsService.h"
#include "platform/windows/ApplicationPaths.h"
#include "platform/windows/AutoStartup.h"
#include "platform/windows/DesktopPresentationDebugLog.h"
#include "platform/windows/DisplayMonitorInfo.h"
#include "platform/windows/LocalAppDataPaths.h"
#include "platform/windows/ProcessIsolationPolicy.h"
#include "settings/FirstRunFlow.h"
#include "renderer/DesktopVideoLayout.h"
#include "renderer/IsolatedDisplayCapture.h"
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
#include <fstream>
#include <cwctype>
#include <filesystem>
#include <new>
#include <optional>
#include <sstream>
#include <span>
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
constexpr int DesktopNotesHotKeyId = 5;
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
struct CompanionHotKey final
{
    int id;
    UINT key;
    std::string_view action;
    std::wstring_view label;
};
constexpr std::array CompanionHotKeys{
    CompanionHotKey{10, '1', "companion:study", L"Ctrl+Alt+1"},
    CompanionHotKey{11, '2', "companion:work", L"Ctrl+Alt+2"},
    CompanionHotKey{12, '3', "companion:rest", L"Ctrl+Alt+3"},
    CompanionHotKey{13, '4', "interaction:pat", L"Ctrl+Alt+4"},
    CompanionHotKey{14, '5', "interaction:wave", L"Ctrl+Alt+5"},
    CompanionHotKey{15, '0', "companion:normal", L"Ctrl+Alt+0"},
    CompanionHotKey{16, 'R', "companion:resume_schedule", L"Ctrl+Alt+R"}};

int LocalMinuteOfDay() noexcept
{
    SYSTEMTIME local{};
    GetLocalTime(&local);
    return local.wHour * 60 + local.wMinute;
}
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
    // Private sessions use a fixed local visual state instead of system input.
    if (aifriends::platform::IsProcessIsolated()) return true;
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
    if (aifriends::platform::IsProcessIsolated()) return true;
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
    localPlanWindow_.Destroy();
    localPlanService_.Stop();
    projectSpaceWindow_.Destroy();
    projectSpaceStore_.Stop();
    restrictedSkillWindow_.Destroy();
    restrictedSkillPackages_.Stop();
    restCompanionWindow_.Destroy();
    chibiEmotionWindow_.Destroy();
    characterResourcesWindow_.Destroy();
    practiceWindow_.Destroy();
    practiceReviewStore_.Stop();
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
    productivity_.Destroy();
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
    conversationCoordinator_.SetReminderOperationCallback({});
    conversationCoordinator_.Shutdown();
    firstRunWindow_.SetAiValidationCallback({});
    firstRunWindow_.SetCompleteCallback({});
    firstRunWindow_.SetTextOnlyCallback({});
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
    characterVisualController_.ClearCompanionContinuity();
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

int CharacterApplication::Run(HINSTANCE instance, int showCommand, const HostLaunchOptions& options,
    const std::optional<std::filesystem::path>& ordinaryDataRoot)
{
    isolatedSession_ = options.IsIsolated();
    isolatedCharacterSession_ = options.isolatedCharacterSession;
    isolatedCompanionHub_ = options.isolatedCompanionHub;
    floatingMenuWindow_.SetExperienceHub(isolatedCompanionHub_);
    if (isolatedSession_ && ordinaryDataRoot)
        throw std::invalid_argument("An isolated session cannot use the ordinary profile root.");
    isolatedStartupCheck_ = options.isolatedStartupCheck;
    if (isolatedSession_ != aifriends::platform::IsProcessIsolated()
        || (isolatedStartupCheck_ && !isolatedSession_))
        throw std::invalid_argument("Process isolation must be selected before application startup.");
    firstRunTextOnly_ = isolatedSession_ && !isolatedCharacterSession_;
    StartupBeginResult startupBeginResult;
    RunRequiredStartupStage(
        "ApplicationPaths",
        [this, &startupBeginResult, &options, &ordinaryDataRoot]
        {
            appDataLayout_ = isolatedSession_
                ? CreateAIFriendsAppDataLayoutAtRoot(*options.isolatedDataRoot)
                : ordinaryDataRoot ? CreateAIFriendsAppDataLayoutAtRoot(*ordinaryDataRoot)
                    : GetAIFriendsAppDataLayout();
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
        if (isolatedStartupCheck_)
            throw std::runtime_error("The isolated profile requires recovery; startup check stopped without a dialog.");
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
            const UserDataOperationReport migration = isolatedSession_ ? UserDataOperationReport{} :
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
                    isolatedSession_ ? AIFriendsRuntimeConfig::BuiltInDefaults()
                        : AIFriendsRuntimeConfig::StartupDefaults());
            runtimeConfigRecoveryResult_ =
                startupRecoveryManager_->ResolveRuntimeConfig(
                    primaryLoad,
                    useSafeRecoverySettings);
            runtimeConfig_ = runtimeConfigRecoveryResult_.config;
            presentationStyleInitialConfigMissing_ = primaryLoad.status == RuntimeTuningLoadStatus::Missing;
            SynchronizePresentationStyle(true);
            CaptureCharacterResourceBase(useSafeRecoverySettings);
            if (isolatedCharacterSession_ && primaryLoad.status == RuntimeTuningLoadStatus::Missing)
                runtimeConfig_.character.appearanceId = L"cream_knit_chibi_pixel_v1";
            if (isolatedSession_)
            {
                runtimeConfig_.display.mode = DisplayMode::Floating;
                runtimeConfig_.desktop = DesktopRuntimeConfig{};
                runtimeConfig_.voice = VoiceRuntimeConfig{};
                runtimeConfig_.voice.enabled = false;
                runtimeConfig_.voice.modelDir.clear();
                runtimeConfig_.startup.enabled = false;
            }
            savedVoiceModel_ = runtimeConfig_.voice.modelDir;
            runtimeConfigWritesAllowed_ =
                runtimeConfigRecoveryResult_.persistentConfigWritesAllowed;
            autoStartupReconciliationAllowed_ =
                runtimeConfigRecoveryResult_.autoStartupReconciliationAllowed;
            firstRunActive_ = !isolatedSession_ && FirstRunFlow::ShouldShow(runtimeConfig_);
            presentationController_.SetDesktopTargetMonitorDevice(
                runtimeConfig_.desktop.targetMonitorDevice);
            presentationController_.SetFloatingAlwaysOnTop(
                runtimeConfig_.display.floatingAlwaysOnTop);
            presentationController_.SetFloatingScale(runtimeConfig_.character.floatingScale);
            if (!isolatedSession_ && !TtsModelRegistry::IsSupported(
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
            if (firstRunActive_ || isolatedStartupCheck_)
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
                ApplyCheckedCharacterAppearance(InspectKnownCharacterResources(
                    applicationPaths_.installRoot, runtimeConfig_.character.appearanceId));
            }
            catch (const GraphicsDeviceLostError&) { throw; }
            catch (const std::bad_alloc&) { throw; }
            catch (const std::exception&)
            {
                if (runtimeConfig_.character.appearanceId == L"chibi_v1") throw;
                DesktopPresentationDebugLog::Write(L"Selected appearance unavailable; starting the classic appearance.");
                characterResourcePersisted_ = false;
                characterResourceDiagnostic_ = L"已选形象的必要资源无法加载，本次使用经典小棉；原配置与偏好文件保留。";
                ApplyCheckedCharacterAppearance(InspectKnownCharacterResources(
                    applicationPaths_.installRoot, L"chibi_v1"));
            }
            renderer_.SetExpression(characterRuntime_.GetExpression());
            sceneRenderer_.LoadAssets(applicationPaths_.installRoot);
            RenderCurrentPresentation();
        });
    DebugExpressionChanged(characterRuntime_.GetExpression());
    rendererInitialized_ = true;
    SynchronizeCharacterResourceState();
    if (!characterResourceDiagnostic_.empty())
    {
        try { chatWindow_.AppendSystemMessage(characterResourceDiagnostic_); }
        catch (...) { DesktopPresentationDebugLog::Write(L"Resource preference diagnostic could not be shown in chat."); }
    }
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
            pendingCompanionMenuAt_.reset();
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
            if (const auto intent = ParseProductivityIntent(message, GetCurrentReminderUtcFileTime()))
            {
                if (conversationCoordinator_.IsSending() || productivity_.IsBusy()) return false;
                RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
                if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return false;
                chibiEmotionPreviewController_.Restore();
                chibiEmotionWindow_.Hide();
                productivity_.Open(characterWindow_.GetHwnd(), anchor, work, dpi,
                    runtimeConfig_.display.floatingAlwaysOnTop, intent->kind, intent->action != ProductivityIntentAction::Capture);
                const auto result = productivity_.HandleIntent(*intent);
                if (!conversationCoordinator_.RecordLocalExchange(message, result.message))
                    chatWindow_.AppendSystemMessage(L"事项结果以工具卡片为准；本次对话记录未能保存，重启后可能缺失。");
                if (!result.success)
                    HandleProductivityFeedback(intent->kind, false, result.message, false);
                NotifyMeaningfulInteraction();
                return true;
            }
            if (firstRunTextOnly_)
            {
                chatWindow_.AppendSystemMessage(L"当前先用便签、待办和提醒。普通对话需要完成 AI 设置；输入仍保留，下次启动可继续设置。");
                return false;
            }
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
                chibiEmotionPreviewController_.Restore();
                chibiEmotionWindow_.Hide();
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
                    RestoreDesktopCards();
                    ShowChatComposerForInteraction();
                }
                return result;
            });
        firstRunWindow_.SetTextOnlyCallback(
            [this, showCommand](const FirstRunDraft& draft)
            {
                if (!firstRunActive_ || !draft.privacyAccepted) return false;
                try
                {
                    CancelVoiceModelCheck();
                    ttsCoordinator_.Interrupt();
                    ttsCoordinator_.SetMuted(true);
                    firstRunTextOnly_ = true;
                    firstRunActive_ = false;
                    characterWindow_.Show(showCommand);
                    RestoreDesktopCards();
                    ShowChatComposerForInteraction();
                    chatWindow_.AppendSystemMessage(L"先用文字和本地工具：可以输入“记一下：内容”或“十分钟后提醒我喝水”。设置尚未完成，下次启动继续；本次不启用普通聊天或自动语音。");
                    return true;
                }
                catch (...)
                {
                    firstRunTextOnly_ = false;
                    firstRunActive_ = true;
                    ttsCoordinator_.SetMuted(!runtimeConfig_.voice.enabled);
                    ShowWindow(characterWindow_.GetHwnd(), SW_HIDE);
                    return false;
                }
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
    conversationCoordinator_.SetAssistantReplyFailedCallback([this]
    {
        if (characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1")
        {
            const auto now = CharacterRuntime::Clock::now();
            characterVisualController_.TriggerPose(CharacterPose::Offline, std::chrono::seconds(5),
                now, false, CharacterExpression::Worried);
            ObserveChibiEmotionFeedback(CharacterExpression::Worried, now);
        }
    });
    conversationCoordinator_.SetAssistantReplyCompletedCallback(
        [this](std::wstring_view completeReply)
        {
            NotifyMeaningfulInteraction();
            const auto requestedPose = std::exchange(pendingReplyPose_, std::nullopt);
            const auto directRequestedExpression = std::exchange(pendingReplyExpression_, std::nullopt);
            const bool desktopActionRequested = std::exchange(pendingReplyDesktopAction_, false);
            // Explicit requested expressions/poses remain previews, rather than
            // changing the companion's own background emotion.
            if (!requestedPose && !directRequestedExpression && !desktopActionRequested)
                ObserveChibiEmotionFeedback(InferAssistantExpression(completeReply),
                    CharacterRuntime::Clock::now());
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
            conversationCoordinator_.Start(GetCurrentThreadId(), !isolatedSession_);
        });
    static_cast<void>(RunOptionalStartupStage(L"Local practice review",
        [this]
        {
            practiceReviewStore_.Initialize(appDataLayout_.dataDirectory / L"practice_review.json");
            practiceWindow_.ConfigureReviewStore(practiceReviewStore_);
        }, [this]() noexcept
        {
            practiceWindow_.Destroy();
            practiceReviewStore_.Stop();
        }));
    static_cast<void>(RunOptionalStartupStage(L"Productivity workspace",
        [this]
        {
            productivity_.Initialize(appDataLayout_);
            projectSpaceStore_.Initialize(appDataLayout_.dataDirectory / L"project_spaces.json");
            projectSpaceWindow_.onReadSources = [this] { return ReadProjectSpaceSources(appDataLayout_); };
            projectSpaceWindow_.onReadFactReview = [this](const ProjectSpaceRecord& expected)
                -> std::optional<ProjectFactReview>
            {
                ProjectSpaceStore before;
                before.Initialize(appDataLayout_.dataDirectory / L"project_spaces.json");
                const auto* project = before.Find(expected.id);
                if (!before.CanWrite() || !project || *project != expected) return std::nullopt;
                std::vector<ProjectSpaceSource> sources;
                bool readFailed = false;
                try { sources = ReadProjectSpaceSources(appDataLayout_, expected.sources); }
                catch (...) { readFailed = true; }
                // The association itself is permission: recheck after reading so
                // an external unlink cannot publish a body through the old UI.
                ProjectSpaceStore after;
                after.Initialize(appDataLayout_.dataDirectory / L"project_spaces.json");
                const auto* current = after.Find(expected.id);
                if (!after.CanWrite() || !current || *current != expected) return std::nullopt;
                return BuildProjectFactReview(expected, sources, readFailed);
            };
            projectSpaceWindow_.onOpenSource = [this](const ProductivityKey& key)
            {
                if (!ProjectSourceSnapshotMatches(appDataLayout_, memoService_, todoService_,
                    conversationCoordinator_.GetReminderService(), key.kind))
                {
                    MessageBoxW(characterWindow_.GetHwnd(),
                        L"原记录文件已经变化或暂时无法读取。请保留当前项目编辑，重启小棉后再打开原记录。",
                        L"来源已变化", MB_OK | MB_ICONINFORMATION);
                    return false;
                }
                return OpenProductivityPanel(key, {}, std::nullopt);
            };
            localPlanService_.onReadContext = [this](std::wstring_view projectId)
                -> std::optional<LocalPlanContext>
            {
                ProjectSpaceStore snapshot;
                snapshot.Initialize(appDataLayout_.dataDirectory / L"project_spaces.json");
                if (!snapshot.CanWrite()) return std::nullopt;
                const auto* project = snapshot.Find(projectId);
                if (!project) return std::nullopt;
                const ProjectSpaceRecord expected = *project;
                auto sources = ReadProjectSpaceSources(appDataLayout_, expected.sources);
                ProjectSpaceStore after;
                after.Initialize(appDataLayout_.dataDirectory / L"project_spaces.json");
                const auto* current = after.Find(projectId);
                if (!after.CanWrite() || !current || *current != expected) return std::nullopt;
                return LocalPlanContext{expected, std::move(sources)};
            };
            localPlanService_.onQueryCreate = [this](ProductivityKind kind,
                std::wstring_view operationId, std::wstring_view resultId, std::wstring_view text)
            {
                return productivity_.Service().QueryIdempotentCreate(kind, operationId, resultId, text);
            };
            localPlanService_.onCreate = [this](ProductivityKind kind,
                std::wstring_view operationId, std::wstring_view resultId, std::wstring_view text)
            {
                auto result = productivity_.Service().CreateIdempotent(kind, operationId, resultId, text);
                if (result.IsSuccess()) productivity_.Refresh();
                return result;
            };
            localPlanService_.Initialize(appDataLayout_.dataDirectory / L"local_plans.json");
            projectSpaceWindow_.onOpenLocalPlan = [this](std::wstring_view projectId)
            {
                RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
                if (!localPlanService_.ReadContext(projectId)
                    || !TryGetCharacterScreenPlacement(anchor, work, dpi)) return false;
                localPlanWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                    runtimeConfig_.display.floatingAlwaysOnTop, projectId);
                return localPlanWindow_.IsShowingProject(projectId);
            };
            projectSpaceWindow_.onOpenReviewPreview = [this](const ProjectSpaceRecord& project,
                const std::vector<ProjectSourceReference>& sources, std::wstring_view nextGoal)
            {
                RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
                if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return false;
                return localPlanWindow_.ShowReviewPreview(characterWindow_.GetHwnd(), anchor, work, dpi,
                    runtimeConfig_.display.floatingAlwaysOnTop, project, sources, nextGoal);
            };
            localPlanWindow_.onOpenSource = [this](const ProjectSourceReference& reference)
            {
                const auto sources = ReadProjectSpaceSources(appDataLayout_,
                    std::span<const ProjectSourceReference>(&reference, 1));
                const bool current = std::any_of(sources.begin(), sources.end(), [&](const auto& source)
                    { return source.reference == reference; });
                if (!current || !ProjectSourceSnapshotMatches(appDataLayout_, memoService_, todoService_,
                    conversationCoordinator_.GetReminderService(), reference.key.kind)) return false;
                return OpenProductivityPanel(reference.key, {}, std::nullopt);
            };
            localPlanWindow_.onOpenResult = [this](const ProjectSourceReference& reference)
            {
                const auto sources = ReadProjectSpaceSources(appDataLayout_,
                    std::span<const ProjectSourceReference>(&reference, 1));
                const bool current = std::any_of(sources.begin(), sources.end(), [&](const auto& source)
                    { return source.reference == reference; });
                if (!current || !ProjectSourceSnapshotMatches(appDataLayout_, memoService_, todoService_,
                    conversationCoordinator_.GetReminderService(), reference.key.kind)) return false;
                return OpenProductivityCard(reference.key)
                    || OpenProductivityPanel(reference.key, {}, std::nullopt);
            };
            memoWindow_.ConfigureDraftStore(productivity_.DraftStore());
            todoWindow_.ConfigureDraftStore(productivity_.DraftStore());
            reminderWindow_.ConfigureDraftStore(productivity_.DraftStore());
            memoWindow_.ConfigureAttachmentStore(productivity_.AttachmentStore());
            todoWindow_.ConfigureAttachmentStore(productivity_.AttachmentStore());
            reminderWindow_.ConfigureAttachmentStore(productivity_.AttachmentStore());
            productivity_.onManage = [this](const auto& key, std::wstring_view draft, const auto& timeDraft) { return OpenProductivityPanel(key, draft, timeDraft); };
            productivity_.onFeedback = [this](auto kind, bool completed, std::wstring_view text) { HandleProductivityFeedback(kind, completed, text); };
            conversationCoordinator_.SetReminderOperationCallback([this](const ReminderOperationResult& result)
            {
                if (!result.success || (result.operation != ReminderOperation::Create && result.operation != ReminderOperation::Reschedule && result.operation != ReminderOperation::List)) return;
                if (result.reminderId)
                {
                    const auto pending = conversationCoordinator_.GetReminderService().GetPendingSnapshot();
                    if (std::none_of(pending.begin(), pending.end(), [&](const auto& item) { return item.id == *result.reminderId; })) return;
                }
                RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
                if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return;
                productivity_.Open(characterWindow_.GetHwnd(), anchor, work, dpi, runtimeConfig_.display.floatingAlwaysOnTop,
                    ProductivityKind::Reminder, true, false);
                productivity_.ObserveReminder(result);
                if (result.deterministicReply.empty()) DismissReplyBubble();
            });
        }, [this]() noexcept
        {
            projectSpaceWindow_.onOpenLocalPlan = {};
            projectSpaceWindow_.onReadFactReview = {};
            projectSpaceWindow_.onOpenReviewPreview = {};
            localPlanWindow_.Destroy();
            localPlanWindow_.onOpenSource = {};
            localPlanWindow_.onOpenResult = {};
            localPlanService_.Stop();
            productivity_.Destroy();
        }));
    proactiveCompanionService_.SetCompletionCallback(
        [this](ProactiveGenerationResult result)
        {
            HandleProactiveGenerationCompleted(std::move(result));
        });
    proactiveCompanionAvailable_ = !isolatedSession_ && RunOptionalStartupStage(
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
    modelDiscoveryAvailable_ = !isolatedSession_ && RunOptionalStartupStage(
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
            if (isolatedSession_)
            {
                controlCenterTuningContext_.voiceStatus = TtsRuntimeStatus::NotStarted;
                controlCenterTuningContext_.voiceDiagnostic = L"隔离体验仅启用本地文字工具；未启动语音或访问外部模型。";
                if (firstRunActive_) firstRunWindow_.UpdateVoicePreparationState(
                    FirstRunVoicePreparationState::Error, controlCenterTuningContext_.voiceDiagnostic);
                return;
            }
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
                auto preparation = status == TtsRuntimeStatus::Ready && !IsSelectedVoiceModelReady()
                    ? FirstRunVoicePreparationState::Error : ToFirstRunVoicePreparationState(status);
                std::wstring userDiagnostic = status == TtsRuntimeStatus::Error
                    ? DescribeTtsRuntimeDiagnostic(diagnostic) : std::wstring(diagnostic);
                if (status == TtsRuntimeStatus::NotStarted)
                {
                    const auto installation = CheckVoiceInstallation();
                    if (!installation.IsAvailable())
                    {
                        preparation = FirstRunVoicePreparationState::Error;
                        userDiagnostic = GetTtsRuntimePathUserMessage(installation.status);
                    }
                }
                else if (status == TtsRuntimeStatus::Ready && !IsSelectedVoiceModelReady())
                    userDiagnostic = controlCenterTuningContext_.voiceSelectionDiagnostic;
                firstRunWindow_.UpdateVoicePreparationState(preparation, userDiagnostic);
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
            practiceSession_.OnSpeechText(speechId, text);
            HandleSpeechReplyText(speechId, text);
        });
    ttsCoordinator_.SetVoiceTuning(runtimeConfig_.voice);
    ttsCoordinator_.SetMuted(!runtimeConfig_.voice.enabled);
    if (!isolatedSession_)
    {
        ttsCoordinator_.Start(GetCurrentThreadId(), applicationPaths_,
            CreateTtsStartOptions(runtimeConfig_.voice));
        RefreshDialogueModels();
        RefreshTtsModels();
        RegisterGlobalHotKeys();
    }
    if (isolatedCompanionHub_) RegisterGlobalHotKeys();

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
    if (!firstRunActive_ && !isolatedStartupCheck_)
    {
        RunRequiredStartupStage(
        "CharacterWindow::Show",
            [this, showCommand]
            {
                characterWindow_.Show(isolatedCharacterSession_ ? SW_SHOWNORMAL : showCommand);
                RestoreDesktopCards();
                if (isolatedSession_ && !isolatedCharacterSession_)
                {
                    ShowChatComposerForInteraction();
                    chatWindow_.AppendSystemMessage(L"这是项目内独立体验：便签、待办和提醒保存在独立目录；未读取原用户存档或凭据，未启用联网、语音及自启动。此会话不完成正常首次设置。");
                }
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
    trayIconAvailable_ = !isolatedSession_ && RunOptionalStartupStage(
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
            if (isolatedStartupCheck_) return;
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
    if (isolatedCharacterSession_) InitializeIsolatedCharacterSettings();
    StartControlCenterIpc();
    if (isolatedCompanionHub_)
    {
        chatWindow_.Hide();
        ToggleFloatingMenu();
    }
    else if (isolatedCharacterSession_) OpenControlCenter(L"character");
    if (!isolatedSession_ && SetWindowSubclass(characterWindow_.GetHwnd(), DesktopLifeLifecycleProcedure,
            0xD35C, reinterpret_cast<DWORD_PTR>(this)))
        desktopLifeSessionNotifications_ = WTSRegisterSessionNotification(
            characterWindow_.GetHwnd(), NOTIFY_FOR_THIS_SESSION) != FALSE;

    if (options.isolatedResourceCheck)
    {
        if (!isolatedSession_ || !isolatedStartupCheck_)
            throw std::runtime_error("Resource workflow check requires a strict isolated startup check.");
        RunIsolatedResourceCheck();
    }
    if (options.isolatedDisplayCheck) RunIsolatedDisplayCheck();
    if (isolatedStartupCheck_)
    {
        const auto checkedStartupResources = renderer_.GetCheckedInspectionSnapshot();
        const auto startupResourceState = ReadCharacterResourceState();
        std::ofstream report(appDataLayout_.logsDirectory / L"isolated-startup.txt",
            std::ios::binary | std::ios::trunc);
        if (!report) throw std::runtime_error("Isolated startup report could not be saved.");
        report << "mode=project-local-isolation\n"
            << "dataRoot=" << MemoryJson::WideToUtf8(appDataLayout_.rootDirectory.wstring()) << "\n"
            << "rendererInitialized=" << (rendererInitialized_ ? "true" : "false") << "\n"
            << "floatingPresentation=" << (!presentationController_.IsDesktopActive() ? "true" : "false") << "\n"
            << "ordinaryFirstRunCompleted=" << (runtimeConfig_.onboardingCompleted ? "true" : "false") << "\n"
            << "appearanceId=" << MemoryJson::WideToUtf8(characterDefinition_.GetAppearanceId()) << "\n"
            << "rendererCheckedAppearanceId=" << (checkedStartupResources
                ? MemoryJson::WideToUtf8(checkedStartupResources->GetDefinition().GetAppearanceId()) : std::string{}) << "\n"
            << "choiceStatus=" << (characterResourceChoice_.status == CharacterResourceSelection::Status::Loaded ? "Loaded"
                : characterResourceChoice_.status == CharacterResourceSelection::Status::Missing ? "Missing"
                : characterResourceChoice_.status == CharacterResourceSelection::Status::Invalid ? "Invalid" : "IoFailure") << "\n"
            << "choiceMatchesBase=" << (characterResourceChoice_.matchesBase ? "true" : "false") << "\n"
            << "choicePersisted=" << (startupResourceState.persisted ? "true" : "false") << "\n"
            << "resourceDiagnostic=" << MemoryJson::WideToUtf8(startupResourceState.diagnostic) << "\n"
            << "legacyMigration=disabled\ncredentialsNetworkAutostart=disabled\n"
            << "TTSWorkerModelDiscoveryIPCGlobalHotkeysPresence=disabled\n"
            << "realAudioHeard=unverified\nuserPASS=false\n";
        report.flush();
        if (!report) throw std::runtime_error("Isolated startup report flush failed.");
        PostQuitMessage(EXIT_SUCCESS);
    }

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
            || restCompanionWindow_.PreTranslateMessage(message)
            || chibiEmotionWindow_.PreTranslateMessage(message)
            || characterResourcesWindow_.PreTranslateMessage(message)
            || productivity_.PreTranslateMessage(message)
            || floatingMenuWindow_.PreTranslateMessage(message)
            || practiceWindow_.PreTranslateMessage(message)
            || memoWindow_.PreTranslateMessage(message)
            || todoWindow_.PreTranslateMessage(message)
            || focusWindow_.PreTranslateMessage(message)
            || projectSpaceWindow_.PreTranslateMessage(message)
            || localPlanWindow_.PreTranslateMessage(message)
            || restrictedSkillWindow_.PreTranslateMessage(message)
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

    restrictedSkillWindow_.Destroy();
    restrictedSkillPackages_.Stop();
    restCompanionWindow_.Destroy();
    chibiEmotionWindow_.Destroy();
    characterResourcesWindow_.Destroy();
    practiceWindow_.Destroy();
    practiceReviewStore_.Stop();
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
    conversationCoordinator_.SetReminderOperationCallback({});
    conversationCoordinator_.Shutdown();
    firstRunWindow_.SetAiValidationCallback({});
    firstRunWindow_.SetCompleteCallback({});
    firstRunWindow_.SetTextOnlyCallback({});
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
    characterVisualController_.ClearCompanionContinuity();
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
    projectSpaceWindow_.Destroy();
    localPlanWindow_.Destroy();
    localPlanService_.Stop();
    projectSpaceStore_.Stop();
    memoWindow_.Destroy();
    todoWindow_.Destroy();
    focusWindow_.Destroy();
    focusSession_.End();
    reminderWindow_.Destroy();
    reminderToastWindow_.Destroy();
    productivity_.Destroy();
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
    if (isolatedSession_ && !isolatedCharacterSession_) return;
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
                return isolatedCharacterSession_
                    ? HandleIsolatedCharacterSettingsCommand(method, parameters)
                    : HandleControlCenterCommand(method, parameters);
            }, isolatedCharacterInstanceKey_))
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
    if (isolatedCharacterSession_)
    {
        if (!ControlCenterLauncher::OpenIsolatedCharacter(applicationPaths_, appDataLayout_.rootDirectory, isolatedCharacterInstanceKey_, isolatedCompanionHub_))
            DesktopPresentationDebugLog::Write(L"Isolated character settings launcher failed.");
        return;
    }
    if (isolatedSession_)
    {
        ShowChatComposerForInteraction();
        chatWindow_.AppendSystemMessage(L"隔离体验不连接正常设置中心；便签、待办和提醒可在本窗口使用。");
        return;
    }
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
    const bool canSave = !characterResourcesWindow_.IsBusy() && !firstRunTextOnly_ && runtimeConfigWritesAllowed_
        && runtimeConfig_.schemaVersion == AIFriendsRuntimeConfig::CurrentSchemaVersion;
    if ((firstRunActive_ || firstRunTextOnly_) && !method.ends_with(".get"))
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
        const bool busy = characterResourcesWindow_.IsBusy() || localPlanWindow_.IsBusy() || localPlanService_.IsBusy()
            || conversationCoordinator_.IsSending()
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
        UpdateCompanionRoutine(CharacterRuntime::Clock::now());
        controlCenterTuningContext_.currentCompanionState = companionRoutineController_.StateId();
        controlCenterTuningContext_.companionSchedulePaused = companionRoutineController_.IsPaused();
        controlCenterTuningContext_.chibiEmotionStatus =
            characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1"
            ? ChibiEmotionPreviewController::DescribeSnapshot(
                chibiEmotionPreviewController_.GetSnapshot(CharacterRuntime::Clock::now()),
                runtimeConfig_.character.effectsEnabled) : L"";
        controlCenterTuningContext_.companionShortcutDiagnostic.clear();
        for (std::size_t index = 0; index < CompanionHotKeys.size(); ++index)
        {
            if (companionHotKeysRegistered_[index]) continue;
            if (!controlCenterTuningContext_.companionShortcutDiagnostic.empty())
                controlCenterTuningContext_.companionShortcutDiagnostic += L"、";
            controlCenterTuningContext_.companionShortcutDiagnostic += CompanionHotKeys[index].label;
        }
        if (!controlCenterTuningContext_.companionShortcutDiagnostic.empty())
            controlCenterTuningContext_.companionShortcutDiagnostic = L"快捷键注册失败："
                + controlCenterTuningContext_.companionShortcutDiagnostic + L"。可从右键菜单触发，或关闭占用快捷键的程序后重启小棉。";
    };
    updateContext();
    bool resetDrafts = false;
    std::optional<CompanionRoutineRuntimeConfig> routineToSave;

    const auto applyValues = [this, &page, &parameters, &method, &routineToSave]
    {
        const auto* values = parameters.FindMember("values");
        if (!values) return;
        AIFriendsRuntimeConfig candidate = runtimeConfig_;
        ControlCenterTuning::ApplyValues(page, *values, candidate, controlCenterTuningContext_);
        if (method == "tuning.save") routineToSave = candidate.companionRoutine;
        candidate.companionRoutine = runtimeConfig_.companionRoutine;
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
        if (const auto* routineValues = parameters.FindMember("routineValues"))
        {
            auto routineCandidate = routineToSave.value_or(runtimeConfig_.companionRoutine);
            ControlCenterTuning::ApplyCompanionRoutineValues(*routineValues, routineCandidate);
            routineToSave = std::move(routineCandidate);
        }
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
        AIFriendsRuntimeConfig candidate = runtimeConfig_;
        if (routineToSave) candidate.companionRoutine = *routineToSave;
        if (!SaveRuntimeConfig(candidate))
        {
            if (credentialChanged && !credentialBackup.Restore())
                throw std::runtime_error("参数保存失败，密钥已更新但未能回退。请重试保存；当前预览仍然有效。");
            throw std::runtime_error("参数保存失败，密钥保持原值。当前预览仍然有效，请重试保存。");
        }
        runtimeConfig_.companionRoutine = candidate.companionRoutine;
        UpdateCompanionRoutine(CharacterRuntime::Clock::now());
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
            if (action.starts_with("companion:") || action.starts_with("interaction:"))
                HandleCompanionAction(action);
            else if (action == "resume") ResumeRuntimeExpression();
            else if (action.starts_with("desktop."))
            {
                if (!HandleDesktopLifeAction(action))
                    throw std::runtime_error("桌面互动暂不可用，请检查真人场景素材或选择其他动作。");
            }
            else if (const auto expression = ParseCharacterExpressionId(action))
            {
                if (!HandlePreviewExpression(*expression))
                    throw std::runtime_error("表情暂时无法应用，请检查角色资源后重试。");
            }
            else if (action.starts_with("pose.") || action.starts_with("effect.")
                || action.starts_with("emotion.")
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
    result += !firstRunTextOnly_ && runtimeConfigWritesAllowed_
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
        // A flag or motion preview must retain the current face, symbol and
        // interaction. Resource selection still performs the full checked load.
        if (characterDefinition_.GetAppearanceId() != config.character.appearanceId)
            ApplyCharacterAppearance(config.character.appearanceId);
        runtimeConfig_.character.posesEnabled = config.character.posesEnabled;
        runtimeConfig_.character.effectsEnabled = config.character.effectsEnabled;
        runtimeConfig_.character.ambientMotionEnabled = config.character.ambientMotionEnabled;
        runtimeConfig_.character.presentationStyle = config.character.presentationStyle;
        SynchronizePresentationStyle();
        HandleTuningPlacementChanged(config.character.placement);
        HandleFloatingScaleChanged(config.character.floatingScale);
        if (runtimeConfig_.desktop.targetMonitorDevice != config.desktop.targetMonitorDevice
            || runtimeConfig_.desktop.sceneId != config.desktop.sceneId
            || runtimeConfig_.desktop.videoAutoplay != config.desktop.videoAutoplay)
            HandleDesktopChanged(config.desktop);
        HandleMotionChanged(config.motion);
        HandleLifeChanged(config.life);
        HandleRoamChanged(config.roam);
        runtimeConfig_.companionRoutine = config.companionRoutine;
        UpdateCompanionRoutine(CharacterRuntime::Clock::now());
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
    const auto registerDesktopNotes = [this]
    {
        desktopNotesHotKeyRegistered_ = RegisterHotKey(nullptr, DesktopNotesHotKeyId,
            MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'N') != FALSE;
        if (!desktopNotesHotKeyRegistered_)
            LogHotKeyRegistrationFailure(L"Ctrl+Alt+N", DesktopNotesHotKeyId,
                MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'N', GetLastError());
    };
    if (isolatedSession_)
    {
        if (isolatedCompanionHub_) registerDesktopNotes();
        return;
    }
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
    for (std::size_t index = 0; index < CompanionHotKeys.size(); ++index)
    {
        const auto& binding = CompanionHotKeys[index];
        if (chatHotKey.virtualKey == binding.key
            && (chatHotKey.modifiers & ~MOD_NOREPEAT) == (MOD_CONTROL | MOD_ALT))
        {
            companionHotKeysRegistered_[index] = false;
            LogHotKeyRegistrationFailure(binding.label.data(), binding.id,
                MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, binding.key, ERROR_HOTKEY_ALREADY_REGISTERED);
            continue;
        }
        companionHotKeysRegistered_[index] = RegisterHotKey(nullptr, binding.id,
            MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, binding.key) != FALSE;
        if (!companionHotKeysRegistered_[index])
            LogHotKeyRegistrationFailure(binding.label.data(), binding.id,
                MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, binding.key, GetLastError());
    }
    registerDesktopNotes();
}

void CharacterApplication::UnregisterGlobalHotKeys() noexcept
{
    if (desktopNotesHotKeyRegistered_)
        static_cast<void>(UnregisterHotKey(nullptr, DesktopNotesHotKeyId));
    desktopNotesHotKeyRegistered_ = false;
    for (std::size_t index = 0; index < CompanionHotKeys.size(); ++index)
    {
        if (companionHotKeysRegistered_[index])
            static_cast<void>(UnregisterHotKey(nullptr, CompanionHotKeys[index].id));
        companionHotKeysRegistered_[index] = false;
    }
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

    if (hotKeyId == DesktopNotesHotKeyId && desktopNotesHotKeyRegistered_)
    {
        ShowDesktopNotes();
        return;
    }

    for (std::size_t index = 0; index < CompanionHotKeys.size(); ++index)
    {
        if (hotKeyId != CompanionHotKeys[index].id || !companionHotKeysRegistered_[index]) continue;
        try
        {
            floatingMenuWindow_.Hide();
            HandleCompanionAction(CompanionHotKeys[index].action);
        }
        catch (const std::exception& error)
        {
            ReportCompanionActionFailure(MemoryJson::Utf8ToWide(error.what()));
        }
        catch (...) { DesktopPresentationDebugLog::Write(L"Companion shortcut could not be applied."); }
        return;
    }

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
    case TrayIconCommand::DesktopNotes:
        ShowDesktopNotes();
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
    CancelCompanionMoment();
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
    return restCompanionWindow_.IsVisible() || characterResourcesWindow_.IsVisible() || chibiEmotionWindow_.IsVisible() || floatingMenuWindow_.IsVisible() || memoWindow_.IsVisible() || todoWindow_.IsVisible()
        || practiceWindow_.IsVisible() || projectSpaceWindow_.IsVisible() || localPlanWindow_.IsVisible()
        || restrictedSkillWindow_.IsVisible()
        || focusWindow_.IsVisible() || reminderWindow_.IsVisible() || reminderToastWindow_.IsVisible() || productivity_.IsVisible();
}

void CharacterApplication::HideFloatingTools() noexcept
{
    pendingCompanionMenuAt_.reset();
    CancelRestCompanion();
    chibiEmotionWindow_.Hide();
    productivity_.HideCompanion();
    characterResourcesWindow_.Hide();
    practiceWindow_.Hide(); // Hidden practice pauses; its draft/context remain in memory.
    floatingMenuWindow_.Hide();
    projectSpaceWindow_.Hide();
    localPlanWindow_.Hide();
    restrictedSkillWindow_.Hide();
    memoWindow_.Hide(); // In-process draft stays in the single editor instance.
    todoWindow_.Hide(); // Its independent draft is retained as well.
    focusWindow_.Hide(); // The countdown continues while its bar is hidden.
    reminderWindow_.Hide();
    reminderToastWindow_.Hide();
}

bool CharacterApplication::ConsumeFloatingToolEscape() noexcept
{
    if (pendingCompanionMenuAt_)
    {
        pendingCompanionMenuAt_.reset();
        floatingToolEscapePendingRelease_ = true;
        return true;
    }
    if (characterResourcesWindow_.IsVisible())
    {
        if (!characterResourcesWindow_.IsBusy()) characterResourcesWindow_.Hide();
        floatingToolEscapePendingRelease_ = true;
        return true;
    }
    if (chibiEmotionWindow_.IsVisible())
    {
        chibiEmotionWindow_.Hide();
        floatingToolEscapePendingRelease_ = true;
        return true;
    }
    if (restrictedSkillWindow_.IsVisible()) { restrictedSkillWindow_.Hide(); floatingToolEscapePendingRelease_ = true; return true; }
    if (localPlanWindow_.IsVisible()) { localPlanWindow_.Hide(); floatingToolEscapePendingRelease_ = true; return true; }
    if (productivity_.IsVisible()) { productivity_.HideCompanion(); floatingToolEscapePendingRelease_ = true; return true; }
    if (projectSpaceWindow_.IsVisible()) { projectSpaceWindow_.Hide(); floatingToolEscapePendingRelease_ = true; return true; }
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
    if (exitConfirmationInProgress_) return false;
    exitConfirmationInProgress_ = true;
    struct ExitConfirmationScope final
    {
        bool& active;
        ~ExitConfirmationScope() { active = false; }
    } resetConfirmation{exitConfirmationInProgress_};
    try
    {
        if (characterResourcesWindow_.IsBusy() || memoWindow_.IsBusy() || todoWindow_.IsBusy() || reminderWindow_.IsBusy() || productivity_.IsBusy() || projectSpaceWindow_.IsBusy() || practiceWindow_.IsBusy()
            || localPlanWindow_.IsBusy() || localPlanService_.IsBusy()) return false;
        if (!chatWindow_.ConfirmExit()) return false;
        const auto confirmedChatRevision = chatWindow_.DraftRevision();
        if (!productivity_.ConfirmExit()) return false;
        if (!characterResourcesWindow_.ConfirmExit()) return false;
        characterResourcesWindow_.Hide();
        if (!practiceWindow_.ConfirmExit()) return false;
        practiceWindow_.Hide(); // Keep confirmed drafts while later tool dialogs pump messages.
        if (!projectSpaceWindow_.ConfirmExit()) return false;
        if (!localPlanWindow_.ConfirmExit()) return false;
        if (!reminderWindow_.ConfirmExit()) return false;
        focusWindow_.Hide(); // Do not end the session if a notebook cancels exit.
        reminderWindow_.Hide();
        reminderToastWindow_.Hide();
        // Prompt one notebook at a time. Cancel/save failure leaves that page open;
        // the other page retains its own in-process draft until the next attempt.
        todoWindow_.Hide();
        if (!memoWindow_.ConfirmExit()) return false;
        memoWindow_.Hide();
        if (!todoWindow_.ConfirmExit()) return false;
        // Another panel's confirmation pumps messages. A newly edited chat draft
        // needs fresh consent; permission never clears the input in advance.
        if (confirmedChatRevision != chatWindow_.DraftRevision() && !chatWindow_.ConfirmExit()) return false;
        if (!projectSpaceWindow_.ConfirmExit()) return false;
        if (!localPlanWindow_.ConfirmExit()) return false;
        if (!characterResourcesWindow_.ConfirmExit()) return false;
        return productivity_.FlushDrafts() && memoWindow_.FlushDraft()
            && todoWindow_.FlushDraft() && reminderWindow_.FlushDraft();
    }
    catch (...)
    {
        MessageBoxW(characterWindow_.GetHwnd(), L"退出确认暂时未完成，请检查当前窗口后再试。",
            L"退出小棉", MB_OK | MB_ICONWARNING);
        return false;
    }
}

void CharacterApplication::SynchronizeFloatingTools() noexcept
{
    if (presentationController_.IsDesktopActive()) HideFloatingTools();
    chibiEmotionWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    chibiEmotionWindow_.SetEffectsEnabled(runtimeConfig_.character.effectsEnabled);
    chibiEmotionWindow_.ClampToWorkArea();
    characterResourcesWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    characterResourcesWindow_.ClampToWorkArea();
    practiceWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    practiceWindow_.ClampToWorkArea();
    floatingMenuWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    projectSpaceWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    projectSpaceWindow_.ClampToWorkArea();
    localPlanWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    localPlanWindow_.ClampToWorkArea();
    restrictedSkillWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    restrictedSkillWindow_.ClampToWorkArea();
    memoWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    todoWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    restCompanionWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    restCompanionWindow_.ClampToWorkArea();
    focusWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    reminderWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    reminderToastWindow_.SetTopmost(runtimeConfig_.display.floatingAlwaysOnTop);
    floatingMenuWindow_.ClampToWorkArea();
    memoWindow_.ClampToWorkArea();
    todoWindow_.ClampToWorkArea();
    focusWindow_.ClampToWorkArea();
    reminderWindow_.ClampToWorkArea();
    reminderToastWindow_.ClampToWorkArea();
    productivity_.Synchronize(runtimeConfig_.display.floatingAlwaysOnTop);
}

void CharacterApplication::ToggleFloatingMenu() noexcept
{
    pendingCompanionMenuAt_.reset();
    if (firstRunActive_ || memoService_.IsStopped() || todoService_.IsStopped()
        || memoWindow_.IsBusy() || todoWindow_.IsBusy() || reminderWindow_.IsBusy() || productivity_.IsBusy() || projectSpaceWindow_.IsBusy()
        || localPlanWindow_.IsBusy() || localPlanService_.IsBusy() || characterResourcesWindow_.IsBusy()
        || presentationTransitionInProgress_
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
        const bool wanderSupported = std::all_of(CharacterWalkDirections.begin(), CharacterWalkDirections.end(),
            [this](CharacterWalkDirection direction) { return IsWalkDirectionAvailable(direction); });
        floatingMenuWindow_.SetInteractionAvailability(
            IsChibiPixelSceneAppearance(characterDefinition_.GetAppearanceId()), wanderSupported,
            runtimeConfig_.companionRoutine.mode != L"off",
            characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1");
        UpdatePresentationStyleMenu();
        floatingMenuWindow_.SetCompanionStatus(companionRoutineController_.StateLabel(),
            companionRoutineController_.IsPaused());
        UpdatePresentationStyleMenu();
        SynchronizeCharacterResourceState();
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

void CharacterApplication::RunIsolatedResourceCheck()
{
    if (!isolatedSession_ || !isolatedStartupCheck_ || !aifriends::platform::IsProcessIsolated())
        throw std::runtime_error("Resource check cannot run outside the isolated Host.");
    const auto started = std::chrono::steady_clock::now();
    const auto deadline = started + std::chrono::minutes(3);
    std::size_t checks = 0;
    const auto require = [&](bool condition, const char* message)
    {
        ++checks;
        if (std::chrono::steady_clock::now() > deadline)
            throw std::runtime_error("Isolated resource check exceeded its bounded deadline.");
        if (!condition) throw std::runtime_error(message);
    };
    struct FileSnapshot final
    {
        bool exists = false;
        std::string bytes;
        BY_HANDLE_FILE_INFORMATION identity{};
    };
    struct OwnedFile final
    {
        HANDLE handle = INVALID_HANDLE_VALUE;
        ~OwnedFile() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    };
    const auto pinOwnedDirectory = [this](const std::filesystem::path& path)
    {
        if (path.parent_path().lexically_normal() != appDataLayout_.rootDirectory.lexically_normal())
            throw std::runtime_error("Resource check directory is outside the explicit profile root.");
        const HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Resource check directory pin failed");
        BY_HANDLE_FILE_INFORMATION identity{};
        if (!GetFileInformationByHandle(handle, &identity)
            || !(identity.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            || (identity.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        {
            CloseHandle(handle);
            throw std::runtime_error("Resource check directory is not an ordinary owned-profile directory.");
        }
        return handle;
    };
    OwnedFile configPin{pinOwnedDirectory(appDataLayout_.configDirectory)};
    OwnedFile dataPin{pinOwnedDirectory(appDataLayout_.dataDirectory)};
    OwnedFile logsPin{pinOwnedDirectory(appDataLayout_.logsDirectory)};
    const auto readOwnedFile = [](const std::filesystem::path& path)
    {
        FileSnapshot result;
        OwnedFile file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
        if (file.handle == INVALID_HANDLE_VALUE)
        {
            const DWORD error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return result;
            throw std::system_error(static_cast<int>(error), std::system_category(), "Resource check file read failed");
        }
        if (!GetFileInformationByHandle(file.handle, &result.identity)
            || (result.identity.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
            || result.identity.nNumberOfLinks != 1 || result.identity.nFileSizeHigh != 0
            || result.identity.nFileSizeLow > 8U * 1024U * 1024U)
            throw std::runtime_error("Resource check accepts only small ordinary owned-profile files.");
        result.exists = true;
        result.bytes.resize(result.identity.nFileSizeLow);
        DWORD count = 0;
        if (!ReadFile(file.handle, result.bytes.data(), static_cast<DWORD>(result.bytes.size()), &count, nullptr)
            || count != result.bytes.size()) throw std::runtime_error("Resource check file read was incomplete.");
        return result;
    };
    const auto createOwnedFile = [](const std::filesystem::path& path, std::string_view bytes)
    {
        OwnedFile file{CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
        if (file.handle == INVALID_HANDLE_VALUE)
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Resource check CreateNew failed");
        DWORD count = 0;
        if (!WriteFile(file.handle, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr)
            || count != bytes.size() || !FlushFileBuffers(file.handle))
            throw std::runtime_error("Resource check output could not be durably flushed.");
    };
    const auto sameFile = [](const FileSnapshot& first, const FileSnapshot& second)
    {
        return first.exists == second.exists && first.bytes == second.bytes
            && (!first.exists || (first.identity.dwVolumeSerialNumber == second.identity.dwVolumeSerialNumber
                && first.identity.nFileIndexHigh == second.identity.nFileIndexHigh
                && first.identity.nFileIndexLow == second.identity.nFileIndexLow
                && first.identity.ftLastWriteTime.dwHighDateTime == second.identity.ftLastWriteTime.dwHighDateTime
                && first.identity.ftLastWriteTime.dwLowDateTime == second.identity.ftLastWriteTime.dwLowDateTime));
    };
    const auto reportPath = appDataLayout_.logsDirectory / L"isolated-resource-check.json";
    require(!readOwnedFile(reportPath).exists, "A resource-check report already exists; use a fresh isolated fixture.");
    require(rendererInitialized_ && renderer_.IsPresentationReady(), "Initial Host renderer is not ready.");
    require(firstRunTextOnly_ && !modelDiscoveryAvailable_ && !proactiveCompanionAvailable_,
        "The offline resource check enabled an online or model-discovery subsystem.");
    require(characterResourceBase_.trusted, "The initial configuration base is not trusted.");
    require(!IsWindowVisible(characterWindow_.GetHwnd()), "The isolated Host must remain hidden.");
    const auto originalConfig = readOwnedFile(runtimeConfigPath_);
    const auto businessPath = appDataLayout_.dataDirectory / L"resource-check-business.txt";
    constexpr std::string_view businessBytes = "xiaomian-owned-resource-check-business-v1\n";
    const auto previousBusiness = readOwnedFile(businessPath);
    require(!previousBusiness.exists || previousBusiness.bytes == businessBytes,
        "An existing resource-check sentinel is not the owned fixed fixture.");
    if (!previousBusiness.exists) createOwnedFile(businessPath, businessBytes);
    const auto business = readOwnedFile(businessPath);
    require(business.exists && business.bytes == businessBytes, "The business sentinel was not preserved.");
    std::string steps = "[";
    const auto record = [&](std::string_view label)
    {
        if (steps.size() > 1) steps += ',';
        const auto state = ReadCharacterResourceState();
        steps += "{\"step\":"; MemoryJson::AppendEscapedString(steps, label);
        steps += ",\"appearanceId\":"; MemoryJson::AppendEscapedString(steps, state.appearanceId);
        steps += ",\"revision\":" + std::to_string(state.revision)
            + ",\"persisted\":" + (state.persisted ? "true" : "false")
            + ",\"rendererReady\":" + (renderer_.IsPresentationReady() ? "true" : "false");
        const auto rendererSnapshot = renderer_.GetCheckedInspectionSnapshot();
        steps += ",\"rendererCheckedAppearanceId\":";
        MemoryJson::AppendEscapedString(steps, rendererSnapshot
            ? std::wstring_view(rendererSnapshot->GetDefinition().GetAppearanceId()) : std::wstring_view{});
        steps += ",\"menuEmotionsAvailable\":" + std::string(floatingMenuWindow_.AreEmotionsSupported() ? "true" : "false")
            + ",\"menuScenesAvailable\":" + (floatingMenuWindow_.AreScenesSupported() ? "true" : "false") + "}";
    };
    const auto checkCurrent = [&](std::wstring_view id, bool persisted)
    {
        const auto state = ReadCharacterResourceState();
        require(state.appearanceId == id && characterDefinition_.GetAppearanceId() == id
            && runtimeConfig_.character.appearanceId == id, "Definition, runtime and actual state disagree.");
        const auto rendererSnapshot = renderer_.GetCheckedInspectionSnapshot();
        require(renderer_.IsPresentationReady() && characterResourceSnapshot_
            && rendererSnapshot == characterResourceSnapshot_
            && rendererSnapshot->GetDefinition().GetAppearanceId() == id,
            "The checked renderer state is not ready for the actual appearance.");
        require(state.persisted == persisted && floatingMenuWindow_.IsCharacterResourcePersisted() == persisted,
            "Actual state and menu preference status disagree.");
        const auto* appearance = FindCharacterAppearance(id);
        require(appearance && floatingMenuWindow_.GetCharacterResourceStatus() == appearance->label,
            "The menu does not show the actual appearance.");
        require(floatingMenuWindow_.AreEmotionsSupported() == (id == L"cream_knit_chibi_pixel_v1")
            && floatingMenuWindow_.AreScenesSupported() == IsChibiPixelSceneAppearance(id),
            "The menu's appearance availability is stale.");
        require(!IsWindowVisible(characterWindow_.GetHwnd()), "Resource operations made the isolated Host visible.");
    };
    record("startup-actual");
    ToggleFloatingMenu();
    require(floatingMenuWindow_.IsVisible() && floatingMenuWindow_.GetHwnd(), "The production floating menu did not open.");
    floatingMenuWindow_.ShowTools();
    const HWND resourceButton = GetDlgItem(floatingMenuWindow_.GetHwnd(), 101);
    require(resourceButton && IsWindowVisible(resourceButton) && IsWindowEnabled(resourceButton),
        "The resource entry is unavailable in the production More menu.");
    SendMessageW(resourceButton, BM_CLICK, 0, 0);
    require(characterResourcesWindow_.IsVisible() && static_cast<bool>(characterResourcesWindow_.onApply),
        "The production resource menu did not open and bind the resource window.");
    require(!floatingMenuWindow_.IsVisible(), "The menu remained open after dispatching its resource entry.");
    record("more-menu-resource-page");
    auto q = InspectKnownCharacterResources(applicationPaths_.installRoot, L"cream_knit_chibi_pixel_v1");
    require(q && q->CanApply() && RevalidateCharacterResourceInspection(*q), "The fixed Q resources cannot be checked and applied.");
    auto expected = ReadCharacterResourceState();
    auto applied = characterResourcesWindow_.onApply(q, expected, false);
    require(applied.applied && applied.persisted && applied.current.appearanceId == L"cream_knit_chibi_pixel_v1",
        "The actual App resource callback did not apply and save Q.");
    checkCurrent(L"cream_knit_chibi_pixel_v1", true);
    record("apply-q");
    const auto qChoice = readOwnedFile(characterResourceChoicePath_);
    expected = ReadCharacterResourceState();
    applied = characterResourcesWindow_.onApply(q, expected, false);
    require(applied.applied && applied.persisted && applied.current.revision == expected.revision
        && applied.current.rawToken == expected.rawToken, "A repeated Q application changed the preference revision.");
    require(sameFile(qChoice, readOwnedFile(characterResourceChoicePath_)),
        "A repeated Q application changed choice bytes, identity or modification time.");
    checkCurrent(L"cream_knit_chibi_pixel_v1", true);
    record("repeat-q-noop-choice");
    auto classic = InspectKnownCharacterResources(applicationPaths_.installRoot, L"chibi_v1");
    require(classic && classic->CanApply() && RevalidateCharacterResourceInspection(*classic), "Classic resources cannot be checked.");
    expected = ReadCharacterResourceState();
    applied = characterResourcesWindow_.onApply(classic, expected, true);
    require(applied.applied && applied.persisted && applied.current.appearanceId == L"chibi_v1",
        "The actual narrow restore callback did not apply and save classic.");
    checkCurrent(L"chibi_v1", true);
    record("restore-classic-narrow-choice");
    expected = ReadCharacterResourceState();
    applied = characterResourcesWindow_.onApply(q, expected, false);
    require(applied.applied && applied.persisted && applied.current.appearanceId == L"cream_knit_chibi_pixel_v1",
        "The final Q preference was not durably saved for cold startup.");
    checkCurrent(L"cream_knit_chibi_pixel_v1", true);
    record("save-q-for-cold-startup");
    const auto beforeClose = ReadCharacterResourceState();
    const auto beforeCloseChoice = readOwnedFile(characterResourceChoicePath_);
    require(characterResourcesWindow_.ConfirmExit(), "The resource window cannot confirm exit.");
    characterResourcesWindow_.Hide();
    const auto afterClose = ReadCharacterResourceState();
    require(!characterResourcesWindow_.IsVisible() && beforeClose.appearanceId == afterClose.appearanceId
        && beforeClose.revision == afterClose.revision && beforeClose.rawToken == afterClose.rawToken
        && beforeClose.persisted == afterClose.persisted, "Closing the resource page changed the actual state.");
    require(sameFile(beforeCloseChoice, readOwnedFile(characterResourceChoicePath_)), "Closing the resource page changed the preference.");
    require(sameFile(originalConfig, readOwnedFile(runtimeConfigPath_)), "The complete runtime configuration changed during the resource workflow.");
    require(sameFile(business, readOwnedFile(businessPath)), "The resource workflow changed the owned business sentinel.");
    record("close-preserves-live-choice-config-business");
    steps += ']';
    const auto final = ReadCharacterResourceState();
    std::string report = "{\"mode\":\"program-driven-same-host-private-profile\",\"userPASS\":false,"
        "\"realUserKeyboardMouse\":false,\"desktopCompositionVisualAcceptance\":false,\"actualChecks\":"
        + std::to_string(checks) + ",\"elapsedMilliseconds\":"
        + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count())
        + ",\"steps\":" + steps + ",\"appearanceId\":";
    MemoryJson::AppendEscapedString(report, final.appearanceId);
    report += ",\"revision\":" + std::to_string(final.revision)
        + ",\"persisted\":" + (final.persisted ? "true" : "false")
        + ",\"completeConfigBytesAndIdentityUnchanged\":true,\"ownedBusinessSentinelUnchanged\":true,"
          "\"coldStartupStillRequiresSeparateRun\":true}\n";
    createOwnedFile(reportPath, report);
}

void CharacterApplication::RunIsolatedDisplayCheck()
{
    if (!isolatedSession_ || !isolatedStartupCheck_ || !aifriends::platform::IsProcessIsolated())
        throw std::runtime_error("Display check requires the explicit isolated Host.");
    const auto started = CharacterRuntime::Clock::now();
    const auto deadline = started + std::chrono::seconds(120);
    std::size_t checks = 0;
    auto require = [&](bool ok, const char* message)
    {
        ++checks;
        if (!ok)
        {
            const auto path = appDataLayout_.logsDirectory / L"isolated-display-failure.txt";
            const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE)
            {
                const std::string text = "actualChecks=" + std::to_string(checks) + "\n" + message + "\n";
                DWORD count = 0; WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &count, nullptr);
                CloseHandle(file);
            }
            throw std::runtime_error(message);
        }
        if (CharacterRuntime::Clock::now() > deadline) throw std::runtime_error("Display check exceeded its deadline.");
    };
    const auto logs = appDataLayout_.logsDirectory;
    const HANDLE pin = CreateFileW(logs.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    struct Close final { HANDLE handle; ~Close() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); } } close{pin};
    BY_HANDLE_FILE_INFORMATION identity{};
    require(pin != INVALID_HANDLE_VALUE && GetFileInformationByHandle(pin, &identity)
        && (identity.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        && !(identity.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT), "Display log directory is not an owned ordinary directory.");
    // The fresh private profile has no accepted onboarding. Permit only this
    // bounded character exercise; restore the gate on every exit. No wizard,
    // model, credential, audio or ordinary settings state is accepted here.
    struct RestoreGate final { bool& active; bool original; ~RestoreGate() { active = original; } } gate{firstRunActive_, firstRunActive_};
    firstRunActive_ = false;
    chatWindow_.Hide();
    characterRuntime_.Tick(CharacterRuntime::Clock::now());
    try
    {
    auto createText = [&](const wchar_t* name, std::string_view text)
    {
        const HANDLE file = CreateFileW((logs / name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        Close owned{file}; DWORD count = 0;
        require(file != INVALID_HANDLE_VALUE && WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &count, nullptr)
            && count == text.size() && FlushFileBuffers(file), "Display report CreateNew failed.");
    };
    auto pumpUntil = [&](CharacterRuntime::Clock::time_point until)
    {
        while (CharacterRuntime::Clock::now() < until)
        {
            if (CharacterRuntime::Clock::now() > deadline) throw std::runtime_error("Display check wait exceeded its deadline.");
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                if (message.message == WM_QUIT) throw std::runtime_error("Isolated display window quit early.");
                TranslateMessage(&message); DispatchMessageW(&message);
            }
            characterRuntime_.Tick(CharacterRuntime::Clock::now());
            HandleAnimationTick();
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
        }
    };
    auto settings = [&](std::string_view values)
    {
        auto candidate = runtimeConfig_;
        ControlCenterTuning::ApplyValues("character", MemoryJson::Parse(values), candidate, controlCenterTuningContext_);
        ApplyControlCenterTuning("character", candidate);
        require(!presentationController_.IsDesktopActive(), "Display check left floating presentation.");
    };
    struct Visibility final
    {
        CharacterWindow& window;
        ~Visibility() { window.SetVisible(false); }
    } visibility{characterWindow_};
    require(!IsWindowVisible(characterWindow_.GetHwnd()), "Display check must start with its own hidden window.");
    ApplyCharacterAppearance(L"cream_knit_chibi_pixel_v1");
    ResumeRuntimeExpression();
    settings(R"({"character.ambientMotionEnabled":false,"character.effectsEnabled":true,"life.enabled":false})");
    require(!chibiEmotionWindow_.GetCheckedResources(), "Settings check must not depend on opening the emotion panel.");
    characterWindow_.SetVisible(true);
    require(IsWindowVisible(characterWindow_.GetHwnd()) != FALSE && renderer_.IsPresentationReady(), "Actual floating Host did not become visible.");
    const RECT resting = characterWindow_.GetWindowRectangle();
    createText(L"character-settings.json", ControlCenterTuning::Serialize("character", runtimeConfig_, controlCenterTuningContext_));
    std::string steps = "[";
    auto capture = [&](std::string_view name, bool save = true)
    {
        // Suppress a random blink only for adjacent frame comparison. The real
        // renderer, expression selection, timers and resource assets still run.
        characterBlinkAnimator_ = CharacterBlinkAnimator{};
        auto frame = IsolatedDisplayCapture::Read(renderer_, [&] { RenderCurrentPresentation(); });
        require(frame.width && frame.height && !frame.pixels.empty(), "Actual Host render was empty.");
        if (save)
        {
            const auto filename = MemoryJson::Utf8ToWide(std::string(name) + ".png");
            IsolatedDisplayCapture::SavePng(frame, logs / filename);
            if (steps.size() > 1) steps += ',';
            steps += "{\"stage\":"; MemoryJson::AppendEscapedString(steps, name);
            steps += ",\"width\":" + std::to_string(frame.width) + ",\"height\":" + std::to_string(frame.height) + "}";
        }
        return frame;
    };
    auto unchangedRoot = [&]
    {
        const auto now = characterWindow_.GetWindowRectangle();
        return EqualRect(&resting, &now) != FALSE;
    };
    static_cast<void>(HandlePreviewExpression(CharacterExpression::Idle));
    const auto baseline = capture("01-static-before");
    settings(R"({"character.ambientMotionEnabled":true,"motion.idle.horizontalAmplitudeRatio":"3","motion.idle.verticalAmplitudeRatio":"1","motion.idle.scaleAmplitude":"0","motion.idle.periodSeconds":"4"})");
    auto phase = [&](double seconds)
    {
        const auto now = CharacterRuntime::Clock::now();
        const auto elapsed = std::chrono::duration<double>(characterRuntime_.GetActivityElapsed(now)).count();
        double delay = std::fmod(seconds - std::fmod(elapsed, 4.0) + 4.0, 4.0);
        pumpUntil(now + std::chrono::duration_cast<CharacterRuntime::Clock::duration>(std::chrono::duration<double>(delay)));
    };
    phase(1.0); const auto right = capture("02-float-right");
    auto sample = ResolveBaseMotionForPresentation(characterRuntime_.GetActivityState(),
        characterRuntime_.GetActivityElapsed(CharacterRuntime::Clock::now()), false, false);
    require(sample.horizontalOffsetRatio > 0.02f, "Floating settings did not produce rightward motion.");
    phase(2.0); const auto up = capture("03-float-up");
    sample = ResolveBaseMotionForPresentation(characterRuntime_.GetActivityState(),
        characterRuntime_.GetActivityElapsed(CharacterRuntime::Clock::now()), false, false);
    require(sample.verticalOffsetRatio < -0.018f, "Floating settings did not produce upward motion.");
    phase(3.0); const auto left = capture("04-float-left");
    sample = ResolveBaseMotionForPresentation(characterRuntime_.GetActivityState(),
        characterRuntime_.GetActivityElapsed(CharacterRuntime::Clock::now()), false, false);
    require(sample.horizontalOffsetRatio < -0.02f, "Floating settings did not produce leftward motion.");
    require(baseline.pixels != right.pixels && right.pixels != up.pixels && up.pixels != left.pixels,
        "Actual floating pixels did not change across loop stages.");
    require(unchangedRoot(), "Ambient motion moved the saved floating window root.");
    settings(R"({"character.ambientMotionEnabled":false})");
    const auto stopped = capture("05-motion-off-restored");
    require(stopped.pixels == baseline.pixels && unchangedRoot(), "Disabling ambient motion did not restore resting pixels and position.");

    for (const auto& expression : CharacterExpressions)
    {
        static_cast<void>(HandlePreviewExpression(expression.expression));
        const auto selected = chibiEmotionPreviewController_.Sample(CharacterRuntime::Clock::now());
        require(selected && selected->expression == expression.expression && selected->held && !selected->effectOverride,
            "Settings expression failed to apply an automatic held composition without the panel.");
        static_cast<void>(capture("catalog-expression", false));
    }
    static_cast<void>(HandlePreviewExpression(CharacterExpression::Happy));
    const auto happy = capture("06-happy-auto-symbol");
    settings(R"({"character.effectsEnabled":false})");
    const auto hidden = capture("07-happy-symbol-off");
    const auto selectionOff = chibiEmotionPreviewController_.Sample(CharacterRuntime::Clock::now());
    require(selectionOff && selectionOff->expression == CharacterExpression::Happy && happy.pixels != hidden.pixels,
        "Turning symbols off changed the face selection or failed to hide actual pixels.");
    settings(R"({"character.effectsEnabled":true})");
    const auto visible = capture("08-happy-symbol-restored");
    require(visible.pixels == happy.pixels, "Turning symbols on failed to restore the current composition.");
    for (const auto* effect : {"blush", "sweat", "hearts", "anger", "sleep", "sparkle", "thought", "tears"})
    {
        HandleCharacterVisualAction(std::string("emotion.") + effect);
        const auto selected = chibiEmotionPreviewController_.Sample(CharacterRuntime::Clock::now());
        require(selected && selected->expression == CharacterExpression::Happy && selected->effectOverride
            && *selected->effectOverride != CharacterEffect::None, "Settings symbol failed to retain the face and hold an explicit effect.");
        const auto frame = capture("catalog-symbol", false);
        require(frame.pixels != hidden.pixels, "A supported symbol had no rendered pixels.");
    }
    static_cast<void>(capture("09-happy-custom-tears"));
    static_cast<void>(HandlePreviewExpression(CharacterExpression::Sad));
    const auto sad = chibiEmotionPreviewController_.Sample(CharacterRuntime::Clock::now());
    require(sad && sad->expression == CharacterExpression::Sad && sad->effectOverride == CharacterEffect::Tears,
        "Switching expression failed to retain the manually selected symbol.");
    HandleCharacterVisualAction("emotion.auto");
    const auto autoSad = chibiEmotionPreviewController_.Sample(CharacterRuntime::Clock::now());
    require(autoSad && autoSad->expression == CharacterExpression::Sad && !autoSad->effectOverride,
        "Automatic pairing failed to clear the manually selected symbol.");
    static_cast<void>(capture("10-sad-auto-symbol"));
    ResumeRuntimeExpression();
    require(!chibiEmotionPreviewController_.IsActive(CharacterRuntime::Clock::now()), "Restore left a held composition active.");
    const auto restored = capture("11-automatic-restored");
    require(restored.pixels == baseline.pixels, "Restore failed to render the actual underlying idle state.");
    require(ApplyChibiEmotionPreview(CharacterExpression::Happy, std::nullopt, false,
        renderer_.GetCheckedInspectionSnapshot()), "Timed preview did not start through production validation.");
    pumpUntil(CharacterRuntime::Clock::now() + std::chrono::milliseconds(8100));
    require(!chibiEmotionPreviewController_.IsActive(CharacterRuntime::Clock::now()), "Timed preview did not expire after eight seconds.");
    const auto expired = capture("12-timed-preview-expired");
    require(expired.pixels == baseline.pixels, "Timed preview failed to restore actual pixels.");
    require(characterRuntime_.GetActivityState() == CharacterActivityState::Idle
        && !characterVisualController_.IsSpeaking() && !chatWindow_.IsVisible(),
        "Owned interaction fixture still has active chat or non-idle runtime state.");
    HandleCompanionAction("interaction:pat");
    require(characterInteractionController_.IsActive(CharacterRuntime::Clock::now()), "Head touch did not activate the existing interaction controller.");
    static_cast<void>(capture("13-head-touch"));
    pumpUntil(CharacterRuntime::Clock::now() + std::chrono::milliseconds(3200));
    require(!characterInteractionController_.IsActive(CharacterRuntime::Clock::now()), "Head touch failed to finish.");
    const auto afterPat = capture("14-interaction-restored");
    require(afterPat.pixels == baseline.pixels && unchangedRoot(), "Head touch failed to restore the floating character.");
    HandleCharacterVisualAction("animation:scene_wander");
    pumpUntil(CharacterRuntime::Clock::now() + std::chrono::milliseconds(2600));
    static_cast<void>(capture("15-existing-walk"));
    const auto walking = characterWindow_.GetWindowRectangle();
    require(!EqualRect(&resting, &walking), "Existing eight-direction wander did not move the actual Host window.");
    HandleCharacterVisualAction("animation:stop");
    require(!characterAutoSceneController_.IsEnabled() && !characterRoamController_.IsMoving(), "Stop did not cancel the automatic wander.");
    characterWindow_.SetWindowPosition(nullptr, resting, SWP_NOACTIVATE | SWP_NOZORDER);
    ResumeRuntimeExpression();
    static_cast<void>(capture("16-walk-stopped"));
    require(unchangedRoot() && !chibiEmotionWindow_.GetCheckedResources(), "Display recovery changed root or opened the prerequisite panel.");
    settings(R"({"character.ambientMotionEnabled":true,"motion.idle.horizontalAmplitudeRatio":"5","motion.idle.verticalAmplitudeRatio":"2.5","motion.idle.scaleAmplitude":"5"})");
    phase(1.0); const auto maximumRight = capture("17-maximum-motion-right");
    phase(2.0); const auto maximumUp = capture("18-maximum-motion-up");
    auto insideSidesAndTop = [](const IsolatedDisplayCapture::Frame& frame)
    {
        for (UINT x = 0; x < frame.width; ++x)
            if (frame.pixels[x * 4 + 3] >= 128) return false;
        for (UINT y = 0; y < frame.height; ++y)
            if (frame.pixels[(static_cast<std::size_t>(y) * frame.width) * 4 + 3] >= 128
                || frame.pixels[(static_cast<std::size_t>(y) * frame.width + frame.width - 1) * 4 + 3] >= 128) return false;
        return true;
    };
    require(insideSidesAndTop(maximumRight) && insideSidesAndTop(maximumUp),
        "Maximum motion settings cropped opaque character pixels at the top or sides.");
    settings(R"({"character.ambientMotionEnabled":false})");
    const auto finalRest = capture("19-maximum-motion-off");
    require(finalRest.pixels == baseline.pixels && unchangedRoot(), "Maximum settings failed to restore the original resting frame.");
    steps += ']';
    std::string report = "{\"mode\":\"actual-isolated-host-own-composition-surface\",\"userPASS\":false,\"realUserKeyboardMouse\":false,"
        "\"systemDesktopScreenshot\":false,\"privateCharacterOnboardingGateFixture\":true,\"expressionCases\":28,\"symbolCases\":8,\"actualChecks\":" + std::to_string(checks + 1)
        + ",\"elapsedMilliseconds\":" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(CharacterRuntime::Clock::now() - started).count())
        + ",\"stages\":" + steps + "}\n";
    createText(L"isolated-display.json", report);
    }
    catch (const std::exception& exception)
    {
        const HANDLE file = CreateFileW((logs / L"isolated-display-exception.txt").c_str(),
            GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE)
        {
            const std::string message = "actualChecks=" + std::to_string(checks) + "\n" + exception.what() + "\n";
            DWORD count = 0; WriteFile(file, message.data(), static_cast<DWORD>(message.size()), &count, nullptr); CloseHandle(file);
        }
        throw;
    }
}

void CharacterApplication::CaptureCharacterResourceBase(bool userRequestedSafeSettings)
{
    const auto status = runtimeConfigRecoveryResult_.originalStatus;
    const auto action = runtimeConfigRecoveryResult_.action;
    bool trusted = !userRequestedSafeSettings
        && !(status == RuntimeTuningLoadStatus::Migrated && !runtimeConfigRecoveryResult_.sourceFileExisted)
        && (status == RuntimeTuningLoadStatus::Missing || status == RuntimeTuningLoadStatus::Loaded
            || status == RuntimeTuningLoadStatus::Migrated)
        && (action == RuntimeConfigRecoveryAction::UsePrimary
            || action == RuntimeConfigRecoveryAction::UseFreshDefaults);
    if (trusted && status == RuntimeTuningLoadStatus::Missing)
    {
        // A new profile needs the ordinary parent identity before binding a
        // missing config. This creates only root/config, never its config file.
        const auto expectedDirectory = (appDataLayout_.rootDirectory / L"config").lexically_normal();
        if (appDataLayout_.configDirectory.lexically_normal() != expectedDirectory)
            trusted = false;
        else
        {
            DWORD attributes = GetFileAttributesW(expectedDirectory.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES)
            {
                const DWORD error = GetLastError();
                if ((error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
                    || (!CreateDirectoryW(expectedDirectory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS))
                    trusted = false;
                attributes = GetFileAttributesW(expectedDirectory.c_str());
            }
            if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)
                || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) trusted = false;
        }
    }
    characterResourceChoicePath_ = appDataLayout_.dataDirectory / L"character_appearance.json";
    // This captures the safely loaded configuration, never the subsequently applied ID.
    characterResourceBase_ = CharacterResourceSelection::CaptureBase(
        runtimeConfigPath_, runtimeConfig_.character.appearanceId, trusted);
    characterResourceChoice_ = CharacterResourceSelection::Load(
        characterResourceChoicePath_, characterResourceBase_);
    characterResourceWritesEnabled_ = true;
    characterResourcePersisted_ = false;
    characterResourceDiagnostic_ = characterResourceBase_.diagnostic;
    if (!characterResourceBase_.trusted)
    {
        characterResourceDiagnostic_ = L"当前配置基底未经安全确认；已保留形象偏好，本次只使用安全加载的配置，资源应用不能保存。";
        return;
    }
    if (characterResourceChoice_.status == CharacterResourceSelection::Status::Loaded)
    {
        if (!characterResourceChoice_.matchesBase)
            characterResourceDiagnostic_ = L"形象偏好属于另一个配置来源，本次未自动应用；原偏好文件保留。";
        else if (!IsKnownCharacterAppearance(characterResourceChoice_.appearanceId))
            characterResourceDiagnostic_ = L"形象偏好中的形象不受当前版本支持，本次未自动应用；原偏好文件保留。";
        else
        {
            runtimeConfig_.character.appearanceId = characterResourceChoice_.appearanceId;
            characterResourcePersisted_ = true;
            characterResourceDiagnostic_.clear();
        }
    }
    else if (characterResourceChoice_.status != CharacterResourceSelection::Status::Missing)
    {
        characterResourceDiagnostic_ = characterResourceChoice_.diagnostic;
        if (characterResourceDiagnostic_.empty())
            characterResourceDiagnostic_ = L"形象偏好无法安全读取，本次未自动应用；原文件保留。";
    }
}

CharacterResourcesAppliedState CharacterApplication::ReadCharacterResourceState() const
{
    CharacterResourcesAppliedState state{characterDefinition_.GetAppearanceId(), characterResourceChoice_.revision,
        characterResourceChoice_.rawToken, characterResourcePersisted_, characterResourceDiagnostic_};
    // Validate the original baseline without adopting an external configuration
    // or preference as a new confirmation/save baseline.
    const auto freshBase = CharacterResourceSelection::CaptureBase(characterResourceBase_.configurationPath,
        characterResourceBase_.appearanceId, characterResourceBase_.trusted);
    if (characterResourceBase_.trusted
        && (!freshBase.trusted || freshBase.sourceToken != characterResourceBase_.sourceToken))
    {
        state.persisted = false;
        state.diagnostic = L"原配置已变化或无法安全核实；当前形象仅在本次运行中生效。请先重新加载配置，再检查并确认形象偏好。";
    }
    else if (state.persisted)
    {
        const auto freshChoice = CharacterResourceSelection::Load(characterResourceChoicePath_, characterResourceBase_);
        if (freshChoice.status != CharacterResourceSelection::Status::Loaded || !freshChoice.matchesBase
            || freshChoice.rawToken != characterResourceChoice_.rawToken
            || freshChoice.revision != characterResourceChoice_.revision
            || freshChoice.appearanceId != state.appearanceId)
        {
            state.persisted = false;
            state.diagnostic = L"保存的形象偏好已变化、被删除或无法读取；当前形象仍保留。请重新打开资源页，检查后再次确认。";
        }
    }
    return state;
}

void CharacterApplication::SynchronizeCharacterResourceState() noexcept
{
    const bool wanderSupported = rendererInitialized_ && std::all_of(
        CharacterWalkDirections.begin(), CharacterWalkDirections.end(),
        [this](CharacterWalkDirection direction) { return IsWalkDirectionAvailable(direction); });
    floatingMenuWindow_.SetInteractionAvailability(rendererInitialized_
        && IsChibiPixelSceneAppearance(characterDefinition_.GetAppearanceId()), wanderSupported,
        runtimeConfig_.companionRoutine.mode != L"off", rendererInitialized_
        && characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1");
    const auto* appearance = FindCharacterAppearance(characterDefinition_.GetAppearanceId());
    const auto label = appearance ? appearance->label : std::wstring_view(characterDefinition_.GetAppearanceId());
    try
    {
        const auto state = ReadCharacterResourceState();
        floatingMenuWindow_.SetCharacterResourceStatus(label, state.persisted);
        characterResourcesWindow_.SetAppliedState(state);
    }
    catch (...)
    {
        floatingMenuWindow_.SetCharacterResourceStatus(label, false);
        DesktopPresentationDebugLog::Write(L"Resource state display could not be refreshed.");
    }
}

bool CharacterApplication::OpenCharacterResourcesWindow() noexcept
{
    if (firstRunActive_ || exitConfirmationInProgress_ || presentationTransitionInProgress_
        || characterResourcesWindow_.IsBusy() || memoWindow_.IsBusy() || todoWindow_.IsBusy()
        || productivity_.IsBusy() || practiceWindow_.IsBusy() || projectSpaceWindow_.IsBusy()
        || localPlanWindow_.IsBusy() || localPlanService_.IsBusy() || reminderWindow_.IsBusy()
        || !characterResourceWritesEnabled_) return false;
    try
    {
        RECT anchor{}, work{};
        UINT dpi = USER_DEFAULT_SCREEN_DPI;
        if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return false;
        // Opening establishes a fresh expected preference snapshot. Read callbacks
        // and confirmation dialogs never silently replace this baseline.
        characterResourceChoice_ = CharacterResourceSelection::Load(
            characterResourceChoicePath_, characterResourceBase_);
        const auto freshBase = CharacterResourceSelection::CaptureBase(characterResourceBase_.configurationPath,
            characterResourceBase_.appearanceId, characterResourceBase_.trusted);
        characterResourcePersisted_ = characterResourceBase_.trusted
            && freshBase.trusted && freshBase.sourceToken == characterResourceBase_.sourceToken
            && characterResourceChoice_.status == CharacterResourceSelection::Status::Loaded
            && characterResourceChoice_.matchesBase
            && characterResourceChoice_.appearanceId == characterDefinition_.GetAppearanceId();
        if (characterResourceChoice_.status == CharacterResourceSelection::Status::Invalid
            || characterResourceChoice_.status == CharacterResourceSelection::Status::IoFailure)
            characterResourceDiagnostic_ = characterResourceChoice_.diagnostic;
        else if (characterResourceChoice_.status == CharacterResourceSelection::Status::Loaded
            && !characterResourcePersisted_)
            characterResourceDiagnostic_ = L"当前形象与保存偏好或配置来源不同；检查后显式应用才会保存新偏好。";
        HideFloatingTools();
        characterResourcesWindow_.onReadAppliedState = [this]
        {
            const auto state = ReadCharacterResourceState();
            const auto* appearance = FindCharacterAppearance(state.appearanceId);
            floatingMenuWindow_.SetCharacterResourceStatus(appearance ? appearance->label
                : std::wstring_view(state.appearanceId), state.persisted);
            return state;
        };
        characterResourcesWindow_.onApply = [this](
            std::shared_ptr<const CharacterResourceInspectionSnapshot> snapshot,
            const CharacterResourcesAppliedState& expected, bool restoreDefault)
        {
            return ApplyCharacterResourceSnapshot(std::move(snapshot), expected, restoreDefault);
        };
        SynchronizeCharacterResourceState();
        const bool shown = characterResourcesWindow_.Show(characterWindow_.GetHwnd(), anchor,
            work, dpi, runtimeConfig_.display.floatingAlwaysOnTop, applicationPaths_.installRoot);
        if (shown) NotifyMeaningfulInteraction();
        return shown;
    }
    catch (...)
    {
        characterResourcesWindow_.Hide();
        MessageBoxW(characterWindow_.GetHwnd(), L"形象资源窗口暂时无法打开，请稍后重试。",
            L"小棉", MB_OK | MB_ICONWARNING);
        return false;
    }
}

CharacterResourcesApplyResult CharacterApplication::ApplyCharacterResourceSnapshot(
    std::shared_ptr<const CharacterResourceInspectionSnapshot> snapshot,
    const CharacterResourcesAppliedState& expected, bool restoreDefault) noexcept
{
    CharacterResourcesApplyResult result;
    try
    {
        result.current = ReadCharacterResourceState();
        if (!characterResourceWritesEnabled_ || exitConfirmationInProgress_
            || presentationTransitionInProgress_ || !rendererInitialized_
            || memoWindow_.IsBusy() || todoWindow_.IsBusy() || reminderWindow_.IsBusy()
            || productivity_.IsBusy() || practiceWindow_.IsBusy() || projectSpaceWindow_.IsBusy()
            || localPlanWindow_.IsBusy() || localPlanService_.IsBusy())
        {
            result.error = L"当前不能应用形象资源，请等待操作完成。";
            return result;
        }
        if (expected.appearanceId != result.current.appearanceId
            || expected.revision != result.current.revision || expected.rawToken != result.current.rawToken)
        {
            result.error = L"当前形象或偏好已变化，请重新检查并确认。";
            return result;
        }
        if (!snapshot || !snapshot->CanApply()
            || !IsKnownCharacterAppearance(snapshot->GetDefinition().GetAppearanceId())
            || (restoreDefault && snapshot->GetDefinition().GetAppearanceId() != L"chibi_v1")
            || snapshot->GetAssetRoot() != applicationPaths_.installRoot.lexically_normal()
            || snapshot->GetOptions() != CharacterResourceInspectionOptions{})
        {
            result.error = L"候选资源不是当前安装目录中的可应用检查结果。";
            return result;
        }
        if (!RevalidateCharacterResourceInspection(*snapshot))
        {
            result.error = L"资源已变化，请重新检查后再应用。";
            return result;
        }
        // The renderer loads only the immutable checked image bytes. Even the
        // same appearance goes through revalidation and transactional loading.
        const bool optionalFallbacks = !snapshot->IsComplete();
        ApplyCheckedCharacterAppearance(std::move(snapshot));
        result.applied = true;
        characterResourcePersisted_ = false;
        characterResourceDiagnostic_ = L"当前形象已应用，偏好尚未保存。";
        const auto saved = CharacterResourceSelection::Save(characterResourceChoicePath_,
            characterResourceBase_, characterResourceChoice_, characterDefinition_.GetAppearanceId(), restoreDefault);
        if (saved.saved)
        {
            characterResourceChoice_ = saved.snapshot;
            characterResourcePersisted_ = true;
            characterResourceDiagnostic_ = saved.diagnostic;
            if (characterResourceDiagnostic_.empty()) characterResourceDiagnostic_ = L"当前形象已应用，偏好已保存。";
        }
        else
        {
            characterResourceDiagnostic_ += L" " + saved.diagnostic;
            // Do not adopt a conflicting writer's returned snapshot as permission
            // for an automatic retry. Reopening is an explicit new baseline.
            result.error = characterResourceDiagnostic_;
        }
        if (optionalFallbacks)
            characterResourceDiagnostic_ += L" 部分可选资源使用回退，可在资源窗口查看缺失原因。";
        SynchronizeCharacterResourceState();
        RenderCurrentPresentation();
        result.current = ReadCharacterResourceState();
        result.persisted = result.current.persisted;
        if (result.applied && !result.persisted && result.error.empty()) result.error = result.current.diagnostic;
    }
    catch (const std::exception& error)
    {
        try
        {
            result.current = ReadCharacterResourceState();
            result.persisted = result.current.persisted;
            result.error = L"形象资源操作未完整完成：" + MemoryJson::Utf8ToWide(error.what());
        }
        catch (...) { }
        SynchronizeCharacterResourceState();
    }
    catch (...)
    {
        try { result.current = ReadCharacterResourceState(); result.persisted = result.current.persisted;
            result.error = L"形象资源操作未完整完成，请检查当前状态。"; }
        catch (...) { }
        SynchronizeCharacterResourceState();
    }
    return result;
}

bool CharacterApplication::OpenChibiEmotionWindow() noexcept
{
    if (!rendererInitialized_ || firstRunActive_ || presentationTransitionInProgress_
        || presentationController_.IsDesktopActive()
        || characterDefinition_.GetAppearanceId() != L"cream_knit_chibi_pixel_v1") return false;
    try
    {
        RECT anchor{}, work{};
        UINT dpi = USER_DEFAULT_SCREEN_DPI;
        if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return false;
        HideFloatingTools();
        CancelFloatingRoam(true);
        chibiEmotionWindow_.onApply = [this](CharacterExpression expression,
            std::optional<CharacterEffect> effect, bool hold)
        {
            return ApplyChibiEmotionPreview(expression, effect, hold,
                chibiEmotionWindow_.GetCheckedResources());
        };
        chibiEmotionWindow_.onRestore = [this] { ResumeRuntimeExpression(); };
        chibiEmotionWindow_.SetEffectsEnabled(runtimeConfig_.character.effectsEnabled);
        chibiEmotionWindow_.SetCheckedResources(renderer_.GetCheckedInspectionSnapshot());
        SynchronizeChibiEmotionState(CharacterRuntime::Clock::now());
        chibiEmotionWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
            runtimeConfig_.display.floatingAlwaysOnTop,
            applicationPaths_.assetsDirectory / L"characters" / L"xiaomian" / L"cream_knit_chibi_pixel_v1");
        NotifyMeaningfulInteraction();
        return true;
    }
    catch (...)
    {
        chibiEmotionWindow_.Hide();
        ReportCompanionActionFailure(L"情绪组合暂时无法打开，请稍后重试。");
        return false;
    }
}

bool CharacterApplication::ApplyChibiEmotionPreview(CharacterExpression expression,
    std::optional<CharacterEffect> effectOverride, bool hold,
    std::shared_ptr<const CharacterResourceInspectionSnapshot> previewResources) noexcept
{
    if (!rendererInitialized_
        || characterDefinition_.GetAppearanceId() != L"cream_knit_chibi_pixel_v1") return false;
    try
    {
        const auto loadedResources = renderer_.GetCheckedInspectionSnapshot();
        if (!loadedResources || !previewResources
            || loadedResources->GetToken() != previewResources->GetToken()
            || !previewResources->CanApply()
            || !RevalidateCharacterResourceInspection(*previewResources))
        {
            ReportCompanionActionFailure(L"当前形象资源已变化或不可用，请检查资源后重新打开设置或表情面板。");
            return false;
        }
        const auto selectedEffect = effectOverride.value_or(GetChibiEmotionComposition(expression).effect);
        const bool expressionAvailable = std::any_of(previewResources->GetMappings().begin(),
            previewResources->GetMappings().end(), [expression](const auto& mapping)
            {
                return mapping.kind == CharacterResourceMappingKind::Expression
                    && mapping.expression == expression && IsUsableCharacterResourceState(mapping.state);
            });
        if (!expressionAvailable) return false;
        if (runtimeConfig_.character.effectsEnabled && selectedEffect != CharacterEffect::None
            && !renderer_.IsEffectAvailable(selectedEffect))
        {
            ReportCompanionActionFailure(L"这个情绪符号暂时不可用，请检查安装资源。");
            return false;
        }
        const auto now = CharacterRuntime::Clock::now();
        if (!chibiEmotionPreviewController_.Apply(expression, effectOverride, hold, now)) return false;
        characterAutoSceneController_.Stop();
        characterAssetAnimator_.StopPreview();
        CancelFloatingRoam(true);
        characterInteractionController_.Cancel();
        characterVisualController_.ClearTransient();
        previewExpressionOverride_.reset();
        NotifyMeaningfulInteraction();
        SynchronizeChibiEmotionState(now);
        RenderCurrentPresentation(now);
        return true;
    }
    catch (...)
    {
        chibiEmotionPreviewController_.Restore();
        SynchronizeChibiEmotionState(CharacterRuntime::Clock::now());
        HandleCallbackFailure();
        return false;
    }
}

void CharacterApplication::SynchronizeChibiEmotionState(CharacterRuntime::Clock::time_point now) noexcept
{
    chibiEmotionWindow_.SetEffectsEnabled(runtimeConfig_.character.effectsEnabled);
    chibiEmotionWindow_.SetAppliedState(chibiEmotionPreviewController_.GetSnapshot(now));
}

void CharacterApplication::OpenFloatingTool(FloatingMenuAction action) noexcept
{
    if (exitConfirmationInProgress_ || characterResourcesWindow_.IsBusy()) return;
    if (action == FloatingMenuAction::RestrictedSkillPackages)
    {
        try
        {
            RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
            if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return;
            floatingMenuWindow_.Hide(); CancelFloatingRoam(true);
            restrictedSkillWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop, applicationPaths_.assetsDirectory / L"skill-packages",
                appDataLayout_.dataDirectory / L"restricted_skill_packages.json");
            NotifyMeaningfulInteraction();
        }
        catch (...) { DesktopPresentationDebugLog::Write(L"Restricted skill package page could not open."); }
        return;
    }
    if (action == FloatingMenuAction::AbilityReference)
    {
        RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
        if (TryGetCharacterScreenPlacement(anchor, work, dpi))
        {
            HideFloatingTools();
            if (practiceWindow_.ShowAbilityReference(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop))
            { floatingMenuWindow_.Hide(); NotifyMeaningfulInteraction(); }
        }
        return;
    }
    if (action == FloatingMenuAction::StyleSaveDefault) { SavePresentationStyleDefault(); return; }
    if (action == FloatingMenuAction::StyleRestoreSaved) { RestoreSavedPresentationStyle(); return; }
    if (action == FloatingMenuAction::StyleOnlyThisSession)
    {
        presentationStyleOnlyThisSession_ = true;
        presentationStyleNotice_ = L"仅本次应用；已存默认不变。";
        UpdatePresentationStyleMenu(); return;
    }
    if (action == FloatingMenuAction::StyleQuiet || action == FloatingMenuAction::StyleDaily
        || action == FloatingMenuAction::StyleLively || action == FloatingMenuAction::StyleConfigured)
    {
        SelectPresentationStyle(action == FloatingMenuAction::StyleQuiet ? CharacterPresentationStyle::Quiet
            : action == FloatingMenuAction::StyleDaily ? CharacterPresentationStyle::Daily
            : action == FloatingMenuAction::StyleLively ? CharacterPresentationStyle::Lively : CharacterPresentationStyle::Configured);
        return;
    }
    if (isolatedCompanionHub_ && action == FloatingMenuAction::EndIsolatedExperience)
    {
        PostQuitMessage(0);
        return;
    }
    if (action == FloatingMenuAction::EndCompanionInteraction)
    {
        restrictedSkillWindow_.RevokeAll();
        StopFocusRestFlow();
        CancelRestCompanion();
        CancelCompanionMoment();
        characterInteractionController_.Cancel();
        characterVisualController_.ClearTransient();
        characterAutoSceneController_.Stop();
        characterAssetAnimator_.StopPreview();
        CancelFloatingRoam(true);
        RenderCurrentPresentation();
        return;
    }
    if (action == FloatingMenuAction::RestrictedSkillPackages)
    {
        try
        {
            RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
            if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return;
            floatingMenuWindow_.Hide(); CancelFloatingRoam(true);
            restrictedSkillWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop, applicationPaths_.assetsDirectory / L"skill-packages",
                appDataLayout_.dataDirectory / L"restricted_skill_packages.json");
            NotifyMeaningfulInteraction();
        }
        catch (...) { DesktopPresentationDebugLog::Write(L"Restricted skill package page could not open."); }
        return;
    }
    if (action == FloatingMenuAction::CharacterResources)
    {
        static_cast<void>(OpenCharacterResourcesWindow());
        return;
    }
    if (firstRunTextOnly_ && action == FloatingMenuAction::Practice)
    {
        RECT anchor{}, work{};
        UINT dpi = USER_DEFAULT_SCREEN_DPI;
        if (TryGetCharacterScreenPlacement(anchor, work, dpi))
        {
            HideFloatingTools();
            if (practiceWindow_.ShowLocalReview(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop))
            {
                floatingMenuWindow_.Hide();
                NotifyMeaningfulInteraction();
                return;
            }
        }
        ShowChatComposerForInteraction();
        chatWindow_.AppendSystemMessage(L"本地文字复习暂时无法打开。实时外语练习需要先完成 AI 和声音设置；下次启动可继续设置。当前可以使用便签、待办和提醒。");
        return;
    }
    if (action == FloatingMenuAction::RestCompanion) { static_cast<void>(OpenRestCompanionWindow()); return; }
    if (action == FloatingMenuAction::Emotions) { static_cast<void>(OpenChibiEmotionWindow()); return; }
    std::string_view companionAction;
    switch (action)
    {
    case FloatingMenuAction::Pat: companionAction = "interaction:pat"; break;
    case FloatingMenuAction::Wave: companionAction = "interaction:wave"; break;
    case FloatingMenuAction::Encourage: companionAction = "interaction:encourage"; break;
    case FloatingMenuAction::Comfort: companionAction = "interaction:comfort"; break;
    case FloatingMenuAction::Goodnight: companionAction = "interaction:goodnight"; break;
    case FloatingMenuAction::CancelMoment: companionAction = "interaction:cancel_moment"; break;
    case FloatingMenuAction::StudyTime: companionAction = "companion:study"; break;
    case FloatingMenuAction::WorkTime: companionAction = "companion:work"; break;
    case FloatingMenuAction::RestTime: companionAction = "companion:rest"; break;
    case FloatingMenuAction::ResumeNormal: companionAction = "companion:normal"; break;
    case FloatingMenuAction::ResumeSchedule: companionAction = "companion:resume_schedule"; break;
    default: break;
    }
    std::string_view sceneAction;
    switch (action)
    {
    case FloatingMenuAction::Wander: sceneAction = "animation:scene_wander"; break;
    case FloatingMenuAction::SceneReading: sceneAction = "animation:scene_reading"; break;
    case FloatingMenuAction::SceneTea: sceneAction = "animation:scene_tea"; break;
    case FloatingMenuAction::SceneRest: sceneAction = "animation:scene_rest"; break;
    case FloatingMenuAction::SceneDance: sceneAction = "animation:scene_dance"; break;
    case FloatingMenuAction::SceneFan: sceneAction = "animation:scene_fan"; break;
    case FloatingMenuAction::SceneNoodles: sceneAction = "animation:scene_noodles"; break;
    case FloatingMenuAction::StopScene: sceneAction = "animation:stop"; break;
    default: break;
    }
    if (!companionAction.empty() || !sceneAction.empty())
    {
        floatingMenuWindow_.Hide();
        try
        {
            if (!companionAction.empty()) HandleCompanionAction(companionAction);
            else { HandleCharacterVisualAction(sceneAction); NotifyMeaningfulInteraction(); }
        }
        catch (const std::exception& error) { ReportCompanionActionFailure(MemoryJson::Utf8ToWide(error.what())); }
        catch (...) { DesktopPresentationDebugLog::Write(L"Companion menu action could not be applied."); }
        return;
    }
    if (action == FloatingMenuAction::ScheduleSettings) action = FloatingMenuAction::CharacterSettings;
    const bool productivityAction = action == FloatingMenuAction::Daily || action == FloatingMenuAction::Memo || action == FloatingMenuAction::Todo || action == FloatingMenuAction::Reminder
        || action == FloatingMenuAction::MemoNote || action == FloatingMenuAction::TodoNote || action == FloatingMenuAction::ReminderNote
        || action == FloatingMenuAction::MemoPanel || action == FloatingMenuAction::TodoPanel || action == FloatingMenuAction::ReminderPanel || action == FloatingMenuAction::ProjectSpace;
    if (memoService_.IsStopped() || todoService_.IsStopped() || memoWindow_.IsBusy()
        || todoWindow_.IsBusy() || reminderWindow_.IsBusy() || productivity_.IsBusy() || projectSpaceWindow_.IsBusy()
        || localPlanWindow_.IsBusy() || localPlanService_.IsBusy() || practiceWindow_.IsBusy() || presentationTransitionInProgress_
        || (presentationController_.IsDesktopActive() && !productivityAction)) return;
    if (action == FloatingMenuAction::Daily)
    {
        floatingMenuWindow_.ShowDailyNotes();
        return;
    }
    if(action==FloatingMenuAction::MemoNote||action==FloatingMenuAction::TodoNote||action==FloatingMenuAction::ReminderNote)
    {
        ShowDesktopNotes(action==FloatingMenuAction::MemoNote?ProductivityKind::Memo:action==FloatingMenuAction::TodoNote?ProductivityKind::Todo:ProductivityKind::Reminder);
        return;
    }
    if (action == FloatingMenuAction::Tools)
    {
        floatingMenuWindow_.ShowTools();
        return;
    }
    floatingMenuWindow_.Hide();
    if (action != FloatingMenuAction::ProjectSpace) projectSpaceWindow_.Hide();
    localPlanWindow_.Hide();
    restrictedSkillWindow_.Hide();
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
        if (action == FloatingMenuAction::ProjectSpace)
        {
            productivity_.HideCompanion();
            memoWindow_.Hide(); todoWindow_.Hide(); reminderWindow_.Hide(); focusWindow_.Hide(); chatWindow_.Hide();
            projectSpaceWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop);
            NotifyMeaningfulInteraction();
            return;
        }
        if (action == FloatingMenuAction::Memo || action == FloatingMenuAction::Todo || action == FloatingMenuAction::Reminder)
        {
            const auto kind = action == FloatingMenuAction::Memo ? ProductivityKind::Memo
                : action == FloatingMenuAction::Todo ? ProductivityKind::Todo : ProductivityKind::Reminder;
            memoWindow_.Hide(); todoWindow_.Hide(); reminderWindow_.Hide(); focusWindow_.Hide(); chatWindow_.Hide();
            productivity_.Open(characterWindow_.GetHwnd(), anchor, work, dpi, runtimeConfig_.display.floatingAlwaysOnTop, kind, kind == ProductivityKind::Todo);
            characterVisualController_.TriggerPose(kind == ProductivityKind::Memo ? CharacterPose::Note : kind == ProductivityKind::Todo ? CharacterPose::Point : CharacterPose::Remind,
                std::chrono::seconds(4), CharacterRuntime::Clock::now());
            NotifyMeaningfulInteraction(); return;
        }
        if (action != FloatingMenuAction::ReminderPanel) reminderWindow_.Hide();
        const auto createReminder = [this](std::wstring_view text)
        {
            RECT reminderAnchor{}, reminderWork{}; UINT reminderDpi = USER_DEFAULT_SCREEN_DPI;
            if (!TryGetCharacterScreenPlacement(reminderAnchor, reminderWork, reminderDpi)) return false;
            productivity_.Restore(characterWindow_.GetHwnd(), reminderAnchor, reminderWork, reminderDpi,
                runtimeConfig_.display.floatingAlwaysOnTop);
            if (!productivity_.RequestReminder(text)) return false;
            memoWindow_.Hide(); todoWindow_.Hide(); focusWindow_.Hide();
            return true;
        };
        memoWindow_.onCreateReminder = createReminder;
        todoWindow_.onCreateReminder = createReminder;
        memoWindow_.onPinToDesktop = [this](auto id) { return productivity_.Pin({ProductivityKind::Memo, std::wstring(id)}); };
        todoWindow_.onPinToDesktop = [this](auto id) { return productivity_.Pin({ProductivityKind::Todo, std::wstring(id)}); };
        reminderWindow_.onPinToDesktop = [this](auto id) { return productivity_.Pin({ProductivityKind::Reminder, std::to_wstring(id)}); };
        memoWindow_.onShowCard = [this](auto id) { return OpenProductivityCard({ProductivityKind::Memo, std::wstring(id)}); };
        todoWindow_.onShowCard = [this](auto id) { return OpenProductivityCard({ProductivityKind::Todo, std::wstring(id)}); };
        reminderWindow_.onShowCard = [this](auto id) { return OpenProductivityCard({ProductivityKind::Reminder, std::to_wstring(id)}); };
        if (action == FloatingMenuAction::Practice)
        {
            practiceWindow_.onGetVoiceSelectionState = [this]
            {
                const bool unavailable = !modelDiscoveryAvailable_ || runtimeConfig_.voice.modelDir.empty();
                const bool selectionPending = !voiceModelChecking_ && !unavailable && ttsCoordinator_.IsReady()
                    && !IsSelectedVoiceModelReady();
                std::wstring diagnostic;
                if (voiceModelChecking_) diagnostic = controlCenterTuningContext_.voiceSelectionDiagnostic;
                else if (!modelDiscoveryAvailable_) diagnostic = L"语音模型检查服务暂不可用，请稍后重试。";
                else if (runtimeConfig_.voice.modelDir.empty())
                    diagnostic = L"尚未选择语音模型，请到声音设置选择完整的模型文件夹。";
                else if (voiceModelSelectionFailed_)
                {
                    diagnostic = L"所选语音模型检查或加载失败，请检查声音设置后重试。";
                    if (!controlCenterTuningContext_.voiceSelectionDiagnostic.empty())
                        diagnostic += L"\r\n最近模型选择反馈：" + controlCenterTuningContext_.voiceSelectionDiagnostic;
                    if (!controlCenterTuningContext_.voiceDiagnostic.empty())
                        diagnostic += L"\r\n最近声音反馈：" + controlCenterTuningContext_.voiceDiagnostic;
                }
                else if (selectionPending)
                    diagnostic = L"所选模型尚未加载，声音引擎仍在使用先前模型。请到声音设置检查，再点击启动语音。";
                else diagnostic = controlCenterTuningContext_.voiceSelectionDiagnostic;
                return PracticeVoiceSelectionState{voiceModelChecking_, voiceModelSelectionFailed_ || unavailable || selectionPending,
                    std::move(diagnostic)};
            };
            practiceWindow_.onStartVoice = [this]
                { return !voiceModelChecking_ && (IsSelectedVoiceModelReady() || ApplyVoiceModel()); };
            practiceWindow_.onOpenVoiceSettings = [this]
            {
                OpenControlCenter(L"voice");
            };
            practiceWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop, conversationCoordinator_.GetRequestOptions());
            memoWindow_.Hide(); todoWindow_.Hide(); focusWindow_.Hide();
        }
        else if (action == FloatingMenuAction::ReminderPanel)
        {
            reminderWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop);
            memoWindow_.Hide();
            todoWindow_.Hide();
            focusWindow_.Hide();
        }
        else if (action == FloatingMenuAction::Focus)
        {
            if (focusRestFlowController_.IsActive()) restCompanionWindow_.Hide();
            focusWindow_.onSessionChanged = [this](bool completed) noexcept
            {
                HandleFocusSessionChanged(completed);
            };
            focusWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop);
            memoWindow_.Hide();
            todoWindow_.Hide();
        }
        else if (action == FloatingMenuAction::TodoPanel)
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
        MessageBoxW(characterWindow_.GetHwnd(), action == FloatingMenuAction::ProjectSpace
            ? L"项目空间暂时无法打开。已有项目文件与当前编辑保留，请稍后重试。" : action == FloatingMenuAction::Practice
            ? L"外语练习暂时无法打开，请稍后重试。" : action == FloatingMenuAction::Focus
            ? L"专注条暂时无法打开，请稍后重试。" : action == FloatingMenuAction::Reminder
            ? L"提醒页暂时无法打开，请稍后重试。" : action == FloatingMenuAction::Todo
            ? L"待办窗口暂时无法打开，请稍后重试。" : L"备忘录窗口暂时无法打开，请稍后重试。",
            L"小棉", MB_OK | MB_ICONWARNING);
    }
}

void CharacterApplication::RestoreDesktopCards()
{
    RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
    if (TryGetCharacterScreenPlacement(anchor, work, dpi)) productivity_.Restore(characterWindow_.GetHwnd(), anchor, work, dpi, runtimeConfig_.display.floatingAlwaysOnTop);
}

void CharacterApplication::ShowDesktopNotes(std::optional<ProductivityKind> kind) noexcept
{
    if (firstRunActive_ || !rendererInitialized_ || presentationTransitionInProgress_) return;
    try
    {
        if (productivity_.IsBusy()) return;
        RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
        if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return;
        const bool opened=kind?productivity_.OpenNote(characterWindow_.GetHwnd(),anchor,work,dpi,runtimeConfig_.display.floatingAlwaysOnTop,*kind)
            :productivity_.OpenDaily(characterWindow_.GetHwnd(),anchor,work,dpi,runtimeConfig_.display.floatingAlwaysOnTop);
        if (!opened)
            DesktopPresentationDebugLog::Write(L"Desktop note layout could not be saved; existing records retained.");
        memoWindow_.Hide(); todoWindow_.Hide(); reminderWindow_.Hide(); focusWindow_.Hide(); chatWindow_.Hide();
        productivity_.HideCompanion();
        floatingMenuWindow_.Hide();
        NotifyMeaningfulInteraction();
    }
    catch (...) { DesktopPresentationDebugLog::Write(L"Desktop notes could not be shown; existing records retained."); }
}

bool CharacterApplication::OpenProductivityPanel(const ProductivityKey& key, std::wstring_view draft,
    const std::optional<ReminderEditorDraft>& timeDraft)
{
    if (key.kind == ProductivityKind::Reminder && timeDraft && !reminderWindow_.CanAcceptEditorDraft()) return false;
    OpenFloatingTool(key.kind == ProductivityKind::Memo ? FloatingMenuAction::MemoPanel : key.kind == ProductivityKind::Todo ? FloatingMenuAction::TodoPanel : FloatingMenuAction::ReminderPanel);
    if (key.kind == ProductivityKind::Memo) return memoWindow_.IsVisible() && memoWindow_.OpenRecord(key.id, draft);
    if (key.kind == ProductivityKind::Todo) return todoWindow_.IsVisible() && todoWindow_.OpenRecord(key.id, draft);
    return reminderWindow_.IsVisible() && reminderWindow_.OpenRecord(key.id.empty() ? 0 : std::stoull(key.id), draft, timeDraft);
}

bool CharacterApplication::OpenProductivityCard(const ProductivityKey& key)
{
    if (firstRunActive_ || !rendererInitialized_ || presentationTransitionInProgress_
        || presentationController_.IsDesktopActive()) return false;
    RECT anchor{}, work{}; UINT dpi = USER_DEFAULT_SCREEN_DPI;
    if (!TryGetCharacterScreenPlacement(anchor, work, dpi)) return false;
    productivity_.Restore(characterWindow_.GetHwnd(), anchor, work, dpi,
        runtimeConfig_.display.floatingAlwaysOnTop);
    if (!productivity_.OpenRecord(key)) return false;
    CancelFloatingRoam(true);
    characterRoamController_.ScheduleNextAutoRoam(CharacterRuntime::Clock::now());
    floatingMenuWindow_.Hide(); focusWindow_.Hide();
    return true;
}

void CharacterApplication::HandleProductivityFeedback(ProductivityKind kind, bool completed, std::wstring_view text, bool success)
{
    NotifyMeaningfulInteraction();
    CancelFloatingRoam(true); characterRoamController_.ScheduleNextAutoRoam(CharacterRuntime::Clock::now());
    const bool composedEmotions = characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1";
    const auto expression = !success ? CharacterExpression::Worried : completed
        ? (composedEmotions ? CharacterExpression::Proud : CharacterExpression::Happy) : CharacterExpression::Smile;
    characterRuntime_.OnAssistantReplyCompleted(expression);
    ObserveChibiEmotionFeedback(expression, CharacterRuntime::Clock::now());
    characterVisualController_.TriggerPose(!success ? CharacterPose::Offline : completed ? CharacterPose::Success : kind == ProductivityKind::Memo ? CharacterPose::Note : kind == ProductivityKind::Todo ? CharacterPose::Ok : CharacterPose::Remind,
        std::chrono::seconds(4), CharacterRuntime::Clock::now(), false,
        !success ? std::optional{CharacterExpression::Worried} : completed && composedEmotions ? std::optional{CharacterExpression::Proud} : std::nullopt);
    // The card supplies the visible reply. Speaking uses the same voice settings
    // as an ordinary response, without adding a competing reply bubble.
    static_cast<void>(SpeakWithExpression(text, expression));
}

void CharacterApplication::HandleFocusSessionChanged(bool completed) noexcept
{
    if (focusSession_.State() == FocusSessionState::Running)
        CancelRestCompanion(!focusRestFlowController_.IsActive());
    focusRestFlowController_.Observe();
    // A temporary eligibility gate, separate from the user's persisted quiet
    // hours / Companion Pause / roam settings. Manual chat and reminders keep
    // their existing paths; starting a timer never interrupts current speech.
    NotifyMeaningfulInteraction();
    returnProactiveOpportunity_.reset();
    CancelFloatingRoam(true);
    characterRoamController_.ScheduleNextAutoRoam(CharacterRuntime::Clock::now());
    if (completed && trayIconAvailable_) trayIcon_.NotifyFocusCompleted();
    if (completed && characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1")
    {
        const auto now = CharacterRuntime::Clock::now();
        characterVisualController_.TriggerPose(CharacterPose::Success, std::chrono::seconds(6),
            now, false, CharacterExpression::Proud);
        ObserveChibiEmotionFeedback(CharacterExpression::Proud, now);
    }
}

void CharacterApplication::ObserveChibiEmotionFeedback(CharacterExpression expression,
    CharacterRuntime::Clock::time_point now) noexcept
{
    if (characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1")
        static_cast<void>(characterVisualController_.ObserveCompanionFeedback(expression, now));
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
    if (isolatedSession_ && mode == DisplayMode::Desktop) return false;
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
    if (firstRunTextOnly_ || characterResourcesWindow_.IsBusy()) return false;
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
    if (saved) { savedVoiceModel_ = config.voice.modelDir; presentationStyleInitialConfigMissing_ = false; }
    return saved;
}

void CharacterApplication::ReconcileAutoStartup() noexcept
{
    if (isolatedSession_) return;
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
    characterAssetAnimator_.StopTransientPreview();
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

bool CharacterApplication::IsCompanionFocused() const noexcept
{
    return companionRoutineController_.IsFocused();
}

void CharacterApplication::ReportCompanionActionFailure(std::wstring_view message) noexcept
{
    DesktopPresentationDebugLog::Write(message);
    if (IsReplyPresentationVisible() || characterVisualController_.IsSpeaking()
        || chatWindow_.IsVisible() || conversationCoordinator_.IsSending())
        trayIcon_.NotifyCompanionActionUnavailable(message);
    else
        ShowReplyText(message);
}

void CharacterApplication::UpdateCompanionRoutine(CharacterRuntime::Clock::time_point now)
{
    if (firstRunActive_ || desktopLifeSessionLocked_ || desktopLifeSystemSuspended_) return;
    const bool initial = !companionRoutineConfigured_;
    const bool configChanged = initial
        || companionRoutineController_.Config() != runtimeConfig_.companionRoutine;
    const bool configured = companionRoutineController_.Configure(
        runtimeConfig_.companionRoutine, LocalMinuteOfDay(), now);
    companionRoutineConfigured_ = true;
    const bool changed = companionRoutineController_.Update(LocalMinuteOfDay(), now);
    if (configChanged || configured || changed)
        ApplyCompanionRoutineState(!initial, configChanged && !initial);
}

void CharacterApplication::ApplyCompanionRoutineState(bool announce, bool manual)
{
    const auto now = CharacterRuntime::Clock::now();
    CancelFloatingRoam(true);
    characterAutoSceneController_.Stop();
    if (manual)
    {
        CancelRestCompanion();
        CancelCompanionMoment();
        chibiEmotionPreviewController_.Restore();
        chibiEmotionWindow_.Hide();
        characterInteractionController_.Cancel();
        characterAssetAnimator_.StopPreview();
        previewExpressionOverride_.reset();
        if (!characterVisualController_.IsSpeaking()
            && characterRuntime_.GetActivityState() == CharacterActivityState::Idle)
            characterVisualController_.ClearTransient();
    }
    characterRoamController_.ScheduleNextAutoRoam(now);
    returnProactiveOpportunity_.reset();
    floatingMenuWindow_.SetCompanionStatus(companionRoutineController_.StateLabel(),
        companionRoutineController_.IsPaused());
    if (announce && !IsReplyPresentationVisible() && !FloatingToolsVisible()
        && !chatWindow_.IsVisible() && !characterVisualController_.IsSpeaking()
        && !characterInteractionController_.IsActive(now)
        && !characterVisualController_.IsPosePreviewActive(now)
        && characterRuntime_.GetActivityState() == CharacterActivityState::Idle)
    {
        std::wstring text(companionRoutineController_.StateLabel());
        text += IsCompanionFocused() ? L"，我会安静陪着你。"
            : companionRoutineController_.CurrentState() == CompanionRoutineState::Rest
            ? L"，放松一下吧。" : L"，继续陪着你。";
        ShowReplyText(text);
    }
}

void CharacterApplication::HandleCompanionAction(std::string_view action)
{
    if (action == "interaction:cancel_moment")
    {
        CancelCompanionMoment();
        if (rendererInitialized_) RenderCurrentPresentation();
        return;
    }
    if (!rendererInitialized_ || firstRunActive_ || presentationTransitionInProgress_)
        throw std::runtime_error("小棉正在准备，请稍后重试。");
    if (memoWindow_.IsBusy() || todoWindow_.IsBusy() || reminderWindow_.IsBusy() || productivity_.IsBusy() || projectSpaceWindow_.IsBusy())
        throw std::runtime_error("请先完成当前操作，再切换小棉的状态。");
    const auto now = CharacterRuntime::Clock::now();
    UpdateCompanionRoutine(now);
    if (CompanionMomentController::Find(action)) StartCompanionMoment(action);
    else if (action == "companion:resume_schedule")
    {
        if (runtimeConfig_.companionRoutine.mode == L"off")
            throw std::runtime_error("请先在外观与场景的「状态与定时」中设置定时方式。");
        static_cast<void>(companionRoutineController_.Resume(LocalMinuteOfDay(), now));
        ApplyCompanionRoutineState(true, true);
    }
    else if (action.starts_with("companion:"))
    {
        const auto state = action == "companion:study" ? CompanionRoutineState::Study
            : action == "companion:work" ? CompanionRoutineState::Work
            : action == "companion:rest" ? CompanionRoutineState::Rest
            : CompanionRoutineState::Accompany;
        if (action != "companion:study" && action != "companion:work"
            && action != "companion:rest" && action != "companion:normal")
            throw std::invalid_argument("Unsupported companion state.");
        static_cast<void>(companionRoutineController_.SetManualState(state, now));
        ApplyCompanionRoutineState(true, true);
    }
    else if (action == "interaction:pat" || action == "interaction:wave")
    {
        if (presentationController_.IsDesktopActive())
            throw std::runtime_error("摸头和打招呼用于悬浮小棉，请先切换到悬浮模式。");
        if (characterRuntime_.GetActivityState() != CharacterActivityState::Idle
            || characterVisualController_.IsSpeaking() || chatWindow_.IsVisible())
            throw std::runtime_error("小棉正在聊天，稍等一会儿再互动吧。");
        CancelRestCompanion();
        CancelCompanionMoment();
        CancelFloatingRoam(true);
        characterAutoSceneController_.Stop();
        characterAssetAnimator_.StopPreview();
        previewExpressionOverride_.reset();
        characterVisualController_.ClearTransient();
        chibiEmotionPreviewController_.Restore();
        chibiEmotionWindow_.Hide();
        if (action == "interaction:pat")
        {
            characterInteractionController_.BeginHeadTouch(now);
            characterVisualController_.TriggerEffect(CharacterEffect::Hearts, std::chrono::seconds(2), now);
        }
        else
        {
            characterInteractionController_.Cancel();
            characterRuntime_.OnAssistantReplyCompleted(CharacterExpression::Smile);
            if (renderer_.IsPoseAvailable(CharacterPose::Welcome))
                characterVisualController_.TriggerPose(CharacterPose::Welcome, std::chrono::seconds(3), now);
            else
                characterVisualController_.TriggerEffect(CharacterEffect::Sparkle, std::chrono::seconds(2), now);
        }
        characterRoamController_.ScheduleNextAutoRoam(now);
    }
    else throw std::invalid_argument("Unsupported companion action.");
    NotifyMeaningfulInteraction();
    RenderCurrentPresentation(now);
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
        if (pendingCompanionMenuAt_ && now >= *pendingCompanionMenuAt_)
        {
            pendingCompanionMenuAt_.reset();
            // Use the existing tick and respect the Windows double-click interval.
            // A double-click still opens chat without a menu taking its focus.
            if (GetForegroundWindow() == characterWindow_.GetHwnd()) ToggleFloatingMenu();
        }
        UpdateCompanionRoutine(now);
        conversationCoordinator_.ProcessPendingCompletion();
        practiceSession_.Tick();
        practiceWindow_.Refresh();
        characterRuntime_.Tick(now);
        SynchronizeChibiEmotionState(now);
        productivity_.Tick();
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
        UpdateRestCompanion(now);
        UpdateCompanionMoment(now);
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
    if (characterResourcesWindow_.IsBusy())
        throw std::runtime_error("Finish the resource operation before changing character settings.");
    ApplyCheckedCharacterAppearance(InspectKnownCharacterResources(
        applicationPaths_.installRoot, appearanceId));
    characterResourcePersisted_ = characterResourceBase_.trusted
        && characterResourceChoice_.status == CharacterResourceSelection::Status::Loaded
        && characterResourceChoice_.matchesBase
        && characterResourceChoice_.appearanceId == characterDefinition_.GetAppearanceId();
    if (!characterResourcePersisted_)
        characterResourceDiagnostic_ = L"当前形象来自设置操作，独立资源偏好尚未保存。";
    SynchronizeCharacterResourceState();
}

void CharacterApplication::ApplyCheckedCharacterAppearance(
    std::shared_ptr<const CharacterResourceInspectionSnapshot> snapshot)
{
    if (!snapshot || !snapshot->CanApply() || !RevalidateCharacterResourceInspection(*snapshot))
        throw std::runtime_error("Character resources are unavailable or changed after inspection.");
    // Allocate the app state before committing the renderer. The subsequent
    // moves keep definition/runtime/menu consistent with its committed bytes.
    auto candidate = snapshot->GetDefinition();
    std::wstring appearanceId = candidate.GetAppearanceId();
    renderer_.LoadCharacterAssetsChecked(snapshot);
    CancelRestCompanion();
    CancelCompanionMoment();
    characterDefinition_ = std::move(candidate);
    runtimeConfig_.character.appearanceId = std::move(appearanceId);
    characterResourceSnapshot_ = std::move(snapshot);
    CancelFloatingRoam(true);
    characterActionController_.Reset();
    activeRoamWalkClip_.reset();
    characterInteractionController_.Reset();
    characterBlinkAnimator_ = CharacterBlinkAnimator{};
    characterLifeAnimator_.Reset();
    characterVisualController_.ClearTransient();
    characterVisualController_.ClearCompanionContinuity();
    previewExpressionOverride_.reset();
    chibiEmotionPreviewController_.Restore();
    chibiEmotionWindow_.Hide();
    characterAssetAnimator_.Reset();
    characterAutoSceneController_.Stop();
}

void CharacterApplication::HandleCharacterVisualAction(std::string_view action)
{
    CancelRestCompanion();
    CancelCompanionMoment();
    if (!rendererInitialized_) throw std::runtime_error("角色正在准备，请稍后重试。");
    const auto now = CharacterRuntime::Clock::now();
    if (action.starts_with("emotion."))
    {
        if (characterDefinition_.GetAppearanceId() != L"cream_knit_chibi_pixel_v1")
            throw std::invalid_argument("Emotion compositions require the Q appearance.");
        if (action == "emotion.open")
        {
            if (!OpenChibiEmotionWindow())
                throw std::runtime_error("情绪组合面板暂时无法打开，请先切换到悬浮角色后重试。");
            return;
        }
        const auto current = chibiEmotionPreviewController_.Sample(now);
        std::optional<CharacterEffect> effect;
        if (action == "emotion.hide") effect = CharacterEffect::None;
        else if (action != "emotion.auto")
        {
            effect = CharacterVisualController::ParseEffectAction(
                std::string("effect.") + std::string(action.substr(8)));
            if (!effect) throw std::invalid_argument("Unknown emotion symbol.");
        }
        if (!ApplyChibiEmotionPreview(current ? current->expression
            : previewExpressionOverride_.value_or(characterRuntime_.GetExpression()), effect, true,
            renderer_.GetCheckedInspectionSnapshot()))
            throw std::runtime_error("情绪符号暂时无法应用，请检查角色资源后重试。");
        return;
    }
    if (action == "animation:stop")
    {
        static_cast<void>(companionRoutineController_.SetManualState(CompanionRoutineState::Accompany, now));
        ApplyCompanionRoutineState(false, true);
        ResumeRuntimeExpression();
        return;
    }
    if (action == "animation:auto_scenes" || action == "animation:scene_wander")
    {
        if (presentationController_.IsDesktopActive())
            throw std::runtime_error("自动场景与瞎溜达用于悬浮角色，请先切换到悬浮模式。");
        const bool wander = action == "animation:scene_wander";
        const bool allDirections = std::all_of(CharacterWalkDirections.begin(), CharacterWalkDirections.end(),
            [this](CharacterWalkDirection direction)
            {
                return IsWalkDirectionAvailable(direction);
            });
        if (wander && !allDirections)
            throw std::runtime_error("当前外观尚无完整八方向步行素材。瞎溜达需要同一外观的八个方向。");
        static_cast<void>(companionRoutineController_.SetManualState(CompanionRoutineState::Accompany, now));
        ResumeRuntimeExpression();
        CancelFloatingRoam(true);
        characterInteractionController_.Cancel();
        characterAutoSceneController_.Start(now,
            wander ? CharacterAutoScene::Wander : CharacterAutoScene::Quiet);
        RenderCurrentPresentation(now);
        return;
    }
    const auto animation = CharacterAssetAnimator::ParseAnimation(action);
    const auto mouth = CharacterAssetAnimator::ParseMouth(action);
    if (animation || mouth)
    {
        const auto kind = animation.value_or(CharacterAnimationKind::Speaking);
        if (IsChibiPixelSceneAnimation(kind) && presentationController_.IsDesktopActive()
            && runtimeConfig_.desktop.IsVideoScene())
            throw std::runtime_error("请先切换到悬浮角色或静态陪伴，再开始 Q 版场景动作。");
        if (!renderer_.IsAnimationClipAvailable(kind, CharacterExpression::Idle))
            throw std::runtime_error("当前外观没有完整的这组动画，请检查该外观的图片资源。");
        static_cast<void>(companionRoutineController_.SetManualState(CompanionRoutineState::Accompany, now));
        characterAutoSceneController_.Stop();
        CancelFloatingRoam(true);
        characterInteractionController_.Cancel();
        characterVisualController_.ClearTransient();
        previewExpressionOverride_.reset();
        characterAssetAnimator_.StartPreview(kind, now, mouth);
        chibiEmotionPreviewController_.Restore();
        chibiEmotionWindow_.Hide();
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
        chibiEmotionPreviewController_.Restore();
        chibiEmotionWindow_.Hide();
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
    if (firstRunTextOnly_) return 0;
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
    CancelCompanionMoment(false);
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
    CancelRestCompanion();
    CancelCompanionMoment(false);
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
    characterVisualController_.OnExpression(expression, now,
        characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1");
    if (characterRuntime_.GetActivityState() == CharacterActivityState::Idle)
    {
        pendingReplyPose_.reset();
        pendingReplyExpression_.reset();
        pendingReplyDesktopAction_ = false;
    }
    if (characterRuntime_.GetActivityState() != CharacterActivityState::Idle)
    {
        CancelCompanionMoment();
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
    if (!proactiveCompanionAvailable_ || firstRunActive_ || firstRunTextOnly_)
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
    if (!proactiveCompanionAvailable_ || firstRunTextOnly_)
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
            [this, text = *result.text, triggerType = result.triggerType, expression]
            {
                // Only an accepted shown message seeds continuity. A generated
                // reply that was suppressed or could not show must not do so.
                ObserveChibiEmotionFeedback(expression, CharacterRuntime::Clock::now());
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
        std::wstring deliveryText = reminder->text;
        const auto now = GetCurrentReminderUtcFileTime();
        if (now > reminder->dueAtFileTime && now - reminder->dueAtFileTime > 5 * 600000000ULL)
        {
            deliveryText = L"补提醒：" + deliveryText;
        }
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
            reminderToastWindow_.onSnooze = [this](std::wstring_view text)
            {
                const auto result = conversationCoordinator_.GetReminderService().CreateDirect(text,
                    GetCurrentReminderUtcFileTime() + 10 * 600000000ULL);
                if (!result.success) return false;
                LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction,
                    ProductEventSource::Reminder, ProductEventAction::Rescheduled);
                reminderWindow_.Refresh(); return true;
            };
            reminderToastWindow_.Show(characterWindow_.GetHwnd(), anchor, work, dpi,
                runtimeConfig_.display.floatingAlwaysOnTop, *reminder);
            if (!conversationCoordinator_.MarkReminderDelivered(reminder->id))
            {
                reminderToastWindow_.Hide();
                return;
            }
            NotifyMeaningfulInteraction();
            characterVisualController_.TriggerPose(CharacterPose::Remind,
                std::chrono::seconds(5), CharacterRuntime::Clock::now(), false,
                characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1"
                    ? std::optional{CharacterExpression::Surprised} : std::nullopt);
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
                    std::chrono::seconds(5), CharacterRuntime::Clock::now(), false,
                    characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1"
                        ? std::optional{CharacterExpression::Surprised} : std::nullopt);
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
    if (firstRunTextOnly_) return reject(ProductEventReason::Disabled);
    // Shared by Idle, Return Greeting and the final generation display check.
    // Expiry is inactive naturally; no timer or periodic writes are needed.
    if (focusSession_.IsActive() || IsCompanionFocused()
        || proactiveState_.companionPauseUntilFileTime > GetCurrentUtcFileTime())
    {
        return reject(focusSession_.IsActive() || IsCompanionFocused() ? ProductEventReason::FocusActive : ProductEventReason::CompanionPaused);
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
    if (isolatedSession_) return;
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
    if (isolatedSession_) return;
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

TtsRuntimePathCheck CharacterApplication::CheckVoiceInstallation() const
{
    std::filesystem::path configuredPython;
    const DWORD required = GetEnvironmentVariableW(L"AI_FRIENDS_TTS_PYTHON", nullptr, 0);
    if (required != 0)
    {
        std::wstring value(required, L'\0');
        const DWORD written = GetEnvironmentVariableW(L"AI_FRIENDS_TTS_PYTHON", value.data(), required);
        if (written == 0 || written >= required)
            throw std::runtime_error("Could not read the selected TTS runtime override.");
        value.resize(written);
        configuredPython = value;
    }
    const auto options = CreateTtsStartOptions(runtimeConfig_.voice);
    const auto referenceWav = firstRunActive_
        ? ResolveInstallRelativePath(applicationPaths_.installRoot, runtimeConfig_.voice.voiceProfile.referenceWav)
        : options.voiceWav;
    return CheckTtsInstallationPaths(applicationPaths_, configuredPython, options.benchmarkDir,
        referenceWav, firstRunActive_
            || TtsModelRegistry::GetModelKind(options.modelDir) == TtsModelKind::BaseVoiceClone);
}

bool CharacterApplication::ApplyVoiceModel() noexcept
{
    if (firstRunTextOnly_) return false;
    try
    {
        const auto installation = CheckVoiceInstallation();
        if (!installation.IsAvailable())
        {
            controlCenterTuningContext_.voiceDiagnostic = GetTtsRuntimePathUserMessage(installation.status);
            controlCenterTuningContext_.voiceSelectionDiagnostic = controlCenterTuningContext_.voiceDiagnostic;
            firstRunModelValidated_ = false;
            if (firstRunActive_)
                firstRunWindow_.UpdateVoicePreparationState(FirstRunVoicePreparationState::Error,
                    controlCenterTuningContext_.voiceDiagnostic);
            return false;
        }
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
    return !firstRunTextOnly_ && (!firstRunActive_ || firstRunModelValidated_)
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

bool CharacterApplication::HandlePreviewExpression(
    CharacterExpression expression) noexcept
{
    if (!rendererInitialized_)
    {
        return false;
    }

    CancelRestCompanion();
    CancelCompanionMoment();
    if (characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1")
    {
        const auto current = chibiEmotionPreviewController_.Sample(CharacterRuntime::Clock::now());
        return ApplyChibiEmotionPreview(expression,
            current ? current->effectOverride : std::nullopt, true,
            renderer_.GetCheckedInspectionSnapshot());
    }
    try
    {
        companionRoutineController_.Pause(CharacterRuntime::Clock::now());
        characterAutoSceneController_.Stop();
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
        return true;
    }
    catch (...)
    {
        HandleCallbackFailure();
        return false;
    }
}

void CharacterApplication::ResumeRuntimeExpression() noexcept
{
    CancelRestCompanion();
    CancelCompanionMoment();
    chibiEmotionPreviewController_.Restore();
    SynchronizeChibiEmotionState(CharacterRuntime::Clock::now());
    if (characterAutoSceneController_.IsEnabled()) CancelFloatingRoam(true);
    characterAutoSceneController_.Stop();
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
    if (characterResourcesWindow_.IsBusy() || localPlanWindow_.IsBusy() || localPlanService_.IsBusy() || practiceWindow_.IsBusy())
    {
        UserDataOperationReport report;
        report.failedFileCount = 1;
        return report;
    }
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
    if (characterResourcesWindow_.IsBusy() || memoWindow_.IsBusy() || todoWindow_.IsBusy() || reminderWindow_.IsBusy() || productivity_.IsBusy() || projectSpaceWindow_.IsBusy() || practiceWindow_.IsBusy()
        || localPlanWindow_.IsBusy() || localPlanService_.IsBusy() || conversationCoordinator_.IsSending()
        || practiceSession_.HasPendingRequest()
        || (proactiveCompanionAvailable_
            && proactiveCompanionService_.IsGenerationInFlight()))
    {
        return std::nullopt;
    }

    // The response is delivered before quitting. Position/presentation messages
    // in that short interval must not recreate the configuration just removed.
    practiceWindow_.DiscardForReset();
    characterResourceWritesEnabled_ = false;
    characterResourcesWindow_.onReadAppliedState = {};
    characterResourcesWindow_.onApply = {};
    characterResourcesWindow_.Destroy();
    practiceWindow_.Destroy();
    practiceReviewStore_.Stop();
    practiceSession_.Shutdown();
    practiceSession_.SetDraft({});
    floatingMenuWindow_.Hide();
    productivity_.DiscardDraftsForReset();
    projectSpaceWindow_.DiscardForReset();
    projectSpaceWindow_.onReadFactReview = {};
    projectSpaceWindow_.onOpenReviewPreview = {};
    localPlanWindow_.DiscardForReset();
    localPlanWindow_.onOpenSource = {};
    localPlanWindow_.onOpenResult = {};
    localPlanService_.Stop();
    projectSpaceStore_.Stop();
    memoWindow_.DiscardForReset();
    todoWindow_.DiscardForReset();
    focusWindow_.Destroy();
    reminderWindow_.Destroy();
    reminderToastWindow_.Destroy();
    focusSession_.End();
    productivity_.Destroy();
    runtimeConfigWritesAllowed_ = false;
    autoStartupReconciliationAllowed_ = false;
    ++interactionEpoch_;
    proactiveCompanionService_.SetCompletionCallback({});
    proactiveCompanionService_.Shutdown();
    proactiveCompanionAvailable_ = false;
    conversationCoordinator_.SetCompanionBoundaryCallback({});
    conversationCoordinator_.SetAssistantReplyCompletedCallback({});
    conversationCoordinator_.SetReminderOperationCallback({});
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
    if (firstRunTextOnly_) return false;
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
    if (characterResourcesWindow_.IsBusy()) return;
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
    SynchronizePresentationStyle();
    try
    {
        CaptureCharacterResourceBase(false); // Explicit configuration reload establishes a new safely loaded base.
        ApplyCharacterAppearance(runtimeConfig_.character.appearanceId);
    }
    catch (...)
    {
        runtimeConfig_.character.appearanceId = characterDefinition_.GetAppearanceId();
        DesktopPresentationDebugLog::Write(L"Reload retained the current appearance because selected resources could not load.");
    }
    characterVisualController_.ClearTransient();
    previewExpressionOverride_.reset();
    savedVoiceModel_ = runtimeConfig_.voice.modelDir;
    chibiEmotionPreviewController_.Restore();
    chibiEmotionWindow_.Hide();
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
    if (characterResourcesWindow_.IsBusy()) return;
    CancelVoiceModelCheck();
    const bool previousOnboardingCompleted =
        runtimeConfig_.onboardingCompleted;
    const ProactiveRuntimeConfig previousProactive = runtimeConfig_.proactive;
    const DisplayRuntimeConfig previousDisplay = runtimeConfig_.display;
    const StartupRuntimeConfig previousStartup = runtimeConfig_.startup;
    const CompanionRoutineRuntimeConfig previousRoutine = runtimeConfig_.companionRoutine;
    runtimeConfig_ = AIFriendsRuntimeConfig::BuiltInDefaults();
    SynchronizePresentationStyle();
    try { ApplyCharacterAppearance(runtimeConfig_.character.appearanceId); }
    catch (...)
    {
        runtimeConfig_.character.appearanceId = characterDefinition_.GetAppearanceId();
        DesktopPresentationDebugLog::Write(L"Defaults retained the current appearance because classic resources could not load.");
    }
    characterVisualController_.ClearTransient();
    previewExpressionOverride_.reset();
    runtimeConfig_.onboardingCompleted = previousOnboardingCompleted;
    chibiEmotionPreviewController_.Restore();
    chibiEmotionWindow_.Hide();
    const ProactiveRuntimeConfig defaultProactive = runtimeConfig_.proactive;
    runtimeConfig_.proactive = previousProactive;
    runtimeConfig_.display = previousDisplay;
    runtimeConfig_.startup = previousStartup;
    runtimeConfig_.companionRoutine = previousRoutine;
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
    pendingCompanionMenuAt_.reset();
    CancelRestCompanion();
    CancelCompanionMoment();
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
    if (!windowMoved && rendererInitialized_ && !presentationTransitionInProgress_
        && !presentationController_.IsDesktopActive()
        && renderer_.IsPointInCharacterBounds(pressedClientPosition)
        && renderer_.IsPointInCharacterBounds(releasedClientPosition))
    {
        pendingCompanionMenuAt_ = CharacterRuntime::Clock::now()
            + std::chrono::milliseconds(GetDoubleClickTime());
    }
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
    CancelRestCompanion();
    CancelCompanionMoment();
    characterInteractionController_.BeginHeadTouch(now);
    chibiEmotionPreviewController_.Restore();
    chibiEmotionWindow_.Hide();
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
    pendingCompanionMenuAt_.reset();
    if (presentationTransitionInProgress_)
    {
        DesktopPresentationDebugLog::Write(
            L"Presentation transition request ignored because another transition is in progress.");
        return false;
    }

    CancelRestCompanion();
    CancelCompanionMoment();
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
    const auto stylePolicy = CurrentPresentationStylePolicy(now);
    const CharacterMotionTransform baseMotionTransform = stylePolicy.ApplyAmbient(
        ResolveBaseMotionForPresentation(
            activityState,
            activityElapsed,
            isDesktopActive, characterInteractionController_.IsActive(now)));
    const CharacterMotionTransform lifeMotionTransform = stylePolicy.ApplyAmbient(
        ResolveLifeMotionForPresentation(
            now,
            activityState,
            activityElapsed,
            isDesktopActive));
    const std::optional<CharacterInteractionSample> interactionSample =
        characterInteractionController_.Sample(now);
    const CharacterMotionTransform interactionMotionTransform =
        interactionSample.has_value()
            ? interactionSample->motionTransform
            : CharacterMotionTransform{};
    auto visualState = SampleCharacterVisualState(now);
    const CharacterExpression runtimeVisualExpression = restCompanionController_.IsActive() && restCompanionController_.Sample(now).characterFollowing
        ? visualState.expressionOverride.value_or(characterRuntime_.GetExpression()) : companionMomentController_.Sample(now)
        ? companionMomentController_.Sample(now)->expression : previewExpressionOverride_.value_or(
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
                : std::nullopt,
            visualState.effect != CharacterEffect::None);
    // Lingering emotion is a quiet face, without replaying its short feedback
    // sticker for minutes. Explicit/manual effects retain their original route.
    if (visualSelection.emotionContinuity)
        visualState.compositionEffectOverride = CharacterEffect::None;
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
                visualSelection.frameIndex, visualSelection.sceneOpacity,
                visualSelection.sceneEyesOnly))
        {
            renderer_.ClearAnimationFrame();
        }
    }
    else
    {
        renderer_.ClearAnimationFrame();
    }
    const bool sceneAnimation = visualSelection.clip != nullptr
        && IsChibiPixelSceneAnimation(visualSelection.clip->GetKind());
    // Scene frames include furniture. Keep their shared canvas still instead of
    // applying the ordinary character's breathing, sway, or reaction transform.
    const CharacterMotionTransform motionTransform = sceneAnimation ? CharacterMotionTransform{} : CharacterMotion::Sanitize({
        baseMotionTransform.horizontalOffsetRatio
            + lifeMotionTransform.horizontalOffsetRatio
            + interactionMotionTransform.horizontalOffsetRatio,
        baseMotionTransform.verticalOffsetRatio
            + lifeMotionTransform.verticalOffsetRatio
            + interactionMotionTransform.verticalOffsetRatio,
        baseMotionTransform.scaleMultiplier
            * lifeMotionTransform.scaleMultiplier
            * interactionMotionTransform.scaleMultiplier});
    lastRenderedMotion_ = motionTransform;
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
    inputs.resting = !IsCompanionFocused() && quietRest && now - lastMeaningfulInteraction_ >= std::chrono::minutes(5)
        && !IsReplyPresentationVisible();
    inputs.posesEnabled = runtimeConfig_.character.posesEnabled && !previewExpressionOverride_;
    inputs.effectsEnabled = runtimeConfig_.character.effectsEnabled;
    inputs.expressionFirst = HasExpandedCharacterExpressions(characterDefinition_.GetAppearanceId());
    inputs.composedEmotions = characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1";
    inputs.focusRunning = focusSession_.State() == FocusSessionState::Running;
    inputs.focusPaused = focusSession_.State() == FocusSessionState::Paused;
    auto state = characterVisualController_.Sample(now, inputs);
    if (inputs.composedEmotions)
    {
        if (const auto selection = chibiEmotionPreviewController_.Sample(now))
        {
            state.pose = CharacterPose::None;
            state.expressionOverride = selection->expression;
            state.effect = CharacterEffect::None;
            state.compositionEffectOverride = selection->effectOverride;
            state.effectOpacity = inputs.effectsEnabled ? 1.0f : 0.0f;
            state.effectOffsetY = 0.0f;
            state.effectScale = 1.0f;
        }
    }
    if (const auto rest = restCompanionController_.Sample(now); restCompanionController_.IsActive() && rest.characterFollowing)
    {
        const auto& phase = RestCompanionController::Phases[rest.phase];
        const bool paused = rest.state == RestCompanionController::State::Paused;
        state.pose = CharacterPose::None;
        state.expressionOverride = paused ? CharacterExpression::Relieved : phase.expression;
        const auto effect = paused ? CharacterEffect::None : phase.effect;
        state.effect = inputs.composedEmotions ? CharacterEffect::None : effect;
        state.compositionEffectOverride = inputs.composedEmotions ? std::optional(effect) : std::nullopt;
        state.effectOpacity = inputs.effectsEnabled ? 1.0f : 0.0f;
        state.effectOffsetY = 0.0f; state.effectScale = 1.0f;
    }
    if (const auto* moment = companionMomentController_.Sample(now))
    {
        state.pose = CharacterPose::None;
        state.expressionOverride = moment->expression;
        state.effect = inputs.composedEmotions ? CharacterEffect::None : moment->effect;
        state.compositionEffectOverride = inputs.composedEmotions ? std::optional(moment->effect) : std::nullopt;
        state.effectOpacity = inputs.effectsEnabled ? 1.0f : 0.0f;
        state.effectOffsetY = 0.0f;
        state.effectScale = 1.0f;
    }
    if (inputs.activity == CharacterActivityState::Idle && !inputs.composerVisible
        && !inputs.modelLoading && !characterVisualController_.IsSpeaking()
        && !characterInteractionController_.IsActive(now)
        && !characterAssetAnimator_.IsPreviewActive() && !previewExpressionOverride_
        && state.pose == CharacterPose::None && !state.expressionOverride)
    {
        const auto routineState = companionRoutineController_.CurrentState();
        const auto pose = routineState == CompanionRoutineState::Study ? CharacterPose::Read
            : routineState == CompanionRoutineState::Work ? CharacterPose::Note
            : routineState == CompanionRoutineState::Rest ? CharacterPose::Drink : CharacterPose::None;
        if (inputs.posesEnabled && pose != CharacterPose::None && renderer_.IsPoseAvailable(pose))
            state.pose = pose;
        else if (routineState == CompanionRoutineState::Rest)
            state.expressionOverride = CharacterExpression::Smile;
    }
    CurrentPresentationStylePolicy(now).ApplySymbols(state);
    return state;
}

CharacterApplication::CharacterVisualFrameSelection
CharacterApplication::ResolveCharacterVisual(
    CharacterRuntime::Clock::time_point now,
    CharacterActivityState activityState,
    CharacterRuntime::Clock::duration activityElapsed,
    bool isDesktopActive,
    CharacterExpression runtimeVisualExpression,
    CharacterPose visiblePose,
    std::optional<CharacterExpression> interactionExpressionOverride,
    bool visualEffectActive) noexcept
{
    UpdateFloatingActionPolicy(isDesktopActive, activityState);

    if (const auto preview = characterAssetAnimator_.SamplePreview(characterDefinition_, now);
        preview && renderer_.IsAnimationClipAvailable(preview->clip->GetKind(), CharacterExpression::Idle))
    {
        return {CharacterExpression::Idle, preview->clip, preview->index,
            preview->sceneOpacity, preview->sceneEyesOnly};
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

    CharacterExpression resolvedExpression = actionFrame.has_value() || previewExpressionOverride_.has_value()
        || chibiEmotionPreviewController_.IsActive(now)
        ? runtimeVisualExpression
        : interactionExpressionOverride.value_or(runtimeVisualExpression);
    bool emotionContinuity = false;
    CharacterVisualController::ContinuityInputs continuity;
    continuity.activity = activityState;
    continuity.runtimeExpression = runtimeVisualExpression;
    continuity.composedAppearance = characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1";
    continuity.posesEnabled = runtimeConfig_.character.posesEnabled;
    continuity.desktop = isDesktopActive;
    continuity.manualOverride = previewExpressionOverride_.has_value()
        || chibiEmotionPreviewController_.IsActive(now);
    continuity.speaking = characterVisualController_.IsSpeaking();
    continuity.composerVisible = chatWindow_.IsVisible();
    continuity.modelLoading = ttsCoordinator_.GetRuntimeStatus() == TtsRuntimeStatus::Loading;
    continuity.focusActive = focusSession_.IsActive();
    // Keep the existing quiet-rest rule, including presence and Companion Pause.
    const bool quietRest = IsQuietHour(runtimeConfig_.proactive)
        || proactiveState_.companionPauseUntilFileTime > GetCurrentUtcFileTime()
        || !IsUserRecentlyPresent();
    continuity.resting = !IsCompanionFocused() && quietRest
        && now - lastMeaningfulInteraction_ >= std::chrono::minutes(5)
        && !IsReplyPresentationVisible();
    continuity.routineActive = companionRoutineController_.CurrentState() != CompanionRoutineState::Accompany;
    continuity.actionActive = actionFrame.has_value() || characterActionController_.HasActiveAction();
    continuity.roaming = characterRoamController_.IsMoving() || preparedNativeWalk_.has_value()
        || pendingNativeWalkStop_ != nullptr;
    continuity.assetPreviewActive = characterAssetAnimator_.IsPreviewActive();
    continuity.interactionActive = interactionExpressionOverride.has_value()
        || characterInteractionController_.IsActive(now);
    continuity.visualOverride = visiblePose != CharacterPose::None || visualEffectActive;
    // Apply after validating the original action's runtime base. The ordinary
    // Sample/roam eligibility expressionOverride chain never contains this mood.
    if (const auto lingering = characterVisualController_.ResolveCompanionContinuity(now, continuity))
    {
        resolvedExpression = *lingering;
        emotionContinuity = true;
    }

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
        return CharacterVisualFrameSelection{resolvedExpression, nullptr, 0, 1.0f, false, emotionContinuity};
    }

    const std::optional<std::size_t> blinkFrameIndex = blinkClip->GetFrameIndex(
        now - *blinkClipStartedAt);
    if (!blinkFrameIndex.has_value())
    {
        return CharacterVisualFrameSelection{resolvedExpression, nullptr, 0, 1.0f, false, emotionContinuity};
    }

    return CharacterVisualFrameSelection{
        resolvedExpression,
        blinkClip,
        *blinkFrameIndex, 1.0f, false, emotionContinuity};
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
            return IsWalkDirectionAvailable(direction);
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
        || IsCompanionFocused()
        || FloatingToolsVisible()
        || focusSession_.IsActive()
        || chatWindow_.IsVisible() || characterVisualController_.IsSpeaking()
        || characterAssetAnimator_.IsPreviewActive();

    const bool completeDirectionalWalk = std::all_of(CharacterWalkDirections.begin(), CharacterWalkDirections.end(),
        [this](CharacterWalkDirection direction)
        {
            return IsWalkDirectionAvailable(direction);
        });
    characterAutoSceneController_.Tick(now,
        semanticRoamAllowed && !interactionSuppressesRoam && !uiSuppressesRoam,
        characterRoamController_.IsMoving() || preparedNativeWalk_.has_value()
            || pendingNativeWalkStop_ != nullptr
            || (characterDefinition_.GetAppearanceId() == L"cream_knit_chibi_pixel_v1"
                && characterActionController_.HasActiveAction()), completeDirectionalWalk);

    if (preparedNativeWalk_)
    {
        if (!semanticRoamAllowed || interactionSuppressesRoam || uiSuppressesRoam
            || !characterAutoSceneController_.AllowsNewRoam() || !activeRoamWalkClip_)
        {
            CancelFloatingRoam(true);
            characterRoamController_.ScheduleNextAutoRoam(now);
            return;
        }
        if (now < preparedNativeWalk_->readyAt) return;
        const auto prepared = *preparedNativeWalk_;
        RECT bounds{};
        try { bounds = characterWindow_.GetWindowRectangle(); }
        catch (...)
        {
            CancelFloatingRoam(false);
            characterRoamController_.ScheduleNextAutoRoam(now);
            return;
        }
        preparedNativeWalk_.reset();
        if (bounds.left != prepared.start.xPx || bounds.top != prepared.start.yPx
            || bounds.right-bounds.left != prepared.size.widthPx
            || bounds.bottom-bounds.top != prepared.size.heightPx)
        {
            CancelFloatingRoam(true);
            characterRoamController_.ScheduleNextAutoRoam(now);
            return;
        }
        if (!characterRoamController_.BeginMove(prepared.start,prepared.target,prepared.size,
                prepared.workArea,prepared.pixelsPerSecond,now)
            || !characterActionController_.StartAnimationAction(*activeRoamWalkClip_,CharacterAnimationPlayback::Loop,now))
        {
            CancelFloatingRoam(true);
            characterRoamController_.ScheduleNextAutoRoam(now);
        }
        else
        {
            nativeWalkLoopStartedAt_ = now;
        }
        return;
    }
    if (activeRoamWalkClip_ && characterAutoSceneController_.ShouldFinishWalkingCycle())
        QueueNativeWalkStop(now);
    if (pendingNativeWalkStop_)
    {
        if (!semanticRoamAllowed || interactionSuppressesRoam || uiSuppressesRoam || !activeRoamWalkClip_)
        {
            CancelFloatingRoam(true);
            characterRoamController_.ScheduleNextAutoRoam(now);
            return;
        }
        const auto frame = characterActionController_.ResolveCurrentFrame(now);
        if (!frame || frame->clip != &*activeRoamWalkClip_)
        {
            CancelFloatingRoam(true);
            return;
        }
        if (pendingNativeWalkStopAt_ && now >= *pendingNativeWalkStopAt_)
        {
            const auto* stop = pendingNativeWalkStop_;
            CancelFloatingRoam(true);
            static_cast<void>(characterActionController_.StartAnimationAction(*stop,CharacterAnimationPlayback::Once,now));
            characterRoamController_.ScheduleNextAutoRoam(now);
        }
        return;
    }

    if (characterRoamController_.IsMoving())
    {
        const bool matchingWalkPlaying = activeRoamWalkClip_.has_value()
            && renderer_.IsAnimationClipAvailable(
                activeRoamWalkClip_->GetKind(),
                activeRoamWalkClip_->GetBaseExpression())
            && characterActionController_.IsPlaying(*activeRoamWalkClip_);
        if (matchingWalkPlaying && characterAutoSceneController_.ShouldFinishWalkingCycle())
        {
            const auto frame = characterActionController_.ResolveCurrentFrame(now);
            if (frame && characterAutoSceneController_.ShouldStopAfterWalkFrame(
                    frame->frameIndex, activeRoamWalkClip_->GetFrames().size()))
            {
                CancelFloatingRoam(true);
                characterRoamController_.CancelAutoRoamSchedule();
                return;
            }
        }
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
    if (!CurrentPresentationStylePolicy(now).allowAutomaticRoam
        || !characterAutoSceneController_.AllowsNewRoam())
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
        if (characterAutoSceneController_.IsEnabled()
            && characterAutoSceneController_.AllowsNewRoam()
            && TryStartAutomaticFloatingRoam(now)) return;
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
        QueueNativeWalkStop(now);
        if (!pendingNativeWalkStop_)
        {
            characterActionController_.Cancel();
            activeRoamWalkClip_.reset();
            nativeWalkLoopStartedAt_.reset();
        }
        SynchronizeFloatingRootPosition(true);
        characterRoamController_.ScheduleNextAutoRoam(now);
    }
}

void CharacterApplication::CancelFloatingRoam(bool capturePlacement) noexcept
{
    preparedNativeWalk_.reset();
    pendingNativeWalkStop_ = nullptr;
    pendingNativeWalkStopAt_.reset();
    nativeWalkLoopStartedAt_.reset();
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

bool CharacterApplication::IsWalkDirectionAvailable(CharacterWalkDirection direction) const noexcept
{
    if (!renderer_.IsAnimationClipAvailable(GetCharacterWalkAnimationKind(direction),CharacterExpression::Idle)) return false;
    const auto* enter=characterDefinition_.FindAnimationClip(GetCharacterWalkStartKind(direction),CharacterExpression::Idle);
    const auto* exit=characterDefinition_.FindAnimationClip(GetCharacterWalkStopKind(direction),CharacterExpression::Idle);
    if (!enter && !exit) return true;
    return enter && exit
        && renderer_.IsAnimationClipAvailable(enter->GetKind(),CharacterExpression::Idle)
        && renderer_.IsAnimationClipAvailable(exit->GetKind(),CharacterExpression::Idle);
}

const CharacterAnimationClip* CharacterApplication::FindWalkStopClip(CharacterAnimationKind walkKind) const noexcept
{
    for (const auto direction : CharacterWalkDirections)
    {
        if (GetCharacterWalkAnimationKind(direction) != walkKind) continue;
        const auto* clip=characterDefinition_.FindAnimationClip(GetCharacterWalkStopKind(direction),CharacterExpression::Idle);
        return clip && renderer_.IsAnimationClipAvailable(clip->GetKind(),CharacterExpression::Idle) ? clip : nullptr;
    }
    return nullptr;
}

void CharacterApplication::QueueNativeWalkStop(CharacterRuntime::Clock::time_point now) noexcept
{
    if (pendingNativeWalkStop_ || !activeRoamWalkClip_ || !nativeWalkLoopStartedAt_) return;
    const auto* stop = FindWalkStopClip(activeRoamWalkClip_->GetKind());
    if (!stop) return;
    const auto delay = GetChibiWalkStopDelay(*activeRoamWalkClip_, now - *nativeWalkLoopStartedAt_);
    if (!delay) return;
    pendingNativeWalkStop_ = stop;
    pendingNativeWalkStopAt_ = now + *delay;
}

bool CharacterApplication::TryStartAutomaticFloatingRoam(
    CharacterRuntime::Clock::time_point now) noexcept
{
    if (!CurrentPresentationStylePolicy(now).allowAutomaticRoam
        || !characterAutoSceneController_.AllowsNewRoam()
        || presentationTransitionInProgress_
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
        || focusSession_.IsActive() || IsCompanionFocused())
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
            if (IsWalkDirectionAvailable(direction))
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
                renderer_.GetFloatingImageScale(), activeRoamWalkClip_->GetTotalDuration(), plan->direction);
            if (!calibratedSpeed)
            {
                activeRoamWalkClip_.reset();
                return false;
            }
            pixelsPerSecond = *calibratedSpeed;
        }

        if (const auto* entry=characterDefinition_.FindAnimationClip(
                GetCharacterWalkStartKind(plan->direction),CharacterExpression::Idle))
        {
            if (!renderer_.IsAnimationClipAvailable(entry->GetKind(),CharacterExpression::Idle))
            {
                activeRoamWalkClip_.reset();
                return false;
            }
            auto target = plan->targetPosition;
            if (walkingProfile)
            {
                const double dx = target.xPx-startPosition.xPx;
                const double dy = target.yPx-startPosition.yPx;
                const double distance = std::hypot(dx,dy);
                const double stride = walkingProfile->GetSourceStridePixels(plan->direction)*renderer_.GetFloatingImageScale();
                const double cycles = std::floor(distance/stride);
                if (cycles < 1.0)
                {
                    activeRoamWalkClip_.reset();
                    return false;
                }
                const double ratio = cycles*stride/distance;
                target = {startPosition.xPx+dx*ratio,startPosition.yPx+dy*ratio};
            }
            preparedNativeWalk_ = PreparedNativeWalk{startPosition,target,windowSize,
                workArea,pixelsPerSecond,now+entry->GetTotalDuration()};
            static_cast<void>(characterActionController_.StartAnimationAction(*entry,CharacterAnimationPlayback::Once,now));
            return true;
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
    bool isDesktopActive, bool interactionActive) const noexcept
{
    // The settings page already exposes this loop. In Floating, let it move the
    // complete artwork gently, while actual walking and interactions own motion.
    if (!isDesktopActive && activityState == CharacterActivityState::Idle
        && (!runtimeConfig_.character.ambientMotionEnabled || interactionActive
            || characterRoamController_.IsMoving() || preparedNativeWalk_
            || pendingNativeWalkStop_ || characterActionController_.HasActiveAction()
            || characterAssetAnimator_.IsPreviewActive()))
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
        auto recoveredResources = InspectKnownCharacterResources(
            applicationPaths_.installRoot, characterDefinition_.GetAppearanceId());
        if (!recoveredResources || !recoveredResources->CanApply()
            || !RevalidateCharacterResourceInspection(*recoveredResources))
            throw std::runtime_error("Current character resources failed fresh renderer recovery inspection.");
        renderer_.LoadCharacterAssetsChecked(recoveredResources);
        characterResourceSnapshot_ = std::move(recoveredResources);
        renderer_.SetExpression(
            previewExpressionOverride_.value_or(characterRuntime_.GetExpression()));
        sceneRenderer_.LoadAssets(applicationPaths_.installRoot);

        RenderCurrentPresentationCore(now);
        rendererInitialized_ = true;
        rendererRecoveryInProgress_ = false;
        SynchronizeCharacterResourceState();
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
