#include "controlcenter/ControlCenterTuning.h"

#include "character/CharacterAppearanceCatalog.h"
#include "character/CharacterExpression.h"
#include "character/ChibiEmotionComposition.h"
#include "character/ChibiPixelSceneCatalog.h"
#include "character/DesktopLifeCatalog.h"
#include "platform/windows/ApplicationPaths.h"
#include "platform/windows/DisplayMonitorInfo.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cwchar>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace
{
using Option = std::pair<std::wstring, std::wstring>;
using Options = std::vector<Option>;

std::string Quoted(std::wstring_view value)
{
    std::string json;
    MemoryJson::AppendEscapedString(json, value);
    return json;
}

std::string Quoted(std::string_view value)
{
    std::string json;
    MemoryJson::AppendEscapedString(json, value);
    return json;
}

std::string Number(double value)
{
    if (!std::isfinite(value)) return "null";
    char buffer[64]{};
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value,
        std::chars_format::general, 7);
    if (result.ec != std::errc{}) throw std::runtime_error("参数无法显示。");
    return std::string(buffer, result.ptr);
}

std::wstring ReadText(const MemoryJson::Value& value)
{
    if (value.type != MemoryJson::ValueType::String || value.stringValue.size() > 16384)
        throw std::invalid_argument("参数文本格式不正确或过长。");
    auto text = MemoryJson::Utf8ToWide(value.stringValue);
    if (text.find(L'\0') != std::wstring::npos)
        throw std::invalid_argument("参数文本包含无效字符。");
    return text;
}

std::filesystem::path StoredModelPath(
    const std::filesystem::path& installRoot, const std::filesystem::path& model)
{
    const auto root = installRoot.lexically_normal();
    const auto resolved = ResolveInstallRelativePath(root, model);
    auto rootPart = root.begin();
    auto modelPart = resolved.begin();
    while (rootPart != root.end() && modelPart != resolved.end())
    {
        if (_wcsicmp(rootPart->c_str(), modelPart->c_str()) != 0) return resolved;
        ++rootPart;
        ++modelPart;
    }
    if (rootPart != root.end()) return resolved;
    std::filesystem::path relative;
    while (modelPart != resolved.end()) relative /= *modelPart++;
    return relative.empty() ? std::filesystem::path{L"."} : relative;
}

void AddCurrentOption(Options& options, const std::wstring& current)
{
    if (std::none_of(options.begin(), options.end(), [&](const auto& option)
        { return option.first == current; }))
        options.emplace_back(current, current);
}

class Form final
{
public:
    Form(const MemoryJson::Value* values, const ControlCenterTuningContext& context)
        : values_(values), context_(context) {}

    void Group(std::string_view id, std::wstring_view title, std::wstring_view description = {},
        bool liveApply = true)
    {
        if (hasGroup_) json_ += "]},";
        json_ += "{\"id\":" + Quoted(id) + ",\"title\":" + Quoted(title)
            + ",\"description\":" + Quoted(description) + ",\"fields\":[";
        hasGroup_ = true;
        firstField_ = true;
        groupLiveApply_ = liveApply;
    }

    template<typename T>
    void Numeric(std::string_view key, std::wstring_view label, T& target,
        double minimum, double maximum, double step, double multiplier = 1.0,
        bool enabled = true, std::wstring_view description = {}, bool slider = false,
        bool normalizeWithRuntime = false)
    {
        if (const auto* value = Read(key))
        {
            if (value->type != MemoryJson::ValueType::String || value->stringValue.size() > 64)
                throw std::invalid_argument("数值参数必须是有效数字。");
            const auto& text = value->stringValue;
            if constexpr (std::is_integral_v<T>)
            {
                std::int64_t parsed = 0;
                const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
                if (result.ec != std::errc{} || result.ptr != text.data() + text.size()
                    || parsed < minimum || parsed > maximum
                    || parsed < std::numeric_limits<T>::lowest()
                    || parsed > std::numeric_limits<T>::max())
                    throw std::invalid_argument("整数参数超出允许范围。");
                target = static_cast<T>(parsed);
            }
            else
            {
                double parsed = 0;
                const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
                // Constants are floats; accept the decimal shown by the form at
                // their exact boundary, then retain the original float value.
                const double epsilon = std::max(1.0, std::abs(parsed)) * 0.000001;
                if (result.ec != std::errc{} || result.ptr != text.data() + text.size()
                    || !std::isfinite(parsed)
                    || (!normalizeWithRuntime && ((minimum > 0 && parsed <= 0)
                        || parsed < minimum - epsilon || parsed > maximum + epsilon))
                    || std::abs(parsed / multiplier) > std::numeric_limits<T>::max())
                    throw std::invalid_argument("数值参数超出允许范围。");
                target = static_cast<T>((normalizeWithRuntime
                    ? parsed : std::clamp(parsed, minimum, maximum)) / multiplier);
            }
        }
        std::string current;
        if constexpr (std::is_integral_v<T>) current = std::to_string(target);
        else current = Number(static_cast<double>(target) * multiplier);
        Field(key, label, std::is_integral_v<T> ? "integer" : "number", Quoted(current),
            true, enabled, description);
        // Int64 editing uses exact text end to end. Floating-point metadata
        // cannot represent its endpoint, so native validation owns that range.
        if constexpr (!std::is_integral_v<T> || sizeof(T) <= 4)
            json_ += ",\"min\":" + Number(minimum) + ",\"max\":" + Number(maximum);
        json_ += ",\"step\":" + Number(step) + ",\"slider\":" + (slider ? "true" : "false")
            + ",\"exactInteger\":" + (std::is_integral_v<T> && sizeof(T) > 4 ? "true" : "false") + '}';
    }

    void Boolean(std::string_view key, std::wstring_view label, bool& target,
        bool enabled = true, std::wstring_view description = {})
    {
        if (const auto* value = Read(key))
        {
            if (value->type != MemoryJson::ValueType::Boolean)
                throw std::invalid_argument("开关参数格式不正确。");
            target = value->booleanValue;
        }
        Field(key, label, "boolean", target ? "true" : "false", true, enabled, description);
        json_ += '}';
    }

    void Text(std::string_view key, std::wstring_view label, std::wstring& target,
        bool enabled = true, std::wstring_view description = {}, std::size_t maximum = 2048)
    {
        if (const auto* value = Read(key))
        {
            const auto text = ReadText(*value);
            if (text.size() > maximum) throw std::invalid_argument("参数文本超出允许长度。");
            target = text;
        }
        Field(key, label, "text", Quoted(target), true, enabled, description);
        json_ += ",\"maxLength\":" + std::to_string(maximum) + '}';
    }

