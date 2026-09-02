#include "tuning/RuntimeTuningStore.h"

#include "platform/windows/DesktopPresentationDebugLog.h"
#include "tuning/CharacterTuningStore.h"

#include <Windows.h>

#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{
struct JsonValue final
{
    enum class Type
    {
        Null,
        Object,
        Array,
        String,
        Number,
        Boolean,
    };

    Type type = Type::Null;
    std::map<std::string, JsonValue> object;
    std::vector<JsonValue> array;
    std::string string;
    std::string numberText;
    double number = 0.0;
    bool boolean = false;
};

void AppendCodePoint(std::string& output, unsigned int codePoint)
{
    if (codePoint <= 0x7F)
    {
        output.push_back(static_cast<char>(codePoint));
    }
    else if (codePoint <= 0x7FF)
    {
        output.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
        output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
    else
    {
        output.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
        output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
}

class JsonParser final
{
public:
    explicit JsonParser(std::string_view json) noexcept
        : json_(json)
    {
    }

    JsonValue Parse()
    {
        SkipWhitespace();
        JsonValue value = ParseValue();
        SkipWhitespace();
        if (position_ != json_.size())
        {
            throw std::invalid_argument("Unexpected content after runtime config JSON.");
        }
        return value;
    }

private:
    JsonValue ParseValue()
    {
        SkipWhitespace();
        if (position_ >= json_.size())
        {
            throw std::invalid_argument("Expected runtime config JSON value.");
        }
        if (json_[position_] == '{')
        {
            return ParseObject();
        }
        if (json_[position_] == '[')
        {
            return ParseArray();
        }
        if (json_[position_] == '"')
        {
            JsonValue value;
            value.type = JsonValue::Type::String;
            value.string = ParseString();
            return value;
        }
        if (ConsumeLiteral("true"))
        {
            JsonValue value;
            value.type = JsonValue::Type::Boolean;
            value.boolean = true;
            return value;
        }
        if (ConsumeLiteral("false"))
        {
            JsonValue value;
            value.type = JsonValue::Type::Boolean;
            return value;
        }
        if (ConsumeLiteral("null"))
        {
            return {};
        }
        return ParseNumber();
    }

    JsonValue ParseObject()
    {
        Expect('{');
        JsonValue value;
        value.type = JsonValue::Type::Object;
        SkipWhitespace();
        if (Consume('}'))
        {
            return value;
        }
        while (true)
        {
            SkipWhitespace();
            const std::string name = ParseString();
            SkipWhitespace();
            Expect(':');
            value.object.insert_or_assign(name, ParseValue());
            SkipWhitespace();
            if (Consume('}'))
            {
                return value;
            }
            Expect(',');
        }
    }

    JsonValue ParseArray()
    {
        Expect('[');
        JsonValue value;
        value.type = JsonValue::Type::Array;
        SkipWhitespace();
        if (Consume(']'))
        {
            return value;
        }
        while (true)
        {
            value.array.push_back(ParseValue());
            SkipWhitespace();
            if (Consume(']'))
            {
                return value;
            }
            Expect(',');
        }
    }

    JsonValue ParseNumber()
    {
        const std::size_t start = position_;
        if (position_ < json_.size() && json_[position_] == '-')
        {
            ++position_;
        }
        if (position_ >= json_.size()
            || json_[position_] < '0' || json_[position_] > '9')
        {
            throw std::invalid_argument("Invalid runtime config JSON value.");
        }
        if (json_[position_] == '0')
        {
            ++position_;
        }
        else
        {
            while (position_ < json_.size()
                   && json_[position_] >= '0' && json_[position_] <= '9')
            {
                ++position_;
            }
        }
        if (position_ < json_.size() && json_[position_] == '.')
        {
            ++position_;
            const std::size_t fractionStart = position_;
            while (position_ < json_.size()
                   && json_[position_] >= '0' && json_[position_] <= '9')
            {
                ++position_;
            }
            if (fractionStart == position_)
            {
                throw std::invalid_argument("Invalid runtime config JSON number.");
            }
        }
        if (position_ < json_.size()
            && (json_[position_] == 'e' || json_[position_] == 'E'))
        {
            ++position_;
            if (position_ < json_.size()
                && (json_[position_] == '+' || json_[position_] == '-'))
            {
                ++position_;
            }
            const std::size_t exponentStart = position_;
            while (position_ < json_.size()
                   && json_[position_] >= '0' && json_[position_] <= '9')
            {
                ++position_;
            }
            if (exponentStart == position_)
            {
                throw std::invalid_argument("Invalid runtime config JSON exponent.");
            }
        }

        JsonValue value;
        value.type = JsonValue::Type::Number;
        value.numberText = std::string(json_.substr(start, position_ - start));
        value.number = std::stod(value.numberText);
        return value;
    }

    std::string ParseString()
    {
        Expect('"');
        std::string result;
        while (position_ < json_.size())
        {
            const char character = json_[position_++];
            if (character == '"')
            {
                return result;
            }
            if (character != '\\')
            {
                if (static_cast<unsigned char>(character) < 0x20)
                {
                    break;
                }
                result.push_back(character);
                continue;
            }
            if (position_ >= json_.size())
            {
                break;
            }
            const char escaped = json_[position_++];
            switch (escaped)
            {
            case '"': result.push_back('"'); break;
            case '\\': result.push_back('\\'); break;
            case '/': result.push_back('/'); break;
            case 'b': result.push_back('\b'); break;
            case 'f': result.push_back('\f'); break;
            case 'n': result.push_back('\n'); break;
            case 'r': result.push_back('\r'); break;
            case 't': result.push_back('\t'); break;
            case 'u':
            {
                if (position_ + 4 > json_.size())
                {
                    throw std::invalid_argument("Truncated runtime config Unicode escape.");
                }
                unsigned int codePoint = 0;
                for (int index = 0; index < 4; ++index)
                {
                    const char digit = json_[position_++];
                    codePoint <<= 4;
                    if (digit >= '0' && digit <= '9')
                        codePoint |= static_cast<unsigned int>(digit - '0');
                    else if (digit >= 'a' && digit <= 'f')
                        codePoint |= static_cast<unsigned int>(digit - 'a' + 10);
                    else if (digit >= 'A' && digit <= 'F')
                        codePoint |= static_cast<unsigned int>(digit - 'A' + 10);
                    else
                        throw std::invalid_argument("Invalid runtime config Unicode escape.");
                }
                AppendCodePoint(result, codePoint);
                break;
            }
            default:
                throw std::invalid_argument("Invalid runtime config JSON escape.");
            }
        }
        throw std::invalid_argument("Unterminated runtime config JSON string.");
    }

    void SkipWhitespace() noexcept
    {
        while (position_ < json_.size())
        {
            const char character = json_[position_];
            if (character != ' ' && character != '\t'
                && character != '\r' && character != '\n')
            {
                return;
            }
            ++position_;
        }
    }

    bool Consume(char expected) noexcept
    {
        if (position_ < json_.size() && json_[position_] == expected)
        {
            ++position_;
            return true;
        }
        return false;
    }

    bool ConsumeLiteral(std::string_view literal) noexcept
    {
        if (json_.substr(position_, literal.size()) == literal)
        {
            position_ += literal.size();
            return true;
        }
        return false;
    }

    void Expect(char expected)
    {
        if (!Consume(expected))
        {
            throw std::invalid_argument("Invalid runtime config JSON structure.");
        }
    }

    std::string_view json_;
    std::size_t position_ = 0;
};

const JsonValue* Find(const JsonValue& object, std::string_view name) noexcept
{
    if (object.type != JsonValue::Type::Object)
    {
        return nullptr;
    }
    const auto item = object.object.find(std::string(name));
    return item == object.object.end() ? nullptr : &item->second;
}

std::wstring Utf8ToWide(std::string_view value)
{
    if (value.empty())
    {
        return {};
    }
    const int length = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0);
    if (length <= 0)
    {
        throw std::invalid_argument("Runtime config contains invalid UTF-8.");
    }
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
            static_cast<int>(value.size()), result.data(), length) != length)
    {
        throw std::invalid_argument("Runtime config UTF-8 conversion failed.");
    }
    return result;
}

