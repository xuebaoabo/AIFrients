#pragma once

#include "chat/ChatProvider.h"
#include "usage/OnlineApiUsage.h"

#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct DialogueRuntimeConfig;

enum class LocalEndpointStatus
{
    Reachable,
    Unreachable,
    Unsupported,
    Invalid,
};

enum class ChatMessageRole
{
    User,
    Assistant
};

struct ChatMessage final
{
    ChatMessageRole role = ChatMessageRole::User;
    std::wstring content;
};

struct ChatResponse final
{
    std::wstring content;
};

class ChatServiceException final : public std::runtime_error
{
public:
    ChatServiceException(const char* diagnostic, std::wstring userMessage);
    [[nodiscard]] const std::wstring& GetUserMessage() const noexcept;

private:
    std::wstring userMessage_;
};

struct ChatRequestOptions final
{
    ChatProvider provider = ChatProvider::Ollama;
    std::wstring endpointUrl;
    std::wstring model;
};

[[nodiscard]] ChatRequestOptions CreateChatRequestOptions(
    const DialogueRuntimeConfig& config);
[[nodiscard]] std::wstring_view GetChatProviderUnavailableMessage(
    ChatProvider provider) noexcept;

struct AuxiliaryCompletionOptions final
{
    bool requireJson = true;
    int maximumOutputTokens = 0;
};

class ChatClient final
{
public:
    ChatClient(std::wstring endpointUrl, std::wstring model);
    explicit ChatClient(ChatRequestOptions options);

    void ValidateConfiguration() const;

    [[nodiscard]] ChatResponse SendChatMessage(
        const std::wstring& message,
        const std::vector<ChatMessage>& history,
        std::wstring_view longTermMemoryContext,
        OnlineApiUsageSource source = OnlineApiUsageSource::Other) const;
    [[nodiscard]] ChatResponse CompleteAuxiliary(
        std::wstring_view systemInstruction,
        std::wstring_view input,
        OnlineApiUsageSource source = OnlineApiUsageSource::Other,
        AuxiliaryCompletionOptions options = {}) const;

    [[nodiscard]] const std::wstring& GetEndpointUrl() const noexcept;
    [[nodiscard]] const std::wstring& GetModel() const noexcept;
    [[nodiscard]] ChatRequestOptions GetRequestOptions() const;
    [[nodiscard]] static std::vector<std::wstring> DiscoverModels(
        const std::wstring& endpointUrl,
        ChatProvider provider = ChatProvider::Ollama);
    // Headers only, loopback only, no credentials, inference or usage recording.
    [[nodiscard]] static LocalEndpointStatus ProbeLocalEndpoint(
        const std::wstring& endpointUrl) noexcept;

private:
    [[nodiscard]] ChatResponse SendRequestBody(
        const std::string& requestBody,
        OnlineApiUsageSource source) const;

    ChatProvider provider_ = ChatProvider::Ollama;
    std::wstring endpointUrl_;
    std::wstring model_;
};
