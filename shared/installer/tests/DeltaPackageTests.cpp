#include "installer/DeltaPackage.h"
#include "installer/InstallerSafetyPolicy.h"

#include <Windows.h>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace
{
using namespace aifriends::installer;
namespace fs = std::filesystem;
int checks = 0;

void Check(bool condition, const char* message)
{
    ++checks;
    if (!condition) throw std::runtime_error(message);
}

template<class Operation> void Reject(Operation operation, const char* message)
{
    ++checks;
    try { operation(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}

void Write(const fs::path& path, std::string_view text)
{
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!file) throw std::runtime_error("Could not write test fixture.");
}

void WriteBytes(const fs::path& path, const std::vector<std::uint8_t>& bytes)
{
    Write(path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

std::string Read(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

bool HasEntry(const PackageReader& reader, const std::string& path)
{
    return std::any_of(reader.Entries().begin(), reader.Entries().end(),
        [&](const auto& entry) { return entry.relativePathUtf8 == path; });
}

void ManifestSafety(const fs::path& root)
{
    const auto payload = root / L"manifest-input";
    Write(payload / L"a.txt", "A");
    Write(payload / L"b.txt", "B");
    const auto good = CreateReleaseManifest(payload, {1, 2, 3, 0});
    const auto bytes = SerializeReleaseManifest(good);
    Check(bytes.size() == 36 + 2 * (44 + 5), "Manifest layout changed unexpectedly");
    Check(bytes[12] == 1 && bytes[16] == 2 && bytes[20] == 3 && bytes[28] == 2,
        "Stable manifest version header offsets changed");
    Check(SerializeReleaseManifest(ParseReleaseManifest(bytes)) == bytes, "Manifest round trip changed bytes");
    auto malformed = bytes;
    malformed.pop_back();
    Reject([&] { (void)ParseReleaseManifest(malformed); }, "Truncated manifest was accepted");
    malformed = bytes; malformed.push_back(0);
    Reject([&] { (void)ParseReleaseManifest(malformed); }, "Trailing manifest data was accepted");
    malformed = bytes; malformed[8] = 9;
    Reject([&] { (void)ParseReleaseManifest(malformed); }, "Unknown manifest version was accepted");
    malformed = bytes;
    for (int index = 28; index < 36; ++index) malformed[index] = 255;
    Reject([&] { (void)ParseReleaseManifest(malformed); }, "Huge file count was accepted");
    malformed = bytes; malformed[36] = 255; malformed[37] = 255;
    Reject([&] { (void)ParseReleaseManifest(malformed); }, "Huge path length was accepted");
    malformed = bytes;
    const std::string escape = "../aa";
    std::copy(escape.begin(), escape.end(), malformed.begin() + 80);
    Reject([&] { (void)ParseReleaseManifest(malformed); }, "Path traversal manifest was accepted");
    auto invalid = good; invalid.files[1].path = "A.TXT";
    Reject([&] { (void)SerializeReleaseManifest(invalid); }, "Case-insensitive duplicate was accepted");
    invalid = good; invalid.files[1].path = "a.txt/child";
    Reject([&] { (void)SerializeReleaseManifest(invalid); }, "File-directory conflict was accepted");
    invalid = good; invalid.files[0].path = ".AIFRIENDS-release/child";
    Reject([&] { (void)SerializeReleaseManifest(invalid); }, "Reserved metadata subtree was accepted");
    invalid = good; invalid.files[0].size = (std::numeric_limits<std::uint64_t>::max)();
    Reject([&] { (void)SerializeReleaseManifest(invalid); }, "Payload size overflow was accepted");
    const auto oversized = root / L"oversized.aifrelease";
    {
        std::ofstream file(oversized, std::ios::binary);
        file.seekp(static_cast<std::streamoff>(MaximumReleaseManifestBytes)); file.put('x');
    }
    Reject([&] { (void)ReadReleaseManifest(oversized); }, "Oversized external metadata was accepted");
    Write(payload / ReleaseManifestFileName, "reserved");
    Reject([&] { (void)CreateReleaseManifest(payload, {1, 2, 3, 0}); }, "Reserved payload metadata was accepted");
}

void RoundTripAndRejections(const fs::path& root)
{
    const auto stub = root / L"Stub.exe";
    const auto oldPayload = root / L"source-v1";
    const auto newPayload = root / L"source-v2";
    const auto oldManifest = root / L"v1.aifrelease";
    const auto newManifest = root / L"v2.aifrelease";
    const auto full = root / L"Full.exe";
    const auto update = root / L"Update.exe";
    const auto installed = root / L"installed";
    const auto staged = root / L"staged";
    Write(stub, "MZstub");
    const std::string unchanged(1024 * 1024, 'u');
    Write(oldPayload / L"assets/unchanged.bin", unchanged);
    Write(oldPayload / L"app.exe", "old app");
    Write(oldPayload / L"obsolete.dll", "delete me");
    Write(oldPayload / L"empty", "");
    Write(newPayload / L"assets/unchanged.bin", unchanged);
    Write(newPayload / L"app.exe", "new app");
    Write(newPayload / L"added/config.txt", "new config");
    Write(newPayload / L"empty", "");
    const auto oldResult = WriteReleasePackage(stub, oldPayload, full, {1, 0, 0, 0}, oldManifest);
    Check(oldResult.addedOrChangedFiles == 4 && oldResult.unchangedFiles == 0, "Full release count is wrong");
    Check(!fs::exists(oldPayload / ReleaseManifestFileName), "Embedded manifest leaked into source payload");
    const auto fullReader = PackageReader::Open(full);
    const auto fullPlan = InspectReleasePackage(fullReader);
    Check(fullPlan && !fullPlan->base, "Full package is not recognized");
    fullReader.ExtractTo(installed);
    CompleteReleaseStaging(*fullPlan, installed, root / L"absent");
    Check(Read(installed / ReleaseManifestFileName) == Read(oldManifest), "Installed full baseline differs from export");
    Write(installed / L"unrelated.txt", "should not be carried into managed tree");
    const auto deltaResult = WriteReleasePackage(stub, newPayload, update, {1, 1, 0, 0}, newManifest, oldManifest);
    Check(deltaResult.addedOrChangedFiles == 2 && deltaResult.unchangedFiles == 2 && deltaResult.removedFiles == 1,
        "Delta change counts are wrong");
    const auto reader = PackageReader::Open(update);
    reader.VerifyPayload();
    const auto plan = InspectReleasePackage(reader);
    Check(plan && plan->base && plan->base->version == ProductVersion{1, 0, 0, 0}, "Delta baseline is missing");
    Check(reader.Entries().size() == 4, "Delta includes files other than metadata and changed content");
    Check(!HasEntry(reader, "assets/unchanged.bin") && !HasEntry(reader, "empty"), "Unchanged files were bundled");
    Check(!HasEntry(reader, "obsolete.dll"), "Removed file was bundled");
    Check(reader.TotalPayloadBytes() < 4096, "Delta unexpectedly contains the 1 MiB unchanged resource");
    Reject([&] { VerifyInstalledReleaseBase(*plan, root / L"not-installed"); }, "Delta accepted absent installation");
    VerifyInstalledReleaseBase(*plan, installed);
    const auto persisted = Read(installed / ReleaseManifestFileName);
    Write(installed / ReleaseManifestFileName, Read(newManifest));
    Reject([&] { VerifyInstalledReleaseBase(*plan, installed); }, "Delta accepted a different installed baseline");
    Write(installed / ReleaseManifestFileName, persisted);
    Write(installed / L"assets/unchanged.bin", "damaged");
    Reject([&] { VerifyInstalledReleaseBase(*plan, installed); }, "Delta accepted damaged unchanged installed data");
    Check(Read(installed / L"app.exe") == "old app", "Baseline rejection modified the installation");
    Write(installed / L"assets/unchanged.bin", unchanged);
    Write(installed / L"obsolete.dll", "corrupt removed file");
    Reject([&] { VerifyInstalledReleaseBase(*plan, installed); }, "Delta failed to validate a removed baseline file");
    Write(installed / L"obsolete.dll", "delete me");
    Check(SetFileAttributesW((installed / L"assets/unchanged.bin").c_str(), FILE_ATTRIBUTE_READONLY) != FALSE,
        "Could not mark baseline resource read-only");
    reader.ExtractTo(staged);
    CompleteReleaseStaging(*plan, staged, installed);
    Check(Read(staged / L"app.exe") == "new app" && Read(staged / L"added/config.txt") == "new config", "Changed files not applied");
    Check(Read(staged / L"assets/unchanged.bin") == unchanged && fs::file_size(staged / L"empty") == 0,
        "Unchanged or empty files lost");
    Check(!fs::exists(staged / L"obsolete.dll") && !fs::exists(staged / L"unrelated.txt"), "Removed/unmanaged file survived merge");
    Check(!fs::exists(staged / UpdateManifestFileName), "Transient update metadata survived merge");
    Check(Read(staged / ReleaseManifestFileName) == Read(newManifest), "Applied target baseline differs from export");
    Check((GetFileAttributesW((staged / L"assets/unchanged.bin").c_str()) & FILE_ATTRIBUTE_READONLY) == 0,
        "Unchanged staged copy cannot be flushed");
    SetFileAttributesW((installed / L"assets/unchanged.bin").c_str(), FILE_ATTRIBUTE_NORMAL);
    Check(Read(installed / L"app.exe") == "old app" && fs::exists(installed / L"obsolete.dll"), "Merge touched baseline files");

    const auto full2 = WriteReleasePackage(stub, newPayload, root / L"Full2.exe", {1, 1, 0, 0}, newManifest);
    Check(full2.addedOrChangedFiles == 4, "Identical output baseline could not be reused for full release");
    Reject([&] { (void)WriteReleasePackage(stub, newPayload, root / L"NoChanges.exe", {1, 2, 0, 0}, root / L"none.aifrelease", newManifest); },
        "Empty update was accepted");
    Reject([&] { (void)WriteReleasePackage(stub, newPayload, root / L"Downgrade.exe", {0, 9, 0, 0}, root / L"downgrade.aifrelease", oldManifest); },
        "Downgrade update was accepted");
    Reject([&] { (void)WriteReleasePackage(stub, newPayload, root / L"SameVersion.exe", {1, 0, 0, 0}, root / L"same.aifrelease", oldManifest); },
        "Same-version update was accepted");
    Reject([&] { (void)WriteReleasePackage(stub, newPayload, root / L"Overwrite.exe", {1, 1, 0, 0}, oldManifest); },
        "Published baseline was overwritten by another release");
    Check(ReadReleaseManifest(oldManifest).version == ProductVersion{1, 0, 0, 0}, "Rejected publication changed baseline");
    Reject([&] { (void)WriteReleasePackage(stub, newPayload, newPayload / L"Unsafe.exe", {1, 1, 0, 0},
        root / L"unsafe-output.aifrelease", oldManifest); }, "Delta output was allowed inside source payload");
    Reject([&] { (void)WriteReleasePackage(stub, newPayload, root / L"Conflict.aifrelease", {1, 1, 0, 0},
        root / L"CONFLICT.AIFRELEASE", oldManifest); }, "Case-aliased package and manifest outputs were accepted");
    Reject([&] { (void)WriteReleasePackage(stub, newPayload, root / L"UnsafeManifest.exe", {1, 1, 0, 0},
        newPayload / L"unsafe.aifrelease", oldManifest); }, "Release manifest output was allowed inside source payload");
    Reject([&] { (void)WriteReleasePackage(root / L"missing-stub.exe", newPayload, root / L"MissingStub.exe", {1, 1, 0, 0},
        root / L"failed-build.aifrelease", oldManifest); }, "Missing stub was accepted");
    Check(!fs::exists(root / L"failed-build.aifrelease"), "Failed build leaked a newly exported release manifest");
    Reject([&] { (void)WriteReleasePackage(stub, newPayload, oldManifest, {1, 1, 0, 0},
        root / L"overwritten-base.aifrelease", oldManifest); }, "Package output replaced its own release baseline");

    const auto invalidPayload = root / L"invalid-package";
    fs::create_directory(invalidPayload);
    WriteReleaseManifest(invalidPayload / ReleaseManifestFileName, plan->target);
    WriteReleaseManifest(invalidPayload / UpdateManifestFileName, *plan->base);
    Write(root / L"Retained.exe", "retained old output");
    Reject([&] { (void)WriteSelfExtractingPackage(stub, invalidPayload, root / L"Retained.exe", plan->target.version); },
        "Delta missing required files was published");
    Check(Read(root / L"Retained.exe") == "retained old output", "Failed metadata verification replaced previous package");
    Write(invalidPayload / L"app.exe", "new app");
    Write(invalidPayload / L"added/config.txt", "new config");
    Write(invalidPayload / L"assets/unchanged.bin", unchanged);
    Reject([&] { (void)WriteSelfExtractingPackage(stub, invalidPayload, root / L"Invalid.exe", plan->target.version); },
        "Delta accepted redundant/undeclared unchanged file");

    const auto deleteOnly = root / L"delete-only-source";
    Write(deleteOnly / L"assets/unchanged.bin", unchanged);
    Write(deleteOnly / L"app.exe", "new app");
    Write(deleteOnly / L"empty", "");
    const auto deleted = WriteReleasePackage(stub, deleteOnly, root / L"DeleteOnly.exe", {1, 2, 0, 0},
        root / L"v3.aifrelease", newManifest);
    Check(deleted.addedOrChangedFiles == 0 && deleted.removedFiles == 1, "Deletion-only release was not supported");
    const auto deleteReader = PackageReader::Open(root / L"DeleteOnly.exe");
    const auto deletePlan = InspectReleasePackage(deleteReader);
    VerifyInstalledReleaseBase(*deletePlan, staged);
    const auto v3 = root / L"staged-v3";
    deleteReader.ExtractTo(v3);
    CompleteReleaseStaging(*deletePlan, v3, staged);
    Check(!fs::exists(v3 / L"added/config.txt") && Read(v3 / L"app.exe") == "new app", "Deletion-only update failed");

    // Symlink support can require Developer Mode or privilege on Windows.
    const auto unsafeRoot = root / L"reparse-source";
    fs::create_directory(unsafeRoot);
    std::error_code linkError;
    fs::create_directory_symlink(newPayload, unsafeRoot / L"linked", linkError);
    if (!linkError)
    {
        Reject([&] { (void)CreateReleaseManifest(unsafeRoot, {1, 0, 0, 0}); }, "Payload directory link was traversed");
        Reject([&] { RequireSafeReleasePath(unsafeRoot / L"linked/app.exe", false); }, "Linked ancestor was accepted");
        fs::remove(unsafeRoot / L"linked");
    }
}
}

int main()
{
    const auto root = fs::temp_directory_path() / (L"AIFriendsDeltaTests-" + std::to_wstring(GetCurrentProcessId())
        + L"-" + std::to_wstring(GetTickCount64()));
    try
    {
        fs::create_directory(root);
        ManifestSafety(root);
        RoundTripAndRejections(root);
        fs::remove_all(root);
        std::cout << "PASS: " << checks << " delta and manifest checks (full/install/update round trip, additions, modifications, "
            "deletions, unchanged omission, baseline integrity, metadata bounds, and publication safety).\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\nFixtures retained at: " << root << '\n';
        return 1;
    }
}
