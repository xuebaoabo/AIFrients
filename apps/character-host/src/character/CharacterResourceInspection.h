#pragma once

#include "character/CharacterDefinition.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

struct CharacterResourceInspectionOptions final
{
    bool includeExperimentalAnimations = false;
    bool includeDirectionalWalking = true;
    friend bool operator==(const CharacterResourceInspectionOptions&,
        const CharacterResourceInspectionOptions&) = default;
};

enum class CharacterResourceState
{
    Ready, SharedFile, BaseExpressionReuse,
    Missing, Unreadable, UnsafePath, TooLarge, Unstable,
    InvalidImage, InvalidGeometry, InvalidManifest, UnknownManifestSchema,
    // The bounded metadata parser cannot establish whether this JSON is valid.
    UnsupportedManifestFormat
};

[[nodiscard]] bool IsUsableCharacterResourceState(CharacterResourceState state) noexcept;
[[nodiscard]] std::wstring_view CharacterResourceStateLabel(CharacterResourceState state) noexcept;

enum class CharacterResourceMappingKind
{
    Expression, Pose, Effect, AnimationFrame, FixedLayer
};

struct CharacterResourceFileFact final
{
    std::filesystem::path relativePath;
    CharacterResourceState state = CharacterResourceState::Unreadable;
    std::uint64_t bytes = 0;
    std::wstring sha256;
    unsigned int widthPx = 0;
    unsigned int heightPx = 0;
    unsigned int decodedFrames = 0;
    bool hasVisiblePixels = false;
    std::wstring diagnostic;
};

struct CharacterResourceMappingFact final
{
    CharacterResourceMappingKind kind = CharacterResourceMappingKind::Expression;
    std::wstring label;
    CharacterResourceState state = CharacterResourceState::Unreadable;
    std::optional<CharacterExpression> expression;
    std::optional<CharacterPose> pose;
    std::optional<CharacterEffect> effect;
    std::optional<CharacterAnimationKind> animationKind;
    std::optional<CharacterExpression> baseExpression;
    std::optional<std::size_t> frameIndex;
    // Empty means the authored frame reuses its clip's base expression.
    std::optional<std::filesystem::path> relativePath;
    std::optional<std::size_t> fileIndex;
    std::optional<CharacterSpriteRegion> sourceRegion;
    std::optional<CharacterFrameDestination> destinationRegion;
    std::chrono::milliseconds duration{};
    bool requiredDefault = false;
    std::wstring diagnostic;
};

struct CharacterResourceManifestClaim final
{
    std::wstring label;
    std::wstring value;
};

struct CharacterResourceManifestHashFact final
{
    std::size_t fileIndex = 0;
    std::wstring declaredSha256;
    bool matchesCurrentBytes = false;
};

struct CharacterResourceManifestFact final
{
    std::filesystem::path relativePath;
    CharacterResourceState state = CharacterResourceState::Unreadable;
    std::uint64_t bytes = 0;
    std::wstring sha256;
    std::optional<std::int64_t> schemaVersion;
    // These are local declarations only. No claim value supplies a read path,
    // executable action, URL request, compatibility or license verification.
    std::vector<CharacterResourceManifestClaim> claims;
    std::vector<CharacterResourceManifestHashFact> hashes;
    std::wstring diagnostic;
};

enum class CharacterResourceCompatibility { Unknown };

class CharacterResourceInspectionSnapshot final
{
public:
    [[nodiscard]] const CharacterDefinition& GetDefinition() const noexcept;
    [[nodiscard]] const CharacterResourceInspectionOptions& GetOptions() const noexcept;
    [[nodiscard]] const std::filesystem::path& GetAssetRoot() const noexcept;
    [[nodiscard]] const std::vector<CharacterResourceFileFact>& GetFiles() const noexcept;
    [[nodiscard]] const std::vector<CharacterResourceMappingFact>& GetMappings() const noexcept;
    [[nodiscard]] const std::vector<CharacterResourceManifestFact>& GetManifests() const noexcept;
    [[nodiscard]] const std::wstring& GetToken() const noexcept;
    [[nodiscard]] bool IsSafe() const noexcept;
    [[nodiscard]] bool CanApply() const noexcept;
    // Complete means all code-mapped components are usable, including explicit
    // shared/base-image reuse. It does not certify art, licenses or host versions.
    [[nodiscard]] bool IsComplete() const noexcept;
    [[nodiscard]] CharacterResourceCompatibility GetCompatibility() const noexcept;
    // Only a code-mapped, checked PNG can be read from this immutable snapshot.
    // The caller must keep this snapshot alive while using the returned span.
    [[nodiscard]] std::span<const std::uint8_t> GetImageBytes(
        const std::filesystem::path& relativePath) const;

private:
    struct CheckedRead final
    {
        std::filesystem::path relativePath;
        CharacterResourceState readState = CharacterResourceState::Unreadable;
        std::uint64_t sizeBytes = 0;
        std::vector<std::uint8_t> bytes;
        std::wstring sha256;
        std::uint64_t fileIdentity = 0;
        std::uint64_t writeTime = 0;
        std::uint32_t volumeIdentity = 0;
        bool manifest = false;
    };
    explicit CharacterResourceInspectionSnapshot(CharacterDefinition definition,
        std::filesystem::path root, CharacterResourceInspectionOptions options);
    CharacterDefinition definition_;
    std::filesystem::path root_;
    CharacterResourceInspectionOptions options_;
    std::vector<CharacterResourceFileFact> files_;
    std::vector<CharacterResourceMappingFact> mappings_;
    std::vector<CharacterResourceManifestFact> manifests_;
    std::vector<CheckedRead> reads_;
    std::wstring token_;
    bool safe_ = false;
    bool canApply_ = false;
    bool complete_ = false;
    friend std::shared_ptr<const CharacterResourceInspectionSnapshot>
        InspectKnownCharacterResources(const std::filesystem::path&,
            std::wstring_view, CharacterResourceInspectionOptions);
    friend bool RevalidateCharacterResourceInspection(
        const CharacterResourceInspectionSnapshot&) noexcept;
};

// Enumerates only the production definition and a fixed local manifest list;
// no directory scan, metadata-discovered file, new art, model or script action.
// Limits: 8192 mapping rows, 1024 image files, 64 MiB/image, 4 MiB/manifest,
// 512 MiB/snapshot, 16384 pixels/axis, 16M pixels/image, one decoded PNG frame.
[[nodiscard]] std::shared_ptr<const CharacterResourceInspectionSnapshot>
InspectKnownCharacterResources(const std::filesystem::path& assetRoot,
    std::wstring_view appearanceId, CharacterResourceInspectionOptions options = {});

// Fresh no-follow reads cover both images and the fixed manifests, including
// previously missing entries. Exact identities, bytes and flags bind approval.
// It never writes or silently adopts changed resource bytes.
[[nodiscard]] bool RevalidateCharacterResourceInspection(
    const CharacterResourceInspectionSnapshot& snapshot) noexcept;