    void Choice(std::string_view key, std::wstring_view label, std::wstring& target,
        Options options, bool enabled = true, std::wstring_view description = {})
    {
        AddCurrentOption(options, target);
        if (const auto* value = Read(key))
        {
            const auto selected = ReadText(*value);
            if (key != "voice.modelDir" && std::none_of(options.begin(), options.end(), [&](const auto& option)
                { return option.first == selected; }))
                throw std::invalid_argument("选项已不可用，请刷新列表后重试。");
            target = selected;
            // An explicitly selected folder is a draft, not a discovery root.
            if (key == "voice.modelDir")
            {
                if (selected.size() > 32767 || selected.find_first_of(L"\r\n") != std::wstring::npos)
                    throw std::invalid_argument("模型路径格式不正确。");
                target = ResolveInstallRelativePath(context_.installRoot, selected).lexically_normal().wstring();
                AddCurrentOption(options, target);
            }
        }
        std::string optionJson;
        std::size_t budget = 0;
        bool first = true;
        bool currentIncluded = false;
        const auto offset = context_.optionField == key
            ? std::min(context_.optionOffset, options.size()) : 0;
        std::size_t nextOffset = options.size();
        const auto append = [&](const std::string& option)
        {
            if (!first) optionJson += ',';
            first = false;
            optionJson += option;
            budget += option.size();
        };
        for (std::size_t index = offset; index < options.size(); ++index)
        {
            const auto& [value, text] = options[index];
            const auto option = "{\"value\":" + Quoted(value) + ",\"label\":" + Quoted(text) + '}';
            if (budget > 0 && budget + option.size() > 12000)
            {
                nextOffset = index;
                break;
            }
            append(option);
            currentIncluded = currentIncluded || value == target;
        }
        if (!currentIncluded)
        {
            const auto current = std::find_if(options.begin(), options.end(),
                [&](const auto& option) { return option.first == target; });
            if (current != options.end())
                append("{\"value\":" + Quoted(current->first) + ",\"label\":" + Quoted(current->second) + '}');
        }
        Field(key, label, "choice", Quoted(target), true, enabled, description);
        json_ += ",\"options\":[" + optionJson + "],\"optionsOffset\":" + std::to_string(offset)
            + ",\"nextOptionsOffset\":" + (nextOffset < options.size() ? std::to_string(nextOffset) : "null") + '}';
    }

    void Time(std::string_view key, std::wstring_view label, int& target, bool enabled)
    {
        if (const auto* value = Read(key))
        {
            const auto text = ReadText(*value);
            if (text.size() != 5 || text[2] != L':'
                || text[0] < L'0' || text[0] > L'9' || text[1] < L'0' || text[1] > L'9'
                || text[3] < L'0' || text[3] > L'9' || text[4] < L'0' || text[4] > L'9')
                throw std::invalid_argument("请按 HH:mm 填写时刻，例如 09:00。");
            const int hours = (text[0] - L'0') * 10 + text[1] - L'0';
            const int minutes = (text[3] - L'0') * 10 + text[4] - L'0';
            if (hours > 23 || minutes > 59)
                throw std::invalid_argument("时刻必须在 00:00 至 23:59 之间。");
            target = hours * 60 + minutes;
        }
        const int hours = target / 60;
        const int minutes = target % 60;
        const auto text = (hours < 10 ? L"0" : L"") + std::to_wstring(hours)
            + L":" + (minutes < 10 ? L"0" : L"") + std::to_wstring(minutes);
        Field(key, label, "text", Quoted(text), true, enabled, L"使用本机时间，格式为 HH:mm。");
        json_ += ",\"maxLength\":5}";
    }

    void ReadOnly(std::string_view key, std::wstring_view label, std::wstring_view text,
        std::wstring_view description = {})
    {
        Field(key, label, "readonly", Quoted(text), false, false, description);
        json_ += '}';
    }

    void Secret(bool hasValue)
    {
        if (const auto* value = Read("dialogue.deepSeek.apiKey"))
        {
            if (value->type != MemoryJson::ValueType::String || value->stringValue.size() > 16384
                || value->stringValue.find('\0') != std::string::npos)
                throw std::invalid_argument("密钥格式不正确或过长。");
        }
        Field("dialogue.deepSeek.apiKey", L"DeepSeek API 密钥", "secret", "\"\"", false, true,
            L"留空保留已保存密钥；输入新密钥后点击保存。密钥由 Windows 凭据管理器保管。");
        json_ += std::string(",\"hasValue\":") + (hasValue ? "true" : "false") + '}';
    }

    std::string Finish()
    {
        if (values_ && readCount_ != values_->memberNames.size())
            throw std::invalid_argument("包含当前页面不支持的参数，请重新打开页面。");
        return '[' + json_ + (hasGroup_ ? "]}]" : "]");
    }

private:
    const MemoryJson::Value* Read(std::string_view key)
    {
        if (!values_) return nullptr;
        const auto* value = values_->FindMember(key);
        if (value) ++readCount_;
        return value;
    }

    void Field(std::string_view key, std::wstring_view label, std::string_view kind,
        const std::string& value, bool live, bool enabled, std::wstring_view description)
    {
        if (context_.isolatedCharacterOnly && !(key.starts_with("character.") || key.starts_with("motion.")
            || key.starts_with("life.") || key.starts_with("roam.") || key.starts_with("companionRoutine."))) enabled = false;
        if (!firstField_) json_ += ',';
        firstField_ = false;
        json_ += "{\"key\":" + Quoted(key) + ",\"label\":" + Quoted(label)
            + ",\"kind\":" + Quoted(kind) + ",\"value\":" + value
            + ",\"description\":" + Quoted(description)
            + ",\"liveApply\":" + (live && groupLiveApply_ ? "true" : "false")
            + ",\"enabled\":" + (enabled ? "true" : "false");
    }

    const MemoryJson::Value* values_;
    const ControlCenterTuningContext& context_;
    std::size_t readCount_ = 0;
    std::string json_;
    bool hasGroup_ = false;
    bool firstField_ = true;
    bool groupLiveApply_ = true;
};

void DialogueFields(Form& form, AIFriendsRuntimeConfig& config, const ControlCenterTuningContext& context)
{
    form.Group("provider", L"对话服务", L"选择小棉使用的对话服务与模型。新密钥在点击保存后更新。");
    std::wstring provider = config.dialogue.provider == ChatProvider::DeepSeek ? L"deepseek" : L"ollama";
    form.Choice("dialogue.provider", L"对话引擎", provider,
        {{L"ollama", L"本地 Ollama"}, {L"deepseek", L"DeepSeek API"}});
    config.dialogue.provider = provider == L"deepseek" ? ChatProvider::DeepSeek : ChatProvider::Ollama;
    form.ReadOnly("dialogue.ollama.endpoint", L"Ollama 服务地址", config.dialogue.ollama.endpoint);
    Options models;
    for (const auto& model : context.ollamaModels) models.emplace_back(model, model);
    form.Choice("dialogue.ollama.model", L"Ollama 模型", config.dialogue.ollama.model,
        std::move(models), config.dialogue.provider == ChatProvider::Ollama);
    Options deepSeekModels;
    for (const auto& model : context.deepSeekModels) deepSeekModels.emplace_back(model, model);
    form.Choice("dialogue.deepSeek.model", L"DeepSeek 模型", config.dialogue.deepSeek.model,
        std::move(deepSeekModels), config.dialogue.provider == ChatProvider::DeepSeek,
        L"保存 API 密钥后，点击刷新可获取当前可用的模型列表。");
    form.Secret(context.hasDeepSeekKey);
    form.ReadOnly("dialogue.effectiveModel", L"当前对话模型", config.dialogue.provider == ChatProvider::DeepSeek
        ? config.dialogue.deepSeek.model : config.dialogue.ollama.model);
    form.Group("proactive", L"主动陪伴", L"有效修改立即应用，点击保存后在下次启动时保留。");
    auto& proactive = config.proactive;
    form.Boolean("proactive.enabled", L"启用主动陪伴", proactive.enabled);
    form.Boolean("proactive.returnGreetingEnabled", L"回来后主动打招呼", proactive.returnGreetingEnabled, proactive.enabled);
    form.Boolean("proactive.voiceEnabled", L"主动消息语音", proactive.voiceEnabled, proactive.enabled);
    form.Numeric("proactive.idleMinutes", L"空闲多久后（分钟）", proactive.idleMinutes,
        ProactiveRuntimeConfig::MinimumIdleMinutes, ProactiveRuntimeConfig::MaximumIdleMinutes, 1, 1, proactive.enabled);
    form.Numeric("proactive.cooldownMinutes", L"主动消息冷却（分钟）", proactive.cooldownMinutes,
        ProactiveRuntimeConfig::MinimumCooldownMinutes, ProactiveRuntimeConfig::MaximumCooldownMinutes, 1, 1, proactive.enabled);
    form.Numeric("proactive.maxPerDay", L"每日最多（次）", proactive.maxPerDay,
        ProactiveRuntimeConfig::MinimumMaxPerDay, ProactiveRuntimeConfig::MaximumMaxPerDay, 1, 1, proactive.enabled);
    form.Boolean("proactive.quietHoursEnabled", L"启用安静时段", proactive.quietHoursEnabled, proactive.enabled);
    form.Numeric("proactive.quietStartHour", L"安静时段开始（时）", proactive.quietStartHour,
        ProactiveRuntimeConfig::MinimumQuietHour, ProactiveRuntimeConfig::MaximumQuietHour, 1, 1, proactive.enabled && proactive.quietHoursEnabled);
    form.Numeric("proactive.quietEndHour", L"安静时段结束（时）", proactive.quietEndHour,
        ProactiveRuntimeConfig::MinimumQuietHour, ProactiveRuntimeConfig::MaximumQuietHour, 1, 1, proactive.enabled && proactive.quietHoursEnabled);
    form.Group("reminder", L"提醒", L"在提醒触发时通过语音提示。");
    form.Boolean("reminder.voiceEnabled", L"提醒语音", config.reminder.voiceEnabled);
}

