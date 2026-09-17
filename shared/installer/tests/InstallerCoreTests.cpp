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
#include <set>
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

void SetUint32(std::span<std::uint8_t> bytes, std::size_t offset, std::uint32_t value)
{
    for (std::size_t index = 0; index < 4; ++index)
    {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (8 * index));
    }
}

void SetUint64(std::span<std::uint8_t> bytes, std::size_t offset, std::uint64_t value)
{
    for (std::size_t index = 0; index < 8; ++index)
    {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (8 * index));
    }
}

void WriteUint32At(const std::filesystem::path& path, std::uint64_t offset, std::uint32_t value)
{
    std::array<std::uint8_t, 4> bytes{};
    SetUint32(bytes, 0, value);
    WriteAt(path, offset, bytes);
}

void RefreshPackageHash(const std::filesystem::path& path)
{
    PackageFooter footer = ReadFooter(path);
    footer.packageSha256 = ComputeFileSegmentSha256(path, footer.packageOffset, footer.packageSize);
    WriteAt(path, GetFileLength(path) - PackageFooterSize, SerializePackageFooter(footer));
}

// Minimal PE layout for certificate-table tests; it is never executed or used
// as a real signature. The production parser does not claim certificate trust.
void WritePeStub(const std::filesystem::path& path, bool pe64)
{
    std::vector<std::uint8_t> bytes(1024);
    bytes[0] = 'M';
    bytes[1] = 'Z';
    SetUint32(bytes, 60, 128);
    SetUint32(bytes, 128, 0x00004550);
    bytes[132] = pe64 ? 0x64 : 0x4c;
    bytes[133] = pe64 ? 0x86 : 0x01;
    bytes[134] = 1; // one section
    const std::uint16_t optionalSize = pe64 ? 240 : 224;
    bytes[148] = static_cast<std::uint8_t>(optionalSize);
    bytes[149] = static_cast<std::uint8_t>(optionalSize >> 8);
    bytes[152] = 0x0b;
    bytes[153] = pe64 ? 2 : 1;
    SetUint32(bytes, 152 + 60, 512); // SizeOfHeaders
    SetUint32(bytes, 152 + (pe64 ? 108 : 92), 16); // NumberOfRvaAndSizes
    SetUint32(bytes, 152 + optionalSize + 16, 512); // SizeOfRawData
    SetUint32(bytes, 152 + optionalSize + 20, 512); // PointerToRawData
    WriteBytes(path, bytes);
}

