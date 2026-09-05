#include "chat/ConversationHistoryStore.h"

#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <array>
#include <cstdint>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace
{
constexpr unsigned int HistoryFormatVersion = 1;
constexpr std::uintmax_t MaximumHistoryFileBytes = 4U * 1024U * 1024U;

class JsonLineReader final
{
public:
    explicit JsonLineReader(std::string_view text) noexcept
        : text_(text)
    {
    }

    void Expect(char expected)
    {
        SkipWhitespace();
        if (position_ >= text_.size() || text_[position_] != expected)
        {
            throw std::runtime_error("invalid conversation history JSON");
        }
        ++position_;
    }

    [[nodiscard]] bool Consume(char value) noexcept
    {
        SkipWhitespace();
        if (position_ >= text_.size() || text_[position_] != value)
        {
            return false;
        }
        ++position_;
        return true;
    }

    [[nodiscard]] std::string ReadString()
    {
        SkipWhitespace();
        if (position_ >= text_.size() || text_[position_] != '"')
        {
            throw std::runtime_error("invalid conversation history JSON string");
        }
        ++position_;

        std::string result;
        while (position_ < text_.size())
        {
            const unsigned char character =
                static_cast<unsigned char>(text_[position_++]);
            if (character == '"')
            {
                return result;
            }
            if (character < 0x20U)
            {
                throw std::runtime_error("invalid control character in history JSON");
            }
            if (character != '\\')
            {
                result.push_back(static_cast<char>(character));
                continue;
            }

            if (position_ >= text_.size())
            {
                throw std::runtime_error("incomplete escape in history JSON");
            }
            const char escaped = text_[position_++];
            switch (escaped)
            {
            case '"':
            case '\\':
            case '/':
                result.push_back(escaped);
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
                ReadEscapedCodePoint(result);
                break;
            default:
                throw std::runtime_error("invalid escape in history JSON");
            }
        }

        throw std::runtime_error("unterminated history JSON string");
    }

    [[nodiscard]] unsigned int ReadUnsignedInteger()
    {
        SkipWhitespace();
        if (position_ >= text_.size() || text_[position_] < '0'
            || text_[position_] > '9')
        {
            throw std::runtime_error("invalid history JSON integer");
        }

        unsigned int value = 0;
        while (position_ < text_.size()
               && text_[position_] >= '0'
               && text_[position_] <= '9')
        {
            const unsigned int digit =
                static_cast<unsigned int>(text_[position_] - '0');
            if (value > (std::numeric_limits<unsigned int>::max() - digit) / 10U)
            {
                throw std::runtime_error("history JSON integer is too large");
            }
            value = value * 10U + digit;
            ++position_;
        }
        return value;
    }

    void ExpectEnd()
    {
        SkipWhitespace();
        if (position_ != text_.size())
        {
            throw std::runtime_error("unexpected data in conversation history JSON");
        }
    }

private:
    [[nodiscard]] static unsigned int HexDigit(char value)
    {
        if (value >= '0' && value <= '9')
        {
            return static_cast<unsigned int>(value - '0');
        }
        if (value >= 'a' && value <= 'f')
        {
            return static_cast<unsigned int>(value - 'a' + 10);
        }
        if (value >= 'A' && value <= 'F')
        {
            return static_cast<unsigned int>(value - 'A' + 10);
        }
        throw std::runtime_error("invalid Unicode escape in history JSON");
    }

    [[nodiscard]] std::uint32_t ReadHexCodeUnit()
    {
        if (text_.size() - position_ < 4)
        {
            throw std::runtime_error("incomplete Unicode escape in history JSON");
        }

        std::uint32_t value = 0;
        for (int index = 0; index < 4; ++index)
        {
            value = value * 16U + HexDigit(text_[position_++]);
        }
        return value;
    }

    static void AppendUtf8(std::string& output, std::uint32_t codePoint)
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
            throw std::runtime_error("invalid Unicode code point in history JSON");
        }
    }

    void ReadEscapedCodePoint(std::string& output)
    {
        const std::uint32_t first = ReadHexCodeUnit();
        if (first >= 0xD800U && first <= 0xDBFFU)
        {
            if (text_.size() - position_ < 6
                || text_[position_] != '\\'
                || text_[position_ + 1] != 'u')
            {
                throw std::runtime_error("incomplete surrogate pair in history JSON");
            }
            position_ += 2;
            const std::uint32_t second = ReadHexCodeUnit();
            if (second < 0xDC00U || second > 0xDFFFU)
            {
                throw std::runtime_error("invalid surrogate pair in history JSON");
            }
            AppendUtf8(
                output,
                0x10000U + ((first - 0xD800U) << 10U) + (second - 0xDC00U));
            return;
        }
        if (first >= 0xDC00U && first <= 0xDFFFU)
        {
            throw std::runtime_error("unpaired surrogate in history JSON");
        }
        AppendUtf8(output, first);
    }

    void SkipWhitespace() noexcept
    {
        while (position_ < text_.size())
        {
            const char character = text_[position_];
            if (character != ' ' && character != '\t'
                && character != '\r' && character != '\n')
            {
                break;
            }
            ++position_;
        }
    }

    std::string_view text_;
    std::size_t position_ = 0;
};