void CharacterFields(Form& form, AIFriendsRuntimeConfig& config, const ControlCenterTuningContext& context)
{
    auto& routine = config.companionRoutine;
    form.Group("companionRoutine", L"状态与定时陪伴",
        L"按每天的时刻切换工作、学习和休息，或循环专注与休息。手动切换状态会暂停定时，可随时恢复。设置在保存后生效。", false);
    form.Choice("companionRoutine.mode", L"定时方式", routine.mode,
        {{L"off", L"关闭定时"}, {L"daily", L"每日时间表"}, {L"cycle", L"专注与休息轮换"}});
    form.Time("companionRoutine.workStart", L"工作开始", routine.workStartMinutes, true);
    form.Time("companionRoutine.studyStart", L"学习开始", routine.studyStartMinutes, true);
    form.Time("companionRoutine.restStart", L"休息开始", routine.restStartMinutes, true);
    form.Choice("companionRoutine.focusState", L"专注状态", routine.focusState,
        {{L"work", L"工作时间"}, {L"study", L"学习时间"}});
    form.Numeric("companionRoutine.focusMinutes", L"专注时长（分钟）", routine.focusMinutes,
        1, CompanionRoutineRuntimeConfig::MaximumFocusMinutes, 1);
    form.Numeric("companionRoutine.restMinutes", L"休息时长（分钟）", routine.restMinutes,
        1, CompanionRoutineRuntimeConfig::MaximumRestMinutes, 1);
    const auto* stateLabel = context.currentCompanionState == "work" ? L"工作时间"
        : context.currentCompanionState == "study" ? L"学习时间"
        : context.currentCompanionState == "rest" ? L"休息时间" : L"日常陪伴";
    const std::wstring routineStatus = std::wstring(stateLabel) + (routine.mode == L"off"
        ? L" · 定时已关闭" : context.companionSchedulePaused ? L" · 定时已暂停" : L" · 定时运行中");
    form.ReadOnly("companionRoutine.status", L"当前陪伴状态", routineStatus,
        context.companionShortcutDiagnostic);

    form.Group("desktopLife", L"桌面生活",
        L"选择书桌陪伴、沙发互动或近景问候。选择后实时生效，保存后下次启动沿用；当前画面可做的动作会亮起。");
    form.Choice("desktop.sceneId", L"桌面场景", config.desktop.sceneId,
        {{DesktopRuntimeConfig::StaticSceneId, L"静态陪伴"},
         {DesktopRuntimeConfig::RealisticReadingSceneId, L"真人窗边书桌"},
         {DesktopRuntimeConfig::RealisticSofaSceneId, L"真人沙发客厅（小样）"},
         {DesktopRuntimeConfig::RealisticSofaCloseSceneId, L"真人近景沙发（初版）"},
         {DesktopRuntimeConfig::RealisticXiaomianSofaSceneId, L"真人小棉·奶油针织（小样）"},
         {DesktopRuntimeConfig::CartoonXiaomianSofaSceneId, L"卡通小棉·沙发生活（小样）"}},
        true, config.desktop.sceneId == DesktopRuntimeConfig::CartoonXiaomianSofaSceneId
            ? L"卡通小棉在桌面沙发上陪伴你，点击亮起的动作开始互动；尚未安装的动作暂不可用。悬浮模式继续使用当前角色外观。"
            : config.desktop.sceneId == DesktopRuntimeConfig::RealisticSofaCloseSceneId
            ? L"真人场景在桌面模式播放。近景初版为面对面的固定问候片段，点击按钮手动播放；悬浮模式继续使用当前角色外观。"
            : config.desktop.sceneId == DesktopRuntimeConfig::RealisticXiaomianSofaSceneId
                ? L"真人场景在桌面模式播放。小棉穿着奶油针织衫面对面陪伴你，点击亮起的动作开始互动；尚未准备好的动作暂不可用。悬浮模式继续使用当前角色外观。"
                : L"真人场景在桌面模式播放，点击亮起的动作开始互动；悬浮模式继续使用当前角色外观。");
    form.Boolean("desktop.videoAutoplay", L"自动安静阅读", config.desktop.videoAutoplay,
        config.desktop.sceneId == DesktopRuntimeConfig::RealisticReadingSceneId,
        L"仅书桌场景自动安静阅读；沙发互动和近景问候由你选择，完成后保持当前姿势。");
    form.ReadOnly("desktop.lifeStatus", L"当前状态", context.desktopLifeStatus.empty()
        ? L"选择视频场景后，可打开桌面互动。" : context.desktopLifeStatus);

    form.Group("appearance", L"外观与表情", L"用于悬浮角色和静态桌面；桌面生活视频使用独立素材。像素外观各提供 11 种表情；Q版精致像素还提供六种透明场景动作，其余像素外观提供八方向行走。修改实时生效，保存后下次启动沿用。");
    Options appearances;
    for (const auto& appearance : GetCharacterAppearances())
        appearances.emplace_back(appearance.id, appearance.label);
    form.Choice("character.appearanceId", L"角色外观", config.character.appearanceId, std::move(appearances));
    const bool isWalkTrial = config.character.appearanceId == L"walk_3d_trial_v1";
    const bool isPngWalk = HasDirectionalPngWalking(config.character.appearanceId);
    const bool calibratedWalk = isWalkTrial || IsChibiPixelSceneAppearance(config.character.appearanceId);
    const bool isPixel = IsPixelAppearance(config.character.appearanceId);
    form.Boolean("character.posesEnabled", L"互动表情反馈", config.character.posesEnabled,
        HasExpandedCharacterExpressions(config.character.appearanceId), L"欢迎、休息和互动请求显示相应表情；聊天回复的表情不受此开关影响。");
    form.Boolean("character.effectsEnabled", L"启用情绪特效", config.character.effectsEnabled,
        !isPixel || config.character.appearanceId == L"cream_knit_chibi_pixel_v1",
        config.character.appearanceId == L"cream_knit_chibi_pixel_v1"
            ? L"组合心情复用基础表情与独立符号；关闭或隐藏符号后，部分组合会显示相同脸部图。"
            : isPixel ? L"当前像素外观通过角色表情传达情绪。" : L"显示爱心、闪光等短暂的情绪点缀。");
    form.Boolean("character.ambientMotionEnabled", L"启用轻量动态", config.character.ambientMotionEnabled,
        true, L"呼吸起伏和轻微摇摆，具体强度可在生命动画中调整。");

    if (IsChibiPixelSceneAppearance(config.character.appearanceId) || isPngWalk || isWalkTrial)
    {
        form.Group("characterScene", L"陪伴场景",
            IsChibiPixelSceneAppearance(config.character.appearanceId)
                ? L"Q 版已有同款八方向步行、起步和收步。自动陪伴会在安静站立与瞎溜达之间轮换，移动速度随像素步幅匹配。旧场景仍为手动预览，不加入自动轮换。"
                : L"自动陪伴在安静站立与瞎溜达之间轮换：进入、停留、退出，再休息一会。瞎溜达复用当前外观的八方向行走；聊天或操作角色时让出控制。用于悬浮角色。");
    }

    if (isWalkTrial)
    {
        form.Group("walkingPreview", L"八方向行走试验",
            L"这是三维动作验证人偶，尚非奶油针织外观。点击方向只播放原地步态，不移动角色窗口；停止预览后恢复自动状态。悬浮桌宠空闲时的自动散步会移动窗口。");
        form.ReadOnly("character.walkingProfile", L"步态节奏", L"每圈 1.333 秒 · 保持原动作步幅",
            L"使用本组资源的周期和步幅；窗口移动速度随角色缩放匹配，不使用下方的通用漫游参数。");
    }
    else if (isPngWalk)
    {
        form.Group("walkingPreview", L"八方向行走",
            L"点击方向播放当前外观的原地步态；停止后恢复自动表情。悬浮桌宠空闲时会自动散步，聊天和互动会暂停散步。");
        form.ReadOnly("character.walkingProfile", L"步态节奏", L"每圈 1.42 秒 · 每方向 8 帧",
            L"原地预览和自动散步使用相同的落脚节奏，落脚前后稍作停留；窗口移动速度仍可在高级设置中调整。");
    }

    form.Group("floatingPlacement", L"悬浮模式", L"单独调整 Floating 桌宠大小；1× 保持原来的大小，保存后下次启动沿用。");
    form.Numeric("character.floatingScale", L"悬浮角色大小", config.character.floatingScale,
        CharacterTuningConfig::MinimumFloatingScale, CharacterTuningConfig::MaximumFloatingScale,
        0.05, 1, true, L"只影响悬浮模式；桌面模式下修改，切回悬浮后显示。放大受屏幕可用区域限制，位置仍通过拖动调整。", true);

    form.Group("placement", L"桌面位置与显示器", L"人物位置和大小用于静态桌面；目标显示器也适用于真人桌面生活。修改实时生效。");
    auto& placement = config.character.placement;
    form.Numeric("character.placement.x", L"水平位置 X", placement.x,
        CharacterPlacementTuning::MinimumX, CharacterPlacementTuning::MaximumX, 1, 1, true, {}, true);
    form.Numeric("character.placement.y", L"垂直位置 Y", placement.y,
        CharacterPlacementTuning::MinimumY, CharacterPlacementTuning::MaximumY, 1, 1, true, {}, true);
    form.Numeric("character.placement.scale", L"桌面角色大小", placement.scale,
        CharacterPlacementTuning::MinimumScale, CharacterPlacementTuning::MaximumScale, 0.01, 1, true, {}, true);
    Options monitors{{L"primary", L"主显示器"}};
    for (const auto& monitor : EnumerateDisplayMonitorInfo())
    {
        const auto width = monitor.monitorRectangle.right - monitor.monitorRectangle.left;
        const auto height = monitor.monitorRectangle.bottom - monitor.monitorRectangle.top;
        monitors.emplace_back(monitor.deviceName, monitor.deviceName + L" · " + std::to_wstring(width)
            + L" × " + std::to_wstring(height) + (monitor.isPrimary ? L" · 主显示器" : L""));
    }
    auto monitor = config.desktop.targetMonitorDevice.empty() ? std::wstring(L"primary") : config.desktop.targetMonitorDevice;
    form.Choice("desktop.targetMonitorDevice", L"桌面模式目标显示器", monitor, std::move(monitors));
    config.desktop.targetMonitorDevice = monitor;

    form.Group("life", L"生命动画", L"调整呼吸节奏与待机时的细微动作。");
    auto& life = config.life;
    form.Boolean("life.enabled", L"启用生命动画", life.enabled);
    form.Numeric("life.breathStrength", L"呼吸强度", life.breathStrength,
        CharacterLifeRuntimeConfig::MinimumStrength, CharacterLifeRuntimeConfig::MaximumStrength, 0.01, 1, true, {}, false, true);
    form.Numeric("life.breathMinPeriodSeconds", L"最短呼吸周期（秒）", life.breathMinPeriodSeconds,
        CharacterLifeRuntimeConfig::MinimumBreathPeriodSeconds, CharacterLifeRuntimeConfig::MaximumBreathPeriodSeconds, 0.1, 1, true, {}, false, true);
    form.Numeric("life.breathMaxPeriodSeconds", L"最长呼吸周期（秒）", life.breathMaxPeriodSeconds,
        CharacterLifeRuntimeConfig::MinimumBreathPeriodSeconds, CharacterLifeRuntimeConfig::MaximumBreathPeriodSeconds, 0.1, 1, true, {}, false, true);
    form.Numeric("life.idleMicroStrength", L"待机微动作强度", life.idleMicroStrength,
        CharacterLifeRuntimeConfig::MinimumStrength, CharacterLifeRuntimeConfig::MaximumStrength, 0.01, 1, true, {}, false, true);
    form.Numeric("life.idleMinIntervalSeconds", L"最短待机间隔（秒）", life.idleMinIntervalSeconds,
        CharacterLifeRuntimeConfig::MinimumIdleIntervalSeconds, CharacterLifeRuntimeConfig::MaximumIdleIntervalSeconds, 0.1, 1, true, {}, false, true);
    form.Numeric("life.idleMaxIntervalSeconds", L"最长待机间隔（秒）", life.idleMaxIntervalSeconds,
        CharacterLifeRuntimeConfig::MinimumIdleIntervalSeconds, CharacterLifeRuntimeConfig::MaximumIdleIntervalSeconds, 0.1, 1, true, {}, false, true);

    form.Group("roam", L"漫游", calibratedWalk
        ? L"三维行走试验使用资源自带的周期和步幅，以下通用参数在该外观下不生效。原有数值保留，切换回其他外观后仍可使用。"
        : isPngWalk
            ? L"当前外观按素材播放落脚节奏，通用帧时长保留但不生效。可调整窗口漫游速度，最小速度不能大于最大速度。"
            : L"调整行走节奏与漫游速度。最小速度不能大于最大速度。");
    const auto* roamDescription = calibratedWalk ? L"当前外观按实际像素步幅匹配速度，不使用此值。" : L"";
    form.Numeric("roam.walkFrameDurationMs", L"行走帧时长（毫秒）", config.roam.walkFrameDurationMs,
        1, std::numeric_limits<int>::max(), 1, 1, !isWalkTrial && !isPngWalk,
        isPngWalk ? L"当前外观使用素材的落脚节奏；此数值保留供其他外观使用。" : roamDescription);
    form.Numeric("roam.speedMinDipPerSecond", L"最小漫游速度（DIP/秒）", config.roam.speedMinDipPerSecond,
        std::numeric_limits<float>::denorm_min(), std::numeric_limits<double>::infinity(), 0.1, 1, !calibratedWalk, roamDescription);
    form.Numeric("roam.speedMaxDipPerSecond", L"最大漫游速度（DIP/秒）", config.roam.speedMaxDipPerSecond,
        std::numeric_limits<float>::denorm_min(), std::numeric_limits<double>::infinity(), 0.1, 1, !calibratedWalk, roamDescription);

    auto loop = [&](std::string_view id, std::wstring_view title, LoopMotionRuntimeConfig& motion)
    {
        form.Group(id, title, id == "idle"
            ? L"启用轻量动态后，悬浮小棉也会按水平、垂直幅度和周期轻轻移动；不改变保存的位置，行走和互动期间让出控制。"
            : L"");
        const std::string key = "motion." + std::string(id) + '.';
        form.Numeric(key + "horizontalAmplitudeRatio", L"水平幅度（%）", motion.horizontalAmplitudeRatio,
            LoopMotionRuntimeConfig::MinimumHorizontalAmplitudeRatio * 100, LoopMotionRuntimeConfig::MaximumHorizontalAmplitudeRatio * 100, 0.001, 100);
        form.Numeric(key + "verticalAmplitudeRatio", L"垂直幅度（%）", motion.verticalAmplitudeRatio,
            LoopMotionRuntimeConfig::MinimumVerticalAmplitudeRatio * 100, LoopMotionRuntimeConfig::MaximumVerticalAmplitudeRatio * 100, 0.001, 100);
        form.Numeric(key + "scaleAmplitude", L"缩放幅度（%）", motion.scaleAmplitude,
            LoopMotionRuntimeConfig::MinimumScaleAmplitude * 100, LoopMotionRuntimeConfig::MaximumScaleAmplitude * 100, 0.001, 100);
        form.Numeric(key + "periodSeconds", L"周期（秒）", motion.periodSeconds,
            LoopMotionRuntimeConfig::MinimumPeriodSeconds, LoopMotionRuntimeConfig::MaximumPeriodSeconds, 0.01);
    };
    loop("idle", L"待机动作", config.motion.idle);
    loop("thinking", L"思考动作", config.motion.thinking);
    form.Group("reacting", L"回应动作");
    form.Numeric("motion.reacting.liftRatio", L"抬升幅度（%）", config.motion.reacting.liftRatio,
        ReactingMotionRuntimeConfig::MinimumLiftRatio * 100, ReactingMotionRuntimeConfig::MaximumLiftRatio * 100, 0.001, 100);
    form.Numeric("motion.reacting.scaleAmplitude", L"缩放幅度（%）", config.motion.reacting.scaleAmplitude,
        ReactingMotionRuntimeConfig::MinimumScaleAmplitude * 100, ReactingMotionRuntimeConfig::MaximumScaleAmplitude * 100, 0.001, 100);
    form.Numeric("motion.reacting.durationSeconds", L"持续时间（秒）", config.motion.reacting.durationSeconds,
        ReactingMotionRuntimeConfig::MinimumDurationSeconds, ReactingMotionRuntimeConfig::MaximumDurationSeconds, 0.01);
}

