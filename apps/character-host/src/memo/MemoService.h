#pragma once

#include "memo/MemoItem.h"
#include "productivity/LocalCreateOperation.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// UI-thread service. Candidate state is committed only after atomic persistence.
class MemoService final
{
public:
    void Initialize(const std::filesystem::path& path) noexcept;
    [[nodiscard]] bool Save(std::wstring_view id, std::wstring_view text,
        std::wstring* savedId = nullptr, const std::vector<LocalAttachment>* attachments = nullptr) noexcept;
    [[nodiscard]] bool Delete(std::wstring_view id) noexcept;
    [[nodiscard]] LocalCreateResult CreateIdempotent(std::wstring_view operationId,
        std::wstring_view resultId, std::wstring_view text) noexcept;
    [[nodiscard]] LocalCreateResult QueryIdempotentCreate(std::wstring_view operationId,
        std::wstring_view resultId, std::wstring_view text) noexcept;
    void StopAndClear() noexcept;
    [[nodiscard]] const std::vector<MemoItem>& Items() const noexcept { return items_; }
    [[nodiscard]] const std::wstring& Error() const noexcept { return error_; }
    [[nodiscard]] bool CanWrite() const noexcept { return initialized_ && writable_; }
    [[nodiscard]] bool IsStopped() const noexcept { return stopped_; }

private:
    [[nodiscard]] bool Persist(const std::vector<MemoItem>& candidate,
        const LocalCreateReceipt* append = nullptr) noexcept;
    std::filesystem::path path_;
    std::vector<MemoItem> items_;
    std::wstring error_;
    std::vector<LocalCreateReceipt> creations_;
    std::string baselineBytes_;
    bool baselineExists_ = false;
    LocalStoreSaveOutcome lastSaveOutcome_ = LocalStoreSaveOutcome::Failed;
    bool initialized_ = false;
    bool writable_ = false;
    bool stopped_ = false;
};
