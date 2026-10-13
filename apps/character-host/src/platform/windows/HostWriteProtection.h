#pragma once

#include <Windows.h>

#include <filesystem>
#include <string_view>

namespace aifriends::platform
{
// Keeps the existing unowned running-marker protocol. The caller must retain
// the returned handle until shutdown and close it without ReleaseMutex.
// An existing object is refused even when an older Host did not own the mutex.
[[nodiscard]] HANDLE AcquireRunningMarker(std::wstring_view name);

// A cooperative writer lock, held before profile recovery or business services
// start. Uses the same .session.lock protocol as isolated sessions, without
// imposing their project-only roots or marker requirements on normal profiles.
class HostProfileWriteLock final
{
public:
    explicit HostProfileWriteLock(const std::filesystem::path& dataRoot);
    ~HostProfileWriteLock();

    HostProfileWriteLock(const HostProfileWriteLock&) = delete;
    HostProfileWriteLock& operator=(const HostProfileWriteLock&) = delete;
    HostProfileWriteLock(HostProfileWriteLock&&) = delete;
    HostProfileWriteLock& operator=(HostProfileWriteLock&&) = delete;

    [[nodiscard]] const std::filesystem::path& GetDataRoot() const noexcept
    { return dataRoot_; }
    [[nodiscard]] const std::filesystem::path& GetPhysicalDataRoot() const noexcept
    { return physicalDataRoot_; }

private:
    std::filesystem::path dataRoot_, physicalDataRoot_;
    HANDLE directoryHandle_ = nullptr;
    HANDLE lockHandle_ = nullptr;
};
}
