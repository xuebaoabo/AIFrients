# Native Windows installer

AI Friends Next ships a project-owned Win32 installer and uninstaller. The
installation is per-user, writes only current-user locations and registry
keys, and does not request elevation. The Setup Stub and Uninstaller both
embed an explicit asInvoker manifest.

Run the supported packaging entry point from the repository root:

    powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-installer.ps1

The script performs one Release configure and build, safely replaces only the
known build\dist\Release\AIFriendsNext staging directory, runs CMake install,
validates the staging tree, and invokes the native packager. Its output is:

    build\installer\AIFriendsNext-Setup-<version>.exe

The product version comes from the top-level CMake project declaration. CMake
generates Version.h and Windows VERSIONINFO resources from the same value.

## Packaging boundary

The native package contains every regular file from the CMake install staging
tree and no files gathered directly from repository assets, workers, or
intermediate compiler output. The required installed payload includes:

- AIFriendsCharacterHost.exe
- AIFriendsNextUninstaller.exe
- assets
- workers\tts

AIFriendsNextSetupStub.exe and AIFriendsNextPackager.exe are build-time tools;
they are not installed into the product directory.

The packager appends the enumerated staging payload and a fixed binary footer
to the Setup Stub. The resulting versioned Setup executable is a single-file
installer. Per-entry relative paths and SHA-256 digests are written by the
native packager and validated by the Setup Stub.

The orchestration contract is:

    AIFriendsNextPackager.exe --stub <stub> --payload <staging> --output <setup> --version <major.minor.patch>

## Build targets

- AIFriendsNextSetupStub: Win32 installer UI and self-extracting setup entry.
- AIFriendsNextUninstaller: installed per-user native uninstaller.
- AIFriendsNextPackager: developer-side binary package writer.
- AIFriendsInstallerTests: pure installer policy and package-format tests.

The top-level MSVC runtime policy applies to every target: Release uses the
static multithreaded runtime and Debug uses its debug equivalent.

## Safety boundaries

The build script refuses to recursively delete any path other than the exact
staging directory below the repository build tree. It rejects reparse points
in that path before deletion. It removes only the exact versioned Setup file
from build\installer and leaves unrelated output untouched.

Runtime installation uses
`%LOCALAPPDATA%\\Programs\\AI Friends Next` for the current user.
Uninstall removes product files, current-user shortcuts, the Installed Apps
entry, and the product auto-start value. It preserves the separate
LocalAppData\AIFriendsNext user-data tree and Credential Manager contents.
