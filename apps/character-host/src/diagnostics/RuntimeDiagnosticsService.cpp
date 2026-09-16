#include "diagnostics/RuntimeDiagnosticsService.h"

#include "Version.h"
#include "chat/DialogueCredentialStore.h"
#include "platform/windows/AutoStartup.h"
#include "practice/LanguagePracticeSession.h"
#include "PracticeAsrApi.h"

#include <array>
#include <string_view>
#include <stdexcept>
#include <utility>

namespace
{
using Severity = DiagnosticSeverity;
enum class PathStatus { Available, Missing, Unavailable };

bool IsMissing(DWORD error) noexcept
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

PathStatus InspectFile(const std::filesystem::path& path) noexcept
{
    if (path.empty()) return PathStatus::Unavailable;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return IsMissing(GetLastError()) ? PathStatus::Missing : PathStatus::Unavailable;
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return PathStatus::Unavailable;
    // OPEN_EXISTING only: check read access without reading a byte of user content.
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return PathStatus::Unavailable;
    CloseHandle(file);
    return PathStatus::Available;
}

PathStatus InspectDirectory(const std::filesystem::path& path, bool userData)
{
    if (path.empty() || !path.is_absolute()) return PathStatus::Unavailable;
    auto candidate = path;
    bool missing = false;
    while (!candidate.empty())
    {
        const DWORD attributes = GetFileAttributesW(candidate.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES)
        {
            if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) return PathStatus::Unavailable;
            // These are access rights on an existing directory, not a create/write operation.
            const DWORD access = FILE_LIST_DIRECTORY
                | (userData ? FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY : 0);
            const HANDLE directory = CreateFileW(candidate.c_str(), access,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (directory == INVALID_HANDLE_VALUE) return PathStatus::Unavailable;
            CloseHandle(directory);
            return missing ? PathStatus::Missing : PathStatus::Available;
        }
        if (!IsMissing(GetLastError())) return PathStatus::Unavailable;
        missing = true;
        const auto parent = candidate.parent_path();
        if (parent == candidate) break;
        candidate = parent;
    }
    return PathStatus::Unavailable;
}

DiagnosticItem StoreItem(const char* id, const wchar_t* name,
    StoreLoadStatus load, const std::filesystem::path& path)
{
    DiagnosticItem item{id, name, Severity::Normal, L"存储状态正常", {}};
    const auto file = InspectFile(path);
    if (file == PathStatus::Unavailable)
    {
        item.severity = Severity::Warning;
        item.summary = L"当前无法访问存储文件";
        item.detail = L"请检查用户数据目录是否可访问。";
    }
    else if (load == StoreLoadStatus::Error)
    {
        item.severity = Severity::Warning;
        item.summary = L"上次加载失败";
        item.detail = L"存储模块未能读取文件，可能是格式损坏或访问失败；诊断不会重新加载或修复。";
    }
    else if (file == PathStatus::Missing)
    {
        item.summary = L"尚无存储文件，可以正常使用";
    }
    else if (load == StoreLoadStatus::NotLoaded)
    {
        item.severity = Severity::Warning;
        item.summary = L"文件可访问，运行模块尚未加载此文件";
    }
    else if (load == StoreLoadStatus::Missing)
    {
        item.detail = L"启动时尚无记录，当前文件可访问；未重新读取内容。";
    }
    else
    {
        item.detail = L"上次加载成功，当前文件可访问；未重新读取内容。";
    }
    return item;
}

std::wstring TtsReason(std::wstring_view diagnostic)
{
    // Only known fixed messages are mapped; arbitrary worker text is never displayed.
    if (diagnostic == L"TTS Python executable is unavailable.")
        return L"未找到本地语音运行环境。";
    if (diagnostic == L"TTS model directory is unavailable.")
        return L"未找到本地语音模型。";
    if (diagnostic == L"TTS worker directory is unavailable."
        || diagnostic == L"TTS worker script is unavailable.")
        return L"本地语音服务文件缺失。";
    if (diagnostic == L"TTS voice reference WAV is unavailable.")
        return L"参考语音文件不可用。";
    if (diagnostic == L"TTS benchmark directory is unavailable.")
        return L"语音所需的辅助资源目录不可用。";
    return L"语音服务启动或运行失败，文字聊天仍可使用。";
}

PathStatus InspectSpeechFile(const std::filesystem::path& path, std::uint64_t& bytes) noexcept
{
    bytes = 0;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return IsMissing(GetLastError()) ? PathStatus::Missing : PathStatus::Unavailable;
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) return PathStatus::Unavailable;
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return PathStatus::Unavailable;
    LARGE_INTEGER size{};
    const bool readableSize = GetFileSizeEx(file, &size) != FALSE && size.QuadPart >= 0;
    CloseHandle(file);
    if (!readableSize) return PathStatus::Unavailable;
    bytes = static_cast<std::uint64_t>(size.QuadPart);
    return PathStatus::Available;
}

