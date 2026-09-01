#include "app/CharacterApplication.h"

#include "character/AssistantExpressionInference.h"
#include "character/CharacterMotion.h"
#include "memory/LongTermMemoryStore.h"
#include "platform/windows/DesktopPresentationDebugLog.h"
#include "platform/windows/DisplayMonitorInfo.h"
#include "reminder/ReminderStore.h"
#include "tts/TtsModelRegistry.h"
#include "tuning/CharacterTuningStore.h"
#include "tuning/RuntimeTuningStore.h"
#include "usage/OnlineApiUsageService.h"
#include "usage/OnlineApiUsageStore.h"

#include <Windows.h>
#include <shellapi.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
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
constexpr UINT RuntimeTickIntervalMilliseconds = 100;
constexpr UINT AnimationTickIntervalMilliseconds = 33;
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

void LogReturnProactiveDrop(std::wstring_view reason) noexcept
{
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

template <typename Action>
void RunStartupStage(const char* stage, Action&& action)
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

std::filesystem::path GetExecutableDirectory()
{
    std::vector<wchar_t> pathBuffer(MAX_PATH);

    while (true)
    {
        const DWORD length = GetModuleFileNameW(
            nullptr,
            pathBuffer.data(),
            static_cast<DWORD>(pathBuffer.size()));

        if (length == 0)
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "GetModuleFileNameW failed");
        }

        if (length < pathBuffer.size())
        {
            return std::filesystem::path(std::wstring(pathBuffer.data(), length)).parent_path();
        }

        pathBuffer.resize(pathBuffer.size() * 2);
    }
}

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
    switch (expression)
    {
    case CharacterExpression::Idle:
        return L"Idle";
    case CharacterExpression::Smile:
        return L"Smile";
    case CharacterExpression::Happy:
        return L"Happy";
    case CharacterExpression::Shy:
        return L"Shy";
    case CharacterExpression::Thinking:
        return L"Thinking";
    case CharacterExpression::Surprised:
        return L"Surprised";
    }

    return L"Unknown";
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
    trayIcon_.Destroy();
    modelDiscovery_.Shutdown();
    ++interactionEpoch_;
    proactiveCompanionService_.SetCompletionCallback({});
    proactiveCompanionService_.Shutdown();
    ttsCoordinator_.SetStatusChangedCallback({});
    ttsCoordinator_.Shutdown();
    conversationCoordinator_.SetAssistantReplyCompletedCallback({});
    conversationCoordinator_.Shutdown();
    onlineApiUsageWindow_.Destroy();
    chatWindow_.SetSubmitCallback({});
    replyBubbleWindow_.SetClickCallback({});
    replyBubbleWindow_.Destroy();
    tuningWindow_.SetPlacementChangedCallback({});
    tuningWindow_.SetDesktopChangedCallback({});
    tuningWindow_.SetMotionChangedCallback({});
    tuningWindow_.SetLifeChangedCallback({});
    tuningWindow_.SetPreviewCallback({});
    tuningWindow_.SetDialogueChangedCallback({});
    tuningWindow_.SetProactiveChangedCallback({});
    tuningWindow_.SetReminderChangedCallback({});
    tuningWindow_.SetVoiceChangedCallback({});
    tuningWindow_.SetRefreshOllamaCallback({});
    tuningWindow_.SetRefreshTtsCallback({});
    tuningWindow_.SetApplyVoiceModelCallback({});
    tuningWindow_.SetPreviewVoiceCallback({});
    tuningWindow_.SetResumeRuntimeCallback({});
    tuningWindow_.SetSaveCallback({});
    tuningWindow_.SetReloadCallback({});
    tuningWindow_.SetResetCallback({});
    tuningWindow_.Destroy();
    chatWindow_.Destroy();
    characterRuntime_.Shutdown();
    if (characterWindow_.GetHwnd() != nullptr)
    {
        presentationController_.Exit(characterWindow_);
    }
    UnregisterGlobalHotKeys();
    characterWindow_.SetResizeCallback({});
    characterWindow_.SetDisplayChangedCallback({});
    characterWindow_.SetPositionChangedCallback({});
    characterWindow_.SetClientHitTestCallback({});
    characterWindow_.SetDoubleClickCallback({});
    characterWindow_.SetKeyDownCallback({});
    DesktopPresentationDebugLog::Shutdown();
}

