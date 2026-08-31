#include "chat/ChatClient.h"

#include "character/XiaomianPrompt.h"

#include <Windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
constexpr wchar_t HttpMethod[] = L"POST";
constexpr wchar_t ContentTypeHeader[] = L"Content-Type: application/json; charset=utf-8\r\n";
constexpr wchar_t AcceptHeader[] = L"Accept: application/json\r\n";
constexpr int ResolveTimeoutMilliseconds = 5000;
constexpr int ConnectTimeoutMilliseconds = 5000;
constexpr int SendTimeoutMilliseconds = 10000;
constexpr int ReceiveTimeoutMilliseconds = 35000;
constexpr std::size_t MaximumMessageCharacters = 4000;
constexpr std::size_t MaximumAuxiliaryCharacters = 24000;
constexpr std::size_t MaximumResponseBytes = 4 * 1024 * 1024;

class WinHttpHandle final
{
public:
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET handle) noexcept
        : handle_(handle)
    {
    }

    ~WinHttpHandle()
    {
        Reset();
    }

    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;

    WinHttpHandle(WinHttpHandle&& other) noexcept
        : handle_(std::exchange(other.handle_, nullptr))
    {
    }

    WinHttpHandle& operator=(WinHttpHandle&& other) noexcept
    {
        if (this != &other)
        {
            Reset();
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    [[nodiscard]] HINTERNET Get() const noexcept
    {
        return handle_;
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return handle_ != nullptr;
    }

private:
    void Reset() noexcept
    {
        if (handle_ != nullptr)
        {
            WinHttpCloseHandle(handle_);
            handle_ = nullptr;
        }
    }

    HINTERNET handle_ = nullptr;
};

[[noreturn]] void ThrowLastError(const char* stage)
{
    throw std::system_error(
        static_cast<int>(GetLastError()),
        std::system_category(),
        stage);
}

std::wstring ResolveChatEndpoint(std::wstring endpoint)
{
    if (endpoint.empty())
    {
        throw std::invalid_argument("Ollama endpoint must not be empty.");
    }
    while (!endpoint.empty() && endpoint.back() == L'/')
    {
        endpoint.pop_back();
    }
    constexpr std::wstring_view ChatPath = L"/api/chat";
    if (endpoint.size() >= ChatPath.size()
        && endpoint.compare(endpoint.size() - ChatPath.size(), ChatPath.size(), ChatPath) == 0)
    {
        return endpoint;
    }
    endpoint += ChatPath;
    return endpoint;
}

std::string ConvertWideToUtf8(std::wstring_view text)
{
    if (text.empty())
    {
        return {};
    }

    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        throw std::length_error("Text is too long to convert to UTF-8.");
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
    if (requiredLength == 0)
    {
        ThrowLastError("WideCharToMultiByte failed");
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
            nullptr) == 0)
    {
        ThrowLastError("WideCharToMultiByte failed");
    }

    return utf8Text;
}

std::wstring ConvertUtf8ToWide(std::string_view text)
{
    if (text.empty())
    {
        return {};
    }

    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        throw std::length_error("UTF-8 response is too long to convert.");
    }

    const int sourceLength = static_cast<int>(text.size());
    const int requiredLength = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        text.data(),
        sourceLength,
        nullptr,
        0);
    if (requiredLength == 0)
    {
        ThrowLastError("MultiByteToWideChar failed");
    }

    std::wstring wideText(static_cast<std::size_t>(requiredLength), L'\0');
    if (MultiByteToWideChar(
            CP_UTF8,
            MB_ERR_INVALID_CHARS,
            text.data(),
            sourceLength,
            wideText.data(),
            requiredLength) == 0)
    {
        ThrowLastError("MultiByteToWideChar failed");
    }

    return wideText;
}

void AppendEscapedJsonString(std::string& json, std::wstring_view value)
{
    const std::string utf8Value = ConvertWideToUtf8(value);
    json.push_back('"');
    for (const unsigned char byte : utf8Value)
    {
        switch (byte)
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
            if (byte < 0x20)
            {
                constexpr char HexDigits[] = "0123456789abcdef";
                json += "\\u00";
                json.push_back(HexDigits[(byte >> 4) & 0x0F]);
                json.push_back(HexDigits[byte & 0x0F]);
            }
            else
            {
                json.push_back(static_cast<char>(byte));
            }
            break;
        }
    }
    json.push_back('"');
}

