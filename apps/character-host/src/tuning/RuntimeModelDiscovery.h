#pragma once

#include "tts/TtsModelRegistry.h"

#include <Windows.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class RuntimeModelDiscovery final
{
public:
    static constexpr UINT OllamaCompletionMessage = WM_APP + 0x140;
    static constexpr UINT TtsCompletionMessage = WM_APP + 0x141;

    using OllamaCallback =
        std::function<void(std::vector<std::wstring> models, std::wstring error)>;
    using TtsCallback =
        std::function<void(std::vector<SupportedTtsModel> models, std::wstring error)>;

    RuntimeModelDiscovery();
    ~RuntimeModelDiscovery();

    RuntimeModelDiscovery(const RuntimeModelDiscovery&) = delete;
    RuntimeModelDiscovery& operator=(const RuntimeModelDiscovery&) = delete;

    void Start(DWORD uiThreadId);
    void Shutdown() noexcept;
    void RefreshOllama(std::wstring endpoint, OllamaCallback callback) noexcept;
    void RefreshTts(
        std::filesystem::path modelsRoot,
        TtsCallback callback) noexcept;
    [[nodiscard]] bool HandleThreadMessage(const MSG& message) noexcept;

private:
    struct State;
    std::shared_ptr<State> state_;
    DWORD uiThreadId_ = 0;
    OllamaCallback ollamaCallback_;
    TtsCallback ttsCallback_;
};