int CharacterApplication::Run(HINSTANCE instance, int showCommand)
{
    DesktopPresentationDebugLog::Initialize();
    DesktopPresentationDebugLog::Write(L"STARTUP");
    lastMeaningfulInteraction_ = std::chrono::steady_clock::now();

    RunStartupStage(
        "RuntimeTuningStore::Load",
        [this]
        {
            const std::filesystem::path executableDirectory = GetExecutableDirectory();
            try
            {
                OnlineApiUsageService::Instance().Configure(
                    OnlineApiUsageStore::GetStorePath());
            }
            catch (...)
            {
                OutputDebugStringW(
                    L"Online API usage storage is unavailable; chat remains enabled.\n");
            }
            conversationCoordinator_.SetHistoryPath(
                ConversationHistoryStore::GetHistoryPath(executableDirectory));
            conversationCoordinator_.SetLongTermMemoryPath(
                LongTermMemoryStore::GetMemoryPath(executableDirectory));
            conversationCoordinator_.SetReminderPath(
                ReminderStore::GetStorePath(executableDirectory));
            proactiveStatePath_ =
                ProactiveCompanionStateStore::GetStatePath(executableDirectory);
            proactiveState_ = ProactiveCompanionStateStore::Load(proactiveStatePath_);
            runtimeConfigPath_ = RuntimeTuningStore::GetConfigPath(executableDirectory);
            legacyCharacterConfigPath_ =
                CharacterTuningStore::GetConfigPath(executableDirectory);
            runtimeConfig_ = RuntimeTuningStore::Load(
                runtimeConfigPath_,
                legacyCharacterConfigPath_,
                AIFriendsRuntimeConfig::StartupDefaults());
            presentationController_.SetDesktopTargetMonitorDevice(
                runtimeConfig_.desktop.targetMonitorDevice);
            if (!TtsModelRegistry::IsSupported(runtimeConfig_.voice.modelDir))
            {
                const VoiceRuntimeConfig builtInVoice =
                    AIFriendsRuntimeConfig::BuiltInDefaults().voice;
                runtimeConfig_.voice.modelDir = builtInVoice.modelDir;
                runtimeConfig_.voice.modelsRoot = builtInVoice.modelsRoot;
                DesktopPresentationDebugLog::Write(
                    L"Configured TTS model is not supported; using the verified built-in model.");
            }
            conversationCoordinator_.SetRequestOptions(
                CreateChatRequestOptions(runtimeConfig_.dialogue));
        });

    RunStartupStage(
        "CharacterWindow::Create",
        [this, instance]
        {
            characterWindow_.Create(
                instance,
                presentationController_.GetInitialWindowOptions());
        });
    RunStartupStage(
        "PresentationController::EnterInitial",
        [this]
        {
            presentationController_.EnterInitial(characterWindow_);
        });
    RunStartupStage(
        "ChatWindow::Create",
        [this, instance]
        {
            chatWindow_.Create(instance);
        });
    RunStartupStage(
        "ReplyBubbleWindow::Create",
        [this, instance]
        {
            replyBubbleWindow_.Create(instance);
        });
    RunStartupStage(
        "CharacterTuningWindow::Create",
        [this, instance]
        {
            tuningWindow_.Create(instance, runtimeConfig_);
        });
    RunStartupStage(
        "OnlineApiUsageWindow::Create",
        [this, instance]
        {
            onlineApiUsageWindow_.Create(instance, runtimeConfig_.dialogue);
        });

    RunStartupStage(
        "CharacterRenderer::Initialize",
        [this]
        {
            const SIZE clientSize = characterWindow_.GetClientSize();
            renderer_.Initialize(
                characterWindow_.GetHwnd(),
                static_cast<unsigned int>(clientSize.cx),
                static_cast<unsigned int>(clientSize.cy));
        });
    RunStartupStage(
        "Character asset load",
        [this]
        {
            renderer_.LoadCharacterAssets(characterDefinition_, GetExecutableDirectory());
            renderer_.SetExpression(characterRuntime_.GetExpression());
            sceneRenderer_.LoadAssets(GetExecutableDirectory());
            RenderCurrentPresentation();
        });
    DebugExpressionChanged(characterRuntime_.GetExpression());
    rendererInitialized_ = true;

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
            if (rendererInitialized_
                && !presentationController_.IsDesktopActive())
            {
                replyBubbleWindow_.Reposition(
                    characterWindow_.GetHwnd(),
                    renderer_.GetCharacterClientRectangle());
            }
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
            if (rendererInitialized_
                && !presentationTransitionInProgress_
                && !presentationController_.IsDesktopActive()
                && renderer_.IsPointInCharacterBounds(clientPosition))
            {
                ShowChatComposerForInteraction();
            }
        });
    characterWindow_.SetKeyDownCallback(
        [this](unsigned int virtualKey)
        {
            HandleWindowKeyDown(virtualKey);
        });
    chatWindow_.SetSubmitCallback(
        [this](std::wstring message)
        {
            const bool submitted =
                conversationCoordinator_.SubmitUserMessage(std::move(message));
            if (submitted)
            {
                NotifyMeaningfulInteraction();
                replyBubbleWindow_.Hide();
                ttsCoordinator_.Interrupt();
            }
            return submitted;
        });
    replyBubbleWindow_.SetClickCallback(
        [this]
        {
            ShowChatComposerForInteraction();
        });
    tuningWindow_.SetPlacementChangedCallback(
        [this](const CharacterPlacementTuning& placement)
        {
            HandleTuningPlacementChanged(placement);
        });
    tuningWindow_.SetDesktopChangedCallback(
        [this](const DesktopRuntimeConfig& desktop)
        {
            HandleDesktopChanged(desktop);
        });
    tuningWindow_.SetMotionChangedCallback(
        [this](const MotionRuntimeConfig& motion)
        {
            HandleMotionChanged(motion);
        });
    tuningWindow_.SetLifeChangedCallback(
        [this](const CharacterLifeRuntimeConfig& life)
        {
            HandleLifeChanged(life);
        });
    tuningWindow_.SetPreviewCallback(
        [this](CharacterExpression expression)
        {
            HandlePreviewExpression(expression);
        });
    tuningWindow_.SetDialogueChangedCallback(
        [this](const DialogueRuntimeConfig& dialogue)
        {
            HandleDialogueChanged(dialogue);
        });
    tuningWindow_.SetProactiveChangedCallback(
        [this](const ProactiveRuntimeConfig& proactive)
        {
            HandleProactiveChanged(proactive);
        });
    tuningWindow_.SetReminderChangedCallback(
        [this](const ReminderRuntimeConfig& reminder)
        {
            HandleReminderChanged(reminder);
        });
    tuningWindow_.SetVoiceChangedCallback(
        [this](const VoiceRuntimeConfig& voice)
        {
            HandleVoiceChanged(voice);
        });
    tuningWindow_.SetRefreshOllamaCallback(
        [this]
        {
            RefreshOllamaModels();
        });
    tuningWindow_.SetRefreshTtsCallback(
        [this]
        {
            RefreshTtsModels();
        });
    tuningWindow_.SetApplyVoiceModelCallback(
        [this]
        {
            ApplyVoiceModel();
        });
    tuningWindow_.SetPreviewVoiceCallback(
        [this]
        {
            ttsCoordinator_.Interrupt();
            ttsCoordinator_.Speak(L"晚上好呀，今天过得怎么样？");
        });
    tuningWindow_.SetResumeRuntimeCallback(
        [this]
        {
            ResumeRuntimeExpression();
        });
    tuningWindow_.SetSaveCallback(
        [this]
        {
            SaveCharacterTuning();
        });
    tuningWindow_.SetReloadCallback(
        [this]
        {
            ReloadCharacterTuning();
        });
    tuningWindow_.SetResetCallback(
        [this]
        {
            ResetCharacterTuning();
        });
    conversationCoordinator_.SetAssistantReplyCompletedCallback(
        [this](std::wstring_view completeReply)
        {
            NotifyMeaningfulInteraction();
            if (!presentationController_.IsDesktopActive())
            {
                replyBubbleWindow_.Show(
                    completeReply,
                    characterWindow_.GetHwnd(),
                    renderer_.GetCharacterClientRectangle());
            }
            ttsCoordinator_.Speak(completeReply);
        });
    conversationCoordinator_.Start(GetCurrentThreadId());
    proactiveCompanionService_.SetCompletionCallback(
        [this](ProactiveGenerationResult result)
        {
            HandleProactiveGenerationCompleted(std::move(result));
        });
    static_cast<void>(
        proactiveCompanionService_.Start(GetCurrentThreadId()));
    ResetProactiveDailyStateIfNeeded();
    modelDiscovery_.Start(GetCurrentThreadId());
    ttsCoordinator_.SetStatusChangedCallback(
        [this](
            TtsRuntimeStatus status,
            const std::filesystem::path& effectiveModel,
            std::wstring_view diagnostic)
        {
            tuningWindow_.SetTtsRuntimeStatus(
                status, effectiveModel, diagnostic);
        });
    ttsCoordinator_.SetVoiceTuning(runtimeConfig_.voice);
    ttsCoordinator_.SetMuted(!runtimeConfig_.voice.enabled);
    ttsCoordinator_.Start(
        GetCurrentThreadId(),
        GetExecutableDirectory(),
        CreateTtsStartOptions(runtimeConfig_.voice));
    tuningWindow_.SetPlaybackCapabilities(
        ttsCoordinator_.GetPlaybackCapabilities());
    RefreshOllamaModels();
    RefreshTtsModels();
    RegisterGlobalHotKeys();

    MessageLoopTimer runtimeTickTimer(RuntimeTickIntervalMilliseconds);
    MessageLoopTimer animationTickTimer(AnimationTickIntervalMilliseconds);
    MessageLoopTimer proactiveTickTimer(ProactiveTickIntervalMilliseconds);
    MessageLoopTimer reminderTickTimer(ReminderTickIntervalMilliseconds);
    RunStartupStage(
        "CharacterWindow::Show",
        [this, showCommand]
        {
            characterWindow_.Show(showCommand);
        });
    RunStartupStage(
        "Desktop presentation initialization",
        [this]
        {
            if (BeginPresentationTransition())
            {
                static_cast<void>(presentationController_.EnterDesktop(characterWindow_));
                CompletePresentationTransition();
            }
        });
    RunStartupStage(
        "TrayIcon::Create",
        [this, instance]
        {
            trayIcon_.Create(
                instance,
                [this](TrayIconCommand command)
                {
                    HandleTrayIconCommand(command);
                });
        });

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

        if (runtimeTickTimer.Matches(message))
        {
            HandleRuntimeTick();
            continue;
        }

        if (animationTickTimer.Matches(message))
        {
            HandleAnimationTick();
            continue;
        }

        if (proactiveTickTimer.Matches(message))
        {
            HandleProactiveTick();
            continue;
        }

        if (reminderTickTimer.Matches(message))
        {
            HandleReminderTick();
            continue;
        }

        if (proactiveCompanionService_.HandleThreadMessage(message))
        {
            continue;
        }

        if (conversationCoordinator_.HandleThreadMessage(message))
        {
            continue;
        }

        if (modelDiscovery_.HandleThreadMessage(message))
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

        if (chatWindow_.PreTranslateMessage(message))
        {
            continue;
        }
        if (tuningWindow_.PreTranslateMessage(message))
        {
            continue;
        }

        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    runtimeTickTimer.Stop();
    animationTickTimer.Stop();
    proactiveTickTimer.Stop();
    reminderTickTimer.Stop();
    trayIcon_.Destroy();
    modelDiscovery_.Shutdown();
    ++interactionEpoch_;
    proactiveCompanionService_.SetCompletionCallback({});
    proactiveCompanionService_.Shutdown();
    ttsCoordinator_.SetStatusChangedCallback({});
    ttsCoordinator_.Shutdown();
    conversationCoordinator_.SetAssistantReplyCompletedCallback({});
    conversationCoordinator_.Shutdown();
    onlineApiUsageWindow_.Destroy();
    chatWindow_.SetSubmitCallback({});
    replyBubbleWindow_.SetClickCallback({});
    replyBubbleWindow_.Destroy();
    tuningWindow_.SetPlacementChangedCallback({});
    tuningWindow_.SetDesktopChangedCallback({});
    tuningWindow_.SetMotionChangedCallback({});
    tuningWindow_.SetLifeChangedCallback({});
    tuningWindow_.SetPreviewCallback({});
    tuningWindow_.SetDialogueChangedCallback({});
    tuningWindow_.SetProactiveChangedCallback({});
    tuningWindow_.SetReminderChangedCallback({});
    tuningWindow_.SetVoiceChangedCallback({});
    tuningWindow_.SetRefreshOllamaCallback({});
    tuningWindow_.SetRefreshTtsCallback({});
    tuningWindow_.SetApplyVoiceModelCallback({});
    tuningWindow_.SetPreviewVoiceCallback({});
    tuningWindow_.SetResumeRuntimeCallback({});
    tuningWindow_.SetSaveCallback({});
    tuningWindow_.SetReloadCallback({});
    tuningWindow_.SetResetCallback({});
    tuningWindow_.Destroy();
    chatWindow_.Destroy();
    characterRuntime_.Shutdown();
    UnregisterGlobalHotKeys();
    characterWindow_.SetResizeCallback({});
    characterWindow_.SetDisplayChangedCallback({});
    characterWindow_.SetPositionChangedCallback({});
    characterWindow_.SetClientHitTestCallback({});
    characterWindow_.SetDoubleClickCallback({});
    characterWindow_.SetKeyDownCallback({});
    presentationController_.Exit(characterWindow_);
    rendererInitialized_ = false;
    sceneRenderer_.Shutdown();
    renderer_.Shutdown();
    characterWindow_.Destroy();

    if (pendingException_)
    {
        std::rethrow_exception(pendingException_);
    }

    return exitCode;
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

    if (hotKeyId == TuningToggleHotKeyId && tuningToggleHotKeyRegistered_)
    {
        tuningWindow_.Toggle();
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
    switch (command)
    {
    case TrayIconCommand::Chat:
        ShowChatComposerForInteraction();
        break;
    case TrayIconCommand::OnlineApiUsage:
        onlineApiUsageWindow_.Show();
        break;
    case TrayIconCommand::Floating:
        ShowFloatingPresentation();
        break;
    case TrayIconCommand::Desktop:
        ShowDesktopPresentation();
        break;
    case TrayIconCommand::Exit:
        characterWindow_.Close();
        break;
    }
}