void VoiceFields(Form& form, AIFriendsRuntimeConfig& config, const ControlCenterTuningContext& context)
{
    auto& voice = config.voice;
    form.Group("voice", L"语音服务", L"选择完整模型文件夹 → 检查并加载 → 真实试听 → 保存。模型路径是草稿，成功加载后才可保存新路径。");
    form.Boolean("voice.enabled", L"启用语音", voice.enabled);
    form.ReadOnly("voice.engine", L"语音引擎", voice.engine);
    Options models;
    for (const auto& model : context.ttsModels)
        models.emplace_back(StoredModelPath(context.installRoot, model.modelDir).wstring(), model.displayName);
    auto selectedModel = voice.modelDir.wstring();
    form.Choice("voice.modelDir", L"模型路径（草稿）", selectedModel, std::move(models), true,
        L"可选择任意位置的完整模型目录；不会复制或删除外部模型。点击“检查并加载”应用，保存后重启沿用。");
    voice.modelDir = selectedModel;
    const auto kind = TtsModelRegistry::GetModelKind(ResolveInstallRelativePath(context.installRoot, voice.modelDir));
    form.ReadOnly("voice.effectiveModel", L"当前运行模型", context.effectiveVoiceModel.empty()
        ? L"尚未加载" : context.effectiveVoiceModel.wstring());
    form.ReadOnly("voice.savedModel", L"已保存模型路径", context.savedVoiceModel.empty()
        ? L"尚未配置语音模型" : context.savedVoiceModel.wstring());
    form.ReadOnly("voice.voiceProfile", L"克隆音色", voice.voiceProfile.displayName,
        kind == TtsModelKind::BaseVoiceClone ? L"当前使用已配置的小棉克隆音色。" : L"仅 Base 模型使用克隆音色。");
    Options speakers{{L"Serena", L"Serena · 温柔女声"}, {L"Vivian", L"Vivian · 明亮女声"}};
    for (const auto* speaker : {L"Uncle_Fu", L"Dylan", L"Eric", L"Ryan", L"Aiden", L"Ono_Anna", L"Sohee"})
        speakers.emplace_back(speaker, speaker);
    form.Choice("voice.customVoiceSpeaker", L"预置声线", voice.customVoiceSpeaker, std::move(speakers), kind == TtsModelKind::CustomVoice);
    const bool supportsInstruction = TtsModelRegistry::SupportsCustomVoiceInstruction(
        ResolveInstallRelativePath(context.installRoot, voice.modelDir));
    form.Text("voice.customVoiceInstruct", L"风格指令", voice.customVoiceInstruct,
        supportsInstruction, supportsInstruction
            ? L"描述希望听到的语气和风格，例如：语气轻快、温柔，像面对面聊天。"
            : L"风格指令需要 1.7B CustomVoice 模型；当前模型不支持，已填写内容会保留。", 4096);
    auto styleModel = supportsInstruction ? voice.modelDir : std::filesystem::path{};
    if (styleModel.empty())
    {
        const auto available = std::find_if(context.ttsModels.begin(), context.ttsModels.end(),
            [&](const SupportedTtsModel& model)
            {
                return TtsModelRegistry::SupportsCustomVoiceInstruction(
                    ResolveInstallRelativePath(context.installRoot, model.modelDir));
            });
        if (available != context.ttsModels.end())
            styleModel = StoredModelPath(context.installRoot, available->modelDir);
    }
    form.ReadOnly("voice.styleModelDir", L"可用的风格模型", styleModel.wstring());

    form.Group("playback", L"播放效果", L"调整音量、语速与音高，让小棉的声音更适合你。");
    form.Numeric("voice.volume", L"音量（%）", voice.volume,
        VoiceRuntimeConfig::MinimumVolume * 100, VoiceRuntimeConfig::MaximumVolume * 100, 1, 100, true, {}, true);
    form.Numeric("voice.playbackRate", L"语速", voice.playbackRate,
        VoiceRuntimeConfig::MinimumPlaybackRate, VoiceRuntimeConfig::MaximumPlaybackRate, 0.01, 1,
        context.playbackCapabilities.supportsPlaybackRate, L"软件处理", true);
    form.Numeric("voice.pitchSemitones", L"音高（半音）", voice.pitchSemitones,
        VoiceRuntimeConfig::MinimumPitchSemitones, VoiceRuntimeConfig::MaximumPitchSemitones, 0.1, 1,
        context.playbackCapabilities.supportsPitch, L"软件处理", true);

    form.Group("sampling", L"生成采样", L"控制生成时的随机变化。固定随机种子有助于比较同一句话的效果。");
    std::wstring seedMode = voice.seedMode == VoiceRuntimeConfig::SeedMode::Random ? L"random" : L"fixed";
    form.Choice("voice.seedMode", L"随机种子模式", seedMode, {{L"fixed", L"固定"}, {L"random", L"随机"}});
    voice.seedMode = seedMode == L"random" ? VoiceRuntimeConfig::SeedMode::Random : VoiceRuntimeConfig::SeedMode::Fixed;
    form.Numeric("voice.seed", L"固定随机种子", voice.seed, 0,
        static_cast<double>(std::numeric_limits<std::int64_t>::max()), 1, 1, voice.seedMode == VoiceRuntimeConfig::SeedMode::Fixed);
    form.Numeric("voice.temperature", L"采样随机度（Temperature）", voice.temperature,
        VoiceRuntimeConfig::MinimumTemperature, VoiceRuntimeConfig::MaximumTemperature, 0.01, 1, true,
        L"提高后生成更随机，也可能更不稳定；不直接控制可爱程度或自然度。", true);
    form.Numeric("voice.topK", L"Top-K", voice.topK,
        VoiceRuntimeConfig::MinimumTopK, VoiceRuntimeConfig::MaximumTopK, 1);
    form.Numeric("voice.topP", L"Top-P", voice.topP,
        VoiceRuntimeConfig::MinimumTopP, VoiceRuntimeConfig::MaximumTopP, 0.01);
    form.Numeric("voice.repetitionPenalty", L"重复抑制", voice.repetitionPenalty,
        VoiceRuntimeConfig::MinimumRepetitionPenalty, VoiceRuntimeConfig::MaximumRepetitionPenalty, 0.01);
    form.Numeric("voice.subtalkerTemperature", L"Subtalker Temperature", voice.subtalkerTemperature,
        VoiceRuntimeConfig::MinimumSubtalkerTemperature, VoiceRuntimeConfig::MaximumSubtalkerTemperature, 0.01);
    form.Numeric("voice.subtalkerTopK", L"Subtalker Top-K", voice.subtalkerTopK,
        VoiceRuntimeConfig::MinimumSubtalkerTopK, VoiceRuntimeConfig::MaximumSubtalkerTopK, 1);
    form.Numeric("voice.subtalkerTopP", L"Subtalker Top-P", voice.subtalkerTopP,
        VoiceRuntimeConfig::MinimumSubtalkerTopP, VoiceRuntimeConfig::MaximumSubtalkerTopP, 0.01);

    form.Group("streaming", L"生成分块", L"生成时分块传输，整条语音准备完成后才开始播放。旧流式预缓冲不控制当前开口时间。");
    form.Numeric("voice.codecChunkFrames", L"Codec Chunk Frames", voice.codecChunkFrames,
        VoiceRuntimeConfig::MinimumCodecChunkFrames, VoiceRuntimeConfig::MaximumCodecChunkFrames, 1);
    form.Numeric("voice.playbackPrebufferMs", L"旧流式预缓冲（毫秒）", voice.playbackPrebufferMs,
        VoiceRuntimeConfig::MinimumPlaybackPrebufferMs, VoiceRuntimeConfig::MaximumPlaybackPrebufferMs, 1, 1, false,
        L"仅保留旧流式路径的兼容配置；当前整条语音准备完成后开播，不使用此值。");
    form.Group("segmentation", L"文本分段", L"需满足：最小字数 ≤ 目标字数 ≤ 软最大字数 ≤ 短尾合并最大字数。");
    form.Numeric("voice.segmentationMinChars", L"最小分段字数", voice.segmentationMinChars,
        VoiceRuntimeConfig::MinimumSegmentationMinChars, VoiceRuntimeConfig::MaximumSegmentationMinChars, 1);
    form.Numeric("voice.segmentationTargetChars", L"目标分段字数", voice.segmentationTargetChars,
        VoiceRuntimeConfig::MinimumSegmentationTargetChars, VoiceRuntimeConfig::MaximumSegmentationTargetChars, 1);
    form.Numeric("voice.segmentationSoftMaxChars", L"软最大字数", voice.segmentationSoftMaxChars,
        VoiceRuntimeConfig::MinimumSegmentationSoftMaxChars, VoiceRuntimeConfig::MaximumSegmentationSoftMaxChars, 1);
    form.Numeric("voice.segmentationTailMergeMaxChars", L"短尾合并最大字数", voice.segmentationTailMergeMaxChars,
        VoiceRuntimeConfig::MinimumSegmentationTailMergeMaxChars, VoiceRuntimeConfig::MaximumSegmentationTailMergeMaxChars, 1);
}

