#include "tuning/RuntimeTuningStore.h"

#include "platform/windows/DesktopPresentationDebugLog.h"
#include "tuning/CharacterTuningStore.h"

#include <Windows.h>

#include <charconv>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <functional>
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
constexpr std::uint64_t MaximumRuntimeConfigSizeBytes = 1024ULL * 1024ULL;
constexpr std::size_t MaximumRuntimeJsonDepth = 32;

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

    bool duplicateKeys = false;
    std::size_t begin = 0, end = 0;
    Type type = Type::Null;
    std::map<std::string, JsonValue> object;
    std::vector<JsonValue> array;
    std::string string;
    std::string numberText;
    double number = 0.0;
    bool numberOutOfRange = false;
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
        JsonValue value = ParseValue(0);
        SkipWhitespace();
        if (position_ != json_.size())
        {
            throw std::invalid_argument("Unexpected content after runtime config JSON.");
        }
        return value;
    }

private:
    JsonValue ParseValue(std::size_t depth)
    {
        SkipWhitespace();
        const std::size_t begin = position_;
        JsonValue result = ParseValueBody(depth);
        result.begin = begin; result.end = position_;
        return result;
    }

    JsonValue ParseValueBody(std::size_t depth)
    {
        SkipWhitespace();
        if (position_ >= json_.size())
        {
            throw std::invalid_argument("Expected runtime config JSON value.");
        }
        if (json_[position_] == '{')
        {
            if (depth >= MaximumRuntimeJsonDepth)
            {
                throw std::invalid_argument(
                    "Runtime config JSON nesting is too deep.");
            }
            return ParseObject(depth);
        }
        if (json_[position_] == '[')
        {
            if (depth >= MaximumRuntimeJsonDepth)
            {
                throw std::invalid_argument(
                    "Runtime config JSON nesting is too deep.");
            }
            return ParseArray(depth);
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

    JsonValue ParseObject(std::size_t depth)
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
            value.duplicateKeys = value.duplicateKeys || value.object.contains(name);
            value.object.insert_or_assign(name, ParseValue(depth + 1));
            SkipWhitespace();
            if (Consume('}'))
            {
                return value;
            }
            Expect(',');
        }
    }

    JsonValue ParseArray(std::size_t depth)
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
            value.array.push_back(ParseValue(depth + 1));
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
        try
        {
            value.number = std::stod(value.numberText);
        }
        catch (const std::out_of_range&)
        {
            // Keep the exact token so schemaVersion can still recognize an
            // arbitrarily large positive future version without data loss.
            value.numberOutOfRange = true;
        }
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

const JsonValue* Find(const JsonValue& object, std::string_view name)
{
    if (object.type != JsonValue::Type::Object)
    {
        return nullptr;
    }
    const auto item = object.object.find(std::string(name));
    return item == object.object.end() ? nullptr : &item->second;
}

const JsonValue* RequireObject(
    const JsonValue* value,
    std::string_view fieldName)
{
    if (value == nullptr)
    {
        return nullptr;
    }
    if (value->type != JsonValue::Type::Object)
    {
        throw std::invalid_argument(
            std::string("Runtime config field must be an object: ")
            + std::string(fieldName));
    }
    return value;
}

void AssignBool(const JsonValue* value, bool& target)
{
    if (value == nullptr)
    {
        return;
    }
    if (value->type != JsonValue::Type::Boolean)
    {
        throw std::invalid_argument(
            "Runtime config boolean field has the wrong type.");
    }
    target = value->boolean;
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
    if (value == nullptr)
    {
        return;
    }
    if (value->type != JsonValue::Type::String)
    {
        throw std::invalid_argument(
            "Runtime config string field has the wrong type.");
    }
    target = Utf8ToWide(value->string);
}