void CharacterApplication::ShowChatComposerForInteraction() noexcept
{
    NotifyMeaningfulInteraction();
    replyBubbleWindow_.Hide();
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

    const RECT characterClientRectangle = renderer_.GetCharacterClientRectangle();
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
    if (!BeginPresentationTransition())
    {
        return;
    }

    NotifyMeaningfulInteraction();
    const bool restored =
        presentationController_.ForceRestoreFloating(characterWindow_);
    CompletePresentationTransition();
    DesktopPresentationDebugLog::Write(
        restored
            ? L"Floating presentation request completed."
            : L"Floating presentation request could not complete.");
}

void CharacterApplication::ShowDesktopPresentation() noexcept
{
    if (presentationController_.IsDesktopActive())
    {
        return;
    }
    if (!BeginPresentationTransition())
    {
        return;
    }

    NotifyMeaningfulInteraction();
    replyBubbleWindow_.Hide();
    const bool entered =
        presentationController_.EnterDesktop(characterWindow_);
    CompletePresentationTransition();
    DesktopPresentationDebugLog::Write(
        entered
            ? L"Desktop presentation request completed."
            : L"Desktop presentation request could not complete.");
}

void CharacterApplication::TogglePresentation() noexcept
{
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
        replyBubbleWindow_.Hide();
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
    if (!rendererInitialized_)
    {
        return;
    }

    try
    {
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
        RenderCurrentPresentation(CharacterRuntime::Clock::now());
    }
    catch (...)
    {
        HandleCallbackFailure();
    }
}

