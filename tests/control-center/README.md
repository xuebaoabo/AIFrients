# Control center state regression tests

From the repository root, with the .NET 10 SDK installed:

```powershell
dotnet run --project tests/control-center/VoiceMixerStateTests.csproj
```

The executable links the production tuning view model directly and uses a fake native host plus a deterministic dispatcher timer stub. It requires no additional NuGet packages. A failed check exits with an exception and a nonzero status.

Checks cover draft preservation, deferred loading while an old model or model-list refresh is busy, loading the selected model once, automatic audition once ready, failure reporting, timeout, and cancellation. These are state and transaction checks; they do not load a real speech model, play audio, or verify acoustic quality and playback continuity.

Settings navigation checks also cover complete field coverage, category selection and draft preservation across refreshes, removal of appearance-specific categories, pending credentials, and inline choice selection boundaries (option count, label length, pagination and metadata changes). These checks do not instantiate WPF controls or replace visual layout and keyboard navigation checks.

Character expression checks exercise native action metadata through the production snapshot and preview paths: all 28 expressions and future categorized expressions remain selectable, other character actions stay in their own controls, refreshes preserve the selected expression, and preview requests send its exact action ID. Legacy snapshots without categories retain their existing expressions and select a valid fallback when an appearance exposes fewer choices.

Desktop life checks cover its independent settings category, native interaction action routing, scene-dependent availability, live autoplay changes, and preservation of preferences when returning to static accompaniment. They do not decode or play the desktop videos.

The sofa scene checks preserve both saved and unsaved scene selections when opening controls, including a late acknowledgement from an older scene preview. Only the selected scene's reachable actions are enabled; stale desk availability cannot enable sofa playback. Both realistic scenes retain the display-mode Save path and leave unrelated voice drafts untouched.

The cartoon Xiaomian sofa scene runs the same draft, stale-preview, unavailable-action, and display-mode Save checks through the production view model. Scene labels and action availability continue to come from native metadata; no separate managed scene whitelist is introduced.

The desktop display-mode draft checks link the production `GeneralViewModel`, `ManagementViewModel`, and `SettingsSession`; their dirty-state and Save-button eligibility logic is not stubbed. Only the native transport and dispatcher timer are simulated. These tests verify request payloads and draft preservation, while native persistence and rendered WPF bindings are checked separately.

Pixel wardrobe checks use native appearance options and the existing character draft field. They cover browsing without side effects, exact appearance IDs in live-preview requests, rejection of unknown IDs, disabled and inactive editing, preservation of newer choices after delayed acknowledgements, metadata refreshes, and the real settings session's Save/Undo gates with unrelated voice drafts. The gallery appears only when native pixel options exist. These checks do not open a real IPC connection, alter user settings, instantiate WPF controls, or replace visual animation checks.

The wardrobe catalog checks load all 16 repository packs and verify their expression/frame counts and authored timing, including irregular atlas dimensions. Isolated temporary header fixtures cover damaged or mismatched manifests, invalid crops/timing, absolute and escaping asset paths, and valid negative destination offsets. Installed assets are read only; fixture files are removed after the checks. PNG header checks do not constitute full image decoding.
