using System.Text.Json;
using System.Text.Json.Serialization;

namespace AIFriendsPackageStudio.Core;

public sealed class SettingsStore
{
    internal static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNameCaseInsensitive = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        Converters = { new JsonStringEnumConverter() }
    };

    public string StorageDirectory { get; }
    public SettingsStore() : this(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "AIFriendsPackageStudio")) { }
    internal SettingsStore(string storageDirectory) => StorageDirectory = Path.GetFullPath(storageDirectory);

    public PackageSettings Load()
    {
        var path = Path.Combine(StorageDirectory, "settings.json");
        try { return File.Exists(path) ? JsonSerializer.Deserialize<PackageSettings>(File.ReadAllText(path), JsonOptions) ?? new() : new(); }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException) { return new(); }
    }

    public void Save(PackageSettings settings)
    {
        FileSafety.AssertNoReparsePoints(StorageDirectory);
        Directory.CreateDirectory(StorageDirectory);
        var path = Path.Combine(StorageDirectory, "settings.json");
        var temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            FileSafety.WriteDurable(temporary, JsonSerializer.SerializeToUtf8Bytes(settings, JsonOptions));
            File.Move(temporary, path, true);
        }
        finally { FileSafety.DeleteTemporary(temporary); }
    }
}