void AssignDialogueProvider(
    const JsonValue* value,
    ChatProvider& target)
{
    if (value == nullptr)
    {
        return;
    }
    if (value->type != JsonValue::Type::String)
    {
        throw std::invalid_argument(
            "Runtime config provider field has the wrong type.");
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
    else
    {
        throw std::invalid_argument(
            "Runtime config provider value is invalid.");
    }
}

void AssignPath(const JsonValue* value, std::filesystem::path& target)
{
    std::wstring path;
    if (value == nullptr)
    {
        return;
    }
    if (value->type != JsonValue::Type::String)
    {
        throw std::invalid_argument(
            "Runtime config path field has the wrong type.");
    }
    path = Utf8ToWide(value->string);
    target = path;
}

void AssignFloat(const JsonValue* value, float& target)
{
    if (value == nullptr)
    {
        return;
    }
    if (value->type != JsonValue::Type::Number
        || value->numberOutOfRange
        || !std::isfinite(value->number)
        || value->number < -std::numeric_limits<float>::max()
        || value->number > std::numeric_limits<float>::max())
    {
        throw std::invalid_argument(
            "Runtime config floating-point field is invalid.");
    }
    target = static_cast<float>(value->number);
}

void AssignInt(const JsonValue* value, int& target)
{
    if (value == nullptr)
    {
        return;
    }
    if (value->type != JsonValue::Type::Number
        || value->numberOutOfRange
        || !std::isfinite(value->number)
        || std::floor(value->number) != value->number
        || value->number < static_cast<double>(std::numeric_limits<int>::min())
        || value->number > static_cast<double>(std::numeric_limits<int>::max()))
    {
        throw std::invalid_argument(
            "Runtime config integer field is invalid.");
    }
    target = static_cast<int>(value->number);
}

void AssignInt64(const JsonValue* value, std::int64_t& target)
{
    if (value == nullptr)
    {
        return;
    }
    if (value->type != JsonValue::Type::Number
        || value->numberText.empty()
        || value->numberOutOfRange)
    {
        throw std::invalid_argument(
            "Runtime config 64-bit integer value is out of range.");
    }
    std::int64_t parsed = 0;
    const char* begin = value->numberText.data();
    const char* end = begin + value->numberText.size();
    const auto [position, error] = std::from_chars(begin, end, parsed);
    if (error != std::errc{} || position != end || parsed < 0)
    {
        throw std::invalid_argument(
            "Runtime config 64-bit integer field is invalid.");
    }
    target = parsed;
}

bool ValidationLeftParsedValuesUnchanged(
    const AIFriendsRuntimeConfig& before,
    const AIFriendsRuntimeConfig& after) noexcept
{
    const auto sameLoop = [](
        const LoopMotionRuntimeConfig& left,
        const LoopMotionRuntimeConfig& right) noexcept
    {
        return left.horizontalAmplitudeRatio == right.horizontalAmplitudeRatio
            && left.verticalAmplitudeRatio == right.verticalAmplitudeRatio
            && left.scaleAmplitude == right.scaleAmplitude
            && left.periodSeconds == right.periodSeconds;
    };
    // Unknown desktop scene ids intentionally fall back to the static scene;
    // they must not invalidate otherwise usable saved settings.
    return before.display.mode == after.display.mode
        && before.companionRoutine == after.companionRoutine
        && before.character.appearanceId == after.character.appearanceId
        && before.character.placement.x == after.character.placement.x
        && before.character.placement.y == after.character.placement.y
        && before.character.placement.scale == after.character.placement.scale
        && before.character.floatingScale == after.character.floatingScale
        && before.character.presentationStyle == after.character.presentationStyle
        && sameLoop(before.motion.idle, after.motion.idle)
        && sameLoop(before.motion.thinking, after.motion.thinking)
        && before.motion.reacting.liftRatio
            == after.motion.reacting.liftRatio
        && before.motion.reacting.scaleAmplitude
            == after.motion.reacting.scaleAmplitude
        && before.motion.reacting.durationSeconds
            == after.motion.reacting.durationSeconds
        && before.life.breathStrength == after.life.breathStrength
        && before.life.breathMinPeriodSeconds
            == after.life.breathMinPeriodSeconds
        && before.life.breathMaxPeriodSeconds
            == after.life.breathMaxPeriodSeconds
        && before.life.idleMicroStrength == after.life.idleMicroStrength
        && before.life.idleMinIntervalSeconds
            == after.life.idleMinIntervalSeconds
        && before.life.idleMaxIntervalSeconds
            == after.life.idleMaxIntervalSeconds
        && before.roam.walkFrameDurationMs == after.roam.walkFrameDurationMs
        && before.roam.speedMinDipPerSecond
            == after.roam.speedMinDipPerSecond
        && before.roam.speedMaxDipPerSecond
            == after.roam.speedMaxDipPerSecond
        && before.proactive.idleMinutes == after.proactive.idleMinutes
        && before.proactive.cooldownMinutes
            == after.proactive.cooldownMinutes
        && before.proactive.maxPerDay == after.proactive.maxPerDay
        && before.proactive.quietStartHour == after.proactive.quietStartHour
        && before.proactive.quietEndHour == after.proactive.quietEndHour
        && before.dialogue.ollama.endpoint
            == after.dialogue.ollama.endpoint
        && before.dialogue.ollama.model == after.dialogue.ollama.model
        && before.dialogue.deepSeek.model == after.dialogue.deepSeek.model
        && before.voice.engine == after.voice.engine
        && before.voice.modelsRoot == after.voice.modelsRoot
        && before.voice.modelDir == after.voice.modelDir
        && before.voice.benchmarkDir == after.voice.benchmarkDir
        && before.voice.voiceProfile.id == after.voice.voiceProfile.id
        && before.voice.voiceProfile.displayName
            == after.voice.voiceProfile.displayName
        && before.voice.voiceProfile.referenceWav
            == after.voice.voiceProfile.referenceWav
        && before.voice.voiceProfile.referenceText
            == after.voice.voiceProfile.referenceText
        && before.voice.customVoiceSpeaker
            == after.voice.customVoiceSpeaker
        && before.voice.volume == after.voice.volume
        && before.voice.playbackRate == after.voice.playbackRate
        && before.voice.pitchSemitones == after.voice.pitchSemitones
        && before.voice.temperature == after.voice.temperature
        && before.voice.topK == after.voice.topK
        && before.voice.topP == after.voice.topP
        && before.voice.repetitionPenalty == after.voice.repetitionPenalty
        && before.voice.subtalkerTemperature
            == after.voice.subtalkerTemperature
        && before.voice.subtalkerTopK == after.voice.subtalkerTopK
        && before.voice.subtalkerTopP == after.voice.subtalkerTopP
        && before.voice.codecChunkFrames == after.voice.codecChunkFrames
        && before.voice.playbackPrebufferMs
            == after.voice.playbackPrebufferMs
        && before.voice.segmentationMinChars
            == after.voice.segmentationMinChars
        && before.voice.segmentationTargetChars
            == after.voice.segmentationTargetChars
        && before.voice.segmentationSoftMaxChars
            == after.voice.segmentationSoftMaxChars
        && before.voice.segmentationTailMergeMaxChars
            == after.voice.segmentationTailMergeMaxChars
        && before.voice.seed == after.voice.seed;
}

void ApplyJson(const JsonValue& root, AIFriendsRuntimeConfig& config)
{
    if (root.type != JsonValue::Type::Object)
    {
        throw std::invalid_argument("Runtime config root must be an object.");
    }
    config.Validate();

    // A config that predates this field belongs to an existing user.
    config.onboardingCompleted = true;
    AssignBool(
        Find(root, "onboardingCompleted"),
        config.onboardingCompleted);

    config.display.mode = DisplayMode::Floating;
    config.display.floatingAlwaysOnTop = false;
    if (const JsonValue* display = RequireObject(
            Find(root, "display"), "display"))
    {
        if (const JsonValue* mode = Find(*display, "mode"))
        {
            if (mode->type != JsonValue::Type::String)
            {
                throw std::invalid_argument(
                    "Runtime config display mode has the wrong type.");
            }
            if (mode->string == "Desktop")
            {
                config.display.mode = DisplayMode::Desktop;
            }
            else if (mode->string != "Floating")
            {
                throw std::invalid_argument(
                    "Runtime config display mode is invalid.");
            }
        }
        AssignBool(
            Find(*display, "floatingAlwaysOnTop"),
            config.display.floatingAlwaysOnTop);
    }

    config.startup.enabled = false;
    if (const JsonValue* startup = RequireObject(
            Find(root, "startup"), "startup"))
    {
        AssignBool(Find(*startup, "enabled"), config.startup.enabled);
    }

    // Older settings never opt a user into a newly introduced schedule.
    config.companionRoutine = CompanionRoutineRuntimeConfig{};
    if (const JsonValue* routine = RequireObject(Find(root, "companionRoutine"), "companionRoutine"))
    {
        auto& target = config.companionRoutine;
        AssignString(Find(*routine, "mode"), target.mode);
        AssignInt(Find(*routine, "workStartMinutes"), target.workStartMinutes);
        AssignInt(Find(*routine, "studyStartMinutes"), target.studyStartMinutes);
        AssignInt(Find(*routine, "restStartMinutes"), target.restStartMinutes);
        AssignString(Find(*routine, "focusState"), target.focusState);
        AssignInt(Find(*routine, "focusMinutes"), target.focusMinutes);
        AssignInt(Find(*routine, "restMinutes"), target.restMinutes);
        if (!target.HasDistinctDailyStarts())
            throw std::invalid_argument("Companion routine start times must be distinct.");
    }

    if (const JsonValue* character = RequireObject(
            Find(root, "character"), "character"))
    {
        AssignString(Find(*character, "appearanceId"), config.character.appearanceId);
        AssignString(Find(*character, "presentationStyle"), config.character.presentationStyle);
        AssignFloat(Find(*character, "floatingScale"), config.character.floatingScale);
        AssignBool(Find(*character, "posesEnabled"), config.character.posesEnabled);
        AssignBool(Find(*character, "effectsEnabled"), config.character.effectsEnabled);
        AssignBool(Find(*character, "ambientMotionEnabled"), config.character.ambientMotionEnabled);
        if (const JsonValue* placement = RequireObject(
                Find(*character, "placement"), "character.placement"))
        {
            AssignFloat(Find(*placement, "x"), config.character.placement.x);
            AssignFloat(Find(*placement, "y"), config.character.placement.y);
            AssignFloat(Find(*placement, "scale"), config.character.placement.scale);
        }
    }
    if (const JsonValue* desktop = RequireObject(
            Find(root, "desktop"), "desktop"))
    {
        AssignString(
            Find(*desktop, "targetMonitorDevice"),
            config.desktop.targetMonitorDevice);
        AssignString(Find(*desktop, "sceneId"), config.desktop.sceneId);
        AssignBool(Find(*desktop, "videoAutoplay"), config.desktop.videoAutoplay);
    }
    if (const JsonValue* motion = RequireObject(
            Find(root, "motion"), "motion"))
    {
        const auto assignLoop = [](const JsonValue* value, LoopMotionRuntimeConfig& target)
        {
            if (value == nullptr)
            {
                return;
            }
            value = RequireObject(value, "motion loop");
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
        if (const JsonValue* reacting = RequireObject(
                Find(*motion, "reacting"), "motion.reacting"))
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
    if (const JsonValue* life = RequireObject(
            Find(root, "life"), "life"))
    {
        AssignBool(Find(*life, "enabled"), config.life.enabled);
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
    if (const JsonValue* roam = RequireObject(
            Find(root, "roam"), "roam"))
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
    if (const JsonValue* dialogue = RequireObject(
            Find(root, "dialogue"), "dialogue"))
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

        if (const JsonValue* ollama = RequireObject(
                Find(*dialogue, "ollama"), "dialogue.ollama"))
        {
            AssignString(
                Find(*ollama, "endpoint"),
                config.dialogue.ollama.endpoint);
            AssignString(
                Find(*ollama, "model"),
                config.dialogue.ollama.model);
        }
        if (const JsonValue* deepSeek = RequireObject(
                Find(*dialogue, "deepseek"), "dialogue.deepseek"))
        {
            AssignString(
                Find(*deepSeek, "model"),
                config.dialogue.deepSeek.model);
        }
    }
    if (const JsonValue* proactive = RequireObject(
            Find(root, "proactive"), "proactive"))
    {
        AssignBool(Find(*proactive, "enabled"), config.proactive.enabled);
        AssignBool(
            Find(*proactive, "returnGreetingEnabled"),
            config.proactive.returnGreetingEnabled);
        AssignBool(
            Find(*proactive, "voiceEnabled"),
            config.proactive.voiceEnabled);
        AssignInt(Find(*proactive, "idleMinutes"), config.proactive.idleMinutes);
        AssignInt(
            Find(*proactive, "cooldownMinutes"),
            config.proactive.cooldownMinutes);
        AssignInt(Find(*proactive, "maxPerDay"), config.proactive.maxPerDay);
        AssignBool(
            Find(*proactive, "quietHoursEnabled"),
            config.proactive.quietHoursEnabled);
        AssignInt(
            Find(*proactive, "quietStartHour"),
            config.proactive.quietStartHour);
        AssignInt(
            Find(*proactive, "quietEndHour"),
            config.proactive.quietEndHour);
    }
    if (const JsonValue* reminder = RequireObject(
            Find(root, "reminder"), "reminder"))
    {
        AssignBool(
            Find(*reminder, "voiceEnabled"),
            config.reminder.voiceEnabled);
    }
    if (const JsonValue* voice = RequireObject(
            Find(root, "voice"), "voice"))
    {
        AssignBool(Find(*voice, "enabled"), config.voice.enabled);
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
        const JsonValue* codecChunkFramesValue =
            Find(*voice, "codecChunkFrames");
        AssignInt(codecChunkFramesValue, codecChunkFrames);
        if (codecChunkFramesValue != nullptr
            && (codecChunkFrames < VoiceRuntimeConfig::MinimumCodecChunkFrames
                || codecChunkFrames
                    > VoiceRuntimeConfig::MaximumCodecChunkFrames))
        {
            throw std::invalid_argument(
                "Runtime config codecChunkFrames is out of range.");
        }
        config.voice.codecChunkFrames = codecChunkFrames;
        int playbackPrebufferMs = config.voice.playbackPrebufferMs;
        const JsonValue* playbackPrebufferValue =
            Find(*voice, "playbackPrebufferMs");
        AssignInt(playbackPrebufferValue, playbackPrebufferMs);
        if (playbackPrebufferValue != nullptr
            && (playbackPrebufferMs
                    < VoiceRuntimeConfig::MinimumPlaybackPrebufferMs
                || playbackPrebufferMs
                    > VoiceRuntimeConfig::MaximumPlaybackPrebufferMs))
        {
            throw std::invalid_argument(
                "Runtime config playbackPrebufferMs is out of range.");
        }
        config.voice.playbackPrebufferMs = playbackPrebufferMs;
        int segmentationMinChars = config.voice.segmentationMinChars;
        int segmentationTargetChars = config.voice.segmentationTargetChars;
        int segmentationSoftMaxChars = config.voice.segmentationSoftMaxChars;
        int segmentationTailMergeMaxChars =
            config.voice.segmentationTailMergeMaxChars;
        const JsonValue* segmentationMinValue =
            Find(*voice, "segmentationMinChars");
        const JsonValue* segmentationTargetValue =
            Find(*voice, "segmentationTargetChars");
        const JsonValue* segmentationSoftMaxValue =
            Find(*voice, "segmentationSoftMaxChars");
        const JsonValue* segmentationTailMergeValue =
            Find(*voice, "segmentationTailMergeMaxChars");
        AssignInt(segmentationMinValue, segmentationMinChars);
        AssignInt(segmentationTargetValue, segmentationTargetChars);
        AssignInt(segmentationSoftMaxValue, segmentationSoftMaxChars);
        AssignInt(segmentationTailMergeValue, segmentationTailMergeMaxChars);
        if (!VoiceRuntimeConfig::AreSegmentationSettingsValid(
                segmentationMinChars,
                segmentationTargetChars,
                segmentationSoftMaxChars,
                segmentationTailMergeMaxChars))
        {
            throw std::invalid_argument(
                "Runtime config voice segmentation values are invalid.");
        }
        config.voice.segmentationMinChars = segmentationMinChars;
        config.voice.segmentationTargetChars = segmentationTargetChars;
        config.voice.segmentationSoftMaxChars = segmentationSoftMaxChars;
        config.voice.segmentationTailMergeMaxChars =
            segmentationTailMergeMaxChars;
        AssignString(
            Find(*voice, "customVoiceSpeaker"),
            config.voice.customVoiceSpeaker);
        AssignString(
            Find(*voice, "customVoiceInstruct"),
            config.voice.customVoiceInstruct);
        if (const JsonValue* seedMode = Find(*voice, "seedMode"))
        {
            if (seedMode->type != JsonValue::Type::String)
            {
                throw std::invalid_argument(
                    "Runtime config seedMode has the wrong type.");
            }
            if (seedMode->string == "fixed")
            {
                config.voice.seedMode = VoiceRuntimeConfig::SeedMode::Fixed;
            }
            else if (seedMode->string == "random")
            {
                config.voice.seedMode = VoiceRuntimeConfig::SeedMode::Random;
            }
            else
            {
                throw std::invalid_argument(
                    "Runtime config seedMode is invalid.");
            }
        }
        AssignInt64(Find(*voice, "seed"), config.voice.seed);
        if (const JsonValue* profile = RequireObject(
                Find(*voice, "voiceProfile"), "voice.voiceProfile"))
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
    const AIFriendsRuntimeConfig parsedConfig = config;
    config.Validate();
    if (!ValidationLeftParsedValuesUnchanged(parsedConfig, config))
    {
        throw std::invalid_argument(
            "Runtime config contains a value outside the supported range.");
    }
}

std::uint64_t ReadSchemaVersion(const JsonValue& root)
{
    constexpr std::uint64_t LegacySchemaVersion = 0;
    if (root.type != JsonValue::Type::Object)
    {
        throw std::invalid_argument(
            "Runtime config JSON root must be an object.");
    }
    const JsonValue* value = Find(root, "schemaVersion");
    if (value == nullptr)
    {
        return LegacySchemaVersion;
    }
    if (value->type != JsonValue::Type::Number || value->numberText.empty())
    {
        throw std::invalid_argument("Runtime config schemaVersion must be an integer.");
    }

    const char* begin = value->numberText.data();
    const char* end = begin + value->numberText.size();
    for (const char digit : value->numberText)
    {
        if (digit < '0' || digit > '9')
        {
            throw std::invalid_argument(
                "Runtime config schemaVersion must be a non-negative integer.");
        }
    }

    std::uint64_t schemaVersion = LegacySchemaVersion;
    const auto [position, error] = std::from_chars(begin, end, schemaVersion);
    if (error == std::errc::result_out_of_range && position == end)
    {
        return std::numeric_limits<std::uint64_t>::max();
    }
    if (error != std::errc{} || position != end)
    {
        throw std::invalid_argument(
            "Runtime config schemaVersion must be a non-negative integer.");
    }
    return schemaVersion;
}

bool ApplyJsonAndMigrateToCurrentSchema(
    const JsonValue& root,
    AIFriendsRuntimeConfig& config,
    std::uint64_t& sourceSchemaVersion)
{
    sourceSchemaVersion = ReadSchemaVersion(root);
    if (sourceSchemaVersion
        > static_cast<std::uint64_t>(
            AIFriendsRuntimeConfig::CurrentSchemaVersion))
    {
        config.schemaVersion = AIFriendsRuntimeConfig::CurrentSchemaVersion + 1;
        return false;
    }

    ApplyJson(root, config);
    switch (sourceSchemaVersion)
    {
    case 0:
    case 1:
        config.display.floatingAlwaysOnTop = false;
        [[fallthrough]];
    case AIFriendsRuntimeConfig::CurrentSchemaVersion:
        config.schemaVersion = AIFriendsRuntimeConfig::CurrentSchemaVersion;
        return true;
    default:
        throw std::invalid_argument("Runtime config schemaVersion is unsupported.");
    }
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

void LogUnsupportedSchemaVersion(int schemaVersion, bool saving) noexcept
{
    DesktopPresentationDebugLog::Write(
        std::wstring(L"Runtime tuning schemaVersion=")
        + std::to_wstring(schemaVersion)
        + L" is not supported; current schemaVersion="
        + std::to_wstring(AIFriendsRuntimeConfig::CurrentSchemaVersion)
        + (saving
            ? L"; save blocked and the existing config was not modified."
            : L"; config fields were not loaded and saving is disabled to prevent data loss."));
}

void LogWin32Failure(
    std::wstring_view operation,
    const std::filesystem::path& path,
    DWORD error) noexcept
{
    DesktopPresentationDebugLog::Write(
        std::wstring(L"Runtime tuning ") + std::wstring(operation)
        + L" failed for " + path.wstring()
        + L"; Win32 error=" + std::to_wstring(error)
        + L"; the existing config remains active.");
}

void LogLoadIoFailure(
    std::wstring_view operation,
    const std::filesystem::path& path,
    DWORD error) noexcept
{
    DesktopPresentationDebugLog::Write(
        std::wstring(L"Runtime tuning ") + std::wstring(operation)
        + L" failed for " + path.wstring()
        + L"; Win32 error=" + std::to_wstring(error)
        + L"; safe in-memory fallback values remain active.");
}

void LogOversizedConfig(
    const std::filesystem::path& path,
    std::uint64_t size) noexcept
{
    DesktopPresentationDebugLog::Write(
        std::wstring(L"Runtime tuning file is too large to classify safely: ")
        + path.wstring() + L"; bytes=" + std::to_wstring(size)
        + L"; maximum=" + std::to_wstring(MaximumRuntimeConfigSizeBytes)
        + L"; the source will not be modified.");
}

[[nodiscard]] bool IsMissingFileError(DWORD error) noexcept
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

class ScopedFileHandle final
{
public:
    explicit ScopedFileHandle(HANDLE handle) noexcept
        : handle_(handle)
    {
    }

    ~ScopedFileHandle()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
        {
            static_cast<void>(CloseHandle(handle_));
        }
    }

    ScopedFileHandle(const ScopedFileHandle&) = delete;
    ScopedFileHandle& operator=(const ScopedFileHandle&) = delete;

    [[nodiscard]] HANDLE Get() const noexcept
    {
        return handle_;
    }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

enum class RuntimeConfigReadStatus
{
    Success,
    Missing,
    TooLarge,
    IoFailure,
};

struct RuntimeConfigReadResult final
{
    RuntimeConfigReadStatus status = RuntimeConfigReadStatus::IoFailure;
    std::string content;
    bool sourceFileExists = false;
    DWORD error = ERROR_SUCCESS;
    std::uint64_t fileSize = 0;
};

[[nodiscard]] RuntimeConfigReadResult ReadRuntimeConfigFile(
    const std::filesystem::path& path)
{
    RuntimeConfigReadResult result;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        result.error = GetLastError();
        result.status = IsMissingFileError(result.error)
            ? RuntimeConfigReadStatus::Missing
            : RuntimeConfigReadStatus::IoFailure;
        return result;
    }

    result.sourceFileExists = true;
    if ((attributes
            & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
    {
        result.error = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0
            ? ERROR_DIRECTORY
            : ERROR_ACCESS_DENIED;
        return result;
    }

    const HANDLE rawFile = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr);
    if (rawFile == INVALID_HANDLE_VALUE)
    {
        result.error = GetLastError();
        return result;
    }
    const ScopedFileHandle file(rawFile);

    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(file.Get(), &fileSize))
    {
        result.error = GetLastError();
        return result;
    }
    if (fileSize.QuadPart < 0)
    {
        result.error = ERROR_FILE_INVALID;
        return result;
    }

    result.fileSize = static_cast<std::uint64_t>(fileSize.QuadPart);
    if (result.fileSize > MaximumRuntimeConfigSizeBytes)
    {
        result.status = RuntimeConfigReadStatus::TooLarge;
        return result;
    }

    result.content.resize(static_cast<std::size_t>(result.fileSize));
    std::size_t offset = 0;
    while (offset < result.content.size())
    {
        const std::size_t remaining = result.content.size() - offset;
        const DWORD requested = remaining > static_cast<std::size_t>(MAXDWORD)
            ? MAXDWORD
            : static_cast<DWORD>(remaining);
        DWORD bytesRead = 0;
        if (!ReadFile(
                file.Get(),
                result.content.data() + offset,
                requested,
                &bytesRead,
                nullptr))
        {
            result.error = GetLastError();
            result.content.clear();
            return result;
        }
        if (bytesRead == 0)
        {
            result.error = ERROR_HANDLE_EOF;
            result.content.clear();
            return result;
        }
        offset += bytesRead;
    }

    result.status = RuntimeConfigReadStatus::Success;
    return result;
}

bool CreateUniqueTemporaryFile(
    const std::filesystem::path& directory,
    std::filesystem::path& temporaryPath,
    HANDLE& temporaryFile,
    DWORD& error)
{
    LARGE_INTEGER performanceCounter{};
    const ULONGLONG uniqueValue = QueryPerformanceCounter(&performanceCounter)
        ? static_cast<ULONGLONG>(performanceCounter.QuadPart)
        : GetTickCount64();

    for (unsigned int attempt = 0; attempt < 128; ++attempt)
    {
        const std::wstring fileName =
            L".aifriends-runtime-"
            + std::to_wstring(GetCurrentProcessId()) + L"-"
            + std::to_wstring(GetCurrentThreadId()) + L"-"
            + std::to_wstring(uniqueValue) + L"-"
            + std::to_wstring(attempt) + L".tmp";
        temporaryPath = directory / fileName;
        temporaryFile = CreateFileW(
            temporaryPath.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH,
            nullptr);
        if (temporaryFile != INVALID_HANDLE_VALUE)
        {
            return true;
        }

        error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
        {
            return false;
        }
    }

    error = ERROR_FILE_EXISTS;
    return false;
}

bool WriteAll(HANDLE file, std::string_view content, DWORD& error) noexcept
{
    std::size_t offset = 0;
    while (offset < content.size())
    {
        const std::size_t remaining = content.size() - offset;
        const DWORD requested = remaining > static_cast<std::size_t>(MAXDWORD)
            ? MAXDWORD
            : static_cast<DWORD>(remaining);
        DWORD written = 0;
        if (!WriteFile(
                file,
                content.data() + offset,
                requested,
                &written,
                nullptr))
        {
            error = GetLastError();
            return false;
        }
        if (written == 0)
        {
            error = ERROR_WRITE_FAULT;
            return false;
        }
        offset += written;
    }
    return true;
}

void CleanupTemporaryFile(
    HANDLE& temporaryFile,
    const std::filesystem::path& temporaryPath) noexcept
{
    if (temporaryFile != INVALID_HANDLE_VALUE)
    {
        static_cast<void>(CloseHandle(temporaryFile));
        temporaryFile = INVALID_HANDLE_VALUE;
    }
    if (!temporaryPath.empty() && !DeleteFileW(temporaryPath.c_str()))
    {
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND)
        {
            LogWin32Failure(L"temporary file cleanup", temporaryPath, error);
        }
    }
}

// File-scoped and process-local namespace; private profiles never use real-user editor locks.
class ScopedRuntimeConfigWrite final
{
public:
    explicit ScopedRuntimeConfigWrite(const std::filesystem::path& path)
    {
        auto identity = std::filesystem::absolute(path).lexically_normal().wstring();
        CharUpperBuffW(identity.data(), static_cast<DWORD>(identity.size()));
        const auto name = L"Local\\AIFriendsNext.RuntimeConfigWrite." + std::to_wstring(std::hash<std::wstring>{}(identity));
        handle_ = CreateMutexW(nullptr, FALSE, name.c_str());
        if (!handle_) throw std::runtime_error("Config write lock unavailable.");
        const DWORD result = WaitForSingleObject(handle_, 0);
        if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED)
        { CloseHandle(handle_); handle_ = nullptr; throw std::runtime_error("Config writer busy."); }
    }
    ~ScopedRuntimeConfigWrite() { if (handle_) { ReleaseMutex(handle_); CloseHandle(handle_); } }
    ScopedRuntimeConfigWrite(const ScopedRuntimeConfigWrite&) = delete;
    ScopedRuntimeConfigWrite& operator=(const ScopedRuntimeConfigWrite&) = delete;
private:
    HANDLE handle_ = nullptr;
};

PresentationStyleSaveOutcome CommitRuntimeConfigContent(const std::filesystem::path& configPath,
    const std::string& content, const RuntimeConfigReadResult* expected = nullptr)
{
    ScopedRuntimeConfigWrite lock(configPath);
    if (content.size() > MaximumRuntimeConfigSizeBytes) return PresentationStyleSaveOutcome::Protected;
    if (expected)
    {
        const auto current = ReadRuntimeConfigFile(configPath);
        if (current.status != expected->status || current.content != expected->content)
            return PresentationStyleSaveOutcome::Conflict;
    }
        if (!configPath.has_parent_path())
        {
            LogFailure(L"resolve parent directory", configPath);
            return PresentationStyleSaveOutcome::Failed;
        }
        const std::filesystem::path directory = configPath.parent_path();
        const DWORD initialDirectoryAttributes =
            GetFileAttributesW(directory.c_str());
        if (initialDirectoryAttributes != INVALID_FILE_ATTRIBUTES
            && ((initialDirectoryAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0
                || (initialDirectoryAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                    != 0))
        {
            LogFailure(L"validate save directory", configPath);
            return PresentationStyleSaveOutcome::Failed;
        }
        if (initialDirectoryAttributes == INVALID_FILE_ATTRIBUTES
            && !IsMissingFileError(GetLastError()))
        {
            LogFailure(L"inspect save directory", configPath);
            return PresentationStyleSaveOutcome::Failed;
        }
        std::filesystem::create_directories(directory);
        const DWORD directoryAttributes = GetFileAttributesW(directory.c_str());
        if (directoryAttributes == INVALID_FILE_ATTRIBUTES
            || (directoryAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0
            || (directoryAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
        {
            LogFailure(L"validate created save directory", configPath);
            return PresentationStyleSaveOutcome::Failed;
        }
        const DWORD targetAttributes = GetFileAttributesW(configPath.c_str());
        if (targetAttributes != INVALID_FILE_ATTRIBUTES
            && (targetAttributes
                & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
                != 0)
        {
            LogFailure(L"validate save target", configPath);
            return PresentationStyleSaveOutcome::Failed;
        }
        if (targetAttributes == INVALID_FILE_ATTRIBUTES
            && !IsMissingFileError(GetLastError()))
        {
            LogFailure(L"inspect save target", configPath);
            return PresentationStyleSaveOutcome::Failed;
        }

        std::filesystem::path temporaryPath;
        HANDLE temporaryFile = INVALID_HANDLE_VALUE;
        DWORD error = ERROR_SUCCESS;
        if (!CreateUniqueTemporaryFile(
                directory,
                temporaryPath,
                temporaryFile,
                error))
        {
            LogWin32Failure(L"temporary file creation", configPath, error);
            return PresentationStyleSaveOutcome::Failed;
        }
        if (!WriteAll(temporaryFile, content, error))
        {
            CleanupTemporaryFile(temporaryFile, temporaryPath);
            LogWin32Failure(L"temporary file write", configPath, error);
            return PresentationStyleSaveOutcome::Failed;
        }
        if (!FlushFileBuffers(temporaryFile))
        {
            error = GetLastError();
            CleanupTemporaryFile(temporaryFile, temporaryPath);
            LogWin32Failure(L"temporary file flush", configPath, error);
            return PresentationStyleSaveOutcome::Failed;
        }

        const HANDLE fileToClose = temporaryFile;
        temporaryFile = INVALID_HANDLE_VALUE;
        if (!CloseHandle(fileToClose))
        {
            error = GetLastError();
            CleanupTemporaryFile(temporaryFile, temporaryPath);
            LogWin32Failure(L"temporary file close", configPath, error);
            return PresentationStyleSaveOutcome::Failed;
        }

        if (expected)
        {
            const auto current = ReadRuntimeConfigFile(configPath);
            if (current.status != expected->status || current.content != expected->content)
            {
                CleanupTemporaryFile(temporaryFile, temporaryPath);
                return PresentationStyleSaveOutcome::Conflict;
            }
        }
        if (!MoveFileExW(
                temporaryPath.c_str(),
                configPath.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            error = GetLastError();
            CleanupTemporaryFile(temporaryFile, temporaryPath);
            LogWin32Failure(L"atomic replace", configPath, error);
            return PresentationStyleSaveOutcome::Failed;
        }
        DesktopPresentationDebugLog::Write(
            std::wstring(L"Runtime tuning saved to ") + configPath.wstring() + L".");
        return PresentationStyleSaveOutcome::Saved;
}
}

RuntimeTuningLoadResult RuntimeTuningStore::LoadWithStatus(
    const std::filesystem::path& configPath,
    const std::filesystem::path& legacyCharacterConfigPath,
    const AIFriendsRuntimeConfig& fallbackConfig) noexcept
{
    RuntimeTuningLoadResult result;
    try
    {
        result.config = fallbackConfig;

        const RuntimeConfigReadResult readResult =
            ReadRuntimeConfigFile(configPath);
        result.sourceFileExists = readResult.sourceFileExists;
        if (readResult.status == RuntimeConfigReadStatus::Missing)
        {
            if (legacyCharacterConfigPath.empty())
            {
                result.status = RuntimeTuningLoadStatus::Missing;
                return result;
            }

            const DWORD legacyAttributes =
                GetFileAttributesW(legacyCharacterConfigPath.c_str());
            if (legacyAttributes == INVALID_FILE_ATTRIBUTES)
            {
                const DWORD error = GetLastError();
                if (IsMissingFileError(error))
                {
                    result.status = RuntimeTuningLoadStatus::Missing;
                }
                else
                {
                    LogLoadIoFailure(
                        L"legacy character config inspection",
                        legacyCharacterConfigPath,
                        error);
                    result.status = RuntimeTuningLoadStatus::IoFailure;
                }
                return result;
            }
            if ((legacyAttributes
                    & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
                != 0)
            {
                LogLoadIoFailure(
                    L"legacy character config inspection",
                    legacyCharacterConfigPath,
                    (legacyAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0
                        ? ERROR_DIRECTORY
                        : ERROR_ACCESS_DENIED);
                result.status = RuntimeTuningLoadStatus::IoFailure;
                return result;
            }

            result.config.character =
                CharacterTuningStore::Load(legacyCharacterConfigPath);
            result.config.onboardingCompleted = true;
            result.config.Validate();
            result.status = RuntimeTuningLoadStatus::Migrated;
            DesktopPresentationDebugLog::Write(
                L"Runtime tuning imported placement from legacy character_tuning.json.");
            return result;
        }
        if (readResult.status == RuntimeConfigReadStatus::IoFailure)
        {
            LogLoadIoFailure(L"read", configPath, readResult.error);
            result.status = RuntimeTuningLoadStatus::IoFailure;
            return result;
        }
        if (readResult.status == RuntimeConfigReadStatus::TooLarge)
        {
            LogOversizedConfig(configPath, readResult.fileSize);
            // The bounded reader cannot safely inspect the schema. Preserve the
            // source exactly as an I/O-protected file rather than guessing that
            // a potentially newer config is corrupt.
            result.status = RuntimeTuningLoadStatus::IoFailure;
            return result;
        }

        try
        {
            const JsonValue root = JsonParser(readResult.content).Parse();
            std::uint64_t sourceSchemaVersion =
                AIFriendsRuntimeConfig::CurrentSchemaVersion;
            if (!ApplyJsonAndMigrateToCurrentSchema(
                    root,
                    result.config,
                    sourceSchemaVersion))
            {
                LogUnsupportedSchemaVersion(result.config.schemaVersion, false);
                result.status =
                    RuntimeTuningLoadStatus::UnsupportedFutureSchema;
                return result;
            }
            result.status = sourceSchemaVersion
                    == static_cast<std::uint64_t>(
                        AIFriendsRuntimeConfig::CurrentSchemaVersion)
                ? RuntimeTuningLoadStatus::Loaded
                : RuntimeTuningLoadStatus::Migrated;
            return result;
        }
        catch (const std::invalid_argument& exception)
        {
            OutputDebugStringA("Runtime tuning parse failed: ");
            OutputDebugStringA(exception.what());
            OutputDebugStringA("\n");
            LogFailure(L"parse", configPath);
            result.config = fallbackConfig;
            result.status = RuntimeTuningLoadStatus::Corrupt;
            return result;
        }
        catch (const std::out_of_range& exception)
        {
            OutputDebugStringA("Runtime tuning parse failed: ");
            OutputDebugStringA(exception.what());
            OutputDebugStringA("\n");
            LogFailure(L"parse", configPath);
            result.config = fallbackConfig;
            result.status = RuntimeTuningLoadStatus::Corrupt;
            return result;
        }
    }
    catch (const std::exception& exception)
    {
        OutputDebugStringA("Runtime tuning load failed: ");
        OutputDebugStringA(exception.what());
        OutputDebugStringA("\n");
        LogFailure(L"load", configPath);
        result.status = RuntimeTuningLoadStatus::IoFailure;
        return result;
    }
    catch (...)
    {
        LogFailure(L"load", configPath);
        result.status = RuntimeTuningLoadStatus::IoFailure;
        return result;
    }
}

AIFriendsRuntimeConfig RuntimeTuningStore::Load(
    const std::filesystem::path& configPath,
    const std::filesystem::path& legacyCharacterConfigPath,
    const AIFriendsRuntimeConfig& fallbackConfig) noexcept
{
    return LoadWithStatus(
        configPath,
        legacyCharacterConfigPath,
        fallbackConfig).config;
}

bool RuntimeTuningStore::Save(
    const std::filesystem::path& configPath,
    const AIFriendsRuntimeConfig& sourceConfig) noexcept
{
    try
    {
        if (sourceConfig.schemaVersion
            != AIFriendsRuntimeConfig::CurrentSchemaVersion)
        {
            LogUnsupportedSchemaVersion(sourceConfig.schemaVersion, true);
            return false;
        }

        AIFriendsRuntimeConfig config = sourceConfig;
        config.Validate();
        if (config.companionRoutine != sourceConfig.companionRoutine)
        {
            DesktopPresentationDebugLog::Write(L"Runtime config save rejected: invalid companion routine.");
            return false;
        }
        std::ostringstream output;

        output << std::fixed << std::setprecision(2)
               << "{\n  \"schemaVersion\": "
               << AIFriendsRuntimeConfig::CurrentSchemaVersion
               << ",\n  \"onboardingCompleted\": "
               << (config.onboardingCompleted ? "true" : "false")
               << ",\n  \"display\": {\n    \"mode\": \""
               << (config.display.mode == DisplayMode::Desktop
                    ? "Desktop"
                    : "Floating")
               << "\",\n    \"floatingAlwaysOnTop\": "
               << (config.display.floatingAlwaysOnTop ? "true" : "false")
               << "\n  },\n  \"startup\": {\n    \"enabled\": "
               << (config.startup.enabled ? "true" : "false")
               << "\n  },\n  \"character\": {\n    \"appearanceId\": ";
        WriteJsonString(output, config.character.appearanceId);
        output << ",\n    \"presentationStyle\": ";
        WriteJsonString(output, config.character.presentationStyle);
        output << ",\n    \"floatingScale\": " << config.character.floatingScale
               << ",\n    \"posesEnabled\": " << (config.character.posesEnabled ? "true" : "false")
               << ",\n    \"effectsEnabled\": " << (config.character.effectsEnabled ? "true" : "false")
               << ",\n    \"ambientMotionEnabled\": " << (config.character.ambientMotionEnabled ? "true" : "false")
               << ",\n    \"placement\": {\n"
               << "      \"x\": " << config.character.placement.x << ",\n"
               << "      \"y\": " << config.character.placement.y << ",\n"
               << "      \"scale\": " << config.character.placement.scale << "\n"
               << "    }\n  },\n  \"desktop\": {\n    \"targetMonitorDevice\": ";
        WriteJsonString(output, config.desktop.targetMonitorDevice);
        output << ",\n    \"sceneId\": ";
        WriteJsonString(output, config.desktop.sceneId);
        output << ",\n    \"videoAutoplay\": " << (config.desktop.videoAutoplay ? "true" : "false")
               << "\n  },\n  \"companionRoutine\": {\n    \"mode\": ";
        WriteJsonString(output, config.companionRoutine.mode);
        output << ",\n    \"workStartMinutes\": " << config.companionRoutine.workStartMinutes
               << ",\n    \"studyStartMinutes\": " << config.companionRoutine.studyStartMinutes
               << ",\n    \"restStartMinutes\": " << config.companionRoutine.restStartMinutes
               << ",\n    \"focusState\": ";
        WriteJsonString(output, config.companionRoutine.focusState);
        output << ",\n    \"focusMinutes\": " << config.companionRoutine.focusMinutes
               << ",\n    \"restMinutes\": " << config.companionRoutine.restMinutes
               << "\n  },\n  \"motion\": {\n"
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
        if (!output)
        {
            LogFailure(L"serialize", configPath);
            return false;
        }

        const std::string content = output.str();
        return CommitRuntimeConfigContent(configPath, content) == PresentationStyleSaveOutcome::Saved;
    }
    catch (...)
    {
        LogFailure(L"save", configPath);
        return false;
    }
}

PresentationStyleSaveOutcome RuntimeTuningStore::SavePresentationStyle(
    const std::filesystem::path& configPath, std::wstring_view expectedStyle,
    std::wstring_view selectedStyle, const AIFriendsRuntimeConfig& missingFileDefaults) noexcept
{
    try
    {
        if (!CharacterTuningConfig::IsPresentationStyleValid(expectedStyle)
            || !CharacterTuningConfig::IsPresentationStyleValid(selectedStyle))
            return PresentationStyleSaveOutcome::Protected;
        ScopedRuntimeConfigWrite lock(configPath);
        const auto read = ReadRuntimeConfigFile(configPath);
        if (read.status == RuntimeConfigReadStatus::Missing)
        {
            if (expectedStyle != L"configured") return PresentationStyleSaveOutcome::Conflict;
            auto candidate = missingFileDefaults;
            candidate.character.presentationStyle = selectedStyle;
            return Save(configPath, candidate) ? PresentationStyleSaveOutcome::Saved : PresentationStyleSaveOutcome::Failed;
        }
        if (read.status != RuntimeConfigReadStatus::Success) return PresentationStyleSaveOutcome::Protected;
        const auto root = JsonParser(read.content).Parse();
        const auto hasDuplicates = [](auto&& self, const JsonValue& node) -> bool
        {
            if (node.duplicateKeys) return true;
            for (const auto& [key, child] : node.object) if (self(self, child)) return true;
            for (const auto& child : node.array) if (self(self, child)) return true;
            return false;
        };
        if (hasDuplicates(hasDuplicates, root)) return PresentationStyleSaveOutcome::Protected;
        auto candidate = AIFriendsRuntimeConfig::BuiltInDefaults();
        std::uint64_t schema = AIFriendsRuntimeConfig::CurrentSchemaVersion;
        if (!ApplyJsonAndMigrateToCurrentSchema(root, candidate, schema)) return PresentationStyleSaveOutcome::Protected;
        if (candidate.character.presentationStyle != expectedStyle) return PresentationStyleSaveOutcome::Conflict;
        if (selectedStyle == expectedStyle) return PresentationStyleSaveOutcome::Saved;
        const std::string value = "\"" + WideToUtf8(selectedStyle) + "\"";
        std::string content = read.content;
        if (const auto* character = Find(root, "character"))
        {
            if (character->type != JsonValue::Type::Object) return PresentationStyleSaveOutcome::Protected;
            if (const auto* existing = Find(*character, "presentationStyle"))
                content.replace(existing->begin, existing->end - existing->begin, value);
            else
                content.insert(character->end - 1, (character->object.empty() ? "" : ",")
                    + std::string("\n    \"presentationStyle\": ") + value + "\n  ");
        }
        else
            content.insert(root.end - 1, (root.object.empty() ? "" : ",")
                + std::string("\n  \"character\": {\"presentationStyle\": ") + value + "}\n");
        return CommitRuntimeConfigContent(configPath, content, &read);
    }
    catch (...) { return PresentationStyleSaveOutcome::Protected; }
}