std::string Fields(std::string_view page, AIFriendsRuntimeConfig& config,
    const ControlCenterTuningContext& context, const MemoryJson::Value* values)
{
    Form form(values, context);
    if (page == "ai") DialogueFields(form, config, context);
    else if (page == "voice") VoiceFields(form, config, context);
    else if (page == "character") CharacterFields(form, config, context);
    else throw std::invalid_argument("未知的调参页面。");
    return form.Finish();
}

std::string Actions(std::string_view page, const AIFriendsRuntimeConfig& config,
    const ControlCenterTuningContext& context)
{
    std::string json = "[";
    auto add = [&](std::string_view id, std::wstring_view label, bool enabled = true,
        bool confirm = false, std::string_view category = {})
    {
        if (context.isolatedCharacterOnly && (page != "character" || id.starts_with("desktop.")
            || (id.starts_with("animation:") && !id.starts_with("animation:walk_")
                && id != "animation:auto_scenes" && id != "animation:scene_wander" && id != "animation:stop"))) enabled = false;
        if (json.size() > 1) json += ',';
        json += "{\"id\":" + Quoted(id) + ",\"label\":" + Quoted(label)
            + ",\"category\":" + Quoted(category)
            + ",\"description\":" + Quoted(id == "clearDeepSeekKey"
                ? L"将从 Windows 凭据管理器中删除已保存的 DeepSeek 密钥。"
                : L"")
            + ",\"enabled\":" + (enabled ? "true" : "false")
            + ",\"requiresConfirmation\":" + (confirm ? "true" : "false") + '}';
    };
    if (page == "ai") add("clearDeepSeekKey", L"清除 DeepSeek 密钥", context.hasDeepSeekKey, true);
    if (page == "voice")
    {
        add("applyModel", L"检查并加载", !context.voiceModelChecking && context.voiceStatus != TtsRuntimeStatus::Loading);
        add("previewVoice", L"试听当前设置", context.selectedVoiceModelReady && config.voice.enabled);
        add("stopPreview", L"停止试听", context.voicePreviewRunning);
        add("restoreBaseline", L"恢复已验收基线");
    }
    if (page == "character")
    {
        add("companion:study", L"学习时间", true, false, "companionState");
        add("companion:work", L"工作时间", true, false, "companionState");
        add("companion:rest", L"休息时间", true, false, "companionState");
        add("companion:normal", L"日常陪伴", true, false, "companionState");
        add("companion:resume_schedule", L"恢复定时陪伴", config.companionRoutine.mode != L"off", false, "companionState");
        const bool desktopLifeEnabled = config.desktop.IsVideoScene();
        const std::wstring_view actionScene = desktopLifeEnabled
            ? std::wstring_view(config.desktop.sceneId)
            : std::wstring_view(DesktopRuntimeConfig::RealisticReadingSceneId);
        const bool hasAvailableActions = desktopLifeEnabled && std::any_of(
            context.desktopLifeAvailableActions.begin(), context.desktopLifeAvailableActions.end(),
            [actionScene](const auto& id)
            {
                return FindDesktopLifeAction(id, actionScene) != nullptr;
            });
        add("desktop.openControls", L"打开桌面互动", true, false, "desktopLife");
        add("desktop.pause", L"暂停画面", desktopLifeEnabled && context.desktopLifeActive
            && !context.desktopLifePaused, false, "desktopLife");
        add("desktop.resume", L"继续陪伴", desktopLifeEnabled
            && (context.desktopLifeActive || hasAvailableActions), false, "desktopLife");
        for (const auto& interaction : DesktopLifeActions)
        {
            if (interaction.sceneId != actionScene) continue;
            const bool available = std::find(context.desktopLifeAvailableActions.begin(),
                context.desktopLifeAvailableActions.end(), interaction.id) != context.desktopLifeAvailableActions.end();
            add(interaction.id, interaction.label, desktopLifeEnabled && available, false, "desktopLife");
        }
        add("desktop.chat", L"聊聊天", desktopLifeEnabled, false, "desktopLife");
        for (const auto& expression : CharacterExpressions)
        {
            if (IsPixelAppearance(config.character.appearanceId)
                && config.character.appearanceId != L"cream_knit_chibi_pixel_v1"
                && expression.expression > CharacterExpression::Curious) continue;
            if (!HasExpandedCharacterExpressions(config.character.appearanceId)
                && expression.expression > CharacterExpression::Surprised) continue;
            add(expression.id, config.character.appearanceId == L"cream_knit_chibi_pixel_v1"
                ? ChibiEmotionChoiceLabel(expression) : std::wstring(expression.label), true, false, "expression");
        }
        if (IsChibiPixelSceneAppearance(config.character.appearanceId)
            || HasDirectionalPngWalking(config.character.appearanceId)
            || config.character.appearanceId == L"walk_3d_trial_v1")
        {
            const bool sceneActionsEnabled = config.display.mode != DisplayMode::Desktop
                || !config.desktop.IsVideoScene();
            const bool floating = config.display.mode != DisplayMode::Desktop;
            add("animation:auto_scenes", L"自动陪伴", floating, false, "characterScene");
            add("animation:scene_wander", L"瞎溜达", floating
                && (HasDirectionalPngWalking(config.character.appearanceId)
                    || config.character.appearanceId == L"walk_3d_trial_v1"), false, "characterScene");
            if (IsChibiPixelSceneAppearance(config.character.appearanceId))
                for (const auto& scene : ChibiPixelScenes)
                    add(scene.action, scene.label, sceneActionsEnabled, false, "characterScene");
            add("animation:stop", L"结束场景，恢复陪伴", true, false, "characterScene");
        }
        if (config.character.appearanceId == L"cream_knit_v1")
        {
            add("pose.welcome", L"姿势 · 挥手欢迎");
            add("pose.listening", L"姿势 · 等你输入");
            add("pose.speaking", L"姿势 · 说话示意");
            add("pose.waiting", L"姿势 · 安静等待");
            add("pose.sleep", L"姿势 · 休息");
            add("pose.sleepy", L"姿势 · 困倦");
            add("pose.wake", L"姿势 · 醒来");
            add("pose.present", L"姿势 · 展示");
            add("pose.point", L"姿势 · 指引");
            add("pose.remind", L"姿势 · 提醒");
            add("pose.heart", L"姿势 · 比心");
            add("pose.ok", L"姿势 · OK");
            add("pose.cheer", L"姿势 · 加油");
            add("pose.success", L"姿势 · 庆祝");
            add("pose.read", L"姿势 · 读书");
            add("pose.drink", L"姿势 · 捧杯");
            add("pose.teddy", L"姿势 · 抱玩偶");
            add("pose.hug", L"姿势 · 拥抱");
            add("pose.reach", L"姿势 · 伸手");
            add("pose.note", L"姿势 · 记笔记");
            add("pose.question", L"姿势 · 疑问");
            add("pose.eyesClosed", L"姿势 · 闭眼");
            add("pose.eyesHalf", L"姿势 · 半闭眼");
            add("pose.wink", L"姿势 · 眨眼");
            add("pose.starry", L"姿势 · 星星眼");
            add("pose.sad", L"姿势 · 难过");
            add("pose.privacy", L"插画预览 · 隐私说明");
            add("pose.offline", L"插画预览 · 服务离线");
            add("pose.update", L"插画预览 · 更新");
            add("pose.search", L"姿势 · 查找");
            add("pose.gift", L"姿势 · 礼物");
        }
        if (config.character.appearanceId == L"walk_3d_trial_v1"
            || HasDirectionalPngWalking(config.character.appearanceId))
        {
            add("animation:walk_front", L"↓ 前方");
            add("animation:walk_front_right", L"↘ 右前方");
            add("animation:walk_right", L"→ 右侧");
            add("animation:walk_back_right", L"↗ 右后方");
            add("animation:walk_back", L"↑ 后方");
            add("animation:walk_back_left", L"↖ 左后方");
            add("animation:walk_left", L"← 左侧");
            add("animation:walk_front_left", L"↙ 左前方");
            add("animation:stop", L"停止步态预览");
        }
        if (config.character.appearanceId == L"cream_knit_chibi_pixel_v1")
        {
            add("emotion.open", L"情绪组合面板", config.display.mode != DisplayMode::Desktop, false, "effect");
            add("emotion.auto", L"符号 · 随表情", true, false, "effect");
            add("emotion.hide", L"符号 · 隐藏", true, false, "effect");
            add("emotion.blush", L"符号 · 脸红", true, false, "effect");
            add("emotion.sweat", L"符号 · 汗滴", true, false, "effect");
            add("emotion.hearts", L"符号 · 爱心", true, false, "effect");
            add("emotion.anger", L"符号 · 生气", true, false, "effect");
            add("emotion.sleep", L"符号 · 困意", true, false, "effect");
            add("emotion.sparkle", L"符号 · 闪光", true, false, "effect");
            add("emotion.thought", L"符号 · 思考", true, false, "effect");
            add("emotion.tears", L"符号 · 泪花", true, false, "effect");
        }
        if (!IsPixelAppearance(config.character.appearanceId))
        {
            add("effect.blush", L"特效 · 脸红");
            add("effect.sweat", L"特效 · 汗滴");
            add("effect.hearts", L"特效 · 爱心");
            add("effect.anger", L"特效 · 生气");
            add("effect.sleep", L"特效 · 困意");
            add("effect.sparkle", L"特效 · 闪光");
            add("effect.thought", L"特效 · 思绪");
            add("effect.tears", L"特效 · 泪花");
        }
        add("resume", L"恢复自动状态");
    }
    return json + ']';
}
}