std::wstring SpeechPathText(const std::filesystem::path& path)
{
    // Visible only in the live diagnostics UI, never in the frozen support ZIP.
    auto text = path.wstring();
    if (text.size() > 2048) text = text.substr(0, 2048) + L"…（路径过长，显示已截断）";
    return text;
}

DiagnosticItem SpeechFileItem(const char* id, const wchar_t* name,
    const std::filesystem::path& path, std::optional<std::uint64_t> expectedBytes,
    const PracticeSpeechDiagnostics& observed)
{
    DiagnosticItem item{id, name, Severity::Normal, {}, L"位置：" + SpeechPathText(path)};
    std::uint64_t bytes = 0;
    const auto state = InspectSpeechFile(path, bytes);
    if (state == PathStatus::Missing)
    {
        item.severity = Severity::Warning;
        item.summary = L"文件缺失，语音识别尚未准备好";
        item.detail += L"\r\n请按上方路径放置该文件，再重新运行诊断。键盘练习仍可使用。";
    }
    else if (state == PathStatus::Unavailable)
    {
        item.severity = Severity::Warning;
        item.summary = L"文件不可访问";
        item.detail += L"\r\n请确认该位置是可读文件，并检查权限或占用；键盘练习仍可使用。";
    }
    else if (bytes == 0 || (expectedBytes && bytes != *expectedBytes))
    {
        item.severity = Severity::Warning;
        item.summary = L"文件大小不符，可能尚未下载完整";
        item.detail += L"\r\n当前大小：" + std::to_wstring(bytes) + L" 字节。";
        if (expectedBytes) item.detail += L"固定文件应为 " + std::to_wstring(*expectedBytes) + L" 字节。";
    }
    else
    {
        item.summary = expectedBytes ? L"文件可读，大小符合固定模型" : L"识别模块文件可读";
        item.detail += L"\r\n文件大小：" + std::to_wstring(bytes) + L" 字节。";
    }

    if (expectedBytes)
    {
        item.detail += L"\r\n本次仅检查文件信息，未读取模型内容或计算 SHA-256。实际开始语音练习时会校验并加载。";
        if (observed.runtimeLoaded)
            item.detail += L"\r\n当前进程已有通过校验的模型副本；本次未重新验证磁盘文件是否与该副本一致。";
    }
    else
    {
        const std::wstring engine(PracticeAsr::EngineVersion,
            PracticeAsr::EngineVersion + sizeof(PracticeAsr::EngineVersion) - 1);
        item.detail += L"\r\n要求 whisper.cpp " + engine + L" / 桥接接口 v" + std::to_wstring(PracticeAsr::ApiVersion) + L"。";
        item.detail += observed.apiVerified ? L"本进程已实际验证桥接接口。" : L"桥接接口尚未实际加载验证。";
        item.detail += observed.runtimeLoaded ? L"当前已加载的引擎通过版本核对。" : L"引擎版本尚未完成实际加载核对。";
        if (observed.lastError == PracticeInputError::VersionMismatch)
        {
            item.severity = Severity::Warning;
            item.detail += L"\r\n最近一次加载报告版本不匹配，请使用固定源码生成配套 DLL 后重试。";
        }
        item.detail += L"\r\n本次诊断不加载 DLL；文件可读不代表模块已就绪。";
    }
    return item;
}