void CharacterApplication::HandleRuntimeExpressionChanged(CharacterExpression expression)
{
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

void CharacterApplication::HandleDesktopChanged(
    const DesktopRuntimeConfig& desktop) noexcept
{
    runtimeConfig_.desktop = desktop;
    presentationController_.SetDesktopTargetMonitorDevice(
        runtimeConfig_.desktop.targetMonitorDevice);
    if (presentationController_.IsDesktopActive())
    {
        HandleDisplayChanged();
    }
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

void CharacterApplication::HandleDialogueChanged(
    const DialogueRuntimeConfig& dialogue) noexcept
{
    try
    {
        runtimeConfig_.dialogue = dialogue;
        runtimeConfig_.Validate();
        conversationCoordinator_.SetRequestOptions(
            CreateChatRequestOptions(runtimeConfig_.dialogue));
        onlineApiUsageWindow_.SetDialogue(runtimeConfig_.dialogue);
        if (runtimeConfig_.dialogue.provider == ChatProvider::Ollama)
        {
            RefreshOllamaModels();
        }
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
        ++interactionEpoch_;
        DesktopPresentationDebugLog::Write(L"Proactive companion disabled.");
    }
    else if (!wasEnabled && runtimeConfig_.proactive.enabled)
    {
        NotifyMeaningfulInteraction();
        DesktopPresentationDebugLog::Write(L"Proactive companion enabled.");
    }
}

void CharacterApplication::HandleReminderChanged(
    const ReminderRuntimeConfig& reminder) noexcept
{
    runtimeConfig_.reminder = reminder;
}

void CharacterApplication::NotifyMeaningfulInteraction() noexcept
{
    static_cast<void>(conversationCoordinator_.RefreshPresenceNow());
    lastMeaningfulInteraction_ = std::chrono::steady_clock::now();
    ++interactionEpoch_;
}

void CharacterApplication::HandleReturnProactiveTick() noexcept
{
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
    if (!IsProactiveEligible(
            ProactiveTriggerType::ReturnedRecently,
            true))
    {
        lastHandledReturnEventId_ = opportunity.returnEvent.eventId;
        returnProactiveOpportunity_.reset();
        LogReturnProactiveDrop(
            proactiveCompanionService_.IsGenerationInFlight()
                ? L"inflight"
                : L"eligibility");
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
    HandleReturnProactiveTick();
    if (returnProactiveOpportunity_
        || !IsProactiveEligible(ProactiveTriggerType::Idle, true))
    {
        return;
    }
    static_cast<void>(
        TryQueueProactiveGeneration(ProactiveTriggerType::Idle));
}

bool CharacterApplication::TryQueueProactiveGeneration(
    ProactiveTriggerType triggerType,
    std::optional<std::uint64_t> approximateAwayDurationMinutes) noexcept
{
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
        return proactiveCompanionService_.TryGenerate(std::move(request));
    }
    catch (...)
    {
        nextProactiveAttemptNotBefore_ =
            std::chrono::steady_clock::now() + ProactiveFailureBackoff;
        DesktopPresentationDebugLog::Write(
            L"Proactive generation preparation failed.");
        return false;
    }
}

void CharacterApplication::HandleProactiveGenerationCompleted(
    ProactiveGenerationResult result) noexcept
{
    if (!result.text)
    {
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
        return;
    }
    if (result.interactionEpoch != interactionEpoch_
        || !IsProactiveEligible(result.triggerType, false))
    {
        DesktopPresentationDebugLog::Write(
            L"Proactive generation discarded: stale.");
        return;
    }

    try
    {
        const CharacterExpression expression =
            InferAssistantExpression(*result.text);
        characterRuntime_.OnAssistantReplyCompleted(expression);
        replyBubbleWindow_.Show(
            *result.text,
            characterWindow_.GetHwnd(),
            renderer_.GetCharacterClientRectangle());
        if (!replyBubbleWindow_.IsVisible())
        {
            nextProactiveAttemptNotBefore_ =
                std::chrono::steady_clock::now() + ProactiveFailureBackoff;
            DesktopPresentationDebugLog::Write(
                L"Proactive generation discarded because the reply bubble did not show.");
            return;
        }

        static_cast<void>(
            conversationCoordinator_.RecordProactiveAssistantMessage(
                *result.text));
        proactiveCompanionService_.RecordShownMessage(*result.text);
        if (runtimeConfig_.proactive.voiceEnabled)
        {
            ttsCoordinator_.Speak(*result.text);
        }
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
        if (result.triggerType == ProactiveTriggerType::ReturnedRecently)
        {
            DesktopPresentationDebugLog::Write(
                L"Return proactive displayed.");
        }
    }
    catch (...)
    {
        nextProactiveAttemptNotBefore_ =
            std::chrono::steady_clock::now() + ProactiveFailureBackoff;
        DesktopPresentationDebugLog::Write(
            L"Proactive message could not be shown.");
    }
}

void CharacterApplication::HandleReminderTick() noexcept
{
    const std::optional<ReminderItem> reminder =
        conversationCoordinator_.GetDueReminder(
            GetCurrentReminderUtcFileTime());
    if (!reminder
        || !rendererInitialized_
        || presentationTransitionInProgress_
        || replyBubbleWindow_.IsVisible()
        || chatWindow_.IsVisible()
        || conversationCoordinator_.IsSending()
        || !IsUserRecentlyPresent()
        || !WindowsAcceptsCompanionNotifications())
    {
        return;
    }

    const RECT characterRectangle = renderer_.GetCharacterClientRectangle();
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
        replyBubbleWindow_.Show(
            deliveryText,
            characterWindow_.GetHwnd(),
            characterRectangle);
        if (!replyBubbleWindow_.IsVisible())
        {
            return;
        }

        NotifyMeaningfulInteraction();
        if (!conversationCoordinator_.MarkReminderDelivered(reminder->id))
        {
            return;
        }
        static_cast<void>(
            conversationCoordinator_.RecordLocalAssistantMessage(deliveryText));
        if (runtimeConfig_.reminder.voiceEnabled)
        {
            ttsCoordinator_.Speak(deliveryText);
        }
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Reminder could not be displayed; it remains pending.");
    }
}

bool CharacterApplication::IsProactiveEligible(
    ProactiveTriggerType triggerType,
    bool includeAttemptBackoff) noexcept
{
    ResetProactiveDailyStateIfNeeded();
    const ProactiveRuntimeConfig& proactive = runtimeConfig_.proactive;
    const bool isReturnTrigger =
        triggerType == ProactiveTriggerType::ReturnedRecently;
    if (!proactive.enabled
        || (isReturnTrigger && !proactive.returnGreetingEnabled)
        || !rendererInitialized_
        || presentationTransitionInProgress_
        || presentationController_.IsDesktopActive()
        || chatWindow_.IsVisible()
        || conversationCoordinator_.IsSending()
        || (isReturnTrigger
            && (replyBubbleWindow_.IsVisible()
                || tuningWindow_.IsVisible()))
        || (includeAttemptBackoff
            && proactiveCompanionService_.IsGenerationInFlight()))
    {
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    if ((includeAttemptBackoff && now < nextProactiveAttemptNotBefore_)
        || (!isReturnTrigger
            && now - lastMeaningfulInteraction_
                < std::chrono::minutes(proactive.idleMinutes)))
    {
        return false;
    }
    if (IsQuietHour(proactive))
    {
        return false;
    }
    if (proactiveState_.dailyCount >= proactive.maxPerDay
        || !IsUserRecentlyPresent()
        || !WindowsAcceptsCompanionNotifications())
    {
        return false;
    }

    if (proactiveState_.lastShownFileTime != 0)
    {
        const std::uint64_t nowFileTime = GetCurrentUtcFileTime();
        const std::uint64_t requiredTicks =
            static_cast<std::uint64_t>(proactive.cooldownMinutes)
            * FileTimeTicksPerMinute;
        if (nowFileTime <= proactiveState_.lastShownFileTime
            || nowFileTime - proactiveState_.lastShownFileTime < requiredTicks)
        {
            return false;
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
    runtimeConfig_.voice = voice;
    runtimeConfig_.Validate();
    ttsCoordinator_.SetVoiceTuning(runtimeConfig_.voice);
    ttsCoordinator_.SetMuted(!runtimeConfig_.voice.enabled);
}

void CharacterApplication::RefreshOllamaModels() noexcept
{
    if (runtimeConfig_.dialogue.provider != ChatProvider::Ollama)
    {
        return;
    }
    modelDiscovery_.RefreshOllama(
        runtimeConfig_.dialogue.ollama.endpoint,
        [this](std::vector<std::wstring> models, std::wstring error)
        {
            tuningWindow_.SetOllamaModels(models, error);
        });
}

void CharacterApplication::RefreshTtsModels() noexcept
{
    modelDiscovery_.RefreshTts(
        runtimeConfig_.voice.modelsRoot,
        [this](std::vector<SupportedTtsModel> models, std::wstring error)
        {
            tuningWindow_.SetTtsModels(models, error);
        });
}

void CharacterApplication::ApplyVoiceModel() noexcept
{
    try
    {
        const VoiceRuntimeConfig& voice = runtimeConfig_.voice;
        if (!TtsModelRegistry::IsSupported(voice.modelDir))
        {
            tuningWindow_.SetTtsValidationError(
                L"所选模型不在支持列表中。");
            return;
        }
        const TtsModelKind modelKind =
            TtsModelRegistry::GetModelKind(voice.modelDir);
        const bool isBaseVoiceClone =
            modelKind == TtsModelKind::BaseVoiceClone;
        if (!std::filesystem::is_directory(voice.benchmarkDir)
            || (isBaseVoiceClone
                && !std::filesystem::is_regular_file(
                    voice.voiceProfile.referenceWav)))
        {
            tuningWindow_.SetTtsValidationError(
                isBaseVoiceClone
                    ? L"基准目录或音色参考 WAV 文件不存在。"
                    : L"基准目录不存在。");
            return;
        }
        if (!ttsCoordinator_.ApplyVoiceModel(CreateTtsStartOptions(voice)))
        {
            tuningWindow_.SetTtsValidationError(
                L"语音模型切换正在进行，或参数无效。");
        }
    }
    catch (...)
    {
        tuningWindow_.SetTtsValidationError(
            L"语音模型校验失败。");
    }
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

void CharacterApplication::SaveCharacterTuning() noexcept
{
    static_cast<void>(RuntimeTuningStore::Save(runtimeConfigPath_, runtimeConfig_));
}

void CharacterApplication::ReloadCharacterTuning() noexcept
{
    const ProactiveRuntimeConfig previousProactive = runtimeConfig_.proactive;
    runtimeConfig_ = RuntimeTuningStore::Load(
        runtimeConfigPath_,
        legacyCharacterConfigPath_,
        AIFriendsRuntimeConfig::StartupDefaults());
    const ProactiveRuntimeConfig loadedProactive = runtimeConfig_.proactive;
    runtimeConfig_.proactive = previousProactive;
    HandleProactiveChanged(loadedProactive);
    presentationController_.SetDesktopTargetMonitorDevice(
        runtimeConfig_.desktop.targetMonitorDevice);
    tuningWindow_.SetConfig(runtimeConfig_);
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
    const ProactiveRuntimeConfig previousProactive = runtimeConfig_.proactive;
    runtimeConfig_ = AIFriendsRuntimeConfig::BuiltInDefaults();
    const ProactiveRuntimeConfig defaultProactive = runtimeConfig_.proactive;
    runtimeConfig_.proactive = previousProactive;
    HandleProactiveChanged(defaultProactive);
    presentationController_.SetDesktopTargetMonitorDevice(
        runtimeConfig_.desktop.targetMonitorDevice);
    tuningWindow_.SetConfig(runtimeConfig_);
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
    if (TtsModelRegistry::GetModelKind(voice.modelDir)
        == TtsModelKind::CustomVoice)
    {
        return TtsWorkerStartOptions{
            voice.modelDir,
            voice.benchmarkDir,
            {},
            {}};
    }
    return TtsWorkerStartOptions{
        voice.modelDir,
        voice.benchmarkDir,
        voice.voiceProfile.referenceWav,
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
        renderer_.Resize(widthPx, heightPx);
        RenderCurrentPresentation();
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
    if (presentationController_.IsDesktopActive())
    {
        replyBubbleWindow_.Hide();
    }
    else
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
    const CharacterActivityState activityState = characterRuntime_.GetActivityState();
    const CharacterRuntime::Clock::duration activityElapsed =
        characterRuntime_.GetActivityElapsed(now);
    const CharacterMotionTransform baseMotionTransform = CharacterMotion::Sample(
        activityState,
        activityElapsed,
        runtimeConfig_.motion);
    const CharacterMotionTransform lifeMotionTransform = characterLifeAnimator_.Sample(
        now,
        activityState,
        activityElapsed,
        runtimeConfig_.motion.reacting.durationSeconds,
        runtimeConfig_.life);
    const CharacterMotionTransform motionTransform = CharacterMotion::Sanitize({
        baseMotionTransform.horizontalOffsetRatio
            + lifeMotionTransform.horizontalOffsetRatio,
        baseMotionTransform.verticalOffsetRatio
            + lifeMotionTransform.verticalOffsetRatio,
        baseMotionTransform.scaleMultiplier
            * lifeMotionTransform.scaleMultiplier});
    const bool isDesktopActive = presentationController_.IsDesktopActive();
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
        const std::filesystem::path executableDirectory = GetExecutableDirectory();
        renderer_.LoadCharacterAssets(characterDefinition_, executableDirectory);
        renderer_.SetExpression(
            previewExpressionOverride_.value_or(characterRuntime_.GetExpression()));
        sceneRenderer_.LoadAssets(executableDirectory);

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
