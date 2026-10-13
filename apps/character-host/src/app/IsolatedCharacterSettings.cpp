#include "app/CharacterApplication.h"
#include "renderer/IsolatedDisplayCapture.h"
#include "platform/windows/ProcessIsolationPolicy.h"
#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace
{
std::string Quote(std::wstring_view value) { std::string result; MemoryJson::AppendEscapedString(result, value); return result; }
std::string Quote(std::string_view value) { std::string result; MemoryJson::AppendEscapedString(result, value); return result; }
struct DirectoryPin final
{
    HANDLE handle = INVALID_HANDLE_VALUE;
    explicit DirectoryPin(const std::filesystem::path& directory)
    {
        handle = CreateFileW(directory.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        if (handle == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle, &info)
            || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); handle = INVALID_HANDLE_VALUE;
          throw std::runtime_error("Private log directory is unavailable."); }
    }
    ~DirectoryPin() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
};
void CreateText(const std::filesystem::path& path, std::string_view text)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Private receipt already exists or cannot be created.");
    DWORD written = 0;
    const bool good = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr)
        && written == text.size() && FlushFileBuffers(file);
    CloseHandle(file); if (!good) throw std::runtime_error("Private receipt cannot be written.");
}
bool CharacterField(std::string_view key)
{
    return key.starts_with("character.") || key.starts_with("motion.") || key.starts_with("life.")
        || key.starts_with("roam.") || key.starts_with("companionRoutine.");
}
}

void CharacterApplication::InitializeIsolatedCharacterSettings()
{
    if (!isolatedCharacterSession_ || !aifriends::platform::IsProcessIsolated())
        throw std::runtime_error("Private settings require process isolation.");
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) throw std::runtime_error("Private session ID unavailable.");
    wchar_t buffer[40]{}; StringFromGUID2(guid, buffer, 40);
    isolatedCharacterInstanceKey_ = L"character-";
    for (wchar_t c : std::wstring_view(buffer))
        if (c != L'{' && c != L'}' && c != L'-') isolatedCharacterInstanceKey_ += static_cast<wchar_t>(towlower(c));
    isolatedCharacterSavedConfig_ = runtimeConfig_;
    DirectoryPin pin(appDataLayout_.logsDirectory);
    CreateText(appDataLayout_.logsDirectory / (L"character-session-" + isolatedCharacterInstanceKey_.substr(10) + L".json"),
        "{\"instanceKey\":" + Quote(isolatedCharacterInstanceKey_)
        + ",\"hostProcessId\":" + std::to_string(GetCurrentProcessId())
        + ",\"dataRoot\":" + Quote(appDataLayout_.rootDirectory.wstring())
        + ",\"experienceHub\":" + (isolatedCompanionHub_ ? "true" : "false")
        + ",\"persistent\":true,\"networkEnabled\":false,\"voiceEnabled\":false,\"ordinaryUserNamespace\":false}");
}

