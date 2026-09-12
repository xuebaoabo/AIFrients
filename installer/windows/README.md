# Native Windows installer

AI Friends Next ships a project-owned Win32 installer and uninstaller. The
installation is per-user, writes only current-user locations and registry
keys, and does not request elevation. The Setup Stub and Uninstaller both
embed an explicit asInvoker manifest.

Build prerequisites are Windows x64, the existing MSVC C++/Windows SDK toolchain,
CMake, and the .NET 10 SDK with Windows Desktop support on PATH. End users do
not need to install .NET: the Control Center is published self-contained.

Prepare the complete bundled TTS runtime first. The preparation command requires
explicit Python, site-packages, benchmark, voice, and approved license/
provenance paths and writes only to `build\external-alpha\tts-payload`:

    powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\prepare-tts-payload.ps1 <required named arguments>

There is no `-ModelDirectory` packaging argument. Users download the complete
official `Qwen/Qwen3-TTS-12Hz-1.7B-Base` model separately and select its folder in
First Run or the voice page. See [External Alpha instructions](../../docs/EXTERNAL_ALPHA_READINESS.md)
for exact preparation commands, download guidance and acceptance checks.

Then run the supported packaging entry point from the repository root:

    powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-installer.ps1

The script performs one Release configure and builds the five distribution
targets, including a self-contained Windows x64 WPF publish. It safely replaces only the
known build\dist\Release\AIFriendsNext staging directory, runs CMake install,
validates the staging tree, and invokes the native packager. Its output is:

    build\installer\AIFriendsNext-Setup-<version>.exe

The product version comes from the top-level CMake project declaration. CMake
generates Version.h and Windows VERSIONINFO resources from the same value.
The Control Center CMake target passes that value as `AIFriendsProductVersion`
to MSBuild for assembly/file/informational versions and the UI version display.
Visual Studio and direct `dotnet build`/`publish` read the version from the
top-level CMake declaration when this property is not supplied. The C# project
has no independent product version default.

## Packaging boundary

The native package contains every regular file from the CMake install staging
tree and no files gathered directly from repository assets, workers, or
intermediate compiler output. The required installed payload includes:

- AIFriendsCharacterHost.exe
- AIFriendsNextUninstaller.exe
- assets
- workers\tts
- control-center\AIFriendsControlCenter.exe and its complete published subtree
- runtime\python with the application-private Python 3.12 runtime and frozen packages
- runtime\tts with three parity algorithms and Xiaomian reference audio/text
- licenses and payload-manifest.json

The `control-center` directory includes the .NET runtime, Windows Desktop/WPF,
WPF UI 4.3.0 assemblies, native dependencies, satellite resources, and application manifests.
Publishing uses `win-x64`, self-contained, without trimming, AOT, or single-file
bundling. CMake install copies the entire directory, without extension filters.
The script checks required application/runtime files and rejects framework-dependent
runtime configuration before handing the staging tree to the existing packager.
It also validates every prepared TTS file against the generated length/SHA-256
manifest before configure and again in CMake install staging. Missing runtime/voice
payload or licenses, an old bundled-model staging, or more than 65,536 files is fatal.
Manifest v2 explicitly records `external-user-owned` model distribution. Model weights,
model configurations and tokenizer resources are not packaged. Preparation rebuilds
only its fixed owned staging; CMake uses explicit runtime/algorithm/voice/license
directories. Both scripts report actual file counts and bytes. Externalizing models
does not promise a sub-2-GB Setup; frozen ROCm dependencies remain large.

AIFriendsNextSetupStub.exe and AIFriendsNextPackager.exe are build-time tools;
they are not installed into the product directory.

The packager appends the enumerated staging payload and a fixed binary footer
to the Setup Stub. The resulting versioned Setup executable is a single-file
installer. Per-entry relative paths and SHA-256 digests are written by the
native packager and validated by the Setup Stub.

The orchestration contract is:

    AIFriendsNextPackager.exe --stub <stub> --payload <staging> --output <setup> --version <major.minor.patch>

## Build targets

- AIFriendsControlCenter: independent WPF process; an `ALL` custom target that
  uses `dotnet build` for Debug and `dotnet publish` for other configurations.
- AIFriendsNextSetupStub: Win32 installer UI and self-extracting setup entry.
- AIFriendsNextUninstaller: installed per-user native uninstaller.
- AIFriendsNextPackager: developer-side binary package writer.
- AIFriendsInstallerTests: pure installer policy and package-format tests.

The top-level MSVC runtime policy applies to every native target: Release uses the
static multithreaded runtime and Debug uses its debug equivalent.

`AIFriendsCharacterHost` has no managed target dependency and can still be built
alone. A normal top-level build includes the Control Center. To build just the
two development processes, run:

    cmake -S . -B build -A x64
    cmake --build build --config Debug --target AIFriendsCharacterHost AIFriendsControlCenter

Both development and installed paths use the same layout:

    build\bin\Debug\AIFriendsCharacterHost.exe
    build\bin\Debug\control-center\AIFriendsControlCenter.exe
    build\bin\Release\AIFriendsCharacterHost.exe
    build\bin\Release\control-center\AIFriendsControlCenter.exe

Debug uses the developer's .NET Desktop Runtime. Release carries the full runtime
beside the WPF executable. CMake's selected binary directory replaces `build`
when a different build tree is configured. The installer script uses the standard
`build` tree and stages its full Release payload under
`build\dist\Release\AIFriendsNext` before producing the one Setup executable.
Ordinary Debug builds do not require the large prepared TTS payload.

Building or installing the binaries does not launch Control Center. CharacterHost
opens the requested management page on demand from the relative `control-center`
directory under its install root. Settings and API Usage entries now go directly
to the unified seven-page WPF window. Repeated launches activate the existing
window and select the requested page. See [UI-C2](../../docs/UI_C2_CONTROL_CENTER.md).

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