std::wstring Utf8ToWide(std::string_view text)
{
    if (text.empty())
    {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        throw std::runtime_error("history string is too large");
    }

    const int textLength = static_cast<int>(text.size());
    const int wideLength = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), textLength, nullptr, 0);
    if (wideLength <= 0)
    {
        throw std::runtime_error("history contains invalid UTF-8");
    }

    std::wstring result(static_cast<std::size_t>(wideLength), L'\0');
    if (MultiByteToWideChar(
            CP_UTF8,
            MB_ERR_INVALID_CHARS,
            text.data(),
            textLength,
            result.data(),
            wideLength) != wideLength)
    {
        throw std::runtime_error("history UTF-8 conversion failed");
    }
    return result;
}

std::string WideToUtf8(std::wstring_view text)
{
    if (text.empty())
    {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        throw std::runtime_error("history string is too large");
    }

    const int textLength = static_cast<int>(text.size());
    const int utf8Length = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        text.data(),
        textLength,
        nullptr,
        0,
        nullptr,
        nullptr);
    if (utf8Length <= 0)
    {
        throw std::runtime_error("history contains invalid Unicode text");
    }

    std::string result(static_cast<std::size_t>(utf8Length), '\0');
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            text.data(),
            textLength,
            result.data(),
            utf8Length,
            nullptr,
            nullptr) != utf8Length)
    {
        throw std::runtime_error("history UTF-8 conversion failed");
    }
    return result;
}

void WriteJsonString(std::ostream& output, std::wstring_view text)
{
    const std::string utf8 = WideToUtf8(text);
    output.put('"');
    for (const unsigned char character : utf8)
    {
        switch (character)
        {
        case '"':
            output << "\\\"";
            break;
        case '\\':
            output << "\\\\";
            break;
        case '\b':
            output << "\\b";
            break;
        case '\f':
            output << "\\f";
            break;
        case '\n':
            output << "\\n";
            break;
        case '\r':
            output << "\\r";
            break;
        case '\t':
            output << "\\t";
            break;
        default:
            if (character < 0x20U)
            {
                constexpr char HexDigits[] = "0123456789abcdef";
                output << "\\u00"
                       << HexDigits[(character >> 4U) & 0x0FU]
                       << HexDigits[character & 0x0FU];
            }
            else
            {
                output.put(static_cast<char>(character));
            }
            break;
        }
    }
    output.put('"');
}

unsigned int ParseVersionLine(std::string_view line)
{
    JsonLineReader reader(line);
    reader.Expect('{');
    if (reader.ReadString() != "version")
    {
        throw std::runtime_error("conversation history version is missing");
    }
    reader.Expect(':');
    const unsigned int version = reader.ReadUnsignedInteger();
    reader.Expect('}');
    reader.ExpectEnd();
    return version;
}

