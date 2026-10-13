#pragma once

#include "memory/MemoryJson.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

enum class LocalAttachmentKind { Image, Document, Audio, Video };
struct LocalAttachment final
{
    std::string sha256;
    std::wstring name;
    std::wstring extension;
    std::uint64_t bytes = 0;
    LocalAttachmentKind kind = LocalAttachmentKind::Document;
    bool operator==(const LocalAttachment&) const = default;
};

inline constexpr std::size_t MaximumAttachmentsPerRecord = 16;
inline constexpr std::size_t MaximumLocalAttachmentLibraryItems = 4096;
inline constexpr std::uint64_t MaximumLocalAttachmentLibraryBytes = 1024ULL * 1024 * 1024;
inline constexpr std::uint64_t LocalAttachmentFreeSpaceReserve = 32ULL * 1024 * 1024;

[[nodiscard]] bool LocalAttachmentFormat(std::wstring_view extension,
    LocalAttachmentKind& kind, std::uint64_t& limit) noexcept;
[[nodiscard]] bool ValidLocalAttachment(const LocalAttachment& value) noexcept;
[[nodiscard]] bool ValidLocalAttachments(const std::vector<LocalAttachment>& values,
    std::size_t limit = MaximumAttachmentsPerRecord) noexcept;
[[nodiscard]] std::wstring LocalAttachmentKey(const LocalAttachment& value);
[[nodiscard]] const wchar_t* LocalAttachmentKindLabel(LocalAttachmentKind kind) noexcept;
[[nodiscard]] std::wstring LocalAttachmentDescription(const LocalAttachment& value);
[[nodiscard]] std::vector<LocalAttachment> ParseLocalAttachments(const MemoryJson::Value& value,
    std::size_t limit = MaximumAttachmentsPerRecord);
void AppendLocalAttachments(std::string& document, const std::vector<LocalAttachment>& values,
    std::size_t limit = MaximumAttachmentsPerRecord);