DiagnosticItem SpeechRuntimeItem(const LanguagePracticeSession* practice)
{
    DiagnosticItem item{"asr_runtime", L"语音识别运行状态", Severity::Warning,
        L"尚未取得语音识别状态", L"此项只读取已观察到的状态，不会开启麦克风、加载模型或执行识别。"};
    if (!practice) return item;
    const auto observed = practice->GetSpeechDiagnostics();
    item.severity = Severity::Normal;
    item.detail += observed.runtimeLoaded ? L"\r\n模型：当前已加载。" : L"\r\n模型：当前未加载。";
    item.detail += !practice->Active() ? L"练习尚未开始或已结束。" : practice->Paused() ? L"练习已暂停。" : L"练习进行中。";
    item.detail += practice->Keyboard() ? L"\r\n输入方式：键盘。" : L"\r\n输入方式：语音。";
    item.detail += practice->Microphone() ? L"麦克风选项：开启（不等于正在收音）。" : L"麦克风选项：关闭。";
    item.detail += practice->ReadAloud() ? L"朗读选项：开启。" : L"朗读选项：关闭。";
    if (observed.captureCloseFailed)
    {
        item.severity = Severity::Error;
        item.summary = L"驱动未确认麦克风已关闭";
        item.detail += L"\r\n" + PracticeSpeechInput::Describe(PracticeInputError::CaptureStopFailed);
    }
    else if (observed.lastError != PracticeInputError::None)
    {
        item.severity = Severity::Warning;
        item.summary = L"最近一次语音输入未完成，等待明确重试";
        item.detail += L"\r\n最近一次尝试：" + PracticeSpeechInput::Describe(observed.lastError)
            + L"\r\n准备好文件或设备后，在练习中关闭再开启麦克风；重新诊断只更新检查结果，不会重试识别。";
    }
    else
    {
        switch (observed.phase)
        {
        case PracticeInputPhase::Loading:
            item.summary = L"练习正在校验并加载本地识别模型"; break;
        case PracticeInputPhase::Opening:
            item.summary = L"练习正在尝试打开麦克风，尚未确认开始收音"; break;
        case PracticeInputPhase::Listening:
            item.summary = L"设备已打开，当前正在收音"; break;
        case PracticeInputPhase::Hearing:
            item.summary = L"当前正在收音，Silero 已检测到语音"; break;
        case PracticeInputPhase::Transcribing:
            item.summary = L"正在转写上一段原话，当前已停止收音"; break;
        case PracticeInputPhase::Fault:
            item.severity = Severity::Warning;
            item.summary = L"语音输入出现故障，请查看练习提示"; break;
        case PracticeInputPhase::Idle:
            item.summary = practice->Paused() ? L"练习已暂停，当前未收音"
                : practice->Keyboard() ? L"键盘输入中，自动收音已暂停"
                : !practice->Microphone() ? L"麦克风已关闭"
                : observed.runtimeLoaded ? L"识别模型已加载，当前未收音"
                : L"识别模型尚未加载，当前未收音";
            break;
        }
    }
    item.detail += L"\r\n文件就绪、模型加载成功及一次转写均不代表识别准确率、连续对话或防回录已通过实机验收。";
    return item;
}
}

const wchar_t* RuntimeDiagnosticsService::GetItemName(std::size_t index) noexcept
{
    static constexpr std::array<const wchar_t*, ItemCount> names{
        L"应用运行", L"运行配置", L"启动恢复", L"程序资源", L"用户数据目录",
        L"聊天服务", L"Ollama", L"本地语音", L"最近对话", L"长期记忆",
        L"提醒存储", L"角色显示", L"开机启动", L"语音识别模块",
        L"语音转写模型", L"Silero 语音检测模型", L"语音识别运行状态"};
    return index < names.size() ? names[index] : L"系统诊断";
}

DiagnosticsRun RuntimeDiagnosticsService::Collect(const RuntimeDiagnosticsContext& context)
{
    DiagnosticsRun result;
    for (std::size_t index = 0; index < ItemCount; ++index)
    {
        auto item = CollectItem(context, index);
        result.snapshot.version = std::move(item.snapshot.version);
        result.snapshot.items.push_back(std::move(item.snapshot.items.front()));
        if (item.ollamaEndpoint) result.ollamaEndpoint = std::move(item.ollamaEndpoint);
    }
    Summarize(result.snapshot);
    return result;
}

