#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

enum class LocalCreateOutcome { Created, Existing, NotCreated, Unknown, Conflict };
enum class LocalCreateReceiptState { Intact, Changed, Removed };
enum class LocalStoreSaveOutcome { Saved, Conflict, Failed };

struct LocalCreateResult final
{
    LocalCreateOutcome outcome = LocalCreateOutcome::Unknown;
    std::wstring resultId;
    std::string createdAtUtc;
    std::string updatedAtUtc;
    std::uint64_t createdAtFileTime = 0;
    std::wstring versionToken;
    std::wstring message;
    [[nodiscard]] bool IsSuccess() const noexcept
    { return outcome == LocalCreateOutcome::Created || outcome == LocalCreateOutcome::Existing; }
};

// Stored with the business items, including after an item is edited/deleted.
struct LocalCreateReceipt final
{
    std::wstring operationId;
    std::wstring resultId;
    std::string contentHash;
    std::string createdAtUtc;
    LocalCreateReceiptState state = LocalCreateReceiptState::Intact;
};

inline constexpr std::size_t MaximumLocalCreateOperations = 4096;
