# Native Windows installer

For the standalone graphical build tool, see [AI Friends Package Studio](../../docs/PACKAGE_STUDIO.md).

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
targets and installer tests, including a self-contained Windows x64 WPF publish.
Installer tests must pass before staging and packaging. It safely replaces only the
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
to the Setup Stub. Format v2 uses independent, at most 1 MiB XPRESS_HUFF blocks,
with raw blocks when compression would not save space. Large files are streamed;
the complete Python environment is never buffered in memory. The reader remains
compatible with uncompressed format v1 packages. Per-entry relative paths and
SHA-256 digests over the original file contents are validated by the Setup Stub.

The temporary output is fully reread and checked before atomically replacing
the previous Setup. The build script does not delete the prior installer first.
Use `AIFriendsNextPackager.exe --verify <setup>` to repeat package validation.
The reader also supports an Authenticode certificate table appended after the
payload footer, including PE alignment padding. This is file-format support,
not publisher authentication: SHA-256 checks do not replace a trusted signature,
and the build does not select a certificate or sign on the publisher's behalf.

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
in that path before deletion. It validates the exact versioned Setup path in
build\installer and preserves the previous file until a replacement is verified.

Runtime installation uses
`%LOCALAPPDATA%\\Programs\\AI Friends Next` for the current user.
Uninstall removes product files, current-user shortcuts, the Installed Apps
entry, and the product auto-start value. It preserves the separate
LocalAppData\AIFriendsNext user-data tree and Credential Manager contents.

## Installation and update experience

The Chinese installer uses the same cream/green palette as Control Center.
It distinguishes a new installation, an update, a same-version repair and a
switch to an older version. The current and target versions are shown together.
Existing desktop shortcut preference is used by default. Verification and
recovery show an activity animation; extraction shows a percentage without
flooding the window message queue with per-file updates. Failures can be retried,
and successful installations with pending cleanup show a separate warning.

To inspect the real native window without installing anything:

    powershell -NoProfile -File .\scripts\preview-installer.ps1 -State update

Preview states are `ready`, `update`, `repair`, `progress`, `verifying`,
`recovering`, `complete`, `warning` and `error`. The Setup Stub also accepts
`--preview=<state>` directly. Preview buttons cannot install or launch the product.

Updates still use a manually obtained executable; no online release feed or
background download service is configured. The graphical tool can generate
full installers or file-level incremental updates from a previous `.aifrelease`
manifest. Unchanged dependencies are omitted from incremental packages.
TTS dependencies remain part of full packages, and models remain external.

Full releases now embed `.aifriends-release`. Incremental packages include the
complete target manifest and an exact baseline manifest, plus only changed/new
files. The installer validates the baseline, reconstructs a verified staging
tree using unchanged installed files, and applies the existing transaction.
Absent target entries are removed rather than copied forward. An old installation
without release metadata must first receive a new full installer. The packager
also accepts `--manifest-version <release.aifrelease>` for strict manifest inspection.

## Maintenance recovery

Installation and uninstallation use one per-user maintenance mutex across
Windows sessions. CharacterHost and Control Center publish running markers
under the same startup gate, preventing a new process from slipping into a
directory switch. Existing versions' local running markers remain supported.

The installer journals each transaction in the per-user Programs directory
before replacing files. An interrupted uncommitted transaction restores the old
directory, Installed Apps values and shortcut preference on the next maintenance
run. A committed transaction only retries cleanup. Failed recovery leaves the
journal and backup in place and reports the error instead of swallowing it.
Prepared files, including preserved ASR resources, are flushed before switching.
The journal is itself flushed and atomically replaced. Physical power-loss
behavior still needs validation on the actual target filesystem and hardware.

Existing `runtime/asr` files are copied into staging, with files in the new
package taking precedence. This protects manually prepared ASR modules/models
from whole-directory updates. Reparse points are rejected. A copied read-only
ASR file is made writable only in staging; the old file stays unchanged before
commit. Required free space includes the new payload and preserved ASR files.

`AIFriendsInstallerTests` covers v1/v2 round trips, compression corruption and
limits, signed PE container boundaries and atomic package replacement.
`AIFriendsInstallerTransactionTests` exercises the production recovery code
against an isolated temporary tree, injecting metadata callbacks so it never
touches the real user's registration. It covers interrupted switches,
repeated recovery, cleanup failures, uninstall recovery, ASR preservation,
file flushing, junction rejection and cross-process lock contention.
