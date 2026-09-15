#include "tuning/RuntimeModelDiscovery.h"

#include "chat/ChatClient.h"

#include <atomic>
#include <cstdint>
#include <exception>
#include <iterator>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>

namespace
{
std::wstring ExceptionMessage() noexcept
{
    try
    {
        throw;
    }
    catch (const ChatServiceException& exception)
    {
        return exception.GetUserMessage();
    }
    catch (const std::exception& exception)
    {
        wchar_t converted[1024]{};
        if (MultiByteToWideChar(
                CP_UTF8, 0, exception.what(), -1,
                converted, static_cast<int>(std::size(converted))) > 0)
        {
            return converted;
        }
        return L"Model discovery failed.";
    }
    catch (...)
    {
        return L"Model discovery failed with an unknown error.";
    }
}
}

struct RuntimeModelDiscovery::State final
{
    struct DialogueResult final
    {
        std::vector<std::wstring> models;
        std::wstring error;
        std::uint64_t serial = 0;
    };
    struct TtsResult final
    {
        std::vector<SupportedTtsModel> models;
        std::wstring error;
        std::uint64_t serial = 0;
    };

    std::atomic_bool acceptsResults = false;
    std::atomic_uint64_t dialogueSerial = 0;
    std::atomic_uint64_t ttsSerial = 0;
    std::atomic_uint64_t validationSerial = 0;
    std::mutex mutex;
    std::optional<DialogueResult> dialogueResult;
    std::optional<TtsResult> ttsResult;
    std::optional<std::pair<std::uint64_t, TtsModelValidation>> validationResult;
    DWORD uiThreadId = 0;
};

RuntimeModelDiscovery::RuntimeModelDiscovery()
    : state_(std::make_shared<State>())
{
}

RuntimeModelDiscovery::~RuntimeModelDiscovery()
{
    Shutdown();
}

void RuntimeModelDiscovery::Start(DWORD uiThreadId)
{
    if (uiThreadId == 0)
    {
        throw std::invalid_argument("RuntimeModelDiscovery requires a UI thread id.");
    }
    uiThreadId_ = uiThreadId;
    state_->uiThreadId = uiThreadId;
    state_->acceptsResults.store(true, std::memory_order_release);
}

void RuntimeModelDiscovery::Shutdown() noexcept
{
    CancelTtsValidation();
    state_->acceptsResults.store(false, std::memory_order_release);
    {
        const std::scoped_lock lock(state_->mutex);
        state_->dialogueResult.reset();
        state_->ttsResult.reset();
    }
    dialogueCallback_ = {};
    ttsCallback_ = {};
    uiThreadId_ = 0;
}

void RuntimeModelDiscovery::RefreshDialogue(
    ChatProvider provider,
    std::wstring endpoint,
    DialogueCallback callback) noexcept
{
    if (uiThreadId_ == 0)
    {
        return;
    }
    dialogueCallback_ = std::move(callback);
    const std::shared_ptr<State> state = state_;
    const std::uint64_t serial = state->dialogueSerial.fetch_add(1) + 1;
    std::thread(
        [state, provider, endpoint = std::move(endpoint), serial]() mutable
        {
            State::DialogueResult result;
            result.serial = serial;
            try
            {
                result.models = ChatClient::DiscoverModels(endpoint, provider);
            }
            catch (...)
            {
                result.error = ExceptionMessage();
            }
            {
                const std::scoped_lock lock(state->mutex);
                if (!state->acceptsResults.load(std::memory_order_acquire)
                    || serial != state->dialogueSerial.load(std::memory_order_acquire))
                    return;
                state->dialogueResult = std::move(result);
            }
            static_cast<void>(PostThreadMessageW(
                state->uiThreadId, DialogueCompletionMessage, 0, 0));
        }).detach();
}

void RuntimeModelDiscovery::RefreshTts(
    std::filesystem::path modelsRoot,
    TtsCallback callback) noexcept
{
    if (uiThreadId_ == 0)
    {
        return;
    }
    ttsCallback_ = std::move(callback);
    const std::shared_ptr<State> state = state_;
    const std::uint64_t serial = state->ttsSerial.fetch_add(1) + 1;
    std::thread(
        [state, modelsRoot = std::move(modelsRoot), serial]() mutable
        {
            State::TtsResult result;
            result.serial = serial;
            try
            {
                result.models = TtsModelRegistry::Discover(modelsRoot);
            }
            catch (...)
            {
                result.error = ExceptionMessage();
            }
            if (!state->acceptsResults.load(std::memory_order_acquire)
                || serial != state->ttsSerial.load(std::memory_order_acquire))
            {
                return;
            }
            {
                const std::scoped_lock lock(state->mutex);
                state->ttsResult = std::move(result);
            }
            static_cast<void>(PostThreadMessageW(
                state->uiThreadId, TtsCompletionMessage, 0, 0));
        }).detach();
}

void RuntimeModelDiscovery::CancelTtsValidation() noexcept
{
    ++state_->validationSerial;
    validationCallback_ = {};
    const std::scoped_lock lock(state_->mutex);
    state_->validationResult.reset();
}

void RuntimeModelDiscovery::ValidateTts(
    std::filesystem::path modelDir, std::vector<std::filesystem::path> ownedRoots,
    ValidationCallback callback)
{
    if (uiThreadId_ == 0) throw std::runtime_error("模型检查服务尚未启动。");
    CancelTtsValidation();
    validationCallback_ = std::move(callback);
    const auto state = state_;
    const auto serial = state->validationSerial.load();
    std::thread([state, serial, modelDir = std::move(modelDir), ownedRoots = std::move(ownedRoots)]
    {
        auto result = TtsModelRegistry::ValidateDirectory(modelDir, ownedRoots);
        const std::scoped_lock lock(state->mutex);
        if (!state->acceptsResults.load() || state->validationSerial.load() != serial) return;
        state->validationResult = std::make_pair(serial, std::move(result));
        static_cast<void>(PostThreadMessageW(state->uiThreadId, TtsValidationMessage, 0, 0));
    }).detach();
}

bool RuntimeModelDiscovery::HandleThreadMessage(const MSG& message) noexcept
{
    if (message.hwnd != nullptr)
    {
        return false;
    }
    if (message.message == TtsValidationMessage)
    {
        std::optional<std::pair<std::uint64_t, TtsModelValidation>> result;
        {
            const std::scoped_lock lock(state_->mutex);
            result = std::move(state_->validationResult);
            state_->validationResult.reset();
        }
        if (result && result->first == state_->validationSerial.load() && validationCallback_)
        {
            auto callback = std::move(validationCallback_);
            callback(std::move(result->second));
        }
        return true;
    }
    if (message.message == DialogueCompletionMessage)
    {
        std::optional<State::DialogueResult> result;
        {
            const std::scoped_lock lock(state_->mutex);
            result = std::move(state_->dialogueResult);
            state_->dialogueResult.reset();
        }
        if (result && result->serial == state_->dialogueSerial.load(std::memory_order_acquire)
            && dialogueCallback_)
        {
            dialogueCallback_(std::move(result->models), std::move(result->error));
        }
        return true;
    }
    if (message.message == TtsCompletionMessage)
    {
        std::optional<State::TtsResult> result;
        {
            const std::scoped_lock lock(state_->mutex);
            result = std::move(state_->ttsResult);
            state_->ttsResult.reset();
        }
        if (result && ttsCallback_)
        {
            ttsCallback_(std::move(result->models), std::move(result->error));
        }
        return true;
    }
    return false;
}