std::string ControlCenterTuning::Serialize(std::string_view page,
    const AIFriendsRuntimeConfig& config, const ControlCenterTuningContext& context)
{
    auto copy = config;
    const auto groups = Fields(page, copy, context, nullptr);
    const auto* title = page == "ai" ? L"AI" : page == "voice" ? L"声音" : L"角色";
    std::wstring status = page == "character" ? context.companionShortcutDiagnostic : context.modelError;
    if (page == "character" && config.character.appearanceId == L"cream_knit_chibi_pixel_v1"
        && !context.chibiEmotionStatus.empty())
    {
        if (!status.empty()) status += L" · ";
        status += context.chibiEmotionStatus;
    }
    bool loading = page != "character" && context.modelsLoading;
    if (page == "voice")
    {
        if (!status.empty()) status += L" · ";
        switch (context.voiceStatus)
        {
        case TtsRuntimeStatus::NotStarted: status += config.voice.modelDir.empty()
            ? L"尚未配置语音模型" : L"语音服务尚未启动"; break;
        case TtsRuntimeStatus::Loading: status += L"正在加载语音模型"; loading = true; break;
        case TtsRuntimeStatus::Ready: status += context.selectedVoiceModelReady
            ? L"语音服务已就绪 · 模型加载成功，尚需实际试听"
            : L"当前运行模型与草稿未确认一致，请检查并加载"; break;
        case TtsRuntimeStatus::Error: status += L"语音服务需要处理"; break;
        }
        if (!context.voiceDiagnostic.empty()) status += L" · " + context.voiceDiagnostic;
        if (!context.voiceSelectionDiagnostic.empty()) status += L" · " + context.voiceSelectionDiagnostic;
        loading = loading || context.voiceModelChecking;
    }
    else if (page == "ai" && status.empty())
        status = context.modelsLoading
            ? (config.dialogue.provider == ChatProvider::DeepSeek
                ? L"正在获取 DeepSeek 模型列表" : L"正在发现本地模型")
            : L"配置由小棉管理";
    std::string json = "{\"page\":" + Quoted(page) + ",\"title\":" + Quoted(title)
        + ",\"description\":" + Quoted(L"修改后可实时体验效果。保存、重新加载和恢复默认会一并处理 AI、声音与角色参数。")
        + ",\"groups\":" + groups + ",\"actions\":" + Actions(page, config, context)
        + ",\"modelsLoading\":" + (loading ? "true" : "false")
        + ",\"voicePreviewRunning\":" + (context.voicePreviewRunning ? "true" : "false")
        + ",\"status\":" + Quoted(status.substr(0, 2048)) + '}';
    return json;
}

