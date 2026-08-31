#pragma once

#include <string>
#include <string_view>
#include <vector>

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

struct ChatRequestOptions final
{
    std::wstring endpointUrl;
    std::wstring model;
};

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

    [[nodiscard]] ChatResponse SendChatMessage(
        const std::wstring& message,
        const std::vector<ChatMessage>& history,
        std::wstring_view longTermMemoryContext = {}) const;
    [[nodiscard]] ChatResponse CompleteAuxiliary(
        std::wstring_view systemInstruction,
        std::wstring_view input,
        AuxiliaryCompletionOptions options = {}) const;

    [[nodiscard]] const std::wstring& GetEndpointUrl() const noexcept;
    [[nodiscard]] const std::wstring& GetModel() const noexcept;
    [[nodiscard]] ChatRequestOptions GetRequestOptions() const;
    [[nodiscard]] static std::vector<std::wstring> DiscoverModels(
        const std::wstring& endpointUrl);

private:
    [[nodiscard]] ChatResponse SendRequestBody(
        const std::string& requestBody) const;

    std::wstring endpointUrl_;
    std::wstring model_;
};
