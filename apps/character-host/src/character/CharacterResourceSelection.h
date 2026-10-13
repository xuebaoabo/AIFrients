#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

// A narrow appearance preference. It never rewrites the runtime configuration.
namespace CharacterResourceSelection
{
enum class Status { Missing, Loaded, Invalid, IoFailure };

struct Base final
{
    std::filesystem::path configurationPath;
    std::wstring appearanceId;
    std::string sourceToken;
    bool trusted = false;
    std::wstring diagnostic;
};

struct Snapshot final
{
    Status status = Status::Missing;
    std::uint64_t revision = 0;
    std::wstring appearanceId;
    std::string baseToken;
    std::string rawToken;
    std::string originalBytes;
    bool matchesBase = false;
    std::wstring diagnostic;
};

struct WriteResult final
{
    bool saved = false;
    Snapshot snapshot;
    std::wstring diagnostic;
    std::filesystem::path recoveryArchive;
};

// Call after safe configuration loading, before applying a resource preference.
// An absent config is bound to its parent's stable identity and modification time.
[[nodiscard]] Base CaptureBase(const std::filesystem::path& configPath,
    std::wstring_view configuredAppearanceId, bool trusted) noexcept;
[[nodiscard]] Snapshot Load(const std::filesystem::path& choicePath,
    const Base& base) noexcept;
// Uses an expected raw-file snapshot, a profile-local writer lock and atomic replacement.
// Invalid/future data is preserved unless explicit default restoration allows recovery;
// recovery keeps the original bytes in a newly named archive before replacement.
[[nodiscard]] WriteResult Save(const std::filesystem::path& choicePath,
    const Base& base, const Snapshot& expected, std::wstring_view appearanceId,
    bool allowRecovery = false) noexcept;
}
