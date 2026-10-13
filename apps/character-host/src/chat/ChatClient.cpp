#include "chat/ChatClient.h"
#include "platform/windows/ProcessIsolationPolicy.h"

#include "character/XiaomianPrompt.h"
#include "chat/DeepSeekModelList.h"
#include "chat/DialogueCredentialStore.h"
#include "memory/MemoryJson.h"
#include "tuning/RuntimeTuningConfig.h"
#include "usage/DeepSeekPricing.h"
#include "usage/OnlineApiUsageService.h"

#include <Windows.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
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
void RequireNetworkAccess()
{
    if (aifriends::platform::IsProcessIsolated())
        throw ChatServiceException("Network services are disabled in process isolation.",
            L"网络功能在隔离模式下禁用。");
}

constexpr wchar_t HttpMethod[] = L"POST";
constexpr wchar_t ContentTypeHeader[] = L"Content-Type: application/json; charset=utf-8\r\n";
constexpr wchar_t AcceptHeader[] = L"Accept: application/json\r\n";
constexpr int ResolveTimeoutMilliseconds = 5000;
constexpr int ConnectTimeoutMilliseconds = 5000;
constexpr int SendTimeoutMilliseconds = 10000;
constexpr int ReceiveTimeoutMilliseconds = 35000;
constexpr int DeepSeekReceiveTimeoutMilliseconds = 60000;
constexpr std::size_t MaximumMessageCharacters = 4000;
constexpr std::size_t MaximumAuxiliaryCharacters = 24000;
constexpr std::size_t MaximumResponseBytes = 4 * 1024 * 1024;
constexpr wchar_t DeepSeekChatEndpoint[] =
    L"https://api.deepseek.com/chat/completions";

class SecureWideString final
{
public:
    explicit SecureWideString(std::wstring value) noexcept
        : value_(std::move(value))
    {
    }

    ~SecureWideString()
    {
        if (!value_.empty())
        {
            SecureZeroMemory(value_.data(), value_.size() * sizeof(wchar_t));
        }
    }

    SecureWideString(const SecureWideString&) = delete;
    SecureWideString& operator=(const SecureWideString&) = delete;

    [[nodiscard]] std::wstring_view View() const noexcept
    {
        return value_;
    }

    [[nodiscard]] const wchar_t* Data() const noexcept
    {
        return value_.c_str();
    }

    [[nodiscard]] DWORD Size() const noexcept
    {
        return static_cast<DWORD>(value_.size());
    }

    void Append(std::wstring_view value)
    {
        value_.append(value);
    }

    void Reserve(std::size_t capacity)
    {
        value_.reserve(capacity);
    }

private:
    std::wstring value_;
};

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

std::uint64_t GetCurrentFileTimeUtc() noexcept
{
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    ULARGE_INTEGER value{};
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    return value.QuadPart;
}

