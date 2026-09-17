#include "InstallerTransaction.h"
#include "InstallerFileOperations.h"
#include "installer/ReleaseManifest.h"
#include "platform/WindowsMaintenanceLock.h"

#include <Windows.h>
#include <winioctl.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>

using namespace aifriends::installer;
namespace fs = std::filesystem;

namespace
{
void Check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
template<typename Action> void Reject(Action&& action, const char* message)
{
    try { action(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}
void Write(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file << text;
    Check(file.good(), "Could not create test fixture");
}
std::string Read(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    Check(file.good(), "Expected fixture file is missing");
    return std::string(std::istreambuf_iterator<char>(file), {});
}

void CreateJunction(const fs::path& path, const fs::path& target)
{
    struct MountPoint final
    {
        DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
        WORD dataLength = 0;
        WORD reserved = 0;
        WORD substituteOffset = 0;
        WORD substituteLength = 0;
        WORD printOffset = 0;
        WORD printLength = 0;
        wchar_t names[2048]{};
    } buffer;
    const std::wstring substitute = L"\\??\\" + target.native();
    const std::wstring display = target.native();
    Check(substitute.size() + display.size() + 2 < std::size(buffer.names), "Junction target too long");
    buffer.substituteLength = static_cast<WORD>(substitute.size() * sizeof(wchar_t));
    buffer.printOffset = buffer.substituteLength + sizeof(wchar_t);
    buffer.printLength = static_cast<WORD>(display.size() * sizeof(wchar_t));
    buffer.dataLength = 8 + buffer.printOffset + buffer.printLength + sizeof(wchar_t);
    std::memcpy(buffer.names, substitute.c_str(), buffer.substituteLength + sizeof(wchar_t));
    std::memcpy(reinterpret_cast<std::byte*>(buffer.names) + buffer.printOffset,
        display.c_str(), buffer.printLength + sizeof(wchar_t));
    fs::create_directory(path);
    HANDLE directory = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    Check(directory != INVALID_HANDLE_VALUE, "Cannot open junction fixture");
    DWORD returned = 0;
    const BOOL created = DeviceIoControl(directory, FSCTL_SET_REPARSE_POINT,
        &buffer, static_cast<DWORD>(buffer.dataLength) + 8U, nullptr, 0, &returned, nullptr);
    CloseHandle(directory);
    Check(created != FALSE, "Cannot create junction fixture");
}

class Fixture final
{
public:
    ProductPaths paths;
    MaintenanceTransaction transaction;
    int restored = 0;
    int removed = 0;
    explicit Fixture(const fs::path& testRoot, unsigned int index, bool installed = true)
    {
        root_ = testRoot / std::to_wstring(index);
        paths.localAppData = root_ / L"LocalAppData";
        fs::create_directories(paths.localAppData);
        const auto model = BuildProductPaths(paths.localAppData, root_ / L"StartMenu", root_ / L"Desktop");
        paths.installRoot = model.installRoot;
        paths.installParent = model.installRoot.parent_path();
        paths.userDataRoot = model.userDataRoot;
        paths.startMenuDirectory = model.startMenuDirectory;
        paths.startMenuShortcut = model.startMenuShortcut;
        paths.desktopShortcut = model.desktopShortcut;
        fs::create_directories(paths.installParent);
        Write(paths.userDataRoot / L"private.txt", "private-user-data");
        transaction.directories = BuildTransactionPaths(paths.installRoot, 123, index + 1);
        transaction.hadInstallation = installed;
        transaction.registry.existed = installed;
        transaction.registry.values.push_back({L"DisplayVersion", REG_BINARY,
            {std::byte{1}, std::byte{2}, std::byte{3}}});
        transaction.shortcuts = {true, true};
        if (installed) Write(paths.installRoot / L"version.txt", "old");
        Write(transaction.directories.stagingRoot / L"version.txt", "new");
    }
    MaintenanceRecoveryActions Actions(bool failRestore = false, bool failRemove = false)
    {
        return {
            [this, failRestore](const MaintenanceTransaction& loaded) {
                Check(loaded.registry.existed == transaction.registry.existed,
                    "Registry existence did not roundtrip");
                Check(loaded.registry.values.size() == 1
                    && loaded.registry.values.front().name == L"DisplayVersion"
                    && loaded.registry.values.front().data == transaction.registry.values.front().data,
                    "Registry snapshot did not roundtrip");
                Check(loaded.shortcuts.desktopExists && loaded.shortcuts.startMenuExists,
                    "Shortcut snapshot did not roundtrip");
                ++restored;
                if (failRestore) throw std::runtime_error("injected metadata restore failure");
            },
            [this, failRemove] {
                ++removed;
                if (failRemove) throw std::runtime_error("injected metadata removal failure");
            }};
    }
    void Save(MaintenancePhase phase)
    {
        transaction.phase = phase;
        SaveMaintenanceTransaction(paths, transaction);
    }
    void Backup() { MoveDirectory(paths.installRoot, transaction.directories.backupRoot); }
    void Publish() { MoveDirectory(transaction.directories.stagingRoot, paths.installRoot); }
    void Recover() { RecoverMaintenanceTransaction(paths, Actions()); }
    void RequireClean(bool installed, const char* version = "old")
    {
        Check(!HasMaintenanceTransaction(paths), "Recovery journal was not cleared");
        Check(!fs::exists(transaction.directories.stagingRoot), "Staging tree remains");
        Check(!fs::exists(transaction.directories.backupRoot), "Backup tree remains");
        Check(!fs::exists(transaction.directories.removalRoot), "Removal tree remains");
        Check(fs::exists(paths.installRoot) == installed, "Unexpected installation existence");
        if (installed) Check(Read(paths.installRoot / L"version.txt") == version, "Wrong installed version");
        Check(Read(paths.userDataRoot / L"private.txt") == "private-user-data", "User data was modified");
    }
private:
    fs::path root_;
};

void RecoveryBoundaries(const fs::path& root)
{
    for (unsigned int boundary = 0; boundary < 6; ++boundary)
    {
        Fixture test(root, boundary);
        test.Save(boundary == 0 ? MaintenancePhase::Preparing : MaintenancePhase::Switching);
        if (boundary >= 2) test.Backup();
        if (boundary >= 3) test.Publish();
        if (boundary >= 4) MoveDirectory(test.paths.installRoot, test.transaction.directories.removalRoot);
        if (boundary >= 5) MoveDirectory(test.transaction.directories.backupRoot, test.paths.installRoot);
        test.Recover();
        test.RequireClean(true);
        Check(test.restored == (boundary == 0 ? 0 : 1), "Unexpected metadata restore count");
        test.Recover(); // Recovery is idempotent after a successfully removed journal.
    }
    {
        Fixture test(root, 10, false);
        test.Save(MaintenancePhase::Switching);
        test.Publish();
        test.Recover();
        test.RequireClean(false);
    }
    {
        Fixture test(root, 11);
        test.Save(MaintenancePhase::Switching);
        test.Backup(); test.Publish();
        Reject([&] { RecoverMaintenanceTransaction(test.paths, test.Actions(true)); },
            "Injected metadata failure was swallowed");
        Check(HasMaintenanceTransaction(test.paths), "Failed recovery lost the journal");
        Check(Read(test.paths.installRoot / L"version.txt") == "old", "Old tree not restored before metadata");
        test.Recover(); test.RequireClean(true);
    }
    {
        Fixture test(root, 12);
        test.Save(MaintenancePhase::Switching); test.Backup(); test.Publish();
        test.Save(MaintenancePhase::Committed);
        const auto lockedPath = test.transaction.directories.backupRoot / L"version.txt";
        HANDLE locked = CreateFileW(lockedPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, 0, nullptr);
        Check(locked != INVALID_HANDLE_VALUE, "Cannot lock cleanup fixture");
        bool failed = false;
        try { test.Recover(); } catch (const std::exception&) { failed = true; }
        CloseHandle(locked);
        Check(failed, "Committed cleanup error was swallowed");
        Check(HasMaintenanceTransaction(test.paths), "Cleanup warning lost the retry journal");
        test.Recover(); test.RequireClean(true, "new");
        Check(test.restored == 0, "Committed transaction rolled back metadata");
    }
    for (unsigned int boundary = 0; boundary < 3; ++boundary)
    {
        Fixture test(root, 20 + boundary);
        RemoveInstallerWorkingDirectory(test.transaction.directories.stagingRoot,
            test.paths, InstallerOwnedDirectoryKind::InstallStaging);
        test.Save(MaintenancePhase::Removing);
        if (boundary >= 1) MoveDirectory(test.paths.installRoot, test.transaction.directories.removalRoot);
        if (boundary == 2) RemoveInstallerWorkingDirectory(test.transaction.directories.removalRoot,
            test.paths, InstallerOwnedDirectoryKind::RemovalStaging);
        Reject([&] { RecoverMaintenanceTransaction(test.paths, test.Actions(false, true)); },
            "Uninstall metadata failure was swallowed");
        Check(HasMaintenanceTransaction(test.paths), "Uninstall failure lost the journal");
        test.Recover(); test.RequireClean(false);
    }
    {
        Fixture test(root, 30);
        test.Save(MaintenancePhase::Switching); test.Backup();
        Write(test.paths.installParent / L".AIFriendsNext.transaction", "invalid-record");
        Reject([&] { test.Recover(); }, "Corrupt journal was accepted");
        Check(Read(test.transaction.directories.backupRoot / L"version.txt") == "old",
            "Corrupt journal recovery destroyed the backup");
        test.Save(MaintenancePhase::Switching); test.Recover(); test.RequireClean(true);
    }
    {
        Fixture test(root, 31);
        auto invalid = test.transaction;
        invalid.directories.backupRoot = test.paths.userDataRoot;
        Reject([&] { SaveMaintenanceTransaction(test.paths, invalid); }, "Unsafe rollback root accepted");
        Check(!HasMaintenanceTransaction(test.paths), "Unsafe transaction was persisted");
    }
    {
        Fixture test(root, 32);
        const auto protectedFile = root / L"hardlink-target.txt";
        Write(protectedFile, "do-not-truncate");
        const auto temporary = test.paths.installParent / L".AIFriendsNext.transaction.tmp";
        Check(CreateHardLinkW(temporary.c_str(), protectedFile.c_str(), nullptr) != FALSE,
            "Cannot create journal hardlink fixture");
        Reject([&] { test.Save(MaintenancePhase::Preparing); }, "Journal hardlink accepted");
        Check(Read(protectedFile) == "do-not-truncate", "Journal truncated an outside hardlink target");
    }
}

void AsrPreservation(const fs::path& root)
{
    Fixture test(root, 40);
    const auto source = test.paths.installRoot / L"runtime" / L"asr";
    const auto destination = test.transaction.directories.stagingRoot / L"runtime" / L"asr";
    Write(source / L"AIFriendsAsrRuntime.dll", "old-dll");
    Write(source / L"models" / L"model.bin", "local-model");
    Write(source / L"licenses" / L"LICENSE", "license");
    Write(destination / L"AIFriendsAsrRuntime.dll", "packaged-dll");
    Check(MeasurePreservedAsr(test.paths) == 25, "Incorrect preserved ASR size");
    PreserveInstalledAsr(test.paths, test.transaction.directories.stagingRoot);
    Check(Read(destination / L"AIFriendsAsrRuntime.dll") == "packaged-dll", "Old ASR overwrote packaged DLL");
    Check(Read(destination / L"models" / L"model.bin") == "local-model", "ASR model was not preserved");
    Check(Read(source / L"AIFriendsAsrRuntime.dll") == "old-dll", "ASR source was modified");
    RequireInstallationSpace(test.paths, 1024, 25, 3);
    Reject([&] { RequireInstallationSpace(test.paths, std::numeric_limits<std::uint64_t>::max(), 1, 0); },
        "Disk space arithmetic overflow was accepted");
    Reject([&] { RequireInstallationSpace(test.paths, 1ULL << 60U, 0, 0); },
        "Insufficient disk space was accepted");

    const auto link = source / L"linked";
    CreateJunction(link, test.paths.userDataRoot);
    Reject([&] { static_cast<void>(MeasurePreservedAsr(test.paths)); }, "ASR reparse point accepted");
    Reject([&] { PreserveInstalledAsr(test.paths, test.transaction.directories.stagingRoot); },
        "ASR reparse point copied");
    Reject([&] { static_cast<void>(CreateReleaseManifest(test.paths.installRoot, {1, 0, 0, 0})); },
        "Release enumeration traversed a junction");
    Reject([&] { RequireSafeReleasePath(link / L"private.txt", false); },
        "Release validation traversed a junction ancestor");
    Check(RemoveDirectoryW(link.c_str()) != FALSE, "Could not remove junction fixture");
    Check(Read(test.paths.userDataRoot / L"private.txt") == "private-user-data", "Junction target changed");
}

void ManagedAsrPreservation(const fs::path& root)
{
    for (unsigned int index = 41; index <= 42; ++index)
    {
        Fixture test(root, index);
        const auto source = test.paths.installRoot / L"runtime/asr";
        const auto destination = test.transaction.directories.stagingRoot / L"runtime/asr";
        Write(source / L"old-shipped.dll", "managed-old-dll");
        const auto baseline = CreateReleaseManifest(test.paths.installRoot, {1, 0, 0, 0});
        WriteReleaseManifest(test.paths.installRoot / ReleaseManifestFileName, baseline);
        Write(source / L"models/local.bin", "user-added-model");
        PreserveInstalledAsr(test.paths, test.transaction.directories.stagingRoot,
            index == 41 ? &baseline : nullptr);
        Check(!fs::exists(destination / L"old-shipped.dll"), "Managed ASR deletion was undone by preservation");
        Check(Read(destination / L"models/local.bin") == "user-added-model", "Manual ASR model was lost");
        Check(Read(source / L"old-shipped.dll") == "managed-old-dll", "ASR baseline was modified before commit");
    }
    Fixture repair(root, 43);
    Write(repair.paths.installRoot / ReleaseManifestFileName, "broken old manifest");
    Write(repair.paths.installRoot / L"runtime/asr/models/local.bin", "user-model");
    PreserveInstalledAsr(repair.paths, repair.transaction.directories.stagingRoot);
    Check(Read(repair.transaction.directories.stagingRoot / L"runtime/asr/models/local.bin") == "user-model",
        "Broken old release metadata prevented full-package repair");
}

void PreparedPayloadFlush(const fs::path& root)
{
    {
        Fixture test(root, 50);
        const auto source = test.paths.installRoot / L"runtime" / L"asr" / L"models" / L"local.bin";
        Write(source, "local-model");
        Check(SetFileAttributesW(source.c_str(), FILE_ATTRIBUTE_READONLY) != FALSE,
            "Cannot mark the source ASR model read-only");
        test.Save(MaintenancePhase::Preparing);
        PreserveInstalledAsr(test.paths, test.transaction.directories.stagingRoot);
        FlushPreparedPayload(test.paths, test.transaction.directories.stagingRoot);
        Check(Read(test.transaction.directories.stagingRoot / L"runtime" / L"asr" / L"models" / L"local.bin")
            == "local-model", "Flushing modified a preserved ASR model");
        Check((GetFileAttributesW(source.c_str()) & FILE_ATTRIBUTE_READONLY) != 0,
            "Preservation modified the source model attributes");
        Check(SetFileAttributesW(source.c_str(), FILE_ATTRIBUTE_NORMAL) != FALSE,
            "Cannot reset test-owned model attributes before cleanup");
        test.Recover(); test.RequireClean(true);
    }
    {
        Fixture test(root, 51);
        test.Save(MaintenancePhase::Preparing);
        const auto file = test.transaction.directories.stagingRoot / L"version.txt";
        HANDLE locked = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        Check(locked != INVALID_HANDLE_VALUE, "Cannot exclusively lock flush fixture");
        bool rejected = false;
        try { FlushPreparedPayload(test.paths, test.transaction.directories.stagingRoot); }
        catch (const std::exception&) { rejected = true; }
        CloseHandle(locked);
        Check(rejected, "Exclusively held staging file did not fail the flush");
        Check(Read(test.paths.installRoot / L"version.txt") == "old", "Failed flush modified the old installation");
        test.Recover(); test.RequireClean(true);
        Check(test.restored == 0, "Preparing flush failure touched installed metadata");
    }
    {
        Fixture test(root, 52);
        test.Save(MaintenancePhase::Preparing);
        const auto junction = test.transaction.directories.stagingRoot / L"linked";
        CreateJunction(junction, test.paths.userDataRoot);
        Reject([&] { FlushPreparedPayload(test.paths, test.transaction.directories.stagingRoot); },
            "Flush traversed a staging junction");
        Check(RemoveDirectoryW(junction.c_str()) != FALSE, "Cannot remove flush junction fixture");
        test.Recover(); test.RequireClean(true);
    }
}

PROCESS_INFORMATION Child(const std::wstring& argument)
{
    const auto executable = GetCurrentExecutablePath();
    std::wstring command = L"\"" + executable.native() + L"\" " + argument;
    STARTUPINFOW startup{}; startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    Check(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) != FALSE, "Cannot spawn lock test child");
    return process;
}
DWORD FinishChild(PROCESS_INFORMATION process)
{
    const DWORD wait = WaitForSingleObject(process.hProcess, 10000);
    if (wait != WAIT_OBJECT_0) TerminateProcess(process.hProcess, 98);
    DWORD exitCode = 99;
    GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
    Check(wait == WAIT_OBJECT_0, "Lock test child timed out");
    return exitCode;
}
void MaintenanceLockTests()
{
    {
        aifriends::platform::WindowsMaintenanceLock lock;
        bool rejected = false;
        std::thread competing([&] {
            try { aifriends::platform::WindowsMaintenanceLock contender; }
            catch (const std::exception&) { rejected = true; }
        });
        competing.join();
        Check(rejected, "Concurrent maintenance thread acquired the lock");
        Check(FinishChild(Child(L"--lock-must-fail")) == 0, "Concurrent process acquired the lock");
    }
    bool acquired = false;
    std::thread retry([&] { aifriends::platform::WindowsMaintenanceLock lock; acquired = true; });
    retry.join();
    Check(acquired, "Released maintenance lock could not be acquired");
    // Keep the kernel object alive across the child's abrupt termination so
    // the next lock constructor observes WAIT_ABANDONED, not a new mutex.
    const auto name = aifriends::platform::ProductMutexName(L"Maintenance");
    HANDLE keeper = CreateMutexW(nullptr, FALSE, name.c_str());
    Check(keeper != nullptr, "Cannot retain abandoned lock fixture");
    const DWORD exitCode = FinishChild(Child(L"--lock-abandon"));
    {
        aifriends::platform::WindowsMaintenanceLock recovered;
    }
    CloseHandle(keeper);
    Check(exitCode == 42, "Child did not exercise abandoned mutex recovery");
}
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 2 && std::wstring_view(argv[1]) == L"--lock-must-fail")
    {
        try { aifriends::platform::WindowsMaintenanceLock lock; return 1; }
        catch (const std::exception&) { return 0; }
    }
    if (argc == 2 && std::wstring_view(argv[1]) == L"--lock-abandon")
    {
        aifriends::platform::WindowsMaintenanceLock lock;
        ExitProcess(42); // Deliberately bypass RAII to simulate a killed installer.
    }
    const auto testRoot = GetTemporaryDirectory() / (L"AIFriendsInstallerTransactionTests-"
        + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    try
    {
        MaintenanceLockTests();
        fs::create_directory(testRoot);
        RecoveryBoundaries(testRoot);
        AsrPreservation(testRoot);
        ManagedAsrPreservation(testRoot);
        PreparedPayloadFlush(testRoot);
        fs::remove_all(testRoot); // Only the unique test-owned tree constructed above.
        std::cout << "PASS: recovery boundaries, rollback retries, committed cleanup, uninstall recovery, "
            "journal safety, ASR preservation, prepared-file flush, space checks, and maintenance lock contention\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\nFixtures retained at: " << testRoot << '\n';
        return 1;
    }
}
