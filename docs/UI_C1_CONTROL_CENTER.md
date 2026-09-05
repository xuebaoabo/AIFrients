# UI-C1 — WPF Control Center Foundation

> Historical foundation note. The current seven-page implementation is documented in
> [UI-C2 — WPF 控制中心完整迁移](UI_C2_CONTROL_CENTER.md).

UI-C1 adds one real management page: 系统诊断. Consumer Settings and all
companion, first-run, tray, installer and uninstaller windows remain native.

## Process boundary

- `AIFriendsCharacterHost.exe` remains a C++20 Win32 executable. It owns all
  runtime services, user data and diagnostic decisions. No CLR hosting,
  C++/CLI or embedded WPF is involved.
- `AIFriendsControlCenter.exe` is an independent .NET 10 WPF application.
  It receives diagnostics through IPC and displays them. It does not read
  runtime configuration, memory, reminders, recovery or credentials.
- Consumer Settings's 运行诊断 action invokes
  `<InstallRoot>\control-center\AIFriendsControlCenter.exe --page diagnostics`
  through `ControlCenterLauncher`, using `ApplicationPaths.installRoot`.
  Failure is logged locally and shown as a friendly message; the companion
  continues running.
- The native pipe server is optional and starts with CharacterHost. It is
  stopped before runtime services and logging are torn down, including the
  exception/destructor path. Launching or closing WPF does not own the host.

## Local protocol v1

The pipe name is
`\\.\pipe\AIFriendsNext.ControlCenter.v1.<Windows user SID>.<session ID>`.
The server rejects remote clients and restricts access to the current user.
One client at a time is sufficient. A disconnected client releases the slot.

Each frame contains a four-byte **unsigned little-endian UTF-8 byte length**,
followed by that many JSON bytes. The permitted body length is 1–65,536 bytes.
Both ends read complete frames across partial reads. JSON is UTF-8 without a
BOM. Invalid sizes, malformed JSON/UTF-8, unsupported versions and unknown
methods cannot escape the native optional subsystem's exception boundary.

The only request is:

```json
{"protocolVersion":1,"requestId":1,"method":"diagnostics.run"}
```

`requestId` is a positive signed 32-bit integer. Every event has
`protocolVersion`, `requestId` and `method`; response IDs correlate with the
active request. Errors whose request ID cannot be recovered use `0`.

| Event method | Additional fields |
| --- | --- |
| `diagnostics.started` | `total` |
| `diagnostics.progress` | `completed`, `total`, `currentItem` (display name) |
| `diagnostics.item` | `completed`, `total`, `item`, `summary` |
| `diagnostics.completed` | `completed`, `total`, `version`, `summary` |
| `error` | `code`, `message` |

`item` contains `id`, `name`, `severity`, `summary` and `detail`.
`summary` contains `normal`, `warning`, `error`, `overallStatus` and
`conclusion`. Both severity fields use `normal`, `warning` or `error`.
Diagnostic item content and the final conclusion originate in the native
diagnostics service. WPF adds presentation labels and connection/protocol
failure messages.

The native worker emits `started`, then a `progress` event before each check,
followed by the finalized `item` and cumulative native summary. After all
13 checks it emits `completed`. The progress count advances only when a real
check has completed. No timers or sleeps manufacture progress.

The worker posts collection notifications to the native UI thread, where
`RuntimeDiagnosticsService::CollectItem` inspects runtime references. A
small window subclass receives notifications even inside native modal or
resize loops. Worker/UI rendezvous uses owned state rather than pointers
inside window messages. Ollama's existing loopback-only, non-inference probe
runs on the worker and is completed through `CompleteOllama` before its item
is sent. WPF never performs that probe.

Pipe I/O is overlapped and has cancellation and deadlines. Shutdown signals
the worker, cancels/drains pending I/O and wakes collection waits. If an
Ollama probe is already underway, shutdown may briefly wait for its existing
500 ms network phase timeouts; there is no detached probe thread. Client
disconnects, incomplete frames and failed checks are confined to the request
or connection and logged without logging request bodies or credentials.

## UI and lifetime

`apps/control-center` contains the WPF project, application entry point,
main shell, reusable theme dictionary, Diagnostics page and IPC client.
The shell has one genuine navigation destination. Diagnostics uses a page
header, overall summary card, server-provided counters, a real ProgressBar,
current-check text and an ItemsControl with WPF diagnostic card templates.
Cards wrap their text inside a scrolling, resizable layout.

Shared resources cover colors, typography, spacing, rounded cards, primary
and secondary buttons, navigation, status badges, progress, scrolling and
separators. Status is conveyed with text and color rather than emoji.

