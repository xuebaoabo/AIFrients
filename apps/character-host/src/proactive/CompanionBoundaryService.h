#pragma once

#include "chat/ChatClient.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

enum class CompanionBoundaryKind { Resume, Duration, Today, Tonight };

struct CompanionBoundaryOperation final
{
    CompanionBoundaryKind kind = CompanionBoundaryKind::Resume;
    int minutes = 0;
};

// Parsing runs on the existing conversation worker. Only the application applies
// operations and owns the persisted state; this service never writes it.
class CompanionBoundaryService final
{
public:
    static constexpr int MaximumDurationMinutes = 24 * 60;

    [[nodiscard]] static std::optional<CompanionBoundaryOperation> Parse(
        std::wstring_view message, const ChatRequestOptions& options) noexcept;
    [[nodiscard]] static std::uint64_t CalculatePauseUntil(
        const CompanionBoundaryOperation& operation, std::uint64_t nowFileTime);
    [[nodiscard]] static std::wstring BuildTransientContext(
        const CompanionBoundaryOperation& operation);
};