std::string WideToUtf8(std::wstring_view value)
{
    if (value.empty())
    {
        return {};
    }
    const int length = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0)
    {
        throw std::invalid_argument("Runtime config text could not be encoded.");
    }
    std::string result(static_cast<std::size_t>(length), '\0');
    if (WideCharToMultiByte(
            CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
            static_cast<int>(value.size()), result.data(), length,
            nullptr, nullptr) != length)
    {
        throw std::invalid_argument("Runtime config text encoding failed.");
    }
    return result;
}

void AssignString(const JsonValue* value, std::wstring& target)
{
    if (value != nullptr && value->type == JsonValue::Type::String)
    {
        target = Utf8ToWide(value->string);
    }
}

void AssignDialogueProvider(
    const JsonValue* value,
    ChatProvider& target) noexcept
{
    if (value == nullptr || value->type != JsonValue::Type::String)
    {
        return;
    }
    if (value->string == "DeepSeek"
        || value->string == "DeepSeek API"
        || value->string == "deepseek")
    {
        target = ChatProvider::DeepSeek;
    }
    else if (value->string == "Ollama"
             || value->string == "ollama")
    {
        target = ChatProvider::Ollama;
    }
}

void AssignPath(const JsonValue* value, std::filesystem::path& target)
{
    std::wstring path;
    if (value != nullptr && value->type == JsonValue::Type::String)
    {
        path = Utf8ToWide(value->string);
        if (!path.empty())
        {
            target = path;
        }
    }
}

