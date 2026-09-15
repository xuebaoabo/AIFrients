#pragma once

#include "memo/MemoItem.h"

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
        std::wstring* savedId = nullptr) noexcept;
    [[nodiscard]] bool Delete(std::wstring_view id) noexcept;
    void StopAndClear() noexcept;
    [[nodiscard]] const std::vector<MemoItem>& Items() const noexcept { return items_; }
    [[nodiscard]] const std::wstring& Error() const noexcept { return error_; }
    [[nodiscard]] bool CanWrite() const noexcept { return initialized_ && writable_; }
    [[nodiscard]] bool IsStopped() const noexcept { return stopped_; }

private:
    std::filesystem::path path_;
    std::vector<MemoItem> items_;
    std::wstring error_;
    bool initialized_ = false;
    bool writable_ = false;
    bool stopped_ = false;
};
