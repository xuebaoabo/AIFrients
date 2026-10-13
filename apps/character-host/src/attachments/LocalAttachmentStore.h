#pragma once
#include "attachments/LocalAttachment.h"
#include <filesystem>

// Shared local content-addressed storage. Import copies only an explicitly
// selected file. Business records and drafts own references; blobs are retained.
class LocalAttachmentStore final
{
public:
    void Initialize(const std::filesystem::path& root) noexcept;
    [[nodiscard]] bool Import(const std::filesystem::path& selected,
        LocalAttachment& result, bool& reused) noexcept;
    [[nodiscard]] bool Resolve(const LocalAttachment& reference,
        std::filesystem::path& verifiedPath) noexcept;
    [[nodiscard]] std::vector<LocalAttachment> Library() noexcept;
    [[nodiscard]] const std::wstring& Error() const noexcept { return error_; }
    [[nodiscard]] const std::filesystem::path& Root() const noexcept { return root_; }
private:
    [[nodiscard]] std::vector<LocalAttachment> ReadLibrary(std::string* baseline = nullptr, bool* exists = nullptr);
    std::filesystem::path root_;
    std::wstring error_;
    bool initialized_ = false;
};