std::string CreateRequestBody(
    const std::wstring& message,
    const std::vector<ChatMessage>& history,
    const std::wstring& model,
    std::wstring_view longTermMemoryContext)
{
    std::string json = "{\"model\":";
    AppendEscapedJsonString(json, model);
    json += ",\"messages\":[{\"role\":\"system\",\"content\":";
    std::wstring systemPrompt(GetXiaomianSystemPrompt());
    if (!longTermMemoryContext.empty())
    {
        systemPrompt += L"\n\n";
        systemPrompt += longTermMemoryContext;
    }
    AppendEscapedJsonString(json, systemPrompt);
    json.push_back('}');

    for (const ChatMessage& historyMessage : history)
    {
        json += ",{\"role\":\"";
        json += historyMessage.role == ChatMessageRole::User ? "user" : "assistant";
        json += "\",\"content\":";
        AppendEscapedJsonString(
            json,
            std::wstring_view(historyMessage.content).substr(
                0,
                MaximumMessageCharacters));
        json.push_back('}');
    }

    json += ",{\"role\":\"user\",\"content\":";
    AppendEscapedJsonString(
        json,
        std::wstring_view(message).substr(0, MaximumMessageCharacters));
    json += "}],\"stream\":false}";
    return json;
}

std::string CreateAuxiliaryRequestBody(
    std::wstring_view systemInstruction,
    std::wstring_view input,
    const std::wstring& model,
    AuxiliaryCompletionOptions options)
{
    std::string json = "{\"model\":";
    AppendEscapedJsonString(json, model);
    json += ",\"messages\":[{\"role\":\"system\",\"content\":";
    AppendEscapedJsonString(
        json,
        systemInstruction.substr(0, MaximumAuxiliaryCharacters));
    json += "},{\"role\":\"user\",\"content\":";
    AppendEscapedJsonString(
        json,
        input.substr(0, MaximumAuxiliaryCharacters));
    json += "}]";
    if (options.requireJson)
    {
        json += ",\"format\":\"json\"";
    }
    if (options.maximumOutputTokens > 0)
    {
        json += ",\"options\":{\"num_predict\":";
        json += std::to_string(options.maximumOutputTokens);
        json.push_back('}');
    }
    json += ",\"stream\":false}";
    return json;
}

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
    throw std::runtime_error("Chat response contains an invalid JSON Unicode escape.");
}

std::uint32_t ParseUnicodeEscape(std::string_view json, std::size_t& position)
{
    if (position + 4 > json.size())
    {
        throw std::runtime_error("Chat response contains a truncated JSON Unicode escape.");
    }

    std::uint32_t codePoint = 0;
    for (int index = 0; index < 4; ++index)
    {
        codePoint = (codePoint << 4) | ParseHexDigit(json[position++]);
    }
    return codePoint;
}