std::uint64_t AppendCertificateTable(const std::filesystem::path& path, bool pe64)
{
    const std::uint64_t originalSize = GetFileLength(path);
    const std::uint64_t certificateOffset = (originalSize + 7) & ~std::uint64_t{7};
    std::vector<std::uint8_t> suffix(static_cast<std::size_t>(certificateOffset - originalSize) + 48);
    const std::size_t begin = static_cast<std::size_t>(certificateOffset - originalSize);
    for (std::size_t record = 0; record < 2; ++record)
    {
        const std::size_t offset = begin + record * 24;
        SetUint32(suffix, offset, record == 0 ? 19 : 24);
        suffix[offset + 5] = 2; // revision 2.0
        suffix[offset + 6] = 2; // PKCS signed data
        std::fill(suffix.begin() + offset + 8,
            suffix.begin() + offset + (record == 0 ? 19 : 24), std::uint8_t{0x30});
    }
    {
        std::ofstream output(path, std::ios::binary | std::ios::app);
        output.write(reinterpret_cast<const char*>(suffix.data()), static_cast<std::streamsize>(suffix.size()));
    }
    WriteUint32At(path, 152 + (pe64 ? 144 : 128), static_cast<std::uint32_t>(certificateOffset));
    WriteUint32At(path, 152 + (pe64 ? 148 : 132), 48);
    return certificateOffset;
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

void VerifyLegacyPackageCompatibility(int& failures)
{
    TemporaryDirectory directory;
    const auto setup = directory.Path() / L"Legacy.exe";
    const std::string path = "legacy.txt";
    const std::string content = "version one payload";
    std::vector<std::uint8_t> bytes(8 + PackageHeaderSize + PackageEntryHeaderSize + path.size() + content.size());
    bytes[0] = 'M';
    bytes[1] = 'Z';
    std::copy(PackageHeaderMagic.begin(), PackageHeaderMagic.end(), bytes.begin() + 8);
    SetUint32(bytes, 8 + 8, LegacyPackageFormatVersion);
    SetUint32(bytes, 8 + 12, PackageHeaderSize);
    SetUint64(bytes, 8 + 16, 1);
    SetUint64(bytes, 8 + 24, content.size());
    SetUint32(bytes, 8 + 32, 1);
    const std::size_t entry = 8 + PackageHeaderSize;
    SetUint32(bytes, entry, static_cast<std::uint32_t>(path.size()));
    SetUint64(bytes, entry + 8, content.size());
    const auto digest = ComputeSha256(std::span(
        reinterpret_cast<const std::uint8_t*>(content.data()), content.size()));
    std::copy(digest.begin(), digest.end(), bytes.begin() + entry + 16);
    std::copy(path.begin(), path.end(), bytes.begin() + entry + PackageEntryHeaderSize);
    std::copy(content.begin(), content.end(), bytes.end() - content.size());
    PackageFooter footer;
    footer.formatVersion = LegacyPackageFormatVersion;
    footer.packageOffset = 8;
    footer.packageSize = bytes.size() - 8;
    footer.entryCount = 1;
    footer.totalPayloadBytes = content.size();
    footer.packageSha256 = ComputeSha256(std::span(bytes).subspan(8));
    const auto footerBytes = SerializePackageFooter(footer);
    bytes.insert(bytes.end(), footerBytes.begin(), footerBytes.end());
    WriteBytes(setup, bytes);

    const auto reader = PackageReader::Open(setup);
    reader.VerifyPayload();
    reader.ExtractTo(directory.Path() / L"extracted");
    Expect(reader.Version() == ProductVersion{1, 0, 0, 0}
        && reader.Entries().front().flags == 0
        && ReadText(directory.Path() / L"extracted" / L"legacy.txt") == content,
        "version one raw packages remain readable and extractable", failures);

    WriteUint32At(setup, 8 + 8, PackageFormatVersion);
    RefreshPackageHash(setup);
    ExpectThrows([&] { static_cast<void>(PackageReader::Open(setup)); },
        "header and footer format versions must agree", failures);
}

void VerifyCompressedBlocks(int& failures)
{
    TemporaryDirectory directory;
    const auto stub = directory.Path() / L"Stub.exe";
    const auto payload = directory.Path() / L"payload";
    const auto setup = directory.Path() / L"Compressed.exe";
    WriteText(stub, "MZfixture");
    const std::string repetitive(2 * MaximumPackageBlockBytes + 123, 'q');
    WriteText(payload / L"a-compressible.bin", repetitive);
    WriteText(payload / L"b-empty.bin", "");
    std::vector<std::uint8_t> random(MaximumPackageBlockBytes + 97);
    std::uint32_t state = 0x718faed1;
    for (auto& byte : random)
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        byte = static_cast<std::uint8_t>(state);
    }
    WriteBytes(payload / L"c-random.bin", random);
    const auto written = WriteSelfExtractingPackage(stub, payload, setup, ConfiguredProductVersion());
    const auto reader = PackageReader::Open(setup);
    reader.VerifyPayload();
    Expect(ReadFooter(setup).formatVersion == PackageFormatVersion
        && written.outputBytes < written.totalPayloadBytes / 2
        && reader.Entries()[0].storedSize < repetitive.size() / 100,
        "version two compresses large files using bounded independent blocks", failures);
    Expect(reader.Entries()[1].size == 0 && reader.Entries()[1].storedSize == 0,
        "empty compressed entries need no block", failures);
    Expect(reader.Entries()[2].storedSize == random.size() + 2 * PackageBlockHeaderSize,
        "incompressible blocks fall back to raw bytes", failures);

    const auto extracted = directory.Path() / L"extracted";
    std::uint64_t completed = 0;
    reader.ExtractTo(extracted, [&](const PackageExtractionProgress& progress) {
        if (progress.completedBytes < completed || progress.completedBytes > progress.totalBytes)
        {
            throw std::runtime_error("Compressed extraction progress is invalid.");
        }
        completed = progress.completedBytes;
    });
    Expect(completed == written.totalPayloadBytes
        && ReadText(extracted / L"a-compressible.bin") == repetitive
        && GetFileLength(extracted / L"b-empty.bin") == 0
        && Sha256DigestsEqual(ComputeFileSha256(extracted / L"c-random.bin"), ComputeSha256(random)),
        "multi-block, empty and raw fallback files extract with original hashes and progress", failures);

    const auto broken = directory.Path() / L"Broken.exe";
    const auto checkBlockRejected = [&](std::uint64_t fieldOffset, std::uint32_t value, const char* name) {
        std::filesystem::copy_file(setup, broken, std::filesystem::copy_options::overwrite_existing);
        WriteUint32At(broken, fieldOffset, value);
        RefreshPackageHash(broken);
        ExpectThrows([&] { static_cast<void>(PackageReader::Open(broken)); }, name, failures);
    };
    const std::uint64_t block = reader.Entries()[0].dataOffset;
    checkBlockRejected(block, 0, "zero-sized compressed block is rejected");
    checkBlockRejected(block, MaximumPackageBlockBytes + 1, "oversized decoded block is rejected before allocation");
    checkBlockRejected(block, MaximumPackageBlockBytes - 1, "unexpected intermediate block length is rejected");
    checkBlockRejected(block + 4, 0, "empty stored compressed block is rejected");
    checkBlockRejected(block + 4, MaximumPackageBlockBytes + 1, "oversized stored block is rejected before allocation");
    checkBlockRejected(reader.Entries()[2].dataOffset + 4, 0xffffffff,
        "stored length overflow cannot escape package boundaries");

    std::filesystem::copy_file(setup, broken, std::filesystem::copy_options::overwrite_existing);
    std::array<std::uint8_t, 256> corruptCompressed{};
    WriteAt(broken, block + PackageBlockHeaderSize, corruptCompressed);
    RefreshPackageHash(broken);
    const auto corruptReader = PackageReader::Open(broken);
    ExpectThrows([&] { corruptReader.VerifyPayload(); },
        "corrupt compressed stream fails full verification", failures);
    const auto failedExtraction = directory.Path() / L"failed-extraction";
    ExpectThrows([&] { corruptReader.ExtractTo(failedExtraction); },
        "corrupt compressed stream aborts extraction", failures);
    Expect(!std::filesystem::exists(failedExtraction),
        "corrupt compressed stream leaves no partial extraction", failures);

    std::filesystem::copy_file(setup, broken, std::filesystem::copy_options::overwrite_existing);
    WriteUint32At(broken, ReadFooter(broken).packageOffset + PackageHeaderSize + 4, 2);
    RefreshPackageHash(broken);
    ExpectThrows([&] { static_cast<void>(PackageReader::Open(broken)); },
        "unknown entry compression flags are rejected", failures);
}