The control center uses a current-user/session mutex to prevent duplicate
instances; a second launch exits without creating another window. Its main
window owns the request cancellation lifetime. Closing
that window exits the process; there is no tray icon, hidden resident window
or background service. Reopening or rerunning diagnostics creates a fresh
connection. Connection loss produces a Chinese recovery message and a retry
entry point, without exposing raw pipe/Win32 errors as the main UI text.
The manifest explicitly requests `asInvoker` and `PerMonitorV2` DPI awareness.
The client uses a four-second connect timeout, a fifteen-second frame deadline
and a sixty-second run deadline, all linked to window cancellation. Completed
results are a timestamped snapshot; a rerun reconnects and refreshes them.

The old `platform/windows/DiagnosticsWindow.h/.cpp` files and their runtime
and CMake references have been removed. `RuntimeDiagnosticsService`, all
13 checks and the existing T0-A read-only state interfaces are retained.

## Build and distribution

The product version has one source: top-level CMake `PROJECT_VERSION`
(currently `0.1.0`). The managed CMake target passes it as
`AIFriendsProductVersion`, which supplies assembly, file and informational
versions. C# contains no separate product version constant.
When Visual Studio or direct `dotnet build`/`publish` does not supply that
property, the project reads the top-level CMake declaration during evaluation,
before generating assembly metadata. No preceding CMake build is needed.

`AIFriendsControlCenter` is an independent CMake `ALL` target. A normal
build includes it; the native `AIFriendsCharacterHost` target can still be
built alone. Debug is framework-dependent for development. Release publishes
`win-x64`, self-contained, without trimming, AOT or single-file bundling.

```text
build/bin/<Debug|Release>/
  AIFriendsCharacterHost.exe
  control-center/
    AIFriendsControlCenter.exe
    AIFriendsControlCenter.dll
    ... application files (and complete runtime for Release)
```

`build-installer.ps1` builds the five distribution targets and uses CMake
install to produce:

```text
build/dist/Release/AIFriendsNext/
  AIFriendsCharacterHost.exe
  AIFriendsNextUninstaller.exe
  assets/
  workers/tts/
  control-center/
    AIFriendsControlCenter.exe
    ... complete self-contained Windows Desktop runtime
```

The script validates required runtime files and the self-contained runtime
configuration. The existing native packager consumes the complete staging
tree and still produces only
`build/installer/AIFriendsNext-Setup-0.1.0.exe`. Package format, SHA-256,
rollback and uninstall architecture are unchanged. Close Control Center
along with CharacterHost before manually accepting installation/uninstallation.

## Minimal developer commands and manual acceptance

Prerequisites: the existing Windows x64 MSVC/CMake toolchain and .NET 10 SDK
with Windows Desktop support. From the repository root, the developer runs:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Debug --target AIFriendsCharacterHost AIFriendsControlCenter
```

For the complete Release installer:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-installer.ps1
```

Minimal manual acceptance after building:

1. Start CharacterHost. Confirm no Control Center process exists yet. Open
   Consumer Settings → 运行诊断; confirm a separate control center opens.
2. Confirm all 13 cards, real item progress, counts and final conclusion;
   rerun once. Check the configured Ollama availability case without inference.
3. Resize the window and check 125%/150% DPI, wrapping, scrolling and keyboard
   focus. Launch diagnostics again; confirm there is only one control center.
4. Close WPF during a check; confirm its process exits and the companion keeps
   running. Reopen, then close CharacterHost during a check; confirm a friendly
   disconnect state and normal host exit.
5. In a disposable development copy, remove/rename the control center executable
   before opening diagnostics; confirm a friendly launch failure and continued
   host operation, then restore the file.
6. Build/install the Release package in a clean Windows x64 environment without
   a preinstalled Desktop Runtime. Open diagnostics, then close both processes
   and uninstall; confirm the whole control-center subtree is removed and
   existing user-data preservation remains intact.

Implementation validation for this change is limited to local static review.
No configure, build, publish, test, executable run, GUI automation, commit or
push was performed by Codex.

## UI-C1 file inventory

Added:

```text
apps/control-center/
  AIFriendsControlCenter.csproj
  CMakeLists.txt
  app.manifest
  App.xaml / App.xaml.cs
  MainWindow.xaml / MainWindow.xaml.cs
  DiagnosticsPage.xaml / DiagnosticsPage.xaml.cs
  DiagnosticsViewModel.cs
  ControlCenterClient.cs
  Resources/Theme.xaml
apps/character-host/src/controlcenter/
  ControlCenterIpcServer.h / ControlCenterIpcServer.cpp
  ControlCenterLauncher.h / ControlCenterLauncher.cpp
docs/UI_C1_CONTROL_CENTER.md
```

Updated: top-level `.gitignore` and `CMakeLists.txt`, CharacterHost's
`CMakeLists.txt` and `src/app/CharacterApplication.h/.cpp`,
`scripts/build-installer.ps1`, and `installer/windows/README.md`.

Removed: the previously untracked Win32
`apps/character-host/src/platform/windows/DiagnosticsWindow.h/.cpp`.
The separate pre-existing T0-A changes remain in the working tree; this task
does not revert or absorb their runtime logic into C#.