void AppendCodePointAsUtf8(std::string& output, std::uint32_t codePoint)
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
    else if (codePoint <= 0xFFFF)
    {
        output.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
        output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
    else if (codePoint <= 0x10FFFF)
    {
        output.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
        output.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
    else
    {
        throw std::runtime_error("Chat response contains an invalid Unicode code point.");
    }
}

std::string ParseJsonString(std::string_view json, std::size_t& position)
{
    if (position >= json.size() || json[position] != '"')
    {
        throw std::runtime_error("Chat response JSON string is invalid.");
    }

    ++position;
    std::string value;
    while (position < json.size())
    {
        const char character = json[position++];
        if (character == '"')
        {
            return value;
        }
        if (character != '\\')
        {
            value.push_back(character);
            continue;
        }
        if (position >= json.size())
        {
            break;
        }

        const char escape = json[position++];
        switch (escape)
        {
        case '"':
        case '\\':
        case '/':
            value.push_back(escape);
            break;
        case 'b':
            value.push_back('\b');
            break;
        case 'f':
            value.push_back('\f');
            break;
        case 'n':
            value.push_back('\n');
            break;
        case 'r':
            value.push_back('\r');
            break;
        case 't':
            value.push_back('\t');
            break;
        case 'u':
        {
            std::uint32_t codePoint = ParseUnicodeEscape(json, position);
            if (codePoint >= 0xD800 && codePoint <= 0xDBFF)
            {
                if (position + 6 > json.size()
                    || json[position] != '\\'
                    || json[position + 1] != 'u')
                {
                    throw std::runtime_error("Chat response contains an invalid Unicode surrogate pair.");
                }
                position += 2;
                const std::uint32_t lowSurrogate = ParseUnicodeEscape(json, position);
                if (lowSurrogate < 0xDC00 || lowSurrogate > 0xDFFF)
                {
                    throw std::runtime_error("Chat response contains an invalid Unicode surrogate pair.");
                }
                codePoint = 0x10000
                    + ((codePoint - 0xD800) << 10)
                    + (lowSurrogate - 0xDC00);
            }
            else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF)
            {
                throw std::runtime_error("Chat response contains an unmatched Unicode surrogate.");
            }
            AppendCodePointAsUtf8(value, codePoint);
            break;
        }
        default:
            throw std::runtime_error("Chat response contains an invalid JSON escape.");
        }
    }

    throw std::runtime_error("Chat response contains an unterminated JSON string.");
}

std::optional<std::string> ExtractJsonStringField(
    std::string_view json,
    std::string_view fieldName)
{
    const std::string fieldToken = "\"" + std::string(fieldName) + "\"";
    std::size_t searchPosition = 0;
    while (true)
    {
        const std::size_t fieldPosition = json.find(fieldToken, searchPosition);
        if (fieldPosition == std::string_view::npos)
        {
            return std::nullopt;
        }

        std::size_t valuePosition = fieldPosition + fieldToken.size();
        while (valuePosition < json.size()
               && (json[valuePosition] == ' '
                   || json[valuePosition] == '\t'
                   || json[valuePosition] == '\r'
                   || json[valuePosition] == '\n'))
        {
            ++valuePosition;
        }
        if (valuePosition >= json.size() || json[valuePosition] != ':')
        {
            searchPosition = fieldPosition + fieldToken.size();
            continue;
        }

        ++valuePosition;
        while (valuePosition < json.size()
               && (json[valuePosition] == ' '
                   || json[valuePosition] == '\t'
                   || json[valuePosition] == '\r'
                   || json[valuePosition] == '\n'))
        {
            ++valuePosition;
        }
        if (valuePosition >= json.size() || json[valuePosition] != '"')
        {
            return std::nullopt;
        }
        return ParseJsonString(json, valuePosition);
    }
}

