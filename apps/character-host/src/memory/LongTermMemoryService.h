#pragma once

#include "chat/ChatClient.h"
#include "memory/LongTermMemoryStore.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

class LongTermMemoryService final
{
public:
    LongTermMemoryService() = default;
    ~LongTermMemoryService();

    LongTermMemoryService(const LongTermMemoryService&) = delete;
    LongTermMemoryService& operator=(const LongTermMemoryService&) = delete;

    void SetMemoryPath(std::filesystem::path path);
    void SetRequestOptions(ChatRequestOptions options);
    void Start() noexcept;
    [[nodiscard]] StoreLoadStatus GetLastLoadStatus() const noexcept
    {
        return store_.GetLastLoadStatus();
    }
    void Shutdown() noexcept;
    [[nodiscard]] bool Clear() noexcept;
    void EnqueueExtraction(
        std::wstring userMessage,
        std::wstring assistantReply) noexcept;
    [[nodiscard]] std::vector<LongTermMemoryItem> Snapshot() const noexcept;
    [[nodiscard]] std::wstring CreateChatContext(
        std::wstring_view userMessage = {}) const noexcept;
    [[nodiscard]] std::optional<std::wstring> ProcessLocalCommand(
        std::wstring_view message) noexcept;

private:
    enum class OperationKind
    {
        Add,
        Replace,
        Delete,
        None
    };

    struct PendingTurn final
    {
        std::wstring userMessage;
        std::wstring assistantReply;
        std::uint64_t memoryRevision = 0;
    };

    struct Operation final
    {
        OperationKind kind = OperationKind::None;
        std::uint64_t id = 0;
        std::string category;
        std::wstring text;
        int importance = 1;
    };

    struct MutationCounts final
    {
        std::size_t added = 0;
        std::size_t replaced = 0;
        std::size_t deleted = 0;
    };

    void WorkerMain() noexcept;
    void ProcessTurn(
        const PendingTurn& turn,
        const ChatRequestOptions& requestOptions,
        const std::vector<LongTermMemoryItem>& inventory);
    [[nodiscard]] static std::vector<Operation> ParseOperations(
        std::wstring_view response);
    [[nodiscard]] bool ApplyOperations(
        const std::vector<Operation>& operations,
        std::uint64_t expectedRevision,
        MutationCounts& counts);

    static constexpr std::size_t MaximumQueuedTurns = 12;

    LongTermMemoryStore store_;
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::deque<PendingTurn> queue_;
    std::vector<LongTermMemoryItem> items_;
    ChatRequestOptions requestOptions_;
    std::thread worker_;
    std::uint64_t nextId_ = 1;
    std::uint64_t memoryRevision_ = 0;
    bool started_ = false;
    bool stopRequested_ = false;
};