std::optional<std::uint64_t> ReadUsageInteger(
    const MemoryJson::Value& object,
    std::string_view name) noexcept
{
    const MemoryJson::Value* value = object.FindMember(name);
    if (value == nullptr || value->type != MemoryJson::ValueType::Integer
        || value->integerValue < 0)
    {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(value->integerValue);
}

class OnlineUsageRequestRecorder final
{
public:
    OnlineUsageRequestRecorder(
        ChatProvider provider,
        std::wstring_view model,
        OnlineApiUsageSource source) noexcept
        : enabled_(provider == ChatProvider::DeepSeek),
          started_(std::chrono::steady_clock::now())
    {
        if (!enabled_)
        {
            return;
        }
        try
        {
            record_.timestampFileTimeUtc = GetCurrentFileTimeUtc();
            record_.provider = provider;
            record_.model = model;
            record_.source = source;
            record_.pricingProfileId = std::string(
                DeepSeekPricing::CurrentProfileId);
            record_.errorCategory = "transport_error";
        }
        catch (...)
        {
            enabled_ = false;
        }
    }

    ~OnlineUsageRequestRecorder()
    {
        if (!enabled_)
        {
            return;
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started_).count();
        record_.latencyMilliseconds = elapsed > 0
            ? static_cast<std::uint64_t>(elapsed)
            : 0;
        OnlineApiUsageService::Instance().Submit(std::move(record_));
    }

    void SetHttpStatus(DWORD status) noexcept
    {
        if (enabled_)
        {
            record_.httpStatus = status <= static_cast<DWORD>(
                std::numeric_limits<int>::max())
                ? static_cast<int>(status)
                : 0;
        }
    }

    void SetErrorCategory(const char* category) noexcept
    {
        if (!enabled_)
        {
            return;
        }
        try
        {
            record_.errorCategory = category;
        }
        catch (...)
        {
        }
    }

    void ReadDeepSeekUsage(std::string_view responseBody) noexcept
    {
        if (!enabled_)
        {
            return;
        }
        try
        {
            const MemoryJson::Value root = MemoryJson::Parse(responseBody);
            if (root.type != MemoryJson::ValueType::Object)
            {
                return;
            }
            const MemoryJson::Value* usage = root.FindMember("usage");
            if (usage == nullptr || usage->type != MemoryJson::ValueType::Object)
            {
                return;
            }
            record_.promptTokens = ReadUsageInteger(
                *usage, "prompt_tokens").value_or(0);
            record_.completionTokens = ReadUsageInteger(
                *usage, "completion_tokens").value_or(0);
            record_.totalTokens = ReadUsageInteger(
                *usage, "total_tokens").value_or(0);
            const std::optional<std::uint64_t> cacheHit = ReadUsageInteger(
                *usage, "prompt_cache_hit_tokens");
            const std::optional<std::uint64_t> cacheMiss = ReadUsageInteger(
                *usage, "prompt_cache_miss_tokens");
            record_.promptCacheHitTokens = cacheHit.value_or(0);
            record_.promptCacheMissTokens = cacheMiss.value_or(0);
            record_.promptCacheDetailsAvailable = cacheHit.has_value()
                && cacheMiss.has_value();
            if (record_.promptCacheDetailsAvailable)
            {
                const DeepSeekCostEstimate estimate = DeepSeekPricing::Estimate(
                    record_.model,
                    record_.timestampFileTimeUtc,
                    *cacheHit,
                    *cacheMiss,
                    record_.completionTokens);
                record_.hasEstimate = estimate.available;
                record_.estimatedCostUsd = estimate.costUsd;
                if (!estimate.pricingProfileId.empty())
                {
                    record_.pricingProfileId = estimate.pricingProfileId;
                }
            }
        }
        catch (...)
        {
            // Missing or malformed usage metadata cannot invalidate chat content.
        }
    }

    void MarkSuccess() noexcept
    {
        if (enabled_)
        {
            record_.success = true;
            record_.errorCategory.clear();
        }
    }

private:
    bool enabled_ = false;
    std::chrono::steady_clock::time_point started_;
    OnlineApiUsageRecord record_;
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

std::wstring ResolveChatEndpoint(
    ChatProvider provider,
    std::wstring endpoint)
{
    if (provider == ChatProvider::DeepSeek)
    {
        return DeepSeekChatEndpoint;
    }
    return ResolveChatEndpoint(std::move(endpoint));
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
    std::wstring_view longTermMemoryContext,
    ChatProvider provider)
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
    json += "}]";
    if (provider == ChatProvider::DeepSeek)
    {
        json += ",\"thinking\":{\"type\":\"disabled\"}";
    }
    json += ",\"stream\":false}";
    return json;
}

std::string CreateAuxiliaryRequestBody(
    std::wstring_view systemInstruction,
    std::wstring_view input,
    const std::wstring& model,
    AuxiliaryCompletionOptions options,
    ChatProvider provider)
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
        json += provider == ChatProvider::DeepSeek
            ? ",\"response_format\":{\"type\":\"json_object\"}"
            : ",\"format\":\"json\"";
    }
    if (options.maximumOutputTokens > 0)
    {
        json += provider == ChatProvider::DeepSeek
            ? ",\"max_tokens\":"
            : ",\"options\":{\"num_predict\":";
        json += std::to_string(options.maximumOutputTokens);
        if (provider == ChatProvider::Ollama)
        {
            json.push_back('}');
        }
    }
    if (provider == ChatProvider::DeepSeek)
    {
        json += ",\"thinking\":{\"type\":\"disabled\"}";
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

std::string ExtractResponseContent(
    std::string_view responseBody,
    ChatProvider provider)
{
    const MemoryJson::Value root = MemoryJson::Parse(responseBody);
    if (root.type != MemoryJson::ValueType::Object)
    {
        throw std::runtime_error("Chat response root is not a JSON object.");
    }

    const MemoryJson::Value* message = nullptr;
    if (provider == ChatProvider::Ollama)
    {
        message = root.FindMember("message");
    }
    else
    {
        const MemoryJson::Value* choices = root.FindMember("choices");
        if (choices == nullptr
            || choices->type != MemoryJson::ValueType::Array
            || choices->values.empty()
            || choices->values.front().type != MemoryJson::ValueType::Object)
        {
            throw std::runtime_error(
                "DeepSeek response does not contain choices[0].");
        }
        message = choices->values.front().FindMember("message");
    }

    if (message == nullptr || message->type != MemoryJson::ValueType::Object)
    {
        throw std::runtime_error(
            provider == ChatProvider::DeepSeek
                ? "DeepSeek response does not contain choices[0].message."
                : "Ollama response does not contain a message object.");
    }
    const MemoryJson::Value* content = message->FindMember("content");
    if (content == nullptr
        || content->type != MemoryJson::ValueType::String
        || content->stringValue.empty())
    {
        throw std::runtime_error(
            provider == ChatProvider::DeepSeek
                ? "DeepSeek response message does not contain content."
                : "Ollama response message does not contain content.");
    }
    return content->stringValue;
}
}

