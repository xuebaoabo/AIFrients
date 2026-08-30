#include "tuning/RuntimeTuningStore.h"

#include "platform/windows/DesktopPresentationDebugLog.h"
#include "tuning/CharacterTuningStore.h"

#include <Windows.h>

#include <cmath>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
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
        value.number = std::stod(std::string(json_.substr(start, position_ - start)));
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
    if (const JsonValue* dialogue = Find(root, "dialogue"))
    {
        AssignString(Find(*dialogue, "provider"), config.dialogue.provider);
        AssignString(Find(*dialogue, "endpoint"), config.dialogue.endpoint);
        AssignString(Find(*dialogue, "model"), config.dialogue.model);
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
               << "    }\n  },\n  \"dialogue\": {\n    \"provider\": ";
        WriteJsonString(output, config.dialogue.provider);
        output << ",\n    \"endpoint\": ";
        WriteJsonString(output, config.dialogue.endpoint);
        output << ",\n    \"model\": ";
        WriteJsonString(output, config.dialogue.model);
        output << "\n  },\n  \"voice\": {\n    \"enabled\": "
               << (config.voice.enabled ? "true" : "false")
               << ",\n    \"engine\": ";
        WriteJsonString(output, config.voice.engine);
        output << ",\n    \"modelsRoot\": ";
        WriteJsonString(output, config.voice.modelsRoot.wstring());
        output << ",\n    \"modelDir\": ";
        WriteJsonString(output, config.voice.modelDir.wstring());
        output << ",\n    \"benchmarkDir\": ";
        WriteJsonString(output, config.voice.benchmarkDir.wstring());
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
