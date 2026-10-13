#pragma once

#include "memo/MemoService.h"
#include "todo/TodoService.h"
#include "reminder/ReminderService.h"
#include "productivity/LocalCreateOperation.h"

enum class ProductivityKind { Memo, Todo, Reminder };

struct ProductivityKey final
{
    ProductivityKind kind = ProductivityKind::Memo;
    std::wstring id;
    bool operator==(const ProductivityKey&) const = default;
};

struct ProductivityRecord final
{
    ProductivityKey key;
    std::wstring text;
    bool completed = false;
    std::uint64_t due = 0;
    std::uint64_t createdAt = 0;
    std::vector<LocalAttachment> attachments;
};

struct ProductivityResult final
{
    bool success = false;
    ProductivityKey key;
    std::wstring message;
    ReminderOperationFailure reminderFailure = ReminderOperationFailure::None;
};

struct ProductivityCreateResult final
{
    LocalCreateOutcome outcome = LocalCreateOutcome::Unknown;
    ProductivityKey key;
    std::string createdAtUtc;
    std::string updatedAtUtc;
    std::uint64_t createdAtFileTime = 0;
    std::wstring versionToken;
    std::wstring message;
    [[nodiscard]] bool IsSuccess() const noexcept
    { return outcome == LocalCreateOutcome::Created || outcome == LocalCreateOutcome::Existing; }
};

enum class ProductivityIntentAction { Capture, Browse, Save, Complete };
struct ProductivityIntent final
{
    ProductivityKind kind = ProductivityKind::Memo;
    ProductivityIntentAction action = ProductivityIntentAction::Capture;
    std::wstring text;
    std::uint64_t due = 0;
};

// Only explicit local commands are intercepted. Ordinary conversation and
// reminder phrases outside this grammar retain the existing model route.
[[nodiscard]] std::optional<ProductivityIntent> ParseProductivityIntent(
    std::wstring_view text, std::uint64_t now);

class ProductivityService final
{
public:
    ProductivityService(MemoService& memos, TodoService& todos, ReminderService& reminders)
        : memos_(memos), todos_(todos), reminders_(reminders) {}
    [[nodiscard]] bool CanWrite(ProductivityKind kind) const;
    [[nodiscard]] std::vector<ProductivityRecord> Records(ProductivityKind kind) const;
    [[nodiscard]] std::optional<ProductivityRecord> Find(const ProductivityKey& key) const;
    [[nodiscard]] ProductivityResult Save(const ProductivityKey& key, std::wstring_view text, std::uint64_t due = 0);
    [[nodiscard]] ProductivityCreateResult CreateIdempotent(ProductivityKind kind,
        std::wstring_view operationId, std::wstring_view resultId, std::wstring_view text) noexcept;
    [[nodiscard]] ProductivityCreateResult QueryIdempotentCreate(ProductivityKind kind,
        std::wstring_view operationId, std::wstring_view resultId, std::wstring_view text) noexcept;
    [[nodiscard]] ProductivityResult SaveReminderIfUnchanged(const ProductivityKey& key,
        std::wstring_view expectedText, std::uint64_t expectedDue, std::wstring_view text, std::uint64_t due,
        std::uint64_t expectedCreatedAt = 0);
    [[nodiscard]] ProductivityResult CancelReminderIfUnchanged(const ProductivityKey& key,
        std::wstring_view expectedText, std::uint64_t expectedDue);
    [[nodiscard]] ProductivityResult Complete(const ProductivityKey& key, bool completed);
    [[nodiscard]] ProductivityResult CopyToTodo(const ProductivityKey& key);
    [[nodiscard]] ProductivityResult Cancel(const ProductivityKey& key);
private:
    MemoService& memos_;
    TodoService& todos_;
    ReminderService& reminders_;
};