ChatServiceException::ChatServiceException(
    const char* diagnostic,
    std::wstring userMessage)
    : std::runtime_error(diagnostic),
      userMessage_(std::move(userMessage))
{
}

const std::wstring& ChatServiceException::GetUserMessage() const noexcept
{
    return userMessage_;
}

std::wstring_view GetChatProviderUnavailableMessage(
    ChatProvider provider) noexcept
{
    return provider == ChatProvider::Ollama
        ? L"无法连接到本地 Ollama 服务。"
        : L"当前对话服务暂时无法连接。";
}

ChatRequestOptions CreateChatRequestOptions(
    const DialogueRuntimeConfig& config)
{
    if (config.provider == ChatProvider::DeepSeek)
    {
        return ChatRequestOptions{
            ChatProvider::DeepSeek,
            DeepSeekChatEndpoint,
            config.deepSeek.model};
    }
    return ChatRequestOptions{
        ChatProvider::Ollama,
        config.ollama.endpoint,
        config.ollama.model};
}

ChatClient::ChatClient(std::wstring endpointUrl, std::wstring model)
    : ChatClient(ChatRequestOptions{
        ChatProvider::Ollama,
        std::move(endpointUrl),
        std::move(model)})
{
}

ChatClient::ChatClient(ChatRequestOptions options)
    : provider_(options.provider),
      endpointUrl_(ResolveChatEndpoint(
          options.provider,
          std::move(options.endpointUrl))),
      model_(std::move(options.model))
{
    if (model_.empty())
    {
        throw std::invalid_argument("Chat model must not be empty.");
    }
}

void ChatClient::ValidateConfiguration() const
{
    RequireNetworkAccess();
    if (provider_ == ChatProvider::DeepSeek
        && !DialogueCredentialStore::HasDeepSeekApiKey())
    {
        throw ChatServiceException(
            "DeepSeek API credential is not configured.",
            L"DeepSeek API 密钥尚未配置。");
    }
}

ChatResponse ChatClient::SendChatMessage(
    const std::wstring& message,
    const std::vector<ChatMessage>& history,
    std::wstring_view longTermMemoryContext,
    OnlineApiUsageSource source) const
{
    RequireNetworkAccess();
    if (message.empty())
    {
        throw std::invalid_argument("ChatClient requires a non-empty message.");
    }

    return SendRequestBody(CreateRequestBody(
        message,
        history,
        model_,
        longTermMemoryContext,
        provider_), source);
}

