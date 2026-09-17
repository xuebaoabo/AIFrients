namespace AIFriendsPackageStudio.Core;

public enum PackageKind { FullInstaller, IncrementalUpdate }
public enum CheckSeverity { Success, Warning, Error }

public sealed class PackageSettings
{
    public string ProjectRoot { get; set; } = "";
    public string ProductVersion { get; set; } = "";
    public string OutputDirectory { get; set; } = "";
    public PackageKind PackageKind { get; set; }
    public string BaseManifestPath { get; set; } = "";
    public string PythonRoot { get; set; } = "";
    public string SitePackages { get; set; } = "";
    public string BenchmarkDirectory { get; set; } = "";
    public string VoiceWav { get; set; } = "";
    public string BenchmarkLicensePath { get; set; } = "";
    public string VoiceLicensePath { get; set; } = "";
    public PackageSettings Clone() => (PackageSettings)MemberwiseClone();
}

public sealed record PreflightCheck(string Name, string Message, CheckSeverity Severity);
public sealed record PreflightReport(IReadOnlyList<PreflightCheck> Checks)
{
    public bool CanProceed => Checks.All(check => check.Severity != CheckSeverity.Error);
}
public sealed record ProcessOutput(string Text, bool IsError = false);
public sealed record BuildEvent(string Message, double? Progress = null, string Stage = "", bool IsError = false);
public sealed record BuildResult(
    string? ArtifactPath, string? ManifestPath, string LogPath, string Version,
    PackageKind PackageKind, string? Sha256, DateTimeOffset StartedAt, DateTimeOffset CompletedAt,
    string? BaseVersion = null, string? ReleaseManifestPath = null);
