#include "tuning/CharacterTuningStore.h"

#include "platform/windows/DesktopPresentationDebugLog.h"

#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace
{
class ConfigJsonReader final
{
public:
    explicit ConfigJsonReader(std::string_view json) noexcept
        : json_(json)
    {
    }

    CharacterTuningConfig Read()
    {
        CharacterTuningConfig config = CharacterTuningConfig::Defaults();
        SkipWhitespace();
        Expect('{');
        ReadObject(
            [this, &config](const std::string& name)
            {
                if (name == "placement")
                {
                    ReadPlacement(config.placement);
                }
                else
                {
                    SkipValue();
                }
            });
        SkipWhitespace();
        if (position_ != json_.size())
        {
            throw std::invalid_argument("Unexpected content after the root object.");
        }
        config.Validate();
        return config;
    }

private:
    template <typename PropertyReader>
    void ReadObject(PropertyReader&& readProperty)
    {
        SkipWhitespace();
        if (Consume('}'))
        {
            return;
        }

        while (true)
        {
            SkipWhitespace();
            const std::string name = ReadString();
            SkipWhitespace();
            Expect(':');
            SkipWhitespace();
            readProperty(name);
            SkipWhitespace();
            if (Consume('}'))
            {
                return;
            }
            Expect(',');
        }
    }

    void ReadPlacement(CharacterPlacementTuning& placement)
    {
        Expect('{');
        ReadObject(
            [this, &placement](const std::string& name)
            {
                if (name == "x")
                {
                    placement.x = ReadFloatOrDefault(
                        CharacterPlacementTuning::DefaultX);
                }
                else if (name == "y")
                {
                    placement.y = ReadFloatOrDefault(
                        CharacterPlacementTuning::DefaultY);
                }
                else if (name == "scale")
                {
                    placement.scale = ReadFloatOrDefault(
                        CharacterPlacementTuning::DefaultScale);
                }
                else
                {
                    SkipValue();
                }
            });
    }

    float ReadFloatOrDefault(float defaultValue)
    {
        const std::size_t start = position_;
        if (position_ < json_.size() && json_[position_] == '-')
        {
            ++position_;
        }
        while (position_ < json_.size()
               && json_[position_] >= '0' && json_[position_] <= '9')
        {
            ++position_;
        }
        if (position_ < json_.size() && json_[position_] == '.')
        {
            ++position_;
            while (position_ < json_.size()
                   && json_[position_] >= '0' && json_[position_] <= '9')
            {
                ++position_;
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
            while (position_ < json_.size()
                   && json_[position_] >= '0' && json_[position_] <= '9')
            {
                ++position_;
            }
        }

        if (position_ == start)
        {
            SkipValue();
            return defaultValue;
        }

        float value = defaultValue;
        const std::string_view token = json_.substr(start, position_ - start);
        const auto result = std::from_chars(
            token.data(), token.data() + token.size(), value);
        return result.ec == std::errc{} && result.ptr == token.data() + token.size()
            && std::isfinite(value)
            ? value
            : defaultValue;
    }

    std::string ReadString()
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
            if (character == '\\')
            {
                if (position_ >= json_.size())
                {
                    break;
                }
                const char escaped = json_[position_++];
                if (escaped == '"' || escaped == '\\' || escaped == '/')
                {
                    result.push_back(escaped);
                    continue;
                }
                if (escaped == 'b' || escaped == 'f' || escaped == 'n'
                    || escaped == 'r' || escaped == 't')
                {
                    result.push_back(' ');
                    continue;
                }
                if (escaped == 'u')
                {
                    if (position_ + 4 > json_.size())
                    {
                        break;
                    }
                    position_ += 4;
                    result.push_back('?');
                    continue;
                }
                break;
            }
            if (static_cast<unsigned char>(character) < 0x20)
            {
                break;
            }
            result.push_back(character);
        }
        throw std::invalid_argument("Invalid JSON string.");
    }

    void SkipValue()
    {
        SkipWhitespace();
        if (position_ >= json_.size())
        {
            throw std::invalid_argument("Expected a JSON value.");
        }

        if (json_[position_] == '"')
        {
            static_cast<void>(ReadString());
            return;
        }
        if (json_[position_] == '{')
        {
            ++position_;
            ReadObject([this](const std::string&) { SkipValue(); });
            return;
        }
        if (json_[position_] == '[')
        {
            ++position_;
            SkipWhitespace();
            if (Consume(']'))
            {
                return;
            }
            while (true)
            {
                SkipValue();
                SkipWhitespace();
                if (Consume(']'))
                {
                    return;
                }
                Expect(',');
            }
        }

        if (json_.substr(position_, 4) == "true"
            || json_.substr(position_, 4) == "null")
        {
            position_ += 4;
            return;
        }
        if (json_.substr(position_, 5) == "false")
        {
            position_ += 5;
            return;
        }

        if (json_[position_] == '-')
        {
            ++position_;
        }
        if (position_ >= json_.size()
            || json_[position_] < '0' || json_[position_] > '9')
        {
            throw std::invalid_argument("Invalid JSON value.");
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
            if (position_ == fractionStart)
            {
                throw std::invalid_argument("Invalid JSON number.");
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
            if (position_ == exponentStart)
            {
                throw std::invalid_argument("Invalid JSON number exponent.");
            }
        }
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

    void Expect(char expected)
    {
        if (!Consume(expected))
        {
            throw std::invalid_argument("Invalid character tuning JSON structure.");
        }
    }

    std::string_view json_;
    std::size_t position_ = 0;
};

void LogStoreFailure(const wchar_t* operation, const std::filesystem::path& path) noexcept
{
    std::wstring message = L"Character tuning ";
    message += operation;
    message += L" failed for ";
    message += path.wstring();
    message += L"; using safe in-memory values.";
    DesktopPresentationDebugLog::Write(message);
}
}

std::filesystem::path CharacterTuningStore::GetConfigPath(
    const std::filesystem::path& executableDirectory)
{
    return executableDirectory / L"config" / L"character_tuning.json";
}

CharacterTuningConfig CharacterTuningStore::Load(
    const std::filesystem::path& configPath) noexcept
{
    CharacterTuningConfig defaults = CharacterTuningConfig::Defaults();
    try
    {
        if (!std::filesystem::exists(configPath))
        {
            return defaults;
        }

        std::ifstream input(configPath, std::ios::binary);
        if (!input)
        {
            LogStoreFailure(L"load", configPath);
            return defaults;
        }
        std::ostringstream content;
        content << input.rdbuf();
        if (!input.good() && !input.eof())
        {
            LogStoreFailure(L"read", configPath);
            return defaults;
        }
        return ConfigJsonReader(content.str()).Read();
    }
    catch (const std::exception& exception)
    {
        OutputDebugStringA("Character tuning parse failed: ");
        OutputDebugStringA(exception.what());
        OutputDebugStringA("\n");
        LogStoreFailure(L"parse", configPath);
        return defaults;
    }
    catch (...)
    {
        OutputDebugStringA("Character tuning parse failed with an unknown error.\n");
        LogStoreFailure(L"parse", configPath);
        return defaults;
    }
}

bool CharacterTuningStore::Save(
    const std::filesystem::path& configPath,
    const CharacterTuningConfig& config) noexcept
{
    try
    {
        CharacterTuningConfig validated = config;
        validated.Validate();
        std::filesystem::create_directories(configPath.parent_path());

        std::ofstream output(configPath, std::ios::binary | std::ios::trunc);
        if (!output)
        {
            LogStoreFailure(L"save", configPath);
            return false;
        }
        output << std::fixed << std::setprecision(2)
               << "{\n"
               << "  \"placement\": {\n"
               << "    \"x\": " << validated.placement.x << ",\n"
               << "    \"y\": " << validated.placement.y << ",\n"
               << "    \"scale\": " << validated.placement.scale << "\n"
               << "  }\n"
               << "}\n";
        output.close();
        if (!output)
        {
            LogStoreFailure(L"write", configPath);
            return false;
        }
        DesktopPresentationDebugLog::Write(
            std::wstring(L"Character tuning saved to ") + configPath.wstring() + L".");
        return true;
    }
    catch (...)
    {
        LogStoreFailure(L"save", configPath);
        return false;
    }
}