std::string CharacterApplication::HandleIsolatedCharacterSettingsCommand(
    std::string_view method, const MemoryJson::Value& parameters)
{
    if (!isolatedCharacterSession_ || !aifriends::platform::IsProcessIsolated())
        throw std::runtime_error("Private character session is required.");
    const bool canSave = runtimeConfigWritesAllowed_
        && runtimeConfig_.schemaVersion == AIFriendsRuntimeConfig::CurrentSchemaVersion;
    if (method == "character.end-session") return "{\"hostWillExit\":true,\"success\":true}";
    if (method == "character.open-settings") { OpenControlCenter(L"character"); return "{\"opened\":true}"; }
    if (method == "character.open-hub")
    {
        if (!isolatedCompanionHub_) throw std::invalid_argument("This session has no experience hub.");
        if (floatingMenuWindow_.IsVisible()) floatingMenuWindow_.Hide();
        ToggleFloatingMenu();
        return floatingMenuWindow_.IsVisible() ? "{\"opened\":true}" : "{\"opened\":false}";
    }
    if (method == "character.open-interactions")
    {
        if (floatingMenuWindow_.IsVisible()) floatingMenuWindow_.Hide();
        ToggleFloatingMenu();
        floatingMenuWindow_.ShowInteractions();
        return floatingMenuWindow_.IsVisible() ? "{\"opened\":true}" : "{\"opened\":false}";
    }
    if (method == "character.capture")
    {
        const auto* name = parameters.FindMember("name");
        if (!parameters.HasExactlyMembers({"name"}) || name->type != MemoryJson::ValueType::String
            || name->stringValue.empty() || name->stringValue.size() > 64
            || name->stringValue.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos)
            throw std::invalid_argument("Capture name must be a private basename.");
        DirectoryPin pin(appDataLayout_.logsDirectory);
        const auto path = appDataLayout_.logsDirectory / (MemoryJson::Utf8ToWide(name->stringValue) + L".png");
        const auto now = CharacterRuntime::Clock::now();
        const auto frame = IsolatedDisplayCapture::Read(renderer_, [this, now] { RenderCurrentPresentation(now); });
        IsolatedDisplayCapture::SavePng(frame, path);
        const auto snapshot = chibiEmotionPreviewController_.GetSnapshot(now);
        const auto rest = restCompanionController_.Sample(now);
        const auto flow = focusRestFlowController_.Sample(now);
        const auto visual = SampleCharacterVisualState(now);
        const auto style = CurrentPresentationStylePolicy(now);
        const auto* moment = companionMomentController_.Sample(now);
        const auto expression = visual.expressionOverride.value_or(characterRuntime_.GetExpression());
        const auto* info = FindCharacterExpression(expression);
        const auto effect = visual.compositionEffectOverride.value_or(GetChibiEmotionComposition(expression).effect);
        RECT rectangle{}; GetWindowRect(characterWindow_.GetHwnd(), &rectangle);
        return "{\"path\":" + Quote(path.wstring()) + ",\"expression\":" + Quote(info ? info->id : "idle")
            + ",\"presentationStyle\":" + Quote(CharacterPresentationStyleId(presentationStyle_))
            + ",\"savedPresentationStyle\":" + Quote(runtimeConfig_.character.presentationStyle)
            + ",\"styleOnlyThisSession\":" + (presentationStyleOnlyThisSession_ ? "true" : "false")
            + ",\"styleNotice\":" + Quote(presentationStyleNotice_)
            + ",\"styleAmbientScale\":" + std::to_string(style.ambientScale)
            + ",\"styleSymbolScale\":" + std::to_string(style.symbolScale)
            + ",\"styleAllowsAutomaticRoam\":" + (style.allowAutomaticRoam ? "true" : "false")
            + ",\"renderedSymbolOpacity\":" + std::to_string(visual.effectOpacity)
            + ",\"renderedMotionX\":" + std::to_string(lastRenderedMotion_.horizontalOffsetRatio)
            + ",\"renderedMotionY\":" + std::to_string(lastRenderedMotion_.verticalOffsetRatio)
            + ",\"renderedMotionScale\":" + std::to_string(lastRenderedMotion_.scaleMultiplier)
            + ",\"restState\":" + std::to_string(static_cast<int>(rest.state))
            + ",\"restPhase\":" + std::to_string(rest.phase)
            + ",\"restRemainingSeconds\":" + std::to_string(rest.totalSeconds)
            + ",\"restSkipped\":" + std::to_string(rest.skipped)
            + ",\"restNaturalFinish\":" + (rest.naturalFinish ? "true" : "false")
            + ",\"restFollowing\":" + (rest.characterFollowing ? "true" : "false")
            + ",\"restCardVisible\":" + (restCompanionWindow_.IsVisible() ? "true" : "false")
            + ",\"focusState\":" + std::to_string(static_cast<int>(focusSession_.State()))
            + ",\"focusRemainingSeconds\":" + std::to_string(focusSession_.RemainingSeconds(now))
            + ",\"focusRestStage\":" + Quote(FocusRestFlowController::StageId(flow.stage))
            + ",\"focusRestRound\":" + std::to_string(flow.round)
            + ",\"focusRestRounds\":" + std::to_string(flow.rounds)
            + ",\"focusRestCompletedFocus\":" + std::to_string(flow.completedFocus)
            + ",\"focusRestEarlyFocus\":" + std::to_string(flow.earlyFocus)
            + ",\"focusRestCompletedRest\":" + std::to_string(flow.completedRest)
            + ",\"focusRestShortenedRest\":" + std::to_string(flow.shortenedRest)
            + ",\"chatVisible\":" + (chatWindow_.IsVisible() ? "true" : "false")
            + ",\"activityIdle\":" + (characterRuntime_.GetActivityState() == CharacterActivityState::Idle ? "true" : "false")
            + ",\"speaking\":" + (characterVisualController_.IsSpeaking() ? "true" : "false")
            + ",\"actionActive\":" + (characterActionController_.HasActiveAction() ? "true" : "false")
            + ",\"assetPreview\":" + (characterAssetAnimator_.IsPreviewActive() ? "true" : "false")
            + ",\"momentActive\":" + (moment ? "true" : "false")
            + ",\"momentAction\":" + Quote(moment ? moment->action : std::string_view{})
            + ",\"momentRemainingMs\":" + std::to_string(companionMomentController_.Remaining(now).count())
            + ",\"momentText\":" + Quote(moment && companionMomentBubbleOwned_ ? moment->text : std::wstring_view{})
            + ",\"replyVisible\":" + (replyBubbleWindow_.IsVisible() ? "true" : "false")
            + ",\"routineState\":" + Quote(companionRoutineController_.StateId())
            + ",\"routinePaused\":" + (companionRoutineController_.IsPaused() ? "true" : "false")
            + ",\"effect\":" + std::to_string(static_cast<int>(effect))
            + ",\"held\":" + (snapshot.applied && snapshot.applied->held ? "true" : "false")
            + ",\"effectsEnabled\":" + (runtimeConfig_.character.effectsEnabled ? "true" : "false")
            + ",\"ambientMotionEnabled\":" + (runtimeConfig_.character.ambientMotionEnabled ? "true" : "false")
            + ",\"left\":" + std::to_string(rectangle.left) + ",\"top\":" + std::to_string(rectangle.top)
            + ",\"width\":" + std::to_string(frame.width) + ",\"height\":" + std::to_string(frame.height) + "}";
    }
    if (method == "settings.get")
        return controlCenterManagement_.Handle(method, parameters, runtimeConfig_, appDataLayout_, canSave, false, {});
    if (!method.starts_with("tuning.")) throw std::invalid_argument("Only character tuning is allowed.");
    const auto* pageValue = parameters.FindMember("page");
    if (!pageValue || pageValue->type != MemoryJson::ValueType::String) throw std::invalid_argument("Page is required.");
    const std::string& page = pageValue->stringValue;
    if (page != "character" && page != "ai" && page != "voice") throw std::invalid_argument("Unsupported page.");
    ControlCenterTuningContext context;
    context.installRoot = applicationPaths_.installRoot;
    context.isolatedCharacterOnly = true;
    context.modelError = L"隔离角色体验：模型与声音保持关闭。";
    context.currentCompanionState = companionRoutineController_.StateId();
    context.companionSchedulePaused = companionRoutineController_.IsPaused();
    context.chibiEmotionStatus = ChibiEmotionPreviewController::DescribeSnapshot(
        chibiEmotionPreviewController_.GetSnapshot(CharacterRuntime::Clock::now()), runtimeConfig_.character.effectsEnabled);
    if (const auto* field = parameters.FindMember("optionField"))
    {
        const auto* offset = parameters.FindMember("optionOffset");
        if (method != "tuning.get" || field->type != MemoryJson::ValueType::String || field->stringValue.size() > 128
            || !offset || offset->type != MemoryJson::ValueType::Integer || offset->integerValue < 0 || offset->integerValue > 1000000)
            throw std::invalid_argument("Invalid option page.");
        context.optionField = field->stringValue; context.optionOffset = static_cast<std::size_t>(offset->integerValue);
    }
    const auto apply = [&]
    {
        if (const auto* values = parameters.FindMember("values"))
        {
            if (values->type != MemoryJson::ValueType::Object) throw std::invalid_argument("Values must be an object.");
            for (const auto& key : values->memberNames)
                if (page != "character" || !CharacterField(key)) throw std::invalid_argument("Only character values are permitted.");
            if (!values->memberNames.empty())
            {
                auto candidate = runtimeConfig_;
                ControlCenterTuning::ApplyValues(page, *values, candidate, context);
                ApplyControlCenterTuning("character", candidate);
            }
        }
    };
    bool reset = false;
    if (method == "tuning.preview") apply();
    else if (method == "tuning.save")
    {
        if (!canSave) throw std::runtime_error("Private configuration is protected.");
        apply();
        if (const auto* routine = parameters.FindMember("routineValues"))
        {
            auto candidate = runtimeConfig_;
            ControlCenterTuning::ApplyCompanionRoutineValues(*routine, candidate.companionRoutine);
            ApplyControlCenterTuning("character", candidate);
        }
        if (!SaveRuntimeConfig(runtimeConfig_)) throw std::runtime_error("Private settings could not be saved.");
        isolatedCharacterSavedConfig_ = runtimeConfig_;
    }
    else if (method == "tuning.reload")
    {
        ApplyControlCenterTuning("character", isolatedCharacterSavedConfig_);
        ResumeRuntimeExpression(); reset = true;
    }
    else if (method == "tuning.action")
    {
        const auto* value = parameters.FindMember("action");
        if (page != "character" || !value || value->type != MemoryJson::ValueType::String)
            throw std::invalid_argument("Only character actions are permitted.");
        const auto& action = value->stringValue;
        const auto expression = ParseCharacterExpressionId(action);
        if (!expression && action != "resume" && !action.starts_with("emotion.")
            && !action.starts_with("pose.") && !action.starts_with("effect.")
            && !action.starts_with("companion:") && !action.starts_with("interaction:")
            && !action.starts_with("animation:walk_") && action != "animation:auto_scenes"
            && action != "animation:scene_wander" && action != "animation:stop")
            throw std::invalid_argument("Action is outside the private character scope.");
        apply();
        if (expression) { if (!HandlePreviewExpression(*expression)) throw std::runtime_error("Expression unavailable."); }
        else if (action == "resume") ResumeRuntimeExpression();
        else if (action.starts_with("companion:") || action.starts_with("interaction:")) HandleCompanionAction(action);
        else HandleCharacterVisualAction(action);
    }
    else if (method != "tuning.get") throw std::invalid_argument("Unsupported private tuning method.");
    context.chibiEmotionStatus = ChibiEmotionPreviewController::DescribeSnapshot(
        chibiEmotionPreviewController_.GetSnapshot(CharacterRuntime::Clock::now()), runtimeConfig_.character.effectsEnabled);
    // Record names only, never user text or credentials.
    {
        DirectoryPin pin(appDataLayout_.logsDirectory);
        std::ofstream log(appDataLayout_.logsDirectory / L"character-settings-commands.jsonl", std::ios::binary | std::ios::app);
        log << "{\"method\":" << Quote(method) << ",\"page\":" << Quote(page);
        if (const auto* action = parameters.FindMember("action")) log << ",\"action\":" << Quote(action->stringValue);
        if (const auto* values = parameters.FindMember("values"))
        { log << ",\"keys\":["; bool first = true; for (const auto& key : values->memberNames) { if (!first) log << ','; first = false; log << Quote(key); } log << ']'; }
        log << "}\n";
    }
    std::string result = ControlCenterTuning::Serialize(page, runtimeConfig_, context); result.pop_back();
    result += canSave ? ",\"canSave\":true" : ",\"canSave\":false";
    if (reset) result += ",\"resetDrafts\":true,\"resetScope\":\"all\"";
    return result + '}';
}