ChatMessage ParseMessageLine(std::string_view line)
{
    JsonLineReader reader(line);
    reader.Expect('{');

    std::string role;
    std::string content;
    bool hasRole = false;
    bool hasContent = false;
    while (!reader.Consume('}'))
    {
        const std::string key = reader.ReadString();
        reader.Expect(':');
        const std::string value = reader.ReadString();
        if (key == "role" && !hasRole)
        {
            role = value;
            hasRole = true;
        }
        else if (key == "content" && !hasContent)
        {
            content = value;
            hasContent = true;
        }
        else
        {
            throw std::runtime_error("invalid conversation history message field");
        }

        if (reader.Consume('}'))
        {
            break;
        }
        reader.Expect(',');
    }
    reader.ExpectEnd();

    if (!hasRole || !hasContent || content.empty())
    {
        throw std::runtime_error("incomplete conversation history message");
    }

    ChatMessageRole messageRole;
    if (role == "user")
    {
        messageRole = ChatMessageRole::User;
    }
    else if (role == "assistant")
    {
        messageRole = ChatMessageRole::Assistant;
    }
    else
    {
        throw std::runtime_error("invalid conversation history role");
    }
    return ChatMessage{messageRole, Utf8ToWide(content)};
}

std::wstring RoleName(ChatMessageRole role)
{
    switch (role)
    {
    case ChatMessageRole::User:
        return L"user";
    case ChatMessageRole::Assistant:
        return L"assistant";
    }
    throw std::runtime_error("invalid conversation history role");
}

void LogCount(std::wstring_view operation, std::size_t count) noexcept
{
    try
    {
        std::wostringstream message;
        message << L"Conversation history " << operation << L": "
                << count << L" messages";
        DesktopPresentationDebugLog::Write(message.str());
    }
    catch (...)
    {
        OutputDebugStringW(L"Conversation history log formatting failed.\n");
    }
}

void LogFailure(
    std::wstring_view operation,
    const std::filesystem::path& path,
    std::wstring_view reason) noexcept
{
    try
    {
        std::wostringstream message;
        message << L"Conversation history " << operation << L" failed: "
                << reason << L" [" << path.wstring() << L"]";
        DesktopPresentationDebugLog::Write(message.str());
    }
    catch (...)
    {
        OutputDebugStringW(L"Conversation history failure logging failed.\n");
    }
}
}

void ConversationHistoryStore::SetPath(std::filesystem::path path)
{
    path_ = std::move(path);
    lastLoadStatus_ = StoreLoadStatus::NotLoaded;
}

std::vector<ChatMessage> ConversationHistoryStore::Load() const noexcept
{
    lastLoadStatus_ = StoreLoadStatus::Error;
    if (path_.empty())
    {
        return {};
    }

    try
    {
        std::error_code fileError;
        if (!std::filesystem::exists(path_, fileError))
        {
            if (fileError)
            {
                throw std::system_error(fileError, "history file lookup failed");
            }
            lastLoadStatus_ = StoreLoadStatus::Missing;
            LogCount(L"loaded", 0);
            return {};
        }

        const std::uintmax_t fileSize = std::filesystem::file_size(path_, fileError);
        if (fileError)
        {
            throw std::system_error(fileError, "history file size lookup failed");
        }
        if (fileSize == 0)
        {
            lastLoadStatus_ = StoreLoadStatus::Loaded;
            LogCount(L"loaded", 0);
            return {};
        }
        if (fileSize > MaximumHistoryFileBytes)
        {
            throw std::runtime_error("history file exceeds the safety limit");
        }

        std::ifstream input(path_, std::ios::binary);
        if (!input)
        {
            throw std::runtime_error("history file could not be opened");
        }

        std::string line;
        bool versionRead = false;
        std::vector<ChatMessage> messages;
        while (std::getline(input, line))
        {
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            if (line.empty())
            {
                continue;
            }

            if (!versionRead)
            {
                if (ParseVersionLine(line) != HistoryFormatVersion)
                {
                    throw std::runtime_error("unsupported conversation history version");
                }
                versionRead = true;
                continue;
            }
            messages.push_back(ParseMessageLine(line));
        }
        if (input.bad())
        {
            throw std::runtime_error("history file read failed");
        }
        if (!versionRead)
        {
            throw std::runtime_error("conversation history version is missing");
        }

        if (messages.size() > MaximumMessages)
        {
            messages.erase(
                messages.begin(),
                messages.end() - static_cast<std::ptrdiff_t>(MaximumMessages));
        }
        LogCount(L"loaded", messages.size());
        lastLoadStatus_ = StoreLoadStatus::Loaded;
        return messages;
    }
    catch (const std::exception& exception)
    {
        wchar_t reason[512]{};
        if (MultiByteToWideChar(
                CP_ACP,
                0,
                exception.what(),
                -1,
                reason,
                static_cast<int>(_countof(reason))) == 0)
        {
            LogFailure(L"load", path_, L"unknown error");
        }
        else
        {
            LogFailure(L"load", path_, reason);
        }
    }
    catch (...)
    {
        LogFailure(L"load", path_, L"unknown error");
    }
    return {};
}

