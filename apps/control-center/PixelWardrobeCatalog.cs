using System.Buffers.Binary;
using System.Collections.ObjectModel;
using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace AIFriendsControlCenter;

/// <summary>Loads installed pixel wardrobe manifests for appearances advertised by the native host.</summary>
internal static class PixelWardrobeCatalog
{
    #region Manifest contract

    private const int SupportedSchemaVersion = 2;
    private const int WalkFrameCount = 8;
    private static readonly Regex AppearanceIdPattern = new(
        @"^(?<theme>[a-z][a-z0-9_]*?)_pixel_(?<style>detailed|simple)_v[1-9][0-9]*$",
        RegexOptions.CultureInvariant);
    private static readonly string[] ExpressionIdArray =
    [
        "idle", "smile", "happy", "shy", "thinking", "surprised",
        "sad", "sleepy", "wink", "starry", "curious"
    ];
    private static readonly string[] DirectionIdArray =
    [
        "front", "front_right", "right", "back_right",
        "back", "back_left", "left", "front_left"
    ];

    #endregion

    #region Catalog loading

    /// <summary>Returns available packs and individual error entries without changing installed assets.</summary>
    /// <param name="characterRoot">Directory containing the installed Xiaomian appearance directories.</param>
    /// <param name="appearanceOptions">Native-host appearance IDs and their display labels.</param>
    public static IReadOnlyList<PixelWardrobePack> LoadPacks(
        string characterRoot,
        IReadOnlyList<TuningOptionMetadata> appearanceOptions)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(characterRoot);
        ArgumentNullException.ThrowIfNull(appearanceOptions);
        string characterRootPath = Path.GetFullPath(characterRoot);
        var packList = new List<PixelWardrobePack>();
        var appearanceIdSet = new HashSet<string>(StringComparer.Ordinal);
        foreach (TuningOptionMetadata option in appearanceOptions)
        {
            if (option is null || string.IsNullOrEmpty(option.Value)) continue;
            Match appearanceMatch = AppearanceIdPattern.Match(option.Value);
            if (!appearanceMatch.Success || !appearanceIdSet.Add(option.Value)) continue;
            string themeId = appearanceMatch.Groups["theme"].Value;
            string style = appearanceMatch.Groups["style"].Value;
            string label = string.IsNullOrWhiteSpace(option.Label) ? option.Value : option.Label;
            string themeLabel = label.Split(" · ", 2, StringSplitOptions.None)[0];
            string directoryPath = Path.Combine(characterRootPath, option.Value);
            try
            {
                packList.Add(LoadPack(option.Value, themeId, themeLabel, style, label, directoryPath));
            }
            catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException
                or JsonException or InvalidOperationException or ArgumentException or NotSupportedException)
            {
                Trace.TraceWarning("Pixel wardrobe pack could not be loaded. AppearanceId={0}; {1}",
                    option.Value, exception);
                packList.Add(new PixelWardrobePack(option.Value, themeId, themeLabel, style, label,
                    directoryPath, "素材缺失或损坏，暂时无法预览。",
                    new ReadOnlyDictionary<string, PixelWardrobeAsset>(new Dictionary<string, PixelWardrobeAsset>()),
                    new ReadOnlyDictionary<string, PixelWardrobeAsset>(new Dictionary<string, PixelWardrobeAsset>()),
                    [1024, 1536], [512, 1480]));
            }
        }

        return packList.AsReadOnly();
    }

    private static PixelWardrobePack LoadPack(
        string appearanceId,
        string themeId,
        string themeLabel,
        string style,
        string label,
        string directoryPath)
    {
        RejectReparsePoint(directoryPath);
        string manifestPath = Path.Combine(directoryPath, "manifest.json");
        RejectReparsePoint(manifestPath);
        using FileStream manifestStream = File.OpenRead(manifestPath);
        using JsonDocument manifestDocument = JsonDocument.Parse(manifestStream);
        JsonElement manifest = manifestDocument.RootElement;
        ValidateUniqueProperties(manifest);
        if (ReadInteger(manifest, "schema_version") != SupportedSchemaVersion
            || ReadString(manifest, "appearance_id") != appearanceId
            || ReadString(manifest, "theme") != themeId
            || ReadString(manifest, "style") != style)
            throw new InvalidDataException("The pixel wardrobe manifest identity is incompatible.");

        double[] canvasArray = ReadNumberArray(manifest, "canvas", 2);
        double[] anchorArray = ReadNumberArray(manifest, "anchor", 2);
        if (canvasArray.Any(dimension => dimension <= 0)
            || anchorArray[0] < 0 || anchorArray[0] > canvasArray[0]
            || anchorArray[1] < 0 || anchorArray[1] > canvasArray[1])
            throw new InvalidDataException("The pixel wardrobe canvas or anchor is invalid.");
        ValidateDeclaredIds(manifest, "authored_expressions", ExpressionIdArray);
        ValidateDeclaredIds(manifest, "directions", DirectionIdArray);
        int cycleMilliseconds = ReadInteger(manifest, "cycle_ms");
        if (cycleMilliseconds <= 0) throw new InvalidDataException("The walk cycle duration is invalid.");

        var expressionDictionary = new Dictionary<string, PixelWardrobeAsset>(StringComparer.Ordinal);
        var walkDictionary = new Dictionary<string, PixelWardrobeAsset>(StringComparer.Ordinal);
        foreach (JsonElement asset in ReadArray(manifest, "assets"))
        {
            string assetId = ReadString(asset, "id");
            string kind = ReadString(asset, "kind");
            Dictionary<string, PixelWardrobeAsset> assetDictionary;
            bool isWalk;
            if (kind == "expressions" && ExpressionIdArray.Contains(assetId, StringComparer.Ordinal))
            {
                assetDictionary = expressionDictionary;
                isWalk = false;
            }
            else if (kind == "walks" && DirectionIdArray.Contains(assetId, StringComparer.Ordinal))
            {
                assetDictionary = walkDictionary;
                isWalk = true;
            }
            else
            {
                throw new InvalidDataException("The manifest contains an unknown wardrobe asset.");
            }

            int[] sizeArray = ReadIntegerArray(asset, "size", 2);
            if (sizeArray.Any(dimension => dimension <= 0))
                throw new InvalidDataException("The image dimensions are invalid.");
            if (!isWalk && (sizeArray[0] != canvasArray[0] || sizeArray[1] != canvasArray[1]))
                throw new InvalidDataException("An expression does not match the logical canvas.");
            string filePath = ResolveAssetPath(directoryPath, ReadString(asset, "file"));
            ValidatePngDimensions(filePath, sizeArray);
            IReadOnlyList<PixelWardrobeFrame> frames = isWalk
                ? ReadFrames(asset, sizeArray, cycleMilliseconds)
                : Array.Empty<PixelWardrobeFrame>();
            if (!assetDictionary.TryAdd(assetId, new PixelWardrobeAsset(filePath, sizeArray, frames)))
                throw new InvalidDataException("The manifest contains a duplicate wardrobe asset.");
        }

        if (expressionDictionary.Count != ExpressionIdArray.Length || walkDictionary.Count != DirectionIdArray.Length)
            throw new InvalidDataException("The pixel wardrobe pack is incomplete.");
        return new PixelWardrobePack(appearanceId, themeId, themeLabel, style, label, directoryPath,
            string.Empty, new ReadOnlyDictionary<string, PixelWardrobeAsset>(expressionDictionary),
            new ReadOnlyDictionary<string, PixelWardrobeAsset>(walkDictionary), canvasArray, anchorArray);
    }

    #endregion

    #region Asset validation

    private static IReadOnlyList<PixelWardrobeFrame> ReadFrames(JsonElement asset, int[] sizeArray, int cycleMilliseconds)
    {
        var frameDictionary = new SortedDictionary<int, PixelWardrobeFrame>();
        long totalMilliseconds = 0;
        foreach (JsonElement frame in ReadArray(asset, "frames"))
        {
            int frameIndex = ReadInteger(frame, "index");
            int[] sourceRectArray = ReadIntegerArray(frame, "source_rect", 4);
            double[] destinationRectArray = ReadNumberArray(frame, "destination_rect", 4);
            int durationMilliseconds = ReadInteger(frame, "duration_ms");
            if (frameIndex < 0 || frameIndex >= WalkFrameCount || durationMilliseconds <= 0
                || sourceRectArray[0] < 0 || sourceRectArray[1] < 0
                || sourceRectArray[2] <= 0 || sourceRectArray[3] <= 0
                || (long)sourceRectArray[0] + sourceRectArray[2] > sizeArray[0]
                || (long)sourceRectArray[1] + sourceRectArray[3] > sizeArray[1]
                || destinationRectArray[2] <= 0 || destinationRectArray[3] <= 0
                || !double.IsFinite(destinationRectArray[0] + destinationRectArray[2])
                || !double.IsFinite(destinationRectArray[1] + destinationRectArray[3]))
                throw new InvalidDataException("A walk frame has invalid bounds or duration.");

            // Destinations may extend outside the logical canvas: this preserves the native foot alignment.
            if (!frameDictionary.TryAdd(frameIndex,
                new PixelWardrobeFrame(sourceRectArray, destinationRectArray, durationMilliseconds)))
                throw new InvalidDataException("The manifest contains a duplicate walk frame.");
            totalMilliseconds += durationMilliseconds;
        }

        if (frameDictionary.Count != WalkFrameCount || totalMilliseconds != cycleMilliseconds)
            throw new InvalidDataException("The walk animation is incomplete.");
        return Array.AsReadOnly(frameDictionary.Values.ToArray());
    }

    private static string ResolveAssetPath(string directoryPath, string relativePath)
    {
        if (Path.IsPathRooted(relativePath) || relativePath.Contains(':'))
            throw new InvalidDataException("The asset path must be relative to its pack.");
        string[] segmentArray = relativePath.Split(['/', '\\']);
        if (segmentArray.Any(segment => string.IsNullOrWhiteSpace(segment) || segment is "." or "..")
            || !string.Equals(Path.GetExtension(relativePath), ".png", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("The asset path is invalid.");
        string filePath = Path.GetFullPath(Path.Combine(directoryPath, Path.Combine(segmentArray)));
        string directoryPrefix = Path.TrimEndingDirectorySeparator(directoryPath) + Path.DirectorySeparatorChar;
        if (!filePath.StartsWith(directoryPrefix, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("The asset path escapes its pack.");
        string currentPath = directoryPath;
        foreach (string segment in segmentArray)
        {
            currentPath = Path.Combine(currentPath, segment);
            RejectReparsePoint(currentPath);
        }
        if (!File.Exists(filePath)) throw new FileNotFoundException("The wardrobe asset is missing.", filePath);
        return filePath;
    }

    private static void RejectReparsePoint(string path)
    {
        if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new InvalidDataException("Wardrobe files must remain inside their installed directory.");
    }

    private static void ValidatePngDimensions(string filePath, int[] sizeArray)
    {
        using FileStream imageStream = File.OpenRead(filePath);
        Span<byte> header = stackalloc byte[24];
        imageStream.ReadExactly(header);
        ReadOnlySpan<byte> signature = [137, 80, 78, 71, 13, 10, 26, 10];
        if (!header[..8].SequenceEqual(signature)
            || BinaryPrimitives.ReadUInt32BigEndian(header[8..12]) != 13
            || !header[12..16].SequenceEqual("IHDR"u8)
            || BinaryPrimitives.ReadInt32BigEndian(header[16..20]) != sizeArray[0]
            || BinaryPrimitives.ReadInt32BigEndian(header[20..24]) != sizeArray[1])
            throw new InvalidDataException("The wardrobe image header does not match its manifest.");
    }

    #endregion

    #region Manifest parsing

    private static void ValidateUniqueProperties(JsonElement element)
    {
        if (element.ValueKind == JsonValueKind.Object)
        {
            var propertyNameSet = new HashSet<string>(StringComparer.Ordinal);
            foreach (JsonProperty property in element.EnumerateObject())
            {
                if (!propertyNameSet.Add(property.Name))
                    throw new InvalidDataException("The manifest contains a duplicate property.");
                ValidateUniqueProperties(property.Value);
            }
        }
        else if (element.ValueKind == JsonValueKind.Array)
        {
            foreach (JsonElement child in element.EnumerateArray()) ValidateUniqueProperties(child);
        }
    }

    private static void ValidateDeclaredIds(JsonElement manifest, string propertyName, string[] expectedIdArray)
    {
        var declaredIdSet = new HashSet<string>(StringComparer.Ordinal);
        foreach (JsonElement value in ReadArray(manifest, propertyName))
        {
            if (value.ValueKind != JsonValueKind.String || !declaredIdSet.Add(value.GetString()!))
                throw new InvalidDataException("The manifest declares invalid or duplicate asset IDs.");
        }
        if (!declaredIdSet.SetEquals(expectedIdArray))
            throw new InvalidDataException("The manifest declares an incomplete asset set.");
    }

    private static JsonElement ReadProperty(JsonElement element, string propertyName)
    {
        if (element.ValueKind != JsonValueKind.Object || !element.TryGetProperty(propertyName, out JsonElement property))
            throw new InvalidDataException($"The manifest is missing {propertyName}.");
        return property;
    }

    private static JsonElement.ArrayEnumerator ReadArray(JsonElement element, string propertyName)
    {
        JsonElement property = ReadProperty(element, propertyName);
        if (property.ValueKind != JsonValueKind.Array)
            throw new InvalidDataException($"The manifest property {propertyName} must be an array.");
        return property.EnumerateArray();
    }

    private static string ReadString(JsonElement element, string propertyName)
    {
        JsonElement property = ReadProperty(element, propertyName);
        if (property.ValueKind != JsonValueKind.String || string.IsNullOrWhiteSpace(property.GetString()))
            throw new InvalidDataException($"The manifest property {propertyName} must be a string.");
        return property.GetString()!;
    }

    private static int ReadInteger(JsonElement element, string propertyName)
    {
        JsonElement property = ReadProperty(element, propertyName);
        if (property.ValueKind != JsonValueKind.Number || !property.TryGetInt32(out int value))
            throw new InvalidDataException($"The manifest property {propertyName} must be an integer.");
        return value;
    }

    private static int[] ReadIntegerArray(JsonElement element, string propertyName, int count)
    {
        JsonElement.ArrayEnumerator values = ReadArray(element, propertyName);
        var valueList = new List<int>();
        foreach (JsonElement value in values)
        {
            if (value.ValueKind != JsonValueKind.Number || !value.TryGetInt32(out int number))
                throw new InvalidDataException($"The manifest property {propertyName} contains an invalid integer.");
            valueList.Add(number);
        }
        if (valueList.Count != count) throw new InvalidDataException($"The manifest property {propertyName} has an invalid length.");
        return valueList.ToArray();
    }

    private static double[] ReadNumberArray(JsonElement element, string propertyName, int count)
    {
        JsonElement.ArrayEnumerator values = ReadArray(element, propertyName);
        var valueList = new List<double>();
        foreach (JsonElement value in values)
        {
            if (value.ValueKind != JsonValueKind.Number || !value.TryGetDouble(out double number) || !double.IsFinite(number))
                throw new InvalidDataException($"The manifest property {propertyName} contains an invalid number.");
            valueList.Add(number);
        }
        if (valueList.Count != count) throw new InvalidDataException($"The manifest property {propertyName} has an invalid length.");
        return valueList.ToArray();
    }

    #endregion
}

/// <summary>A native-advertised appearance and its validated local preview assets.</summary>
internal sealed record PixelWardrobePack(
    string AppearanceId,
    string ThemeId,
    string ThemeLabel,
    string Style,
    string Label,
    string DirectoryPath,
    string ErrorMessage,
    IReadOnlyDictionary<string, PixelWardrobeAsset> Expressions,
    IReadOnlyDictionary<string, PixelWardrobeAsset> Walks,
    double[] Canvas,
    double[] Anchor)
{
    /// <summary>Whether this pack has the complete expression and directional animation set.</summary>
    public bool IsAvailable => string.IsNullOrEmpty(ErrorMessage);
}

/// <summary>An absolute PNG path, pixel dimensions, and optional atlas frames.</summary>
internal sealed record PixelWardrobeAsset(string FilePath, int[] Size, IReadOnlyList<PixelWardrobeFrame> Frames);

/// <summary>One atlas crop and destination on the logical canvas, with its duration in milliseconds.</summary>
internal sealed record PixelWardrobeFrame(int[] SourceRect, double[] DestinationRect, int DurationMilliseconds);
