#include "memory/MemoryJson.h"

#include <Windows.h>

#include <algorithm>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace
{
constexpr std::size_t MaximumJsonDepth = 32;

unsigned int ParseHexDigit(char character)
{
    if (character >= '0' && character <= '9')
    {
        return static_cast<unsigned int>(character - '0');
    }
    if (character >= 'a' && character <= 'f')
    {
        return static_cast<unsigned int>(character - 'a' + 10);
    }
    if (character >= 'A' && character <= 'F')
    {
        return static_cast<unsigned int>(character - 'A' + 10);
    }
    throw std::runtime_error("memory JSON contains an invalid Unicode escape");
}

void AppendCodePoint(std::string& output, std::uint32_t codePoint)
{
    if (codePoint <= 0x7FU)
    {
        output.push_back(static_cast<char>(codePoint));
    }
    else if (codePoint <= 0x7FFU)
    {
        output.push_back(static_cast<char>(0xC0U | (codePoint >> 6U)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    }
    else if (codePoint <= 0xFFFFU)
    {
        output.push_back(static_cast<char>(0xE0U | (codePoint >> 12U)));
        output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    }
    else if (codePoint <= 0x10FFFFU)
    {
        output.push_back(static_cast<char>(0xF0U | (codePoint >> 18U)));
        output.push_back(static_cast<char>(0x80U | ((codePoint >> 12U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    }
    else
    {
        throw std::runtime_error("memory JSON contains an invalid code point");
    }
}

class Parser final
{
public:
    explicit Parser(std::string_view json) noexcept
        : json_(json)
    {
    }

    MemoryJson::Value ParseDocument()
    {
        MemoryJson::Value value = ParseValue(0);
        SkipWhitespace();
        if (position_ != json_.size())
        {
            throw std::runtime_error("memory JSON has trailing content");
        }
        return value;
    }

private:
    MemoryJson::Value ParseValue(std::size_t depth)
    {
        if (depth > MaximumJsonDepth)
        {
            throw std::runtime_error("memory JSON nesting is too deep");
        }
        SkipWhitespace();
        if (position_ >= json_.size())
        {
            throw std::runtime_error("memory JSON is incomplete");
        }

        switch (json_[position_])
        {
        case '{':
            return ParseObject(depth + 1);
        case '[':
            return ParseArray(depth + 1);
        case '"':
        {
            MemoryJson::Value value;
            value.type = MemoryJson::ValueType::String;
            value.stringValue = ParseString();
            return value;
        }
        case 't':
            ExpectLiteral("true");
            return MemoryJson::Value{MemoryJson::ValueType::Boolean, true};
        case 'f':
            ExpectLiteral("false");
            return MemoryJson::Value{MemoryJson::ValueType::Boolean, false};
        case 'n':
            ExpectLiteral("null");
            return MemoryJson::Value{};
        default:
            return ParseInteger();
        }
    }

    MemoryJson::Value ParseObject(std::size_t depth)
    {
        Expect('{');
        MemoryJson::Value object;
        object.type = MemoryJson::ValueType::Object;
        SkipWhitespace();
        if (Consume('}'))
        {
            return object;
        }

        while (true)
        {
            const std::string name = ParseString();
            if (std::find(
                    object.memberNames.begin(),
                    object.memberNames.end(),
                    name) != object.memberNames.end())
            {
                throw std::runtime_error("memory JSON contains a duplicate member");
            }
            Expect(':');
            object.memberNames.push_back(name);
            object.values.push_back(ParseValue(depth));
            if (Consume('}'))
            {
                return object;
            }
            Expect(',');
        }
    }

    MemoryJson::Value ParseArray(std::size_t depth)
    {
        Expect('[');
        MemoryJson::Value array;
        array.type = MemoryJson::ValueType::Array;
        SkipWhitespace();
        if (Consume(']'))
        {
            return array;
        }

        while (true)
        {
            array.values.push_back(ParseValue(depth));
            if (Consume(']'))
            {
                return array;
            }
            Expect(',');
        }
    }

    MemoryJson::Value ParseInteger()
    {
        SkipWhitespace();
        const std::size_t start = position_;
        if (position_ < json_.size() && json_[position_] == '-')
        {
            ++position_;
        }
        if (position_ >= json_.size()
            || json_[position_] < '0'
            || json_[position_] > '9')
        {
            throw std::runtime_error("memory JSON value is invalid");
        }
        if (json_[position_] == '0')
        {
            ++position_;
            if (position_ < json_.size()
                && json_[position_] >= '0'
                && json_[position_] <= '9')
            {
                throw std::runtime_error("memory JSON integer has a leading zero");
            }
        }
        else
        {
            while (position_ < json_.size()
                   && json_[position_] >= '0'
                   && json_[position_] <= '9')
            {
                ++position_;
            }
        }
        if (position_ < json_.size()
            && (json_[position_] == '.'
                || json_[position_] == 'e'
                || json_[position_] == 'E'))
        {
            throw std::runtime_error("memory JSON requires integer numbers");
        }

        std::int64_t integer = 0;
        const char* first = json_.data() + start;
        const char* last = json_.data() + position_;
        const auto result = std::from_chars(first, last, integer);
        if (result.ec != std::errc{} || result.ptr != last)
        {
            throw std::runtime_error("memory JSON integer is out of range");
        }

        MemoryJson::Value value;
        value.type = MemoryJson::ValueType::Integer;
        value.integerValue = integer;
        return value;
    }

    std::string ParseString()
    {
        SkipWhitespace();
        ExpectRaw('"');
        std::string result;
        while (position_ < json_.size())
        {
            const unsigned char character =
                static_cast<unsigned char>(json_[position_++]);
            if (character == '"')
            {
                return result;
            }
            if (character < 0x20U)
            {
                throw std::runtime_error("memory JSON contains a control character");
            }
            if (character != '\\')
            {
                result.push_back(static_cast<char>(character));
                continue;
            }

            if (position_ >= json_.size())
            {
                throw std::runtime_error("memory JSON escape is incomplete");
            }
            const char escape = json_[position_++];
            switch (escape)
            {
            case '"':
            case '\\':
            case '/':
                result.push_back(escape);
                break;
            case 'b':
                result.push_back('\b');
                break;
            case 'f':
                result.push_back('\f');
                break;
            case 'n':
                result.push_back('\n');
                break;
            case 'r':
                result.push_back('\r');
                break;
            case 't':
                result.push_back('\t');
                break;
            case 'u':
                ParseUnicodeEscape(result);
                break;
            default:
                throw std::runtime_error("memory JSON escape is invalid");
            }
        }
        throw std::runtime_error("memory JSON string is unterminated");
    }

    void ParseUnicodeEscape(std::string& output)
    {
        std::uint32_t codePoint = ReadHexCodeUnit();
        if (codePoint >= 0xD800U && codePoint <= 0xDBFFU)
        {
            if (json_.size() - position_ < 6
                || json_[position_] != '\\'
                || json_[position_ + 1] != 'u')
            {
                throw std::runtime_error("memory JSON surrogate pair is incomplete");
            }
            position_ += 2;
            const std::uint32_t lowSurrogate = ReadHexCodeUnit();
            if (lowSurrogate < 0xDC00U || lowSurrogate > 0xDFFFU)
            {
                throw std::runtime_error("memory JSON surrogate pair is invalid");
            }
            codePoint = 0x10000U
                + ((codePoint - 0xD800U) << 10U)
                + (lowSurrogate - 0xDC00U);
        }
        else if (codePoint >= 0xDC00U && codePoint <= 0xDFFFU)
        {
            throw std::runtime_error("memory JSON contains an unmatched surrogate");
        }
        AppendCodePoint(output, codePoint);
    }

    std::uint32_t ReadHexCodeUnit()
    {
        if (json_.size() - position_ < 4)
        {
            throw std::runtime_error("memory JSON Unicode escape is incomplete");
        }
        std::uint32_t value = 0;
        for (int index = 0; index < 4; ++index)
        {
            value = (value << 4U) | ParseHexDigit(json_[position_++]);
        }
        return value;
    }

    void ExpectLiteral(std::string_view literal)
    {
        if (json_.substr(position_, literal.size()) != literal)
        {
            throw std::runtime_error("memory JSON literal is invalid");
        }
        position_ += literal.size();
    }

    void SkipWhitespace() noexcept
    {
        while (position_ < json_.size())
        {
            const char character = json_[position_];
            if (character != ' '
                && character != '\t'
                && character != '\r'
                && character != '\n')
            {
                break;
            }
            ++position_;
        }
    }

    bool Consume(char character) noexcept
    {
        SkipWhitespace();
        if (position_ >= json_.size() || json_[position_] != character)
        {
            return false;
        }
        ++position_;
        return true;
    }

    void Expect(char character)
    {
        SkipWhitespace();
        ExpectRaw(character);
    }

    void ExpectRaw(char character)
    {
        if (position_ >= json_.size() || json_[position_] != character)
        {
            throw std::runtime_error("memory JSON structure is invalid");
        }
        ++position_;
    }

    std::string_view json_;
    std::size_t position_ = 0;
};
}

const MemoryJson::Value* MemoryJson::Value::FindMember(
    std::string_view name) const noexcept
{
    if (type != ValueType::Object)
    {
        return nullptr;
    }
    for (std::size_t index = 0; index < memberNames.size(); ++index)
    {
        if (memberNames[index] == name)
        {
            return &values[index];
        }
    }
    return nullptr;
}

bool MemoryJson::Value::HasExactlyMembers(
    std::initializer_list<std::string_view> names) const noexcept
{
    if (type != ValueType::Object || memberNames.size() != names.size())
    {
        return false;
    }
    return std::all_of(
        names.begin(),
        names.end(),
        [this](std::string_view name)
        {
            return FindMember(name) != nullptr;
        });
}

MemoryJson::Value MemoryJson::Parse(std::string_view json)
{
    return Parser(json).ParseDocument();
}

std::wstring MemoryJson::Utf8ToWide(std::string_view text)
{
    if (text.empty())
    {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        throw std::length_error("memory UTF-8 string is too large");
    }

    const int sourceLength = static_cast<int>(text.size());
    const int requiredLength = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        text.data(),
        sourceLength,
        nullptr,
        0);
    if (requiredLength <= 0)
    {
        throw std::runtime_error("memory JSON contains invalid UTF-8");
    }

    std::wstring wideText(static_cast<std::size_t>(requiredLength), L'\0');
    if (MultiByteToWideChar(
            CP_UTF8,
            MB_ERR_INVALID_CHARS,
            text.data(),
            sourceLength,
            wideText.data(),
            requiredLength) != requiredLength)
    {
        throw std::runtime_error("memory UTF-8 conversion failed");
    }
    return wideText;
}

std::string MemoryJson::WideToUtf8(std::wstring_view text)
{
    if (text.empty())
    {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        throw std::length_error("memory Unicode string is too large");
    }

    const int sourceLength = static_cast<int>(text.size());
    const int requiredLength = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        text.data(),
        sourceLength,
        nullptr,
        0,
        nullptr,
        nullptr);
    if (requiredLength <= 0)
    {
        throw std::runtime_error("memory text contains invalid Unicode");
    }

    std::string utf8Text(static_cast<std::size_t>(requiredLength), '\0');
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            text.data(),
            sourceLength,
            utf8Text.data(),
            requiredLength,
            nullptr,
            nullptr) != requiredLength)
    {
        throw std::runtime_error("memory Unicode conversion failed");
    }
    return utf8Text;
}

void MemoryJson::AppendEscapedString(
    std::string& json,
    std::string_view utf8Text)
{
    json.push_back('"');
    for (const unsigned char character : utf8Text)
    {
        switch (character)
        {
        case '"':
            json += "\\\"";
            break;
        case '\\':
            json += "\\\\";
            break;
        case '\b':
            json += "\\b";
            break;
        case '\f':
            json += "\\f";
            break;
        case '\n':
            json += "\\n";
            break;
        case '\r':
            json += "\\r";
            break;
        case '\t':
            json += "\\t";
            break;
        default:
            if (character < 0x20U)
            {
                constexpr char HexDigits[] = "0123456789abcdef";
                json += "\\u00";
                json.push_back(HexDigits[(character >> 4U) & 0x0FU]);
                json.push_back(HexDigits[character & 0x0FU]);
            }
            else
            {
                json.push_back(static_cast<char>(character));
            }
            break;
        }
    }
    json.push_back('"');
}

void MemoryJson::AppendEscapedString(
    std::string& json,
    std::wstring_view wideText)
{
    AppendEscapedString(json, WideToUtf8(wideText));
}