void AssignFloat(const JsonValue* value, float& target) noexcept
{
    if (value != nullptr && value->type == JsonValue::Type::Number
        && std::isfinite(value->number))
    {
        target = static_cast<float>(value->number);
    }
}

void AssignInt(const JsonValue* value, int& target) noexcept
{
    if (value != nullptr && value->type == JsonValue::Type::Number
        && std::isfinite(value->number)
        && std::floor(value->number) == value->number
        && value->number >= static_cast<double>(std::numeric_limits<int>::min())
        && value->number <= static_cast<double>(std::numeric_limits<int>::max()))
    {
        target = static_cast<int>(value->number);
    }
}

void AssignInt64(const JsonValue* value, std::int64_t& target) noexcept
{
    if (value == nullptr || value->type != JsonValue::Type::Number
        || value->numberText.empty())
    {
        return;
    }
    std::int64_t parsed = 0;
    const char* begin = value->numberText.data();
    const char* end = begin + value->numberText.size();
    const auto [position, error] = std::from_chars(begin, end, parsed);
    if (error == std::errc{} && position == end && parsed >= 0)
    {
        target = parsed;
    }
}

void ApplyJson(const JsonValue& root, AIFriendsRuntimeConfig& config)
{
    if (root.type != JsonValue::Type::Object)
    {
        throw std::invalid_argument("Runtime config root must be an object.");
    }
    if (const JsonValue* character = Find(root, "character"))
    {
        if (const JsonValue* placement = Find(*character, "placement"))
        {
            AssignFloat(Find(*placement, "x"), config.character.placement.x);
            AssignFloat(Find(*placement, "y"), config.character.placement.y);
            AssignFloat(Find(*placement, "scale"), config.character.placement.scale);
        }
    }
    if (const JsonValue* desktop = Find(root, "desktop"))
    {
        AssignString(
            Find(*desktop, "targetMonitorDevice"),
            config.desktop.targetMonitorDevice);
    }
    if (const JsonValue* motion = Find(root, "motion"))
    {
        const auto assignLoop = [](const JsonValue* value, LoopMotionRuntimeConfig& target)
        {
            if (value == nullptr)
            {
                return;
            }
            AssignFloat(
                Find(*value, "horizontalAmplitudeRatio"),
                target.horizontalAmplitudeRatio);
            AssignFloat(
                Find(*value, "verticalAmplitudeRatio"),
                target.verticalAmplitudeRatio);
            AssignFloat(Find(*value, "scaleAmplitude"), target.scaleAmplitude);
            AssignFloat(Find(*value, "periodSeconds"), target.periodSeconds);
        };
        assignLoop(Find(*motion, "idle"), config.motion.idle);
        assignLoop(Find(*motion, "thinking"), config.motion.thinking);
        if (const JsonValue* reacting = Find(*motion, "reacting"))
        {
            AssignFloat(
                Find(*reacting, "liftRatio"),
                config.motion.reacting.liftRatio);
            AssignFloat(
                Find(*reacting, "scaleAmplitude"),
                config.motion.reacting.scaleAmplitude);
            AssignFloat(
                Find(*reacting, "durationSeconds"),
                config.motion.reacting.durationSeconds);
        }
    }
    if (const JsonValue* life = Find(root, "life"))
    {
        if (const JsonValue* enabled = Find(*life, "enabled");
            enabled != nullptr && enabled->type == JsonValue::Type::Boolean)
        {
            config.life.enabled = enabled->boolean;
        }
        AssignFloat(
            Find(*life, "breathStrength"),
            config.life.breathStrength);
        AssignFloat(
            Find(*life, "breathMinPeriodSeconds"),
            config.life.breathMinPeriodSeconds);
        AssignFloat(
            Find(*life, "breathMaxPeriodSeconds"),
            config.life.breathMaxPeriodSeconds);
        AssignFloat(
            Find(*life, "idleMicroStrength"),
            config.life.idleMicroStrength);
        AssignFloat(
            Find(*life, "idleMinIntervalSeconds"),
            config.life.idleMinIntervalSeconds);
        AssignFloat(
            Find(*life, "idleMaxIntervalSeconds"),
            config.life.idleMaxIntervalSeconds);
    }
    if (const JsonValue* roam = Find(root, "roam"))
    {
        AssignInt(
            Find(*roam, "walkFrameDurationMs"),
            config.roam.walkFrameDurationMs);
        AssignFloat(
            Find(*roam, "speedMinDipPerSecond"),
            config.roam.speedMinDipPerSecond);
        AssignFloat(
            Find(*roam, "speedMaxDipPerSecond"),
            config.roam.speedMaxDipPerSecond);
    }
    if (const JsonValue* dialogue = Find(root, "dialogue"))
    {
        AssignDialogueProvider(
            Find(*dialogue, "provider"),
            config.dialogue.provider);

        // D1-A compatibility: legacy flat dialogue fields are Ollama fields.
        AssignString(
            Find(*dialogue, "endpoint"),
            config.dialogue.ollama.endpoint);
        AssignString(
            Find(*dialogue, "model"),
            config.dialogue.ollama.model);

        if (const JsonValue* ollama = Find(*dialogue, "ollama"))
        {
            AssignString(
                Find(*ollama, "endpoint"),
                config.dialogue.ollama.endpoint);
            AssignString(
                Find(*ollama, "model"),
                config.dialogue.ollama.model);
        }
        if (const JsonValue* deepSeek = Find(*dialogue, "deepseek"))
        {
            AssignString(
                Find(*deepSeek, "model"),
                config.dialogue.deepSeek.model);
        }
    }
    if (const JsonValue* proactive = Find(root, "proactive"))
    {
        if (const JsonValue* enabled = Find(*proactive, "enabled");
            enabled != nullptr && enabled->type == JsonValue::Type::Boolean)
        {
            config.proactive.enabled = enabled->boolean;
        }
        if (const JsonValue* returnGreetingEnabled =
                Find(*proactive, "returnGreetingEnabled");
            returnGreetingEnabled != nullptr
            && returnGreetingEnabled->type == JsonValue::Type::Boolean)
        {
            config.proactive.returnGreetingEnabled =
                returnGreetingEnabled->boolean;
        }
        if (const JsonValue* voiceEnabled = Find(*proactive, "voiceEnabled");
            voiceEnabled != nullptr
            && voiceEnabled->type == JsonValue::Type::Boolean)
        {
            config.proactive.voiceEnabled = voiceEnabled->boolean;
        }
        AssignInt(Find(*proactive, "idleMinutes"), config.proactive.idleMinutes);
        AssignInt(
            Find(*proactive, "cooldownMinutes"),
            config.proactive.cooldownMinutes);
        AssignInt(Find(*proactive, "maxPerDay"), config.proactive.maxPerDay);
        if (const JsonValue* quietHoursEnabled =
                Find(*proactive, "quietHoursEnabled");
            quietHoursEnabled != nullptr
            && quietHoursEnabled->type == JsonValue::Type::Boolean)
        {
            config.proactive.quietHoursEnabled = quietHoursEnabled->boolean;
        }
        AssignInt(
            Find(*proactive, "quietStartHour"),
            config.proactive.quietStartHour);
        AssignInt(
            Find(*proactive, "quietEndHour"),
            config.proactive.quietEndHour);
    }
    if (const JsonValue* reminder = Find(root, "reminder"))
    {
        if (const JsonValue* voiceEnabled = Find(*reminder, "voiceEnabled");
            voiceEnabled != nullptr
            && voiceEnabled->type == JsonValue::Type::Boolean)
        {
            config.reminder.voiceEnabled = voiceEnabled->boolean;
        }
    }
    if (const JsonValue* voice = Find(root, "voice"))
    {
        if (const JsonValue* enabled = Find(*voice, "enabled");
            enabled != nullptr && enabled->type == JsonValue::Type::Boolean)
        {
            config.voice.enabled = enabled->boolean;
        }
        AssignString(Find(*voice, "engine"), config.voice.engine);
        const JsonValue* modelsRoot = Find(*voice, "modelsRoot");
        const JsonValue* modelDir = Find(*voice, "modelDir");
        AssignPath(modelsRoot, config.voice.modelsRoot);
        AssignPath(modelDir, config.voice.modelDir);
        if (modelsRoot == nullptr && modelDir != nullptr
            && config.voice.modelDir.has_parent_path())
        {
            config.voice.modelsRoot = config.voice.modelDir.parent_path();
        }
        AssignPath(Find(*voice, "benchmarkDir"), config.voice.benchmarkDir);
        AssignFloat(Find(*voice, "volume"), config.voice.volume);
        AssignFloat(Find(*voice, "playbackRate"), config.voice.playbackRate);
        AssignFloat(Find(*voice, "pitchSemitones"), config.voice.pitchSemitones);
        AssignFloat(Find(*voice, "temperature"), config.voice.temperature);
        AssignInt(Find(*voice, "topK"), config.voice.topK);
        AssignFloat(Find(*voice, "topP"), config.voice.topP);
        AssignFloat(
            Find(*voice, "repetitionPenalty"),
            config.voice.repetitionPenalty);
        AssignFloat(
            Find(*voice, "subtalkerTemperature"),
            config.voice.subtalkerTemperature);
        AssignInt(Find(*voice, "subtalkerTopK"), config.voice.subtalkerTopK);
        AssignFloat(Find(*voice, "subtalkerTopP"), config.voice.subtalkerTopP);
        int codecChunkFrames = config.voice.codecChunkFrames;
        AssignInt(Find(*voice, "codecChunkFrames"), codecChunkFrames);
        if (codecChunkFrames >= VoiceRuntimeConfig::MinimumCodecChunkFrames
            && codecChunkFrames <= VoiceRuntimeConfig::MaximumCodecChunkFrames)
        {
            config.voice.codecChunkFrames = codecChunkFrames;
        }
        int playbackPrebufferMs = config.voice.playbackPrebufferMs;
        AssignInt(Find(*voice, "playbackPrebufferMs"), playbackPrebufferMs);
        if (playbackPrebufferMs >= VoiceRuntimeConfig::MinimumPlaybackPrebufferMs
            && playbackPrebufferMs <= VoiceRuntimeConfig::MaximumPlaybackPrebufferMs)
        {
            config.voice.playbackPrebufferMs = playbackPrebufferMs;
        }
        int segmentationMinChars = config.voice.segmentationMinChars;
        int segmentationTargetChars = config.voice.segmentationTargetChars;
        int segmentationSoftMaxChars = config.voice.segmentationSoftMaxChars;
        int segmentationTailMergeMaxChars =
            config.voice.segmentationTailMergeMaxChars;
        AssignInt(
            Find(*voice, "segmentationMinChars"),
            segmentationMinChars);
        AssignInt(
            Find(*voice, "segmentationTargetChars"),
            segmentationTargetChars);
        AssignInt(
            Find(*voice, "segmentationSoftMaxChars"),
            segmentationSoftMaxChars);
        AssignInt(
            Find(*voice, "segmentationTailMergeMaxChars"),
            segmentationTailMergeMaxChars);
        if (VoiceRuntimeConfig::AreSegmentationSettingsValid(
                segmentationMinChars,
                segmentationTargetChars,
                segmentationSoftMaxChars,
                segmentationTailMergeMaxChars))
        {
            config.voice.segmentationMinChars = segmentationMinChars;
            config.voice.segmentationTargetChars = segmentationTargetChars;
            config.voice.segmentationSoftMaxChars = segmentationSoftMaxChars;
            config.voice.segmentationTailMergeMaxChars =
                segmentationTailMergeMaxChars;
        }
        AssignString(
            Find(*voice, "customVoiceSpeaker"),
            config.voice.customVoiceSpeaker);
        AssignString(
            Find(*voice, "customVoiceInstruct"),
            config.voice.customVoiceInstruct);
        if (const JsonValue* seedMode = Find(*voice, "seedMode");
            seedMode != nullptr && seedMode->type == JsonValue::Type::String)
        {
            if (seedMode->string == "fixed")
            {
                config.voice.seedMode = VoiceRuntimeConfig::SeedMode::Fixed;
            }
            else if (seedMode->string == "random")
            {
                config.voice.seedMode = VoiceRuntimeConfig::SeedMode::Random;
            }
        }
        AssignInt64(Find(*voice, "seed"), config.voice.seed);
        if (const JsonValue* profile = Find(*voice, "voiceProfile"))
        {
            AssignString(Find(*profile, "id"), config.voice.voiceProfile.id);
            AssignString(
                Find(*profile, "displayName"),
                config.voice.voiceProfile.displayName);
            AssignPath(
                Find(*profile, "referenceWav"),
                config.voice.voiceProfile.referenceWav);
            AssignString(
                Find(*profile, "referenceText"),
                config.voice.voiceProfile.referenceText);
        }
    }
    config.Validate();
}