void ControlCenterTuning::ApplyValues(std::string_view page, const MemoryJson::Value& values,
    AIFriendsRuntimeConfig& config, const ControlCenterTuningContext& context)
{
    if (values.type != MemoryJson::ValueType::Object || values.memberNames.size() > 96)
        throw std::invalid_argument("调参内容格式不正确。");
    auto candidate = config;
    (void)Fields(page, candidate, context, &values);
    if (page == "voice" && !VoiceRuntimeConfig::AreSegmentationSettingsValid(
        candidate.voice.segmentationMinChars, candidate.voice.segmentationTargetChars,
        candidate.voice.segmentationSoftMaxChars, candidate.voice.segmentationTailMergeMaxChars))
        throw std::invalid_argument("分段参数需满足：最小字数 ≤ 目标字数 ≤ 软最大字数 ≤ 短尾合并最大字数。");
    if (page == "character" && (candidate.roam.speedMinDipPerSecond <= 0
        || candidate.roam.speedMaxDipPerSecond <= 0
        || candidate.roam.speedMinDipPerSecond > candidate.roam.speedMaxDipPerSecond))
        throw std::invalid_argument("漫游速度必须大于零，且最小速度不能大于最大速度。");
    if (page == "character" && !candidate.companionRoutine.HasDistinctDailyStarts())
        throw std::invalid_argument("工作、学习和休息的开始时刻不能相同。");
    candidate.Validate();
    config = std::move(candidate);
}