DiagnosticsRun RuntimeDiagnosticsService::CollectItem(
    const RuntimeDiagnosticsContext& context, std::size_t itemIndex)
{
    DiagnosticsRun run;
    auto& snapshot = run.snapshot;
    const std::string_view version = AIFRIENDS_VERSION_STRING;
    snapshot.version = L"AI Friends Next " + std::wstring(version.begin(), version.end());
    auto& items = snapshot.items;
    const bool healthy = context.recovery
        && context.recovery->GetCurrentState().phase == StartupPhase::Healthy;
    switch (itemIndex)
    {
    case 0:
    {
        items.push_back({"application", L"应用运行状态", Severity::Normal,
            L"应用运行正常",
            healthy ? L"启动状态正常。" : L"尚未确认启动状态，请查看启动恢复项。"});
        break;
    }
    case 1:
    {
        DiagnosticItem config{"config", L"运行配置", Severity::Normal, L"运行配置读取正常", {}};
        switch (context.configRecovery.action)
        {
        case RuntimeConfigRecoveryAction::InMemorySafeFallback:
            config.severity = Severity::Error;
            config.summary = L"当前正在使用内存备用配置";
            config.detail = context.configRecovery.originalStatus == RuntimeTuningLoadStatus::UnsupportedFutureSchema
                ? L"配置来自更新版本，当前版本无法使用；原文件已保留。"
                : L"配置读取或恢复保存失败，当前无法正常保存设置。";
            break;
        case RuntimeConfigRecoveryAction::RestoredLastKnownGood:
            config.severity = Severity::Warning;
            config.summary = L"发现配置损坏，已从上次可用配置恢复";
            break;
        case RuntimeConfigRecoveryAction::PersistedSafeFallback:
        case RuntimeConfigRecoveryAction::PersistedUserSafeSettings:
            config.severity = Severity::Warning;
            config.summary = L"本次启动已恢复为安全设置";
            break;
        case RuntimeConfigRecoveryAction::UseFreshDefaults:
            config.summary = L"使用初始默认配置";
            break;
        case RuntimeConfigRecoveryAction::UsePrimary:
            break;
        }
        items.push_back(std::move(config));
        break;
    }
    case 2:
    {
        DiagnosticItem recovery{"recovery", L"启动恢复", Severity::Normal, L"上次正常退出", {}};
        if (!context.recovery || !context.recovery->IsTrackingEnabled())
        {
            recovery.severity = Severity::Warning;
            recovery.summary = L"启动恢复状态跟踪当前不可用";
            recovery.detail = L"应用仍可使用，但无法可靠记录启动与退出状态。";
        }
        else
        {
            const auto& begin = context.recovery->GetBeginResult();
            if (begin.recoveryRequired)
            {
                recovery.severity = healthy ? Severity::Warning : Severity::Error;
                recovery.summary = healthy ? L"近期连续启动失败，本次已成功启动" : L"当前存在连续启动失败状态";
            }
            else if (begin.previousStateStatus == StartupStateLoadStatus::Corrupt
                || begin.previousStateStatus == StartupStateLoadStatus::IoFailure)
            {
                recovery.severity = Severity::Warning;
                recovery.summary = L"上次启动记录损坏或无法读取";
            }
            else if (begin.previousRuntimeExitWasUnclean || begin.previousPhase == StartupPhase::Starting)
            {
                recovery.severity = Severity::Warning;
                recovery.summary = L"上次运行异常结束";
            }
            else if (begin.previousStateStatus == StartupStateLoadStatus::Missing)
                recovery.summary = L"尚无上次启动记录，本次运行正常";
        }
        items.push_back(std::move(recovery));
        break;
    }
    case 3:
    {
        DiagnosticItem assets{"assets", L"程序资源", Severity::Normal, L"当前角色关键资源可用", {}};
        bool resourcesAvailable = InspectDirectory(context.paths.installRoot, false) == PathStatus::Available;
        // The definition's required expression images only; no directory/image-tree scan.
        for (const auto& asset : context.character.GetExpressionAssets())
            resourcesAvailable = InspectFile(context.paths.installRoot / asset.relativePath)
                == PathStatus::Available && resourcesAvailable;
        if (!resourcesAvailable)
        {
            assets.severity = Severity::Error;
            assets.summary = L"安装目录或必需角色资源缺失、无法访问";
            assets.detail = L"请检查程序文件是否完整。";
        }
        else if (context.presentation.IsDesktopActive())
        {
            const bool sceneAvailable = context.scene.IsBackgroundLoaded() && context.scene.IsForegroundLoaded()
                && InspectFile(context.paths.installRoot / L"assets/scenes/companion_space_v1/background.png") == PathStatus::Available
                && InspectFile(context.paths.installRoot / L"assets/scenes/companion_space_v1/foreground.png") == PathStatus::Available;
            if (!sceneAvailable)
            {
                assets.severity = Severity::Warning;
                assets.summary = L"角色资源正常，部分桌面场景资源不可用";
                assets.detail = L"当前使用已有简化场景显示，角色仍可使用。";
            }
        }
        items.push_back(std::move(assets));
        break;
    }
    case 4:
    {
        DiagnosticItem data{"data", L"用户数据目录", Severity::Normal, L"用户数据目录可正常访问", {}};
        const std::array directories{
            std::pair{L"用户数据根目录", context.data.rootDirectory},
            std::pair{L"配置目录", context.data.configDirectory},
            std::pair{L"记录目录", context.data.dataDirectory},
            std::pair{L"恢复数据目录", context.data.recoveryDirectory},
            std::pair{L"日志目录", context.data.logsDirectory}};
        for (const auto& [name, path] : directories)
        {
            const auto state = InspectDirectory(path, true);
            if (state == PathStatus::Unavailable)
            {
                data.severity = Severity::Error;
                if (!data.detail.empty()) data.detail += L"\r\n";
                data.detail += std::wstring(name) + L"无法访问或缺少所需权限";
            }
        }
        if (data.severity == Severity::Error) data.summary = L"部分用户数据目录不可用";
        items.push_back(std::move(data));
        break;
    }
    case 5:
    {
        const auto options = context.conversation.GetRequestOptions();
        const bool deepSeek = options.provider == ChatProvider::DeepSeek;
        DiagnosticItem chat{"chat", L"Chat Provider", Severity::Normal,
            deepSeek ? L"当前使用 DeepSeek" : L"当前使用 Ollama", {}};
        if (deepSeek)
        {
            const bool configured = DialogueCredentialStore::HasDeepSeekApiKey();
            chat.severity = configured ? Severity::Normal : Severity::Error;
            chat.detail = configured ? L"API Key 已配置；未验证服务端有效性。"
                                     : L"尚未配置 API Key，请在高级设置中配置。";
        }
        else
        {
            const bool configured = !options.endpointUrl.empty() && !options.model.empty();
            chat.severity = configured ? Severity::Normal : Severity::Error;
            chat.detail = configured ? L"本地聊天配置已提供；服务可达性见 Ollama 项。"
                                     : L"本地聊天地址或模型尚未配置。";
        }
        items.push_back(std::move(chat));
        break;
    }
    case 6:
    {
        const auto options = context.conversation.GetRequestOptions();
        const bool deepSeek = options.provider == ChatProvider::DeepSeek;
        items.push_back({"ollama", L"Ollama", Severity::Normal,
            deepSeek ? L"当前未使用" : L"正在检查本地服务", {}});
        if (!deepSeek) run.ollamaEndpoint = options.endpointUrl;
        break;
    }
    case 7:
    {
        DiagnosticItem voice{"tts", L"本地语音 / TTS", Severity::Warning, L"本地语音当前不可用", {}};
        if (!context.config.voice.enabled) voice.summary = L"本地语音已关闭";
        else if (context.tts.GetRuntimeStatus() == TtsRuntimeStatus::Ready)
        {
            voice.severity = context.tts.IsMuted() ? Severity::Warning : Severity::Normal;
            voice.summary = context.tts.IsMuted() ? L"语音服务已就绪，当前已静音" : L"语音服务已就绪";
        }
        else if (context.tts.GetRuntimeStatus() == TtsRuntimeStatus::Loading)
            voice.summary = L"语音服务正在加载，请稍后重新诊断";
        else if (context.tts.GetRuntimeStatus() == TtsRuntimeStatus::Error)
            voice.detail = TtsReason(context.tts.GetRuntimeDiagnostic());
        else voice.detail = L"语音服务尚未启动，文字聊天仍可使用。";
        items.push_back(std::move(voice));
        break;
    }
    case 8:
    {
        items.push_back(StoreItem("history", L"M1 最近对话", context.conversation.GetHistoryLoadStatus(), context.data.conversationHistoryPath));
        break;
    }
    case 9:
    {
        items.push_back(StoreItem("memory", L"M2 长期记忆", context.conversation.GetMemoryLoadStatus(), context.data.longTermMemoryPath));
        break;
    }
    case 10:
    {
        items.push_back(StoreItem("reminder", L"Reminder 提醒", context.conversation.GetReminderLoadStatus(), context.data.remindersPath));
        break;
    }
    case 11:
    {
        items.push_back({"presentation", L"Presentation 显示", context.presentationReady ? Severity::Normal : Severity::Error,
            context.presentationReady ? L"角色显示正常" : L"角色显示当前不可用",
            context.presentation.GetMode() == CharacterPresentationMode::Desktop ? L"当前模式：桌面" : L"当前模式：浮窗"});
        break;
    }
    case 12:
    {
        const auto startup = AutoStartup::ReadStatus(context.paths.executablePath);
        const bool matches = startup.readable && (context.config.startup.enabled
            ? startup.entryExists && startup.matchesExecutable : !startup.entryExists);
        DiagnosticItem autoStartup{"startup", L"开机启动", matches ? Severity::Normal : Severity::Warning,
            matches ? L"设置与 Windows 启动项一致" : L"设置与 Windows 启动项不一致", {}};
        if (!startup.readable) autoStartup.summary = L"无法读取 Windows 启动项";
        else if (!matches)
            autoStartup.detail = context.config.startup.enabled
                ? (startup.entryExists ? L"启动项未指向当前程序。" : L"设置要求开机启动，但 Windows 启动项不存在。")
                : L"设置已关闭开机启动，但 Windows 启动项仍存在。";
        else autoStartup.detail = context.config.startup.enabled ? L"已启用开机启动。" : L"未启用开机启动。";
        items.push_back(std::move(autoStartup));
        break;
    }
    case 13:
    case 14:
    case 15:
    {
        // Same executable-relative locations and fixed filenames as the loader.
        const auto root = context.paths.executablePath.parent_path() / PracticeAsr::RuntimeDirectory;
        const auto observed = context.practice ? context.practice->GetSpeechDiagnostics() : PracticeSpeechDiagnostics{};
        if (itemIndex == 13)
            items.push_back(SpeechFileItem("asr_module", GetItemName(itemIndex), root / PracticeAsr::RuntimeName,
                std::nullopt, observed));
        else if (itemIndex == 14)
            items.push_back(SpeechFileItem("asr_model", GetItemName(itemIndex),
                root / PracticeAsr::ModelsDirectory / PracticeAsr::ModelName, PracticeAsr::ModelBytes, observed));
        else
            items.push_back(SpeechFileItem("asr_vad", GetItemName(itemIndex),
                root / PracticeAsr::ModelsDirectory / PracticeAsr::VadName, PracticeAsr::VadBytes, observed));
        break;
    }
    case 16:
        items.push_back(SpeechRuntimeItem(context.practice));
        break;
    default:
        throw std::out_of_range("Unknown diagnostic item.");
    }
    items.front().name = GetItemName(itemIndex);
    Summarize(snapshot);
    return run;
}