void WriteJsonString(std::ostream& output, std::wstring_view value)
{
    output << '"';
    for (const unsigned char character : WideToUtf8(value))
    {
        switch (character)
        {
        case '"': output << "\\\""; break;
        case '\\': output << "\\\\"; break;
        case '\b': output << "\\b"; break;
        case '\f': output << "\\f"; break;
        case '\n': output << "\\n"; break;
        case '\r': output << "\\r"; break;
        case '\t': output << "\\t"; break;
        default:
            if (character < 0x20)
            {
                constexpr char Hex[] = "0123456789abcdef";
                output << "\\u00" << Hex[character >> 4] << Hex[character & 0x0F];
            }
            else
            {
                output << static_cast<char>(character);
            }
            break;
        }
    }
    output << '"';
}

void LogFailure(std::wstring_view operation, const std::filesystem::path& path) noexcept
{
    DesktopPresentationDebugLog::Write(
        std::wstring(L"Runtime tuning ") + std::wstring(operation)
        + L" failed for " + path.wstring() + L"; safe fallback values remain active.");
}
}

std::filesystem::path RuntimeTuningStore::GetConfigPath(
    const std::filesystem::path& executableDirectory)
{
    return executableDirectory / L"config" / L"runtime_tuning.json";
}

AIFriendsRuntimeConfig RuntimeTuningStore::Load(
    const std::filesystem::path& configPath,
    const std::filesystem::path& legacyCharacterConfigPath,
    const AIFriendsRuntimeConfig& fallbackConfig) noexcept
{
    AIFriendsRuntimeConfig config = fallbackConfig;
    try
    {
        if (!std::filesystem::exists(configPath))
        {
            if (std::filesystem::exists(legacyCharacterConfigPath))
            {
                config.character = CharacterTuningStore::Load(legacyCharacterConfigPath);
                config.Validate();
                DesktopPresentationDebugLog::Write(
                    L"Runtime tuning imported placement from legacy character_tuning.json.");
            }
            return config;
        }

        std::ifstream input(configPath, std::ios::binary);
        if (!input)
        {
            LogFailure(L"load", configPath);
            return config;
        }
        std::ostringstream content;
        content << input.rdbuf();
        const JsonValue root = JsonParser(content.str()).Parse();
        ApplyJson(root, config);
        return config;
    }
    catch (const std::exception& exception)
    {
        OutputDebugStringA("Runtime tuning parse failed: ");
        OutputDebugStringA(exception.what());
        OutputDebugStringA("\n");
        LogFailure(L"parse", configPath);
        return fallbackConfig;
    }
    catch (...)
    {
        LogFailure(L"parse", configPath);
        return fallbackConfig;
    }
}