void ControlCenterTuning::ApplyCompanionRoutineValues(const MemoryJson::Value& values,
    CompanionRoutineRuntimeConfig& config)
{
    if (values.type != MemoryJson::ValueType::Object || values.memberNames.size() > 7)
        throw std::invalid_argument("定时陪伴设置格式不正确。");
    for (const auto& key : values.memberNames)
        if (!key.starts_with("companionRoutine."))
            throw std::invalid_argument("定时陪伴设置包含不支持的参数。");
    AIFriendsRuntimeConfig candidate;
    candidate.companionRoutine = config;
    ApplyValues("character", values, candidate, {});
    config = std::move(candidate.companionRoutine);
}

void ControlCenterTuning::RestoreVoiceBaseline(VoiceRuntimeConfig& voice) noexcept
{
    voice.volume = VoiceRuntimeConfig::DefaultVolume;
    voice.playbackRate = VoiceRuntimeConfig::DefaultPlaybackRate;
    voice.pitchSemitones = VoiceRuntimeConfig::DefaultPitchSemitones;
    voice.temperature = VoiceRuntimeConfig::DefaultTemperature;
    voice.topK = VoiceRuntimeConfig::DefaultTopK;
    voice.topP = VoiceRuntimeConfig::DefaultTopP;
    voice.repetitionPenalty = VoiceRuntimeConfig::DefaultRepetitionPenalty;
    voice.subtalkerTemperature = VoiceRuntimeConfig::DefaultSubtalkerTemperature;
    voice.subtalkerTopK = VoiceRuntimeConfig::DefaultSubtalkerTopK;
    voice.subtalkerTopP = VoiceRuntimeConfig::DefaultSubtalkerTopP;
    voice.codecChunkFrames = VoiceRuntimeConfig::DefaultCodecChunkFrames;
    voice.playbackPrebufferMs = VoiceRuntimeConfig::DefaultPlaybackPrebufferMs;
    voice.segmentationMinChars = VoiceRuntimeConfig::DefaultSegmentationMinChars;
    voice.segmentationTargetChars = VoiceRuntimeConfig::DefaultSegmentationTargetChars;
    voice.segmentationSoftMaxChars = VoiceRuntimeConfig::DefaultSegmentationSoftMaxChars;
    voice.segmentationTailMergeMaxChars = VoiceRuntimeConfig::DefaultSegmentationTailMergeMaxChars;
    voice.seedMode = VoiceRuntimeConfig::SeedMode::Fixed;
    voice.seed = VoiceRuntimeConfig::DefaultSeed;
}