void RuntimeDiagnosticsService::CompleteOllama(DiagnosticsSnapshot& snapshot, LocalEndpointStatus status)
{
    for (auto& item : snapshot.items)
    {
        if (item.id != "ollama") continue;
        item.severity = Severity::Error;
        item.summary = L"无法连接本地 Ollama 服务";
        item.detail = L"服务可能尚未启动、地址或端口不正确，或未在短时间内响应。";
        if (status == LocalEndpointStatus::Reachable)
        {
            item.severity = Severity::Normal;
            item.summary = L"本地服务可以访问";
            item.detail = L"仅检查服务响应，未验证模型可用性，未执行推理。";
        }
        else if (status == LocalEndpointStatus::Unsupported)
        {
            item.severity = Severity::Warning;
            item.summary = L"当前地址不在本机诊断支持范围，未执行连接检查";
            item.detail = L"仅检查 localhost、127.0.0.1 或 ::1 的服务根地址或 /api/chat。";
        }
        else if (status == LocalEndpointStatus::Invalid)
        {
            item.summary = L"当前 Ollama 地址不适用于本地检查";
            item.detail = L"请检查地址格式；支持本机 HTTP/HTTPS 服务根地址或 /api/chat。";
        }
        break;
    }
    Summarize(snapshot);
}

void RuntimeDiagnosticsService::Summarize(DiagnosticsSnapshot& snapshot)
{
    std::size_t warnings = 0;
    std::size_t errors = 0;
    for (const auto& item : snapshot.items)
    {
        if (item.severity == Severity::Error) ++errors;
        else if (item.severity == Severity::Warning) ++warnings;
    }
    snapshot.overallStatus = errors ? Severity::Error : warnings ? Severity::Warning : Severity::Normal;
    snapshot.conclusion = errors ? L"发现 " + std::to_wstring(errors) + L" 项错误"
        : warnings ? L"发现 " + std::to_wstring(warnings) + L" 项需要注意" : L"全部正常";
    if (errors && warnings) snapshot.conclusion += L"，另有 " + std::to_wstring(warnings) + L" 项需要注意";
}