ChatResponse ChatClient::CompleteAuxiliary(
    std::wstring_view systemInstruction,
    std::wstring_view input,
    OnlineApiUsageSource source,
    AuxiliaryCompletionOptions options) const
{
    RequireNetworkAccess();
    if (systemInstruction.empty() || input.empty())
    {
        throw std::invalid_argument(
            "ChatClient auxiliary completion requires system instruction and input.");
    }

    return SendRequestBody(CreateAuxiliaryRequestBody(
        systemInstruction,
        input,
        model_,
        options,
        provider_), source);
}

ChatResponse ChatClient::SendRequestBody(
    const std::string& requestBody,
    OnlineApiUsageSource source) const
{
    RequireNetworkAccess();
    OnlineUsageRequestRecorder usageRecorder(provider_, model_, source);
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

    const DWORD accessType = provider_ == ChatProvider::DeepSeek
        ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
        : WINHTTP_ACCESS_TYPE_NO_PROXY;
    WinHttpHandle session(WinHttpOpen(
        L"AIFriendsNext/InteractionPhase1",
        accessType,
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
            provider_ == ChatProvider::DeepSeek
                ? DeepSeekReceiveTimeoutMilliseconds
                : ReceiveTimeoutMilliseconds))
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

    if (provider_ == ChatProvider::DeepSeek)
    {
        std::optional<std::wstring> storedApiKey =
            DialogueCredentialStore::ReadDeepSeekApiKey();
        if (!storedApiKey || storedApiKey->empty())
        {
            usageRecorder.SetErrorCategory("credential_unavailable");
            throw ChatServiceException(
                "DeepSeek API credential is not configured.",
                L"DeepSeek API 密钥尚未配置。");
        }
        SecureWideString apiKey(std::move(*storedApiKey));
        if (!storedApiKey->empty())
        {
            SecureZeroMemory(
                storedApiKey->data(),
                storedApiKey->size() * sizeof(wchar_t));
        }
        storedApiKey.reset();
        SecureWideString authorizationHeader(L"Authorization: Bearer ");
        authorizationHeader.Reserve(
            authorizationHeader.View().size() + apiKey.View().size() + 2);
        authorizationHeader.Append(apiKey.View());
        authorizationHeader.Append(L"\r\n");
        if (!WinHttpAddRequestHeaders(
                request.Get(),
                authorizationHeader.Data(),
                authorizationHeader.Size(),
                WINHTTP_ADDREQ_FLAG_ADD))
        {
            ThrowLastError("WinHttpAddRequestHeaders failed");
        }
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
    usageRecorder.SetHttpStatus(statusCode);

    const std::string responseBody = ReadResponseBody(request.Get());
    if (statusCode < 200 || statusCode >= 300)
    {
        usageRecorder.SetErrorCategory("http_error");
        if (provider_ == ChatProvider::DeepSeek)
        {
            if (statusCode == 401 || statusCode == 403)
            {
                throw ChatServiceException(
                    "DeepSeek rejected the configured credential.",
                    L"DeepSeek API 密钥无效或无权访问。");
            }
            throw ChatServiceException(
                "DeepSeek returned a non-success HTTP status.",
                L"当前对话服务暂时无法连接。");
        }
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

    usageRecorder.SetErrorCategory("response_error");
    ChatResponse response{
        ConvertUtf8ToWide(ExtractResponseContent(responseBody, provider_))};
    if (provider_ == ChatProvider::DeepSeek)
    {
        usageRecorder.ReadDeepSeekUsage(responseBody);
    }
    usageRecorder.MarkSuccess();
    return response;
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
    return ChatRequestOptions{provider_, endpointUrl_, model_};
}

std::vector<std::wstring> ChatClient::DiscoverModels(
    const std::wstring& endpointUrl, ChatProvider provider)
{
    RequireNetworkAccess();
    const bool deepSeek = provider == ChatProvider::DeepSeek;
    // Online discovery always uses the official HTTPS origin, never the local endpoint.
    const std::wstring modelsUrl = deepSeek
        ? DeepSeekChatEndpoint : ResolveChatEndpoint(endpointUrl);
    URL_COMPONENTSW urlComponents{};
    urlComponents.dwStructSize = sizeof(urlComponents);
    urlComponents.dwSchemeLength = static_cast<DWORD>(-1);
    urlComponents.dwHostNameLength = static_cast<DWORD>(-1);
    urlComponents.dwUrlPathLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(
            modelsUrl.c_str(), static_cast<DWORD>(modelsUrl.size()), 0, &urlComponents))
    {
        ThrowLastError("WinHttpCrackUrl for model discovery failed");
    }
    if (urlComponents.nScheme != INTERNET_SCHEME_HTTP
        && urlComponents.nScheme != INTERNET_SCHEME_HTTPS)
    {
        throw std::invalid_argument("Model discovery endpoint must use HTTP or HTTPS.");
    }
    const std::wstring hostName(
        urlComponents.lpszHostName, urlComponents.dwHostNameLength);
    WinHttpHandle session(WinHttpOpen(
        L"AIFriendsNext/RuntimeTuning",
        deepSeek ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY : WINHTTP_ACCESS_TYPE_NO_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!session)
    {
        ThrowLastError("WinHttpOpen for model discovery failed");
    }
    if (!WinHttpSetTimeouts(
            session.Get(), ResolveTimeoutMilliseconds, ConnectTimeoutMilliseconds,
            SendTimeoutMilliseconds, 10000))
    {
        ThrowLastError("WinHttpSetTimeouts for model discovery failed");
    }
    WinHttpHandle connection(WinHttpConnect(
        session.Get(), hostName.c_str(), urlComponents.nPort, 0));
    if (!connection)
    {
        ThrowLastError("WinHttpConnect for model discovery failed");
    }
    const DWORD flags = urlComponents.nScheme == INTERNET_SCHEME_HTTPS
        ? WINHTTP_FLAG_SECURE : 0;
    WinHttpHandle request(WinHttpOpenRequest(
        connection.Get(), L"GET", deepSeek ? L"/models" : L"/api/tags", nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!request)
    {
        ThrowLastError("WinHttpOpenRequest for model discovery failed");
    }
    if (deepSeek)
    {
        DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES
            | WINHTTP_DISABLE_AUTHENTICATION;
        if (!WinHttpSetOption(request.Get(), WINHTTP_OPTION_DISABLE_FEATURE,
                &disabled, sizeof(disabled)))
            ThrowLastError("WinHttpSetOption for DeepSeek model discovery failed");

        auto storedApiKey = DialogueCredentialStore::ReadDeepSeekApiKey();
        if (!storedApiKey || storedApiKey->empty())
            throw ChatServiceException("DeepSeek API credential is not configured.",
                L"请先保存 DeepSeek API 密钥，再刷新模型列表。");
        SecureWideString apiKey(std::move(*storedApiKey));
        if (!storedApiKey->empty())
            SecureZeroMemory(storedApiKey->data(), storedApiKey->size() * sizeof(wchar_t));
        storedApiKey.reset();
        SecureWideString authorization(L"Authorization: Bearer ");
        authorization.Reserve(authorization.View().size() + apiKey.View().size() + 2);
        authorization.Append(apiKey.View());
        authorization.Append(L"\r\n");
        if (!WinHttpAddRequestHeaders(request.Get(), authorization.Data(), authorization.Size(),
                WINHTTP_ADDREQ_FLAG_ADD))
            ThrowLastError("WinHttpAddRequestHeaders for DeepSeek model discovery failed");
    }
    if (!WinHttpSendRequest(
            request.Get(), AcceptHeader, static_cast<DWORD>(-1L),
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
        || !WinHttpReceiveResponse(request.Get(), nullptr))
    {
        ThrowLastError("Model discovery request failed");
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
        ThrowLastError("WinHttpQueryHeaders for model discovery failed");
    }
    if (statusCode < 200 || statusCode >= 300)
    {
        if (deepSeek)
            throw ChatServiceException("DeepSeek /models returned a non-success status.",
                statusCode == 401 || statusCode == 403
                    ? L"DeepSeek 密钥无效或无权获取模型列表，请检查并重新保存密钥。"
                    : L"DeepSeek 模型列表刷新失败（HTTP " + std::to_wstring(statusCode) + L"），请稍后重试。");
        throw std::runtime_error("Ollama /api/tags returned a non-success status.");
    }
    const std::string response = ReadResponseBody(request.Get());
    return deepSeek ? ParseDeepSeekModelList(response) : ExtractOllamaModelNames(response);
}

LocalEndpointStatus ChatClient::ProbeLocalEndpoint(
    const std::wstring& endpointUrl) noexcept
{
    if (aifriends::platform::IsProcessIsolated()) return LocalEndpointStatus::Unsupported;
    try
    {
        URL_COMPONENTSW url{};
        url.dwStructSize = sizeof(url);
        url.dwSchemeLength = static_cast<DWORD>(-1);
        url.dwHostNameLength = static_cast<DWORD>(-1);
        url.dwUserNameLength = static_cast<DWORD>(-1);
        url.dwPasswordLength = static_cast<DWORD>(-1);
        url.dwUrlPathLength = static_cast<DWORD>(-1);
        url.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (endpointUrl.empty() || endpointUrl.size() > 8192
            || !WinHttpCrackUrl(endpointUrl.c_str(), static_cast<DWORD>(endpointUrl.size()), 0, &url)
            || (url.nScheme != INTERNET_SCHEME_HTTP && url.nScheme != INTERNET_SCHEME_HTTPS)
            || url.dwUserNameLength != 0 || url.dwPasswordLength != 0
            || url.dwExtraInfoLength != 0)
        {
            return LocalEndpointStatus::Invalid;
        }
        const std::wstring_view path(url.lpszUrlPath, url.dwUrlPathLength);
        if (!path.empty() && path != L"/" && path != L"/api/chat")
            return LocalEndpointStatus::Unsupported;
        std::wstring host(url.lpszHostName, url.dwHostNameLength);
        // Do not resolve arbitrary hostnames or follow redirects off this computer.
        if (_wcsicmp(host.c_str(), L"localhost") == 0) host = L"127.0.0.1";
        if (host != L"127.0.0.1" && host != L"[::1]" && host != L"::1")
            return LocalEndpointStatus::Unsupported;
        if (host == L"[::1]") host = L"::1";
        WinHttpHandle session(WinHttpOpen(L"AIFriendsNext/Diagnostics",
            WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS, 0));
        if (!session || !WinHttpSetTimeouts(session.Get(), 500, 500, 500, 500))
            return LocalEndpointStatus::Unreachable;
        DWORD retries = 0;
        if (!WinHttpSetOption(session.Get(), WINHTTP_OPTION_CONNECT_RETRIES, &retries, sizeof(retries)))
            return LocalEndpointStatus::Unreachable;
        WinHttpHandle connection(WinHttpConnect(session.Get(), host.c_str(), url.nPort, 0));
        if (!connection) return LocalEndpointStatus::Unreachable;
        WinHttpHandle request(WinHttpOpenRequest(connection.Get(), L"GET", L"/api/tags",
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            url.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
        if (!request) return LocalEndpointStatus::Unreachable;
        DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        if (!WinHttpSetOption(request.Get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)))
            return LocalEndpointStatus::Unreachable;
        if (!WinHttpSendRequest(request.Get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
            || !WinHttpReceiveResponse(request.Get(), nullptr))
            return LocalEndpointStatus::Unreachable;
        DWORD status = 0;
        DWORD size = sizeof(status);
        if (!WinHttpQueryHeaders(request.Get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
            return LocalEndpointStatus::Unreachable;
        // Only reachability is established; no body is read and no model is executed.
        return status == 200 ? LocalEndpointStatus::Reachable : LocalEndpointStatus::Unreachable;
    }
    catch (...)
    {
        return LocalEndpointStatus::Unreachable;
    }
}
