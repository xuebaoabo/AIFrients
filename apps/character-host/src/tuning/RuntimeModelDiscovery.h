#pragma once

#include "chat/ChatProvider.h"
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
    static constexpr UINT DialogueCompletionMessage = WM_APP + 0x140;
    static constexpr UINT TtsCompletionMessage = WM_APP + 0x141;
    static constexpr UINT TtsValidationMessage = WM_APP + 0x142;
    using ValidationCallback = std::function<void(TtsModelValidation)>;

    using DialogueCallback =
        std::function<void(std::vector<std::wstring> models, std::wstring error)>;
    using TtsCallback =
        std::function<void(std::vector<SupportedTtsModel> models, std::wstring error)>;

    RuntimeModelDiscovery();
    ~RuntimeModelDiscovery();

    RuntimeModelDiscovery(const RuntimeModelDiscovery&) = delete;
    RuntimeModelDiscovery& operator=(const RuntimeModelDiscovery&) = delete;

    void Start(DWORD uiThreadId);
    void Shutdown() noexcept;
    void RefreshDialogue(ChatProvider provider, std::wstring endpoint,
        DialogueCallback callback) noexcept;
    void RefreshTts(
        std::filesystem::path modelsRoot,
        TtsCallback callback) noexcept;
    void ValidateTts(std::filesystem::path modelDir,
        std::vector<std::filesystem::path> ownedRoots, ValidationCallback callback);
    void CancelTtsValidation() noexcept;
    [[nodiscard]] bool HandleThreadMessage(const MSG& message) noexcept;

private:
    struct State;
    std::shared_ptr<State> state_;
    DWORD uiThreadId_ = 0;
    DialogueCallback dialogueCallback_;
    TtsCallback ttsCallback_;
    ValidationCallback validationCallback_;
};