bool RuntimeTuningStore::Save(
    const std::filesystem::path& configPath,
    const AIFriendsRuntimeConfig& sourceConfig) noexcept
{
    try
    {
        AIFriendsRuntimeConfig config = sourceConfig;
        config.Validate();
        std::filesystem::create_directories(configPath.parent_path());
        std::ofstream output(configPath, std::ios::binary | std::ios::trunc);
        if (!output)
        {
            LogFailure(L"save", configPath);
            return false;
        }

        output << std::fixed << std::setprecision(2)
               << "{\n  \"character\": {\n    \"placement\": {\n"
               << "      \"x\": " << config.character.placement.x << ",\n"
               << "      \"y\": " << config.character.placement.y << ",\n"
               << "      \"scale\": " << config.character.placement.scale << "\n"
               << "    }\n  },\n  \"desktop\": {\n    \"targetMonitorDevice\": ";
        WriteJsonString(output, config.desktop.targetMonitorDevice);
        output << "\n  },\n  \"motion\": {\n"
               << std::setprecision(4)
               << "    \"idle\": {\n"
               << "      \"horizontalAmplitudeRatio\": "
               << config.motion.idle.horizontalAmplitudeRatio << ",\n"
               << "      \"verticalAmplitudeRatio\": "
               << config.motion.idle.verticalAmplitudeRatio << ",\n"
               << "      \"scaleAmplitude\": "
               << config.motion.idle.scaleAmplitude << ",\n"
               << "      \"periodSeconds\": "
               << config.motion.idle.periodSeconds << "\n"
               << "    },\n    \"thinking\": {\n"
               << "      \"horizontalAmplitudeRatio\": "
               << config.motion.thinking.horizontalAmplitudeRatio << ",\n"
               << "      \"verticalAmplitudeRatio\": "
               << config.motion.thinking.verticalAmplitudeRatio << ",\n"
               << "      \"scaleAmplitude\": "
               << config.motion.thinking.scaleAmplitude << ",\n"
               << "      \"periodSeconds\": "
               << config.motion.thinking.periodSeconds << "\n"
               << "    },\n    \"reacting\": {\n"
               << "      \"liftRatio\": "
               << config.motion.reacting.liftRatio << ",\n"
               << "      \"scaleAmplitude\": "
               << config.motion.reacting.scaleAmplitude << ",\n"
               << "      \"durationSeconds\": "
               << config.motion.reacting.durationSeconds << "\n"
               << "    }\n  },\n  \"life\": {\n"
               << "    \"enabled\": "
               << (config.life.enabled ? "true" : "false")
               << ",\n    \"breathStrength\": "
               << config.life.breathStrength
               << ",\n    \"breathMinPeriodSeconds\": "
               << config.life.breathMinPeriodSeconds
               << ",\n    \"breathMaxPeriodSeconds\": "
               << config.life.breathMaxPeriodSeconds
               << ",\n    \"idleMicroStrength\": "
               << config.life.idleMicroStrength
               << ",\n    \"idleMinIntervalSeconds\": "
               << config.life.idleMinIntervalSeconds
               << ",\n    \"idleMaxIntervalSeconds\": "
               << config.life.idleMaxIntervalSeconds
               << "\n  },\n  \"roam\": {\n"
               << std::setprecision(1)
               << "    \"walkFrameDurationMs\": "
               << config.roam.walkFrameDurationMs
               << ",\n    \"speedMinDipPerSecond\": "
               << config.roam.speedMinDipPerSecond
               << ",\n    \"speedMaxDipPerSecond\": "
               << config.roam.speedMaxDipPerSecond
               << "\n  },\n  \"dialogue\": {\n    \"provider\": "
               << std::setprecision(2);
        WriteJsonString(
            output,
            config.dialogue.provider == ChatProvider::DeepSeek
                ? L"DeepSeek"
                : L"Ollama");
        output << ",\n    \"ollama\": {\n      \"endpoint\": ";
        WriteJsonString(output, config.dialogue.ollama.endpoint);
        output << ",\n      \"model\": ";
        WriteJsonString(output, config.dialogue.ollama.model);
        output << "\n    },\n    \"deepseek\": {\n      \"model\": ";
        WriteJsonString(output, config.dialogue.deepSeek.model);
        output << "\n    }\n  },\n  \"proactive\": {\n"
               << "    \"enabled\": "
               << (config.proactive.enabled ? "true" : "false")
               << ",\n    \"returnGreetingEnabled\": "
               << (config.proactive.returnGreetingEnabled ? "true" : "false")
               << ",\n    \"voiceEnabled\": "
               << (config.proactive.voiceEnabled ? "true" : "false")
               << ",\n    \"idleMinutes\": " << config.proactive.idleMinutes
               << ",\n    \"cooldownMinutes\": "
               << config.proactive.cooldownMinutes
               << ",\n    \"maxPerDay\": " << config.proactive.maxPerDay
               << ",\n    \"quietHoursEnabled\": "
               << (config.proactive.quietHoursEnabled ? "true" : "false")
               << ",\n    \"quietStartHour\": "
               << config.proactive.quietStartHour
               << ",\n    \"quietEndHour\": "
               << config.proactive.quietEndHour
               << "\n  },\n  \"reminder\": {\n"
               << "    \"voiceEnabled\": "
               << (config.reminder.voiceEnabled ? "true" : "false")
               << "\n  },\n  \"voice\": {\n    \"enabled\": "
               << (config.voice.enabled ? "true" : "false")
               << ",\n    \"engine\": ";
        WriteJsonString(output, config.voice.engine);
        output << ",\n    \"modelsRoot\": ";
        WriteJsonString(output, config.voice.modelsRoot.wstring());
        output << ",\n    \"modelDir\": ";
        WriteJsonString(output, config.voice.modelDir.wstring());
        output << ",\n    \"benchmarkDir\": ";
        WriteJsonString(output, config.voice.benchmarkDir.wstring());
        output << ",\n    \"customVoiceSpeaker\": ";
        WriteJsonString(output, config.voice.customVoiceSpeaker);
        output << ",\n    \"customVoiceInstruct\": ";
        WriteJsonString(output, config.voice.customVoiceInstruct);
        output << ",\n    \"volume\": " << config.voice.volume
               << ",\n    \"playbackRate\": " << config.voice.playbackRate
               << ",\n    \"pitchSemitones\": " << config.voice.pitchSemitones
               << ",\n    \"temperature\": " << config.voice.temperature
               << ",\n    \"topK\": " << config.voice.topK
               << ",\n    \"topP\": " << config.voice.topP
               << ",\n    \"repetitionPenalty\": " << config.voice.repetitionPenalty
               << ",\n    \"subtalkerTemperature\": " << config.voice.subtalkerTemperature
               << ",\n    \"subtalkerTopK\": " << config.voice.subtalkerTopK
               << ",\n    \"subtalkerTopP\": " << config.voice.subtalkerTopP
               << ",\n    \"codecChunkFrames\": " << config.voice.codecChunkFrames
               << ",\n    \"playbackPrebufferMs\": " << config.voice.playbackPrebufferMs
               << ",\n    \"segmentationMinChars\": "
               << config.voice.segmentationMinChars
               << ",\n    \"segmentationTargetChars\": "
               << config.voice.segmentationTargetChars
               << ",\n    \"segmentationSoftMaxChars\": "
               << config.voice.segmentationSoftMaxChars
               << ",\n    \"segmentationTailMergeMaxChars\": "
               << config.voice.segmentationTailMergeMaxChars
               << ",\n    \"seedMode\": \""
               << (config.voice.seedMode == VoiceRuntimeConfig::SeedMode::Fixed
                    ? "fixed"
                    : "random")
               << "\""
               << ",\n    \"seed\": " << config.voice.seed;
        output << ",\n    \"voiceProfile\": {\n      \"id\": ";
        WriteJsonString(output, config.voice.voiceProfile.id);
        output << ",\n      \"displayName\": ";
        WriteJsonString(output, config.voice.voiceProfile.displayName);
        output << ",\n      \"referenceWav\": ";
        WriteJsonString(output, config.voice.voiceProfile.referenceWav.wstring());
        output << ",\n      \"referenceText\": ";
        WriteJsonString(output, config.voice.voiceProfile.referenceText);
        output << "\n    }\n  }\n}\n";
        output.close();
        if (!output)
        {
            LogFailure(L"write", configPath);
            return false;
        }
        DesktopPresentationDebugLog::Write(
            std::wstring(L"Runtime tuning saved to ") + configPath.wstring() + L".");
        return true;
    }
    catch (...)
    {
        LogFailure(L"save", configPath);
        return false;
    }
}