bool ConversationHistoryStore::Clear() const noexcept
{
    if (path_.empty())
    {
        return false;
    }
    try
    {
        std::filesystem::path temporaryPath = path_;
        temporaryPath += L".tmp";
        const std::array paths{path_, temporaryPath};
        for (const std::filesystem::path& path : paths)
        {
            std::error_code error;
            if (std::filesystem::exists(path, error)
                && !std::filesystem::remove(path, error))
            {
                return false;
            }
            if (error)
            {
                return false;
            }
        }
        LogCount(L"cleared", 0);
        return true;
    }
    catch (...)
    {
    }
    LogFailure(L"clear", path_, L"file removal failed");
    return false;
}

bool ConversationHistoryStore::Save(
    const std::vector<ChatMessage>& messages) const noexcept
{
    if (path_.empty())
    {
        return false;
    }

    std::filesystem::path temporaryPath = path_;
    temporaryPath += L".tmp";
    try
    {
        std::error_code directoryError;
        std::filesystem::create_directories(path_.parent_path(), directoryError);
        if (directoryError)
        {
            throw std::system_error(directoryError, "history directory creation failed");
        }

        std::ofstream output(
            temporaryPath,
            std::ios::binary | std::ios::trunc);
        if (!output)
        {
            throw std::runtime_error("temporary history file could not be opened");
        }

        output << "{\"version\":" << HistoryFormatVersion << "}\n";
        const std::size_t firstMessage =
            messages.size() > MaximumMessages
                ? messages.size() - MaximumMessages
                : 0;
        for (std::size_t index = firstMessage; index < messages.size(); ++index)
        {
            const ChatMessage& message = messages[index];
            output << "{\"role\":";
            WriteJsonString(output, RoleName(message.role));
            output << ",\"content\":";
            WriteJsonString(output, message.content);
            output << "}\n";
        }
        output.flush();
        if (!output)
        {
            throw std::runtime_error("temporary history file write failed");
        }
        output.close();
        if (!output)
        {
            throw std::runtime_error("temporary history file close failed");
        }

        if (!MoveFileExW(
                temporaryPath.c_str(),
                path_.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            const DWORD error = GetLastError();
            std::wostringstream reason;
            reason << L"atomic replace failed with Win32 error " << error;
            LogFailure(L"save", path_, reason.str());
            std::error_code cleanupError;
            std::filesystem::remove(temporaryPath, cleanupError);
            return false;
        }

        LogCount(L"saved", messages.size() - firstMessage);
        return true;
    }
    catch (const std::exception& exception)
    {
        wchar_t reason[512]{};
        if (MultiByteToWideChar(
                CP_ACP,
                0,
                exception.what(),
                -1,
                reason,
                static_cast<int>(_countof(reason))) == 0)
        {
            LogFailure(L"save", path_, L"unknown error");
        }
        else
        {
            LogFailure(L"save", path_, reason);
        }
    }
    catch (...)
    {
        LogFailure(L"save", path_, L"unknown error");
    }

    std::error_code cleanupError;
    std::filesystem::remove(temporaryPath, cleanupError);
    return false;
}
