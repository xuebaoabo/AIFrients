#pragma once

#include "productivity/ProductivityService.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

struct ProductivityDraft final
{
    std::wstring surface;
    ProductivityKey key;
    std::wstring text, original;
    std::uint64_t due = 0, originalDue = 0, originalCreatedAt = 0;
    int minutes = 30, reminderChoice = 0;
    std::wstring clockText;
    int calendarYear = 0, calendarMonth = 0, calendarDay = 0;
    std::vector<LocalAttachment> attachments, originalAttachments;
};

// Shared by UI-thread surfaces. Recovery never writes any business store.
// A failed save retains the newest validated drafts and stays dirty for retry.
class ProductivityDraftStore final
{
public:
    void Initialize(const std::filesystem::path& path) noexcept;
    [[nodiscard]] bool IsWritable() const noexcept { return initialized_ && writable_; }
    [[nodiscard]] bool IsDirty() const noexcept { return dirty_; }
    [[nodiscard]] const std::filesystem::path& Path() const noexcept { return path_; }
    [[nodiscard]] std::vector<ProductivityDraft> GetAll() const { return drafts_; }
    [[nodiscard]] std::vector<ProductivityDraft> GetSurface(std::wstring_view surface) const;
    [[nodiscard]] bool UpdateSurface(std::wstring_view surface,
        const std::vector<ProductivityDraft>& drafts) noexcept;
    // True means the latest cache is durable (or there is no pending write).
    [[nodiscard]] bool Flush() noexcept;
    // Ends this instance before reset/shutdown; late UI callbacks cannot write.
    void StopAndClear() noexcept;

private:
    std::filesystem::path path_;
    std::vector<ProductivityDraft> drafts_;
    std::string baselineBytes_;
    bool baselineExists_ = false;
    bool initialized_ = false;
    bool writable_ = false;
    bool dirty_ = false;
    bool stopped_ = false;
};