std::vector<std::wstring> ExtractOllamaModelNames(std::string_view json)
{
    const std::string fieldToken = "\"name\"";
    std::vector<std::wstring> names;
    std::size_t searchPosition = 0;
    while (true)
    {
        const std::size_t fieldPosition = json.find(fieldToken, searchPosition);
        if (fieldPosition == std::string_view::npos)
        {
            break;
        }
        std::size_t valuePosition = fieldPosition + fieldToken.size();
        while (valuePosition < json.size()
               && (json[valuePosition] == ' ' || json[valuePosition] == '\t'
                   || json[valuePosition] == '\r' || json[valuePosition] == '\n'))
        {
            ++valuePosition;
        }
        if (valuePosition < json.size() && json[valuePosition] == ':')
        {
            ++valuePosition;
            while (valuePosition < json.size()
                   && (json[valuePosition] == ' ' || json[valuePosition] == '\t'
                       || json[valuePosition] == '\r' || json[valuePosition] == '\n'))
            {
                ++valuePosition;
            }
            if (valuePosition < json.size() && json[valuePosition] == '"')
            {
                const std::wstring name = ConvertUtf8ToWide(
                    ParseJsonString(json, valuePosition));
                if (!name.empty()
                    && std::find(names.begin(), names.end(), name) == names.end())
                {
                    names.push_back(name);
                }
            }
        }
        searchPosition = fieldPosition + fieldToken.size();
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::optional<std::string_view> ExtractJsonObjectField(
    std::string_view json,
    std::string_view fieldName)
{
    const std::string fieldToken = "\"" + std::string(fieldName) + "\"";
    const std::size_t fieldPosition = json.find(fieldToken);
    if (fieldPosition == std::string_view::npos)
    {
        return std::nullopt;
    }

    std::size_t valuePosition = fieldPosition + fieldToken.size();
    while (valuePosition < json.size()
           && (json[valuePosition] == ' '
               || json[valuePosition] == '\t'
               || json[valuePosition] == '\r'
               || json[valuePosition] == '\n'))
    {
        ++valuePosition;
    }
    if (valuePosition >= json.size() || json[valuePosition] != ':')
    {
        return std::nullopt;
    }

    ++valuePosition;
    while (valuePosition < json.size()
           && (json[valuePosition] == ' '
               || json[valuePosition] == '\t'
               || json[valuePosition] == '\r'
               || json[valuePosition] == '\n'))
    {
        ++valuePosition;
    }
    if (valuePosition >= json.size() || json[valuePosition] != '{')
    {
        return std::nullopt;
    }

    const std::size_t objectStart = valuePosition;
    std::size_t depth = 0;
    bool insideString = false;
    bool escaped = false;
    for (; valuePosition < json.size(); ++valuePosition)
    {
        const char character = json[valuePosition];
        if (insideString)
        {
            if (escaped)
            {
                escaped = false;
            }
            else if (character == '\\')
            {
                escaped = true;
            }
            else if (character == '"')
            {
                insideString = false;
            }
            continue;
        }

        if (character == '"')
        {
            insideString = true;
        }
        else if (character == '{')
        {
            ++depth;
        }
        else if (character == '}')
        {
            if (--depth == 0)
            {
                return json.substr(objectStart, valuePosition - objectStart + 1);
            }
        }
    }

    throw std::runtime_error("Ollama response contains an unterminated message object.");
}

std::string ReadResponseBody(HINTERNET requestHandle)
{
    std::string responseBody;
    while (true)
    {
        DWORD availableBytes = 0;
        if (!WinHttpQueryDataAvailable(requestHandle, &availableBytes))
        {
            ThrowLastError("WinHttpQueryDataAvailable failed");
        }
        if (availableBytes == 0)
        {
            break;
        }
        if (responseBody.size() + availableBytes > MaximumResponseBytes)
        {
            throw std::length_error("Chat response exceeded the maximum supported size.");
        }

        const std::size_t startOffset = responseBody.size();
        responseBody.resize(startOffset + availableBytes);
        DWORD bytesRead = 0;
        if (!WinHttpReadData(
                requestHandle,
                responseBody.data() + startOffset,
                availableBytes,
                &bytesRead))
        {
            ThrowLastError("WinHttpReadData failed");
        }
        responseBody.resize(startOffset + bytesRead);
        if (bytesRead == 0)
        {
            break;
        }
    }
    return responseBody;
}
}

ChatClient::ChatClient(std::wstring endpointUrl, std::wstring model)
    : endpointUrl_(ResolveChatEndpoint(std::move(endpointUrl))),
      model_(std::move(model))
{
    if (model_.empty())
    {
        throw std::invalid_argument("Ollama model must not be empty.");
    }
}

ChatClient::ChatClient(ChatRequestOptions options)
    : ChatClient(std::move(options.endpointUrl), std::move(options.model))
{
}

ChatResponse ChatClient::SendChatMessage(
    const std::wstring& message,
    const std::vector<ChatMessage>& history,
    std::wstring_view longTermMemoryContext) const
{
    if (message.empty())
    {
        throw std::invalid_argument("ChatClient requires a non-empty message.");
    }

    return SendRequestBody(CreateRequestBody(
        message,
        history,
        model_,
        longTermMemoryContext));
}

ChatResponse ChatClient::CompleteAuxiliary(
    std::wstring_view systemInstruction,
    std::wstring_view input,
    AuxiliaryCompletionOptions options) const
{
    if (systemInstruction.empty() || input.empty())
    {
        throw std::invalid_argument(
            "ChatClient auxiliary completion requires system instruction and input.");
    }

    return SendRequestBody(CreateAuxiliaryRequestBody(
        systemInstruction,
        input,
        model_,
        options));
}

ChatResponse ChatClient::SendRequestBody(const std::string& requestBody) const
{
    URL_COMPONENTSW urlComponents{};
    urlComponents.dwStructSize = sizeof(urlComponents);
    urlComponents.dwSchemeLength = static_cast<DWORD>(-1);
    urlComponents.dwHostNameLength = static_cast<DWORD>(-1);
    urlComponents.dwUrlPathLength = static_cast<DWORD>(-1);
    urlComponents.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(
            endpointUrl_.c_str(),
            static_cast<DWORD>(endpointUrl_.size()),
            0,
            &urlComponents))
    {
        ThrowLastError("WinHttpCrackUrl for chat endpoint failed");
    }
    if (urlComponents.nScheme != INTERNET_SCHEME_HTTP
        && urlComponents.nScheme != INTERNET_SCHEME_HTTPS)
    {
        throw std::invalid_argument("Chat endpoint must use HTTP or HTTPS.");
    }

    const std::wstring hostName(
        urlComponents.lpszHostName,
        urlComponents.dwHostNameLength);
    std::wstring requestPath(
        urlComponents.lpszUrlPath,
        urlComponents.dwUrlPathLength);
    if (urlComponents.dwExtraInfoLength > 0)
    {
        requestPath.append(
            urlComponents.lpszExtraInfo,
            urlComponents.dwExtraInfoLength);
    }
    if (requestPath.empty())
    {
        requestPath = L"/";
    }

    WinHttpHandle session(WinHttpOpen(
        L"AIFriendsNext/InteractionPhase1",
        WINHTTP_ACCESS_TYPE_NO_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!session)
    {
        ThrowLastError("WinHttpOpen failed");
    }
    if (!WinHttpSetTimeouts(
            session.Get(),
            ResolveTimeoutMilliseconds,
            ConnectTimeoutMilliseconds,
            SendTimeoutMilliseconds,
            ReceiveTimeoutMilliseconds))
    {
        ThrowLastError("WinHttpSetTimeouts failed");
    }

    WinHttpHandle connection(WinHttpConnect(
        session.Get(),
        hostName.c_str(),
        urlComponents.nPort,
        0));
    if (!connection)
    {
        ThrowLastError("WinHttpConnect failed");
    }

    const DWORD requestFlags = urlComponents.nScheme == INTERNET_SCHEME_HTTPS
        ? WINHTTP_FLAG_SECURE
        : 0;
    WinHttpHandle request(WinHttpOpenRequest(
        connection.Get(),
        HttpMethod,
        requestPath.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        requestFlags));
    if (!request)
    {
        ThrowLastError("WinHttpOpenRequest failed");
    }

    const std::wstring headers = std::wstring(ContentTypeHeader) + AcceptHeader;
    if (requestBody.size() > static_cast<std::size_t>(std::numeric_limits<DWORD>::max()))
    {
        throw std::length_error("Chat request exceeded the WinHTTP body size limit.");
    }
    const DWORD requestBodyLength = static_cast<DWORD>(requestBody.size());
    if (!WinHttpSendRequest(
            request.Get(),
            headers.c_str(),
            static_cast<DWORD>(headers.size()),
            const_cast<char*>(requestBody.data()),
            requestBodyLength,
            requestBodyLength,
            0))
    {
        ThrowLastError("WinHttpSendRequest failed");
    }
    if (!WinHttpReceiveResponse(request.Get(), nullptr))
    {
        ThrowLastError("WinHttpReceiveResponse failed");
    }

    DWORD statusCode = 0;
    DWORD statusCodeSize = sizeof(statusCode);
    if (!WinHttpQueryHeaders(
            request.Get(),
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &statusCode,
            &statusCodeSize,
            WINHTTP_NO_HEADER_INDEX))
    {
        ThrowLastError("WinHttpQueryHeaders for status code failed");
    }

    const std::string responseBody = ReadResponseBody(request.Get());
    if (statusCode < 200 || statusCode >= 300)
    {
        std::ostringstream messageStream;
        const std::optional<std::string> ollamaError =
            ExtractJsonStringField(responseBody, "error");
        messageStream << "Ollama returned HTTP " << statusCode;
        if (ollamaError && !ollamaError->empty())
        {
            messageStream << ": " << *ollamaError;
        }
        messageStream << ".";
        throw std::runtime_error(messageStream.str());
    }

    const std::optional<std::string_view> messageObject =
        ExtractJsonObjectField(responseBody, "message");
    if (!messageObject)
    {
        throw std::runtime_error("Ollama response does not contain a message object.");
    }

    const std::optional<std::string> responseContent =
        ExtractJsonStringField(*messageObject, "content");
    if (!responseContent || responseContent->empty())
    {
        throw std::runtime_error("Ollama response message does not contain content.");
    }

    return ChatResponse{ConvertUtf8ToWide(*responseContent)};
}

const std::wstring& ChatClient::GetEndpointUrl() const noexcept
{
    return endpointUrl_;
}

const std::wstring& ChatClient::GetModel() const noexcept
{
    return model_;
}

ChatRequestOptions ChatClient::GetRequestOptions() const
{
    return ChatRequestOptions{endpointUrl_, model_};
}

std::vector<std::wstring> ChatClient::DiscoverModels(
    const std::wstring& endpointUrl)
{
    const std::wstring tagsUrl = ResolveChatEndpoint(endpointUrl);
    URL_COMPONENTSW urlComponents{};
    urlComponents.dwStructSize = sizeof(urlComponents);
    urlComponents.dwSchemeLength = static_cast<DWORD>(-1);
    urlComponents.dwHostNameLength = static_cast<DWORD>(-1);
    urlComponents.dwUrlPathLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(
            tagsUrl.c_str(), static_cast<DWORD>(tagsUrl.size()), 0, &urlComponents))
    {
        ThrowLastError("WinHttpCrackUrl for Ollama tags endpoint failed");
    }
    if (urlComponents.nScheme != INTERNET_SCHEME_HTTP
        && urlComponents.nScheme != INTERNET_SCHEME_HTTPS)
    {
        throw std::invalid_argument("Ollama endpoint must use HTTP or HTTPS.");
    }
    const std::wstring hostName(
        urlComponents.lpszHostName, urlComponents.dwHostNameLength);
    WinHttpHandle session(WinHttpOpen(
        L"AIFriendsNext/RuntimeTuning",
        WINHTTP_ACCESS_TYPE_NO_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!session)
    {
        ThrowLastError("WinHttpOpen for Ollama tags failed");
    }
    if (!WinHttpSetTimeouts(
            session.Get(), ResolveTimeoutMilliseconds, ConnectTimeoutMilliseconds,
            SendTimeoutMilliseconds, 10000))
    {
        ThrowLastError("WinHttpSetTimeouts for Ollama tags failed");
    }
    WinHttpHandle connection(WinHttpConnect(
        session.Get(), hostName.c_str(), urlComponents.nPort, 0));
    if (!connection)
    {
        ThrowLastError("WinHttpConnect for Ollama tags failed");
    }
    const DWORD flags = urlComponents.nScheme == INTERNET_SCHEME_HTTPS
        ? WINHTTP_FLAG_SECURE : 0;
    WinHttpHandle request(WinHttpOpenRequest(
        connection.Get(), L"GET", L"/api/tags", nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!request)
    {
        ThrowLastError("WinHttpOpenRequest for Ollama tags failed");
    }
    if (!WinHttpSendRequest(
            request.Get(), AcceptHeader, static_cast<DWORD>(-1L),
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
        || !WinHttpReceiveResponse(request.Get(), nullptr))
    {
        ThrowLastError("Ollama tags request failed");
    }
    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (!WinHttpQueryHeaders(
            request.Get(),
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &statusCode,
            &statusSize,
            WINHTTP_NO_HEADER_INDEX))
    {
        ThrowLastError("WinHttpQueryHeaders for Ollama tags failed");
    }
    const std::string response = ReadResponseBody(request.Get());
    if (statusCode < 200 || statusCode >= 300)
    {
        throw std::runtime_error("Ollama /api/tags returned a non-success status.");
    }
    return ExtractOllamaModelNames(response);
}
