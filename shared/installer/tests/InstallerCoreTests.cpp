#include "Version.h"

#include "installer/InstallerProductModel.h"
#include "installer/InstallerSafetyPolicy.h"
#include "installer/PackageFormat.h"
#include "installer/PackageReader.h"
#include "installer/PackageWriter.h"
#include "installer/Sha256.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#define AIFRIENDS_WIDEN_DETAIL(value) L##value
#define AIFRIENDS_WIDEN(value) AIFRIENDS_WIDEN_DETAIL(value)

namespace
{
using namespace aifriends::installer;

void Expect(bool condition, std::string_view name, int& failures)
{
    if (!condition)
    {
        std::cerr << "FAILED: " << name << '\n';
        ++failures;
    }
}

template<typename Operation>
void ExpectThrows(Operation&& operation, std::string_view name, int& failures)
{
    try
    {
        std::invoke(std::forward<Operation>(operation));
        Expect(false, name, failures);
    }
    catch (const std::exception&)
    {
    }
}

class TemporaryDirectory final
{
public:
    TemporaryDirectory()
        : path_(
            std::filesystem::temp_directory_path()
            / (L"AIFriendsInstallerTests-"
                + std::to_wstring(GetCurrentProcessId()) + L"-"
                + std::to_wstring(GetTickCount64())))
    {
        std::filesystem::create_directories(path_);
    }

    ~TemporaryDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& Path() const noexcept
    {
        return path_;
    }

private:
    std::filesystem::path path_;
};

void WriteBytes(
    const std::filesystem::path& path,
    std::span<const std::uint8_t> bytes)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output)
    {
        throw std::runtime_error("Could not create an Installer test file.");
    }
    output.write(
        reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    if (!output)
    {
        throw std::runtime_error("Could not write an Installer test file.");
    }
}

void WriteText(const std::filesystem::path& path, std::string_view text)
{
    WriteBytes(
        path,
        std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(text.data()),
            text.size()));
}

std::string ReadText(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    std::ostringstream output;
    output << input.rdbuf();
    return output.str();
}

std::uint64_t GetFileLength(const std::filesystem::path& path)
{
    return static_cast<std::uint64_t>(std::filesystem::file_size(path));
}

bool DirectoryContainsFileWithPrefix(
    const std::filesystem::path& directory,
    std::wstring_view prefix)
{
    for (const std::filesystem::directory_entry& entry
         : std::filesystem::directory_iterator(directory))
    {
        if (entry.path().filename().native().starts_with(prefix))
        {
            return true;
        }
    }
    return false;
}

