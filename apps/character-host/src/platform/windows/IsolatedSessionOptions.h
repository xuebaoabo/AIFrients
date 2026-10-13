#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct HostLaunchOptions final
{
    std::optional<std::filesystem::path> isolatedDataRoot;
    bool isolatedStartupCheck = false;
    // A bounded resource workflow check; valid only with an explicit isolated root.
    bool isolatedResourceCheck = false;
    bool isolatedDisplayCheck = false;
    bool isolatedCharacterSession = false;
    bool isolatedCompanionHub = false;

    [[nodiscard]] bool IsIsolated() const noexcept
    {
        return isolatedDataRoot.has_value();
    }
};

// Arguments exclude the executable name. Normal launches retain their existing
// ignored-argument behavior; any isolation option enables strict parsing.
// Invalid isolation requests throw instead of falling back to normal user data.
[[nodiscard]] HostLaunchOptions ParseHostLaunchOptions(
    const std::vector<std::wstring>& arguments,
    const std::filesystem::path& executablePath);

inline constexpr std::wstring_view kIsolatedProfileMarkerFilename =
    L".xiaomian-isolated-profile";
inline constexpr std::string_view kIsolatedProfileMarkerContent =
    "xiaomian-isolated-profile-v1\n";

class IsolatedSessionLock final
{
public:
    // Revalidates the explicit root and pins its directory chain. No default
    // AppData, environment-derived data path, or global mutex is involved.
    IsolatedSessionLock(
        const HostLaunchOptions& options,
        const std::filesystem::path& executablePath);
    ~IsolatedSessionLock();

    IsolatedSessionLock(const IsolatedSessionLock&) = delete;
    IsolatedSessionLock& operator=(const IsolatedSessionLock&) = delete;
    IsolatedSessionLock(IsolatedSessionLock&&) = delete;
    IsolatedSessionLock& operator=(IsolatedSessionLock&&) = delete;

    [[nodiscard]] const std::filesystem::path& GetDataRoot() const noexcept
    {
        return dataRoot_;
    }

private:
    void CloseHandles() noexcept;

    std::filesystem::path dataRoot_;
    std::vector<void*> directoryHandles_;
    void* markerHandle_ = nullptr;
    void* lockHandle_ = nullptr;
};