void VerifySignedPackageLayout(int& failures)
{
    TemporaryDirectory directory;
    const auto stub = directory.Path() / L"PeStub.exe";
    const auto payload = directory.Path() / L"payload";
    const auto setup = directory.Path() / L"SignedLayout.exe";
    for (const bool pe64 : {false, true})
    {
        WritePeStub(stub, pe64);
        std::set<std::uint64_t> paddingLengths;
        for (std::size_t extra = 0; extra < 8; ++extra)
        {
            const std::string content = "payload" + std::string(extra, '!');
            WriteText(payload / L"data.txt", content);
            static_cast<void>(WriteSelfExtractingPackage(stub, payload, setup, ConfiguredProductVersion()));
            const std::uint64_t originalSize = GetFileLength(setup);
            const std::uint64_t certificate = AppendCertificateTable(setup, pe64);
            paddingLengths.insert(certificate - originalSize);
            const auto reader = PackageReader::Open(setup);
            reader.VerifyPayload();
            const auto extracted = directory.Path() / (L"extract-" + std::to_wstring(pe64) + L"-" + std::to_wstring(extra));
            reader.ExtractTo(extracted);
            Expect(ReadText(extracted / L"data.txt") == content,
                "PE32 and PE32+ signed-layout packages extract through certificate alignment", failures);
        }
        Expect(paddingLengths.size() == 8, "signed package tests cover all zero-to-seven alignment lengths", failures);
    }

    WritePeStub(stub, true);
    WriteText(payload / L"data.txt", "payload");
    static_cast<void>(WriteSelfExtractingPackage(stub, payload, setup, ConfiguredProductVersion()));
    const std::uint64_t originalSize = GetFileLength(setup);
    const std::uint64_t certificate = AppendCertificateTable(setup, true);
    const auto broken = directory.Path() / L"BrokenSigned.exe";
    const auto checkRejected = [&](std::uint64_t offset, std::uint32_t value, const char* name) {
        std::filesystem::copy_file(setup, broken, std::filesystem::copy_options::overwrite_existing);
        WriteUint32At(broken, offset, value);
        ExpectThrows([&] { static_cast<void>(PackageReader::Open(broken)); }, name, failures);
    };
    checkRejected(60, 0xfffffff0, "out-of-bounds PE header offset is rejected");
    checkRejected(152 + 108, 4, "missing PE security directory is rejected");
    checkRejected(152 + 108, 0xffffffff, "oversized PE directory count is rejected");
    checkRejected(152 + 144, static_cast<std::uint32_t>(certificate + 1), "unaligned certificate table is rejected");
    checkRejected(152 + 148, 0xffffffff, "certificate table beyond EOF is rejected");
    checkRejected(152 + 148, 24, "data trailing a declared certificate table is rejected");
    checkRejected(certificate, 0, "zero-sized WIN_CERTIFICATE record is rejected");
    checkRejected(certificate, 0xffffffff, "overflow-sized WIN_CERTIFICATE record is rejected");
    checkRejected(certificate + 4, 0x00010200, "unsupported certificate record type is rejected");
    checkRejected(certificate + 19, 1, "nonzero certificate record alignment is rejected");
    checkRejected(152 + 240 + 16, static_cast<std::uint32_t>(certificate), "PE sections overlapping the package are rejected");
    if (certificate > originalSize)
    {
        std::filesystem::copy_file(setup, broken, std::filesystem::copy_options::overwrite_existing);
        constexpr std::array<std::uint8_t, 1> nonzero{1};
        WriteAt(broken, originalSize, nonzero);
        ExpectThrows([&] { static_cast<void>(PackageReader::Open(broken)); },
            "nonzero padding before the certificate table is rejected", failures);
    }
    std::filesystem::copy_file(setup, broken, std::filesystem::copy_options::overwrite_existing);
    std::filesystem::resize_file(broken, GetFileLength(broken) - 1);
    ExpectThrows([&] { static_cast<void>(PackageReader::Open(broken)); },
        "truncated signed package certificate table is rejected", failures);

    // An opaque certificate may contain footer-like bytes, even an internally
    // valid nested package. Its EOF marker must never override the PE anchor.
    const auto nested = directory.Path() / L"Nested.exe";
    WriteText(payload / L"data.txt", "nested!!");
    static_cast<void>(WriteSelfExtractingPackage(stub, payload, nested, ConfiguredProductVersion()));
    PackageFooter nestedFooter = ReadFooter(nested);
    std::ifstream nestedInput(nested, std::ios::binary);
    nestedInput.seekg(static_cast<std::streamoff>(nestedFooter.packageOffset));
    std::vector<std::uint8_t> nestedBytes(static_cast<std::size_t>(nestedFooter.packageSize + PackageFooterSize));
    nestedInput.read(reinterpret_cast<char*>(nestedBytes.data()), static_cast<std::streamsize>(nestedBytes.size()));
    nestedFooter.packageOffset = GetFileLength(setup) + 8;
    const auto nestedFooterBytes = SerializePackageFooter(nestedFooter);
    std::copy(nestedFooterBytes.begin(), nestedFooterBytes.end(), nestedBytes.end() - PackageFooterSize);
    std::vector<std::uint8_t> nestedRecord(8);
    SetUint32(nestedRecord, 0, static_cast<std::uint32_t>(8 + nestedBytes.size()));
    SetUint32(nestedRecord, 4, 0x00020200);
    nestedRecord.insert(nestedRecord.end(), nestedBytes.begin(), nestedBytes.end());
    Expect(nestedRecord.size() % 8 == 0, "nested certificate fixture needs no final padding", failures);
    {
        std::ofstream output(setup, std::ios::binary | std::ios::app);
        output.write(reinterpret_cast<const char*>(nestedRecord.data()), static_cast<std::streamsize>(nestedRecord.size()));
    }
    WriteUint32At(setup, 152 + 148, static_cast<std::uint32_t>(48 + nestedRecord.size()));
    const auto anchoredReader = PackageReader::Open(setup);
    anchoredReader.VerifyPayload();
    Expect(anchoredReader.TotalPayloadBytes() == 7,
        "EOF markers inside certificate data cannot redirect the package reader", failures);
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
    reader.VerifyPayload();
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
    WriteAt(setup, changedEntry.dataOffset + PackageBlockHeaderSize, ChangedByte);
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
    ExpectThrows([&] { internallyCorrupt.VerifyPayload(); },
        "full package verification detects a payload hash mismatch", failures);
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
        VerifyLegacyPackageCompatibility(failures);
        VerifyCompressedBlocks(failures);
        VerifySignedPackageLayout(failures);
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
