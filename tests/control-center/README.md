# Control center state regression tests

From the repository root, with the .NET 10 SDK installed:

```powershell
dotnet run --project tests/control-center/VoiceMixerStateTests.csproj
```

The executable links the production tuning view model directly and uses a fake native host plus a deterministic dispatcher timer stub. It requires no additional NuGet packages. A failed check exits with an exception and a nonzero status.

Checks cover draft preservation, deferred loading while an old model or model-list refresh is busy, loading the selected model once, automatic audition once ready, failure reporting, timeout, and cancellation. These are state and transaction checks; they do not load a real speech model, play audio, or verify acoustic quality and playback continuity.

Settings navigation checks also cover complete field coverage, category selection and draft preservation across refreshes, removal of appearance-specific categories, pending credentials, and inline choice selection boundaries (option count, label length, pagination and metadata changes). These checks do not instantiate WPF controls or replace visual layout and keyboard navigation checks.
