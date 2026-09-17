#include "installer/DeltaPackage.h"

#include "installer/InstallerSafetyPolicy.h"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <set>
#include <stdexcept>

namespace aifriends::installer
{
namespace
{
struct Comparator final
{
    bool operator()(const std::string& left, const std::string& right) const
    { return ReleasePathLess(left, right); }
};
using FileMap = std::map<std::string, const ReleaseFile*, Comparator>;

FileMap IndexFiles(const ReleaseManifest& manifest)
{
    FileMap result;
    for (const auto& file : manifest.files) result.emplace(file.path, &file);
    return result;
}

bool SameFile(const ReleaseFile& left, const ReleaseFile& right)
{
    return left.size == right.size && Sha256DigestsEqual(left.sha256, right.sha256);
}

ReleasePackagePlan MakePlan(ReleaseManifest target, std::optional<ReleaseManifest> base)
{
    ReleasePackagePlan plan{std::move(target), std::move(base), {}, 0};
    if (!plan.base)
    {
        plan.changedFiles = plan.target.files;
        return plan;
    }
    if (!ReleaseVersionsIncrease(plan.base->version, plan.target.version))
        throw std::invalid_argument("更新版本必须高于基线版本，不能降级或重复发布同一版本。");
    const auto oldFiles = IndexFiles(*plan.base);
    const auto newFiles = IndexFiles(plan.target);
    for (const auto& file : plan.target.files)
    {
        const auto old = oldFiles.find(file.path);
        if (old == oldFiles.end() || !SameFile(*old->second, file))
            plan.changedFiles.push_back(file);
    }
    for (const auto& file : plan.base->files)
        if (!newFiles.contains(file.path)) ++plan.removedFileCount;
    if (plan.changedFiles.empty() && plan.removedFileCount == 0)
        throw std::invalid_argument("没有文件变化，无法生成空更新包。");
    return plan;
}

class TemporaryPayload final
{
public:
    explicit TemporaryPayload(const std::filesystem::path& parent)
    {
        std::filesystem::create_directories(parent);
        RequireSafeReleasePath(parent, true);
        static std::atomic_uint64_t sequence{0};
        for (int attempt = 0; attempt < 100; ++attempt)
        {
            root = parent / (L".aifriends-delta-" + std::to_wstring(GetCurrentProcessId())
                + L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++sequence));
            if (std::filesystem::create_directory(root)) return;
        }
        throw std::runtime_error("Could not create a unique delta staging directory.");
    }
    ~TemporaryPayload()
    {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
    std::filesystem::path root;
};

class EmbeddedManifest final
{
public:
    EmbeddedManifest(std::filesystem::path path, const ReleaseManifest& manifest) : path_(std::move(path))
    { WriteReleaseManifest(path_, manifest); }
    ~EmbeddedManifest()
    {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }
private:
    std::filesystem::path path_;
};

void CopyVerifiedFile(const std::filesystem::path& sourceRoot,
    const std::filesystem::path& destinationRoot, const ReleaseFile& file)
{
    VerifyReleaseFile(sourceRoot, file);
    const auto relative = NormalizePayloadPath(file.path);
    const auto destination = destinationRoot / relative;
    std::filesystem::create_directories(destination.parent_path());
    RequireSafeReleasePath(destination.parent_path(), true);
    // copy_file with no overwrite never follows an existing destination link.
    if (!std::filesystem::copy_file(sourceRoot / relative, destination, std::filesystem::copy_options::none))
        throw std::runtime_error("Could not copy a release file to safe staging.");
    const DWORD attributes = GetFileAttributesW(destination.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || ((attributes & FILE_ATTRIBUTE_READONLY) != 0
        && !SetFileAttributesW(destination.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY)))
        throw std::runtime_error("Could not make staged release file writable for durability checks.");
    VerifyReleaseFile(destinationRoot, file);
}

void CheckManifestOutput(const std::filesystem::path& path, const ReleaseManifest& target)
{
    if (std::filesystem::exists(path)
        && SerializeReleaseManifest(ReadReleaseManifest(path)) != SerializeReleaseManifest(target))
        throw std::invalid_argument("发布清单已存在但内容不同。请递增版本号，保留旧清单供已发布版本更新使用。");
}

bool SamePath(const std::filesystem::path& left, const std::filesystem::path& right)
{
    const auto leftName = std::filesystem::weakly_canonical(left).native();
    const auto rightName = std::filesystem::weakly_canonical(right).native();
    return CompareStringOrdinal(leftName.c_str(), -1, rightName.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool IsWithinPayload(const std::filesystem::path& path, const std::filesystem::path& payload)
{
    auto current = std::filesystem::weakly_canonical(path);
    while (!current.empty())
    {
        if (SamePath(current, payload)) return true;
        const auto parent = current.parent_path();
        if (parent == current) break;
        current = parent;
    }
    return false;
}
}

std::optional<ReleasePackagePlan> InspectReleasePackage(const PackageReader& reader)
{
    bool hasRelease = false;
    bool hasUpdate = false;
    for (const auto& entry : reader.Entries())
    {
        if (!IsReleaseMetadataPath(entry.relativePath)) continue;
        if (entry.relativePathUtf8 == ".aifriends-release") hasRelease = true;
        else if (entry.relativePathUtf8 == ".aifriends-update") hasUpdate = true;
        else throw std::invalid_argument("Package contains a conflicting reserved metadata path.");
    }
    if (!hasRelease)
    {
        if (hasUpdate) throw std::invalid_argument("Update package is missing its target release manifest.");
        return std::nullopt;
    }
    auto target = ParseReleaseManifest(reader.ReadSmallEntry(".aifriends-release", MaximumReleaseManifestBytes));
    if (target.version != reader.Version())
        throw std::invalid_argument("Package version differs from its release manifest.");
    std::optional<ReleaseManifest> base;
    if (hasUpdate)
        base = ParseReleaseManifest(reader.ReadSmallEntry(".aifriends-update", MaximumReleaseManifestBytes));
    auto plan = MakePlan(std::move(target), std::move(base));
    std::map<std::string, const ReleaseFile*, Comparator> expected;
    for (const auto& file : plan.changedFiles) expected.emplace(file.path, &file);
    std::size_t verified = 0;
    for (const auto& entry : reader.Entries())
    {
        if (IsReleaseMetadataPath(entry.relativePath)) continue;
        const auto found = expected.find(entry.relativePathUtf8);
        if (found == expected.end() || entry.relativePathUtf8 != found->second->path
            || entry.size != found->second->size || !Sha256DigestsEqual(entry.sha256, found->second->sha256))
            throw std::invalid_argument("Package files do not match the declared release changes.");
        ++verified;
    }
    if (verified != expected.size())
        throw std::invalid_argument("Package is missing files required by its release manifest.");
    return plan;
}

ReleasePackageResult WriteReleasePackage(const std::filesystem::path& stub,
    const std::filesystem::path& payloadRoot, const std::filesystem::path& output, ProductVersion version,
    const std::filesystem::path& releaseManifestOutput,
    const std::optional<std::filesystem::path>& baseManifestPath)
{
    if (releaseManifestOutput.empty())
        throw std::invalid_argument("A release manifest output path is required.");
    auto target = CreateReleaseManifest(payloadRoot, version);
    std::optional<ReleaseManifest> base;
    if (baseManifestPath) base = ReadReleaseManifest(*baseManifestPath);
    auto plan = MakePlan(std::move(target), std::move(base));
    const auto manifestOutput = std::filesystem::absolute(releaseManifestOutput).lexically_normal();
    const auto packageOutput = std::filesystem::absolute(output).lexically_normal();
    const auto canonicalPayload = std::filesystem::canonical(payloadRoot);
    if (SamePath(manifestOutput, packageOutput) || SamePath(manifestOutput, stub)
        || (baseManifestPath && SamePath(packageOutput, *baseManifestPath))
        || IsWithinPayload(manifestOutput, canonicalPayload) || IsWithinPayload(packageOutput, canonicalPayload))
        throw std::invalid_argument("Package and release manifest outputs must be distinct and outside payload.");
    CheckManifestOutput(manifestOutput, plan.target);
    const bool createManifest = !std::filesystem::exists(manifestOutput);
    if (createManifest) WriteReleaseManifest(manifestOutput, plan.target);
    ReleasePackageResult result;
    try
    {
        if (plan.base)
        {
            TemporaryPayload temporary(packageOutput.parent_path());
            for (const auto& file : plan.changedFiles) CopyVerifiedFile(payloadRoot, temporary.root, file);
            WriteReleaseManifest(temporary.root / ReleaseManifestFileName, plan.target);
            WriteReleaseManifest(temporary.root / UpdateManifestFileName, *plan.base);
            result.package = WriteSelfExtractingPackage(stub, temporary.root, output, version);
        }
        else
        {
            EmbeddedManifest embedded(payloadRoot / ReleaseManifestFileName, plan.target);
            result.package = WriteSelfExtractingPackage(stub, payloadRoot, output, version);
        }
    }
    catch (...)
    {
        if (createManifest)
        {
            std::error_code ignored;
            std::filesystem::remove(manifestOutput, ignored);
        }
        throw;
    }
    result.addedOrChangedFiles = plan.changedFiles.size();
    result.removedFiles = plan.removedFileCount;
    result.unchangedFiles = plan.target.files.size() - plan.changedFiles.size();
    return result;
}

void VerifyInstalledReleaseBase(const ReleasePackagePlan& plan, const std::filesystem::path& installRoot,
    const PackageProgressCallback& progress)
{
    if (!plan.base) return;
    if (!std::filesystem::exists(installRoot / ReleaseManifestFileName))
        throw std::runtime_error("当前未安装匹配的基线版本，或此安装来自旧版安装包。请先使用完整安装包安装，再应用对应更新包。");
    RequireSafeReleasePath(installRoot, true);
    const auto installed = ReadReleaseManifest(installRoot / ReleaseManifestFileName);
    if (SerializeReleaseManifest(installed) != SerializeReleaseManifest(*plan.base))
        throw std::runtime_error("更新包与当前安装版本不匹配。请选择对应基线的更新包，或使用完整安装包。");
    std::uint64_t completed = 0;
    const auto total = ReleasePayloadBytes(*plan.base);
    for (const auto& file : plan.base->files)
    {
        VerifyReleaseFile(installRoot, file);
        completed += file.size;
        if (progress) progress(PackageExtractionProgress{completed, total, NormalizePayloadPath(file.path)});
    }
}

void CompleteReleaseStaging(const ReleasePackagePlan& plan, const std::filesystem::path& stagingRoot,
    const std::filesystem::path& installRoot, const PackageProgressCallback& progress)
{
    RequireSafeReleasePath(stagingRoot, true);
    std::set<std::string, Comparator> changed;
    for (const auto& file : plan.changedFiles) changed.insert(file.path);
    std::uint64_t completed = 0;
    const auto total = ReleasePayloadBytes(plan.target);
    for (const auto& file : plan.target.files)
    {
        if (plan.base && !changed.contains(file.path)) CopyVerifiedFile(installRoot, stagingRoot, file);
        else VerifyReleaseFile(stagingRoot, file);
        completed += file.size;
        if (progress) progress(PackageExtractionProgress{completed, total, NormalizePayloadPath(file.path)});
    }
    if (SerializeReleaseManifest(ReadReleaseManifest(stagingRoot / ReleaseManifestFileName))
        != SerializeReleaseManifest(plan.target))
        throw std::runtime_error("Staged release metadata changed during preparation.");
    if (plan.base && !std::filesystem::remove(stagingRoot / UpdateManifestFileName))
        throw std::runtime_error("Could not remove temporary update metadata.");
}
}