PackageFooter ReadFooter(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    const std::uint64_t length = GetFileLength(path);
    input.seekg(
        static_cast<std::streamoff>(length - PackageFooterSize),
        std::ios::beg);
    std::array<std::uint8_t, PackageFooterSize> bytes{};
    input.read(
        reinterpret_cast<char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    if (input.gcount() != static_cast<std::streamsize>(bytes.size()))
    {
        throw std::runtime_error("Could not read the Installer test footer.");
    }
    return ParsePackageFooter(bytes);
}

void WriteAt(
    const std::filesystem::path& path,
    std::uint64_t offset,
    std::span<const std::uint8_t> bytes)
{
    std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
    file.seekp(static_cast<std::streamoff>(offset), std::ios::beg);
    file.write(
        reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    if (!file)
    {
        throw std::runtime_error("Could not mutate an Installer test package.");
    }
}

ProductVersion ConfiguredProductVersion()
{
    return ProductVersion{
        AIFRIENDS_VERSION_MAJOR,
        AIFRIENDS_VERSION_MINOR,
        AIFRIENDS_VERSION_PATCH,
        AIFRIENDS_VERSION_BUILD};
}

void VerifyPayloadPathSafety(int& failures)
{
    Expect(
        NormalizePayloadPath("assets\\characters/xiaomian.png")
            == std::filesystem::path(L"assets") / L"characters"
                / L"xiaomian.png",
        "payload separators normalize to a relative path",
        failures);
    Expect(
        EncodePayloadPathUtf8(
            std::filesystem::path(L"workers") / L"tts" / L"worker_main.py")
            == "workers/tts/worker_main.py",
        "payload writer emits stable forward-slash UTF-8 paths",
        failures);

    const std::array<std::string_view, 20> rejected{
        "",
        "/absolute/file",
        "\\absolute\\file",
        "\\\\server\\share\\file",
        "C:\\Windows\\file",
        "C:file",
        "../file",
        "a/../file",
        "a/./file",
        "a//file",
        "a\\\\file",
        "a/",
        "file:stream",
        "CON.txt",
        "CONIN$",
        "CONOUT$.txt",
        "CLOCK$",
        "\xc3",
        "trailing./file",
        "trailing /file"};
    for (const std::string_view path : rejected)
    {
        ExpectThrows(
            [path] { static_cast<void>(NormalizePayloadPath(path)); },
            "dangerous payload path is rejected",
            failures);
    }

    const TemporaryDirectory directory;
    const std::filesystem::path resolved = ResolvePayloadPath(
        directory.Path(),
        "workers/tts/worker_main.py");
    Expect(
        resolved == directory.Path() / L"workers" / L"tts" / L"worker_main.py",
        "safe payload path resolves strictly below staging",
        failures);
}

void VerifyInstallAndCleanupSafety(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path localAppData = directory.Path() / L"Local";
    std::filesystem::create_directories(localAppData);
    const std::filesystem::path installRoot =
        localAppData / L"Programs" / L"AI Friends Next";
    Expect(
        GetExpectedInstallRoot(localAppData) == installRoot,
        "product install root is LocalAppData Programs AI Friends Next",
        failures);
    Expect(
        IsSafeInstallRoot(installRoot, localAppData),
        "normal product install root is safe",
        failures);
    Expect(
        IsSafeInstallRoot(
            std::filesystem::path(installRoot.native() + L"\\"),
            localAppData),
        "ordinary trailing separator remains cleanup-safe",
        failures);
    std::filesystem::create_directories(localAppData / L"Programs");
    Expect(
        IsSafeInstallRoot(installRoot, localAppData),
        "existing normal Programs with missing product target is safe",
        failures);
    std::filesystem::create_directories(installRoot);
    Expect(
        IsSafeInstallRoot(installRoot, localAppData)
            && IsSafeInstallRoot(
                localAppData / L"Programs" / L"ai friends next",
                localAppData),
        "existing normal product directory uses ordinal case-insensitive identity",
        failures);

    const std::array<std::filesystem::path, 7> dangerous{
        LR"(C:\)",
        LR"(C:\Windows)",
        localAppData.parent_path(),
        localAppData,
        localAppData / L"Programs",
        localAppData / L"Programs" / L"Some Other Product",
        localAppData / L"Programs" / L"other" / L".." / L"AI Friends Next"};
    for (const std::filesystem::path& path : dangerous)
    {
        Expect(
            !IsSafeInstallRoot(path, localAppData)
                && !ClassifyInstallerOwnedDirectory(path, localAppData).has_value(),
            "dangerous cleanup root is rejected",
            failures);
    }

    const InstallerTransactionPaths transaction = BuildTransactionPaths(
        installRoot,
        42,
        9001);
    Expect(
        ClassifyInstallerOwnedDirectory(transaction.stagingRoot, localAppData)
            == InstallerOwnedDirectoryKind::InstallStaging
            && ClassifyInstallerOwnedDirectory(transaction.backupRoot, localAppData)
                == InstallerOwnedDirectoryKind::Backup
            && ClassifyInstallerOwnedDirectory(transaction.removalRoot, localAppData)
                == InstallerOwnedDirectoryKind::RemovalStaging,
        "strictly generated temporary product roots are cleanup-safe",
        failures);
    Expect(
        !ClassifyInstallerOwnedDirectory(
             localAppData / L"Programs" / L".AIFriendsNext.install-42-attacker",
             localAppData).has_value(),
        "arbitrary temporary-looking sibling is rejected",
        failures);
    Expect(
        !ClassifyInstallerOwnedDirectory(
             localAppData / L"Programs" / L".AIFriendsNext.backup-42-9001-extra",
             localAppData).has_value()
            && !ClassifyInstallerOwnedDirectory(
                localAppData / L"Programs" / L".AIFriendsNext.remove-2a-9001",
                localAppData).has_value(),
        "generated cleanup names reject extra dashes and hexadecimal identifiers",
        failures);

    const std::filesystem::path programsAsFileLocal =
        directory.Path() / L"ProgramsAsFileLocal";
    std::filesystem::create_directories(programsAsFileLocal);
    WriteText(programsAsFileLocal / L"Programs", "not-a-directory");
    Expect(
        !IsSafeInstallRoot(
            programsAsFileLocal / L"Programs" / L"AI Friends Next",
            programsAsFileLocal),
        "existing Programs regular file is rejected",
        failures);

    const std::filesystem::path targetAsFileLocal =
        directory.Path() / L"TargetAsFileLocal";
    std::filesystem::create_directories(targetAsFileLocal / L"Programs");
    WriteText(
        targetAsFileLocal / L"Programs" / L"AI Friends Next",
        "not-a-directory");
    Expect(
        !IsSafeInstallRoot(
            targetAsFileLocal / L"Programs" / L"AI Friends Next",
            targetAsFileLocal),
        "existing product target regular file is rejected",
        failures);

    std::error_code linkError;
    const std::filesystem::path relocatedLocal =
        directory.Path() / L"RelocatedLocal";
    const std::filesystem::path localAlias =
        directory.Path() / L"LocalAlias";
    std::filesystem::create_directories(relocatedLocal / L"Programs");
    std::filesystem::create_directory_symlink(
        relocatedLocal,
        localAlias,
        linkError);
    if (!linkError)
    {
        const std::filesystem::path relocatedInstall =
            relocatedLocal / L"Programs" / L"AI Friends Next";
        Expect(
            GetExpectedInstallRoot(localAlias) == relocatedInstall
                && IsSafeInstallRoot(relocatedInstall, localAlias),
            "redirected LocalAppData is allowed after anchoring its canonical root",
            failures);
    }

    linkError.clear();
    const std::filesystem::path programsJunctionLocal =
        directory.Path() / L"ProgramsJunctionLocal";
    const std::filesystem::path redirectedPrograms =
        directory.Path() / L"RedirectedPrograms";
    std::filesystem::create_directories(programsJunctionLocal);
    std::filesystem::create_directories(redirectedPrograms);
    std::filesystem::create_directory_symlink(
        redirectedPrograms,
        programsJunctionLocal / L"Programs",
        linkError);
    if (!linkError)
    {
        Expect(
            !IsSafeInstallRoot(
                programsJunctionLocal / L"Programs" / L"AI Friends Next",
                programsJunctionLocal),
            "Programs reparse point is rejected below canonical LocalAppData",
            failures);
    }

    linkError.clear();
    const std::filesystem::path aliasLocal =
        directory.Path() / L"AliasLocal";
    const std::filesystem::path aliasedPrograms =
        directory.Path() / L"AliasedPrograms";
    std::filesystem::create_directories(
        aliasLocal / L"Programs" / L"AI Friends Next");
    std::filesystem::create_directory_symlink(
        aliasLocal / L"Programs",
        aliasedPrograms,
        linkError);
    if (!linkError)
    {
        Expect(
            !IsSafeInstallRoot(
                aliasedPrograms / L"AI Friends Next",
                aliasLocal),
            "physical alias outside the logical LocalAppData Programs path is rejected",
            failures);
    }

    linkError.clear();
    const std::filesystem::path targetJunctionLocal =
        directory.Path() / L"TargetJunctionLocal";
    const std::filesystem::path redirectedProduct =
        directory.Path() / L"RedirectedProduct";
    std::filesystem::create_directories(targetJunctionLocal / L"Programs");
    std::filesystem::create_directories(redirectedProduct);
    std::filesystem::create_directory_symlink(
        redirectedProduct,
        targetJunctionLocal / L"Programs" / L"AI Friends Next",
        linkError);
    if (!linkError)
    {
        Expect(
            !IsSafeInstallRoot(
                targetJunctionLocal / L"Programs" / L"AI Friends Next",
                targetJunctionLocal),
            "product target reparse point is rejected",
            failures);
    }
}

void VerifyFooterAndVersionFormat(int& failures)
{
    Expect(
        PackageHeaderSize == 48 && PackageEntryHeaderSize == 48
            && PackageFooterSize == 80,
        "package binary structure sizes stay fixed",
        failures);

    PackageFooter footer;
    footer.packageOffset = 1234;
    footer.packageSize = PackageHeaderSize + 500;
    footer.entryCount = 3;
    footer.totalPayloadBytes = 400;
    footer.packageSha256.fill(0xa5);
    const auto bytes = SerializePackageFooter(footer);
    const PackageFooter parsed = ParsePackageFooter(bytes);
    Expect(
        parsed.formatVersion == PackageFormatVersion
            && parsed.packageOffset == footer.packageOffset
            && parsed.packageSize == footer.packageSize
            && parsed.entryCount == footer.entryCount
            && parsed.totalPayloadBytes == footer.totalPayloadBytes
            && parsed.packageSha256 == footer.packageSha256,
        "package footer round trips every fixed field",
        failures);

    auto corruptMagic = bytes;
    corruptMagic[0] ^= 0xff;
    ExpectThrows(
        [&corruptMagic] { static_cast<void>(ParsePackageFooter(corruptMagic)); },
        "corrupt package footer magic is rejected",
        failures);
    auto corruptSize = bytes;
    corruptSize[12] = 0;
    ExpectThrows(
        [&corruptSize] { static_cast<void>(ParsePackageFooter(corruptSize)); },
        "corrupt package footer size is rejected",
        failures);

    const ProductVersion configured = ConfiguredProductVersion();
    Expect(
        configured.IsValid()
            && FormatProductVersion(configured, false)
                == AIFRIENDS_WIDEN(AIFRIENDS_VERSION_STRING)
            && ParseProductVersion(AIFRIENDS_WIDEN(AIFRIENDS_VERSION_STRING))
                == configured,
        "package product version propagates from generated Version.h",
        failures);
    ExpectThrows(
        [] { static_cast<void>(ParseProductVersion(L"1.2.65536")); },
        "product version rejects values outside VERSIONINFO range",
        failures);
}

void VerifySha256(int& failures)
{
    constexpr std::array<std::uint8_t, 3> Abc{'a', 'b', 'c'};
    Expect(
        Sha256ToHex(ComputeSha256(Abc))
            == "ba7816bf8f01cfea414140de5dae2223"
               "b00361a396177a9cb410ff61f20015ad",
        "BCrypt SHA-256 matches the standard abc vector",
        failures);
}

void VerifyProductModel(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path localAppData = directory.Path() / L"Local";
    const std::filesystem::path startMenuPrograms =
        directory.Path() / L"Roaming" / L"Microsoft" / L"Windows"
        / L"Start Menu" / L"Programs";
    const std::filesystem::path desktop = directory.Path() / L"Desktop";
    std::filesystem::create_directories(localAppData);
    const InstallerProductPaths paths = BuildProductPaths(
        localAppData,
        startMenuPrograms,
        desktop);
    Expect(
        paths.installRoot
                == localAppData / L"Programs" / L"AI Friends Next"
            && paths.characterHostExecutable
                == paths.installRoot / L"AIFriendsCharacterHost.exe"
            && paths.uninstallerExecutable
                == paths.installRoot / L"AIFriendsNextUninstaller.exe",
        "product paths construct the per-user install layout",
        failures);
    Expect(
        paths.startMenuShortcut
                == startMenuPrograms / L"AI Friends Next" / L"AI Friends Next.lnk"
            && paths.desktopShortcut == desktop / L"AI Friends Next.lnk",
        "Start Menu and Desktop shortcut paths are current-user paths",
        failures);

    const ShortcutPolicy defaults = BuildShortcutPolicy(paths, false);
    const ShortcutPolicy optedIn = BuildShortcutPolicy(paths, true);
    Expect(
        defaults.createStartMenuShortcut && !defaults.createDesktopShortcut
            && optedIn.createDesktopShortcut,
        "Start Menu defaults on while Desktop remains explicit opt-in",
        failures);

    const InstalledAppValues values = BuildInstalledAppValues(
        paths.installRoot,
        ConfiguredProductVersion(),
        1025);
    Expect(
        values.displayName == ProductDisplayName
            && values.displayVersion
                == AIFRIENDS_WIDEN(AIFRIENDS_VERSION_STRING)
            && values.publisher == ProductPublisher
            && values.installLocation == paths.installRoot.native()
            && values.displayIcon
                == paths.characterHostExecutable.native()
            && values.uninstallString
                == L"\"" + paths.uninstallerExecutable.native() + L"\""
            && values.noModify == 1 && values.noRepair == 1
            && values.estimatedSizeKilobytes == 2,
        "Installed Apps registry values are generated without registry IO",
        failures);

    const InstallerTransactionPaths transaction = BuildTransactionPaths(
        paths.installRoot,
        77,
        123456);
    Expect(
        transaction.stagingRoot.filename()
                == L".AIFriendsNext.install-77-123456"
            && transaction.backupRoot.filename()
                == L".AIFriendsNext.backup-77-123456"
            && transaction.removalRoot.filename()
                == L".AIFriendsNext.remove-77-123456",
        "upgrade transaction paths are unique siblings of install root",
        failures);

    const DirectoryReplacementPolicy replacement =
        BuildDirectoryReplacementPolicy(transaction);
    Expect(
        replacement.replaceWholeInstallDirectory
            && replacement.removeBackupAfterCommit
            && replacement.restoreBackupOnFailure
            && replacement.preserveUserDataRoot
            && paths.userDataRoot == localAppData / L"AIFriendsNext"
            && paths.userDataRoot != paths.installRoot,
        "directory replacement removes stale product files and preserves user data",
        failures);
}

void VerifyDirectoryReplacementBehavior(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path installRoot = directory.Path()
        / L"Local" / L"Programs" / L"AI Friends Next";

    const InstallerTransactionPaths upgrade = BuildTransactionPaths(
        installRoot,
        301,
        7001);
    WriteText(upgrade.installRoot / L"keep-name.txt", "old-content");
    WriteText(upgrade.installRoot / L"stale-only.txt", "stale-content");
    WriteText(upgrade.stagingRoot / L"keep-name.txt", "new-content");
    WriteText(upgrade.stagingRoot / L"new-only.txt", "new-file");
    std::filesystem::rename(upgrade.installRoot, upgrade.backupRoot);
    std::filesystem::rename(upgrade.stagingRoot, upgrade.installRoot);
    Expect(
        ReadText(upgrade.installRoot / L"keep-name.txt") == "new-content"
            && std::filesystem::exists(
                upgrade.installRoot / L"new-only.txt")
            && !std::filesystem::exists(
                upgrade.installRoot / L"stale-only.txt")
            && std::filesystem::exists(
                upgrade.backupRoot / L"stale-only.txt"),
        "whole-directory upgrade removes stale files from the committed install",
        failures);

    std::filesystem::remove_all(upgrade.backupRoot);
    std::filesystem::remove_all(upgrade.installRoot);

    const InstallerTransactionPaths rollback = BuildTransactionPaths(
        installRoot,
        301,
        7002);
    WriteText(rollback.installRoot / L"old-version.txt", "old-version");
    WriteText(rollback.stagingRoot / L"new-version.txt", "new-version");
    std::filesystem::rename(rollback.installRoot, rollback.backupRoot);
    std::filesystem::rename(rollback.stagingRoot, rollback.installRoot);

    // Simulate a post-commit failure: quarantine the failed replacement, then
    // restore the backup through the same sibling-directory rename boundary.
    std::filesystem::rename(rollback.installRoot, rollback.removalRoot);
    std::filesystem::rename(rollback.backupRoot, rollback.installRoot);
    Expect(
        std::filesystem::exists(
            rollback.installRoot / L"old-version.txt")
            && !std::filesystem::exists(
                rollback.installRoot / L"new-version.txt")
            && std::filesystem::exists(
                rollback.removalRoot / L"new-version.txt"),
        "failed replacement can restore the complete backup directory",
        failures);
}

void VerifyPackageRoundTripAndHashMismatch(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path stub = directory.Path() / L"SetupStub.exe";
    const std::filesystem::path payload = directory.Path() / L"payload";
    const std::filesystem::path setup = directory.Path() / L"Setup.exe";
    constexpr std::array<std::uint8_t, 8> StubBytes{
        'M', 'Z', 's', 't', 'u', 'b', 0, 1};
    WriteBytes(stub, StubBytes);
    WriteText(payload / L"AIFriendsCharacterHost.exe", "host-binary");
    WriteText(payload / L"assets" / L"xiaomian.txt", "asset");
    WriteText(payload / L"workers" / L"tts" / L"worker_main.py", "main()\n");
    WriteText(setup, "previous-output");
    const std::filesystem::path tempSentinel =
        directory.Path() / L"Setup.exe.tmp-sentinel";
    WriteText(tempSentinel, "do-not-touch");

    const ProductVersion productVersion = ConfiguredProductVersion();
    const PackageWriteResult written = WriteSelfExtractingPackage(
        stub,
        payload,
        setup,
        productVersion);
    const PackageReader reader = PackageReader::Open(setup);
    Expect(
        written.entryCount == 3 && reader.Entries().size() == 3
            && written.totalPayloadBytes == reader.TotalPayloadBytes()
            && reader.Version() == productVersion,
        "single-file package round trip retains entries and product version",
        failures);
    Expect(
        reader.Entries()[0].relativePathUtf8 == "AIFriendsCharacterHost.exe"
            && reader.Entries()[1].relativePathUtf8 == "assets/xiaomian.txt"
            && reader.Entries()[2].relativePathUtf8
                == "workers/tts/worker_main.py",
        "packager enumeration order is stable UTF-8 lexical order",
        failures);
    Expect(
        ReadText(tempSentinel) == "do-not-touch"
            && !DirectoryContainsFileWithPrefix(
                directory.Path(),
                L"Setup.exe.tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-"),
        "atomic package publication leaves no owned temporary output behind",
        failures);

    const std::filesystem::path lockedOutput =
        directory.Path() / L"LockedSetup.exe";
    WriteText(lockedOutput, "locked-old-output");
    HANDLE lockedHandle = CreateFileW(
        lockedOutput.c_str(),
        GENERIC_READ,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (lockedHandle == INVALID_HANDLE_VALUE)
    {
        throw std::system_error(
            static_cast<int>(GetLastError()),
            std::system_category(),
            "Could not lock the package output test file");
    }
    ExpectThrows(
        [&stub, &payload, &lockedOutput, &productVersion] {
            static_cast<void>(WriteSelfExtractingPackage(
                stub,
                payload,
                lockedOutput,
                productVersion));
        },
        "failed atomic publication reports an error",
        failures);
    CloseHandle(lockedHandle);
    Expect(
        ReadText(lockedOutput) == "locked-old-output"
            && !DirectoryContainsFileWithPrefix(
                directory.Path(),
                L"LockedSetup.exe.tmp-"),
        "failed publication preserves prior output and removes partial temp file",
        failures);
    ExpectThrows(
        [&stub, &payload, &productVersion] {
            static_cast<void>(WriteSelfExtractingPackage(
                stub,
                payload,
                stub,
                productVersion));
        },
        "packager refuses to overwrite its setup stub",
        failures);
    ExpectThrows(
        [&stub, &payload, &productVersion] {
            static_cast<void>(WriteSelfExtractingPackage(
                stub,
                payload,
                payload / L"nested-output.exe",
                productVersion));
        },
        "packager refuses output inside the payload root",
        failures);

    const std::filesystem::path badFooterSetup =
        directory.Path() / L"BadFooterSetup.exe";
    std::filesystem::copy_file(setup, badFooterSetup);
    constexpr std::array<std::uint8_t, 1> BadFooterMagic{0xff};
    WriteAt(
        badFooterSetup,
        GetFileLength(badFooterSetup) - PackageFooterSize,
        BadFooterMagic);
    ExpectThrows(
        [&badFooterSetup] {
            static_cast<void>(PackageReader::Open(badFooterSetup));
        },
        "reader rejects a corrupt fixed-position footer",
        failures);

    const std::filesystem::path extracted = directory.Path() / L"extracted";
    std::uint64_t lastCompleted = 0;
    reader.ExtractTo(
        extracted,
        [&lastCompleted](const PackageExtractionProgress& progress) {
            if (progress.completedBytes < lastCompleted
                || progress.completedBytes > progress.totalBytes)
            {
                throw std::runtime_error("Invalid extraction progress.");
            }
            lastCompleted = progress.completedBytes;
        });
    Expect(
        lastCompleted == reader.TotalPayloadBytes()
            && ReadText(extracted / L"AIFriendsCharacterHost.exe")
                == "host-binary"
            && ReadText(extracted / L"assets" / L"xiaomian.txt") == "asset"
            && ReadText(extracted / L"workers" / L"tts" / L"worker_main.py")
                == "main()\n",
        "reader extracts every payload file with verified bytes",
        failures);

    const PackageEntry& changedEntry = reader.Entries().front();
    constexpr std::array<std::uint8_t, 1> ChangedByte{'X'};
    WriteAt(setup, changedEntry.dataOffset, ChangedByte);
    PackageFooter footer = ReadFooter(setup);
    footer.packageSha256 = ComputeFileSegmentSha256(
        setup,
        footer.packageOffset,
        footer.packageSize);
    const auto rewrittenFooter = SerializePackageFooter(footer);
    WriteAt(
        setup,
        GetFileLength(setup) - PackageFooterSize,
        rewrittenFooter);

    const PackageReader internallyCorrupt = PackageReader::Open(setup);
    const std::filesystem::path failedExtraction =
        directory.Path() / L"failed-extraction";
    ExpectThrows(
        [&internallyCorrupt, &failedExtraction] {
            internallyCorrupt.ExtractTo(failedExtraction);
        },
        "entry SHA-256 mismatch aborts extraction",
        failures);
    Expect(
        !std::filesystem::exists(failedExtraction),
        "failed extraction cleans only paths created by the reader",
        failures);
}
}

int main()
{
    int failures = 0;
    try
    {
        VerifyPayloadPathSafety(failures);
        VerifyInstallAndCleanupSafety(failures);
        VerifyFooterAndVersionFormat(failures);
        VerifySha256(failures);
        VerifyProductModel(failures);
        VerifyDirectoryReplacementBehavior(failures);
        VerifyPackageRoundTripAndHashMismatch(failures);
    }
    catch (const std::exception& exception)
    {
        std::cerr << "FAILED: unexpected Installer test exception: "
                  << exception.what() << '\n';
        ++failures;
    }
    catch (...)
    {
        std::cerr << "FAILED: unexpected unknown Installer test exception\n";
        ++failures;
    }

    if (failures == 0)
    {
        std::cout << "AIFriendsInstallerTests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
