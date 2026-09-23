using System.Text.Json;
using System.Text.Json.Serialization;

namespace AIFriendsControlCenter;

/// <summary>Describes a native-owned tuning form; this is presentation metadata, not runtime configuration.</summary>
internal sealed class TuningSnapshot
{
    [JsonPropertyName("page")]
    public string Page { get; init; } = string.Empty;

    [JsonPropertyName("title")]
    public string Title { get; init; } = string.Empty;

    [JsonPropertyName("description")]
    public string Description { get; init; } = string.Empty;

    [JsonPropertyName("status")]
    public string Status { get; init; } = string.Empty;

    [JsonPropertyName("modelsLoading")]
    public bool IsLoadingModels { get; init; }

    [JsonPropertyName("voicePreviewRunning")]
    public bool IsVoicePreviewRunning { get; init; }

    [JsonPropertyName("resetDrafts")]
    public bool ShouldResetDrafts { get; init; }

    [JsonPropertyName("resetScope")]
    public string ResetScope { get; init; } = string.Empty;

    [JsonPropertyName("canSave")]
    public bool CanSave { get; init; } = true;

    [JsonPropertyName("groups")]
    public List<TuningGroupMetadata> Groups { get; init; } = [];

    [JsonPropertyName("actions")]
    public List<TuningActionMetadata> Actions { get; init; } = [];
}

internal sealed class TuningGroupMetadata
{
    [JsonPropertyName("id")]
    public string Id { get; init; } = string.Empty;

    [JsonPropertyName("title")]
    public string Title { get; init; } = string.Empty;

    [JsonPropertyName("description")]
    public string Description { get; init; } = string.Empty;

    [JsonPropertyName("fields")]
    public List<TuningFieldMetadata> Fields { get; init; } = [];
}

internal sealed class TuningFieldMetadata
{
    [JsonPropertyName("key")]
    public string Key { get; init; } = string.Empty;

    [JsonPropertyName("label")]
    public string Label { get; init; } = string.Empty;

    [JsonPropertyName("description")]
    public string Description { get; init; } = string.Empty;

    [JsonPropertyName("kind")]
    public string Kind { get; init; } = string.Empty;

    [JsonPropertyName("value")]
    public JsonElement Value { get; init; }

    [JsonPropertyName("min"), JsonNumberHandling(JsonNumberHandling.AllowReadingFromString)]
    public double? Minimum { get; init; }

    [JsonPropertyName("max"), JsonNumberHandling(JsonNumberHandling.AllowReadingFromString)]
    public double? Maximum { get; init; }

    [JsonPropertyName("step"), JsonNumberHandling(JsonNumberHandling.AllowReadingFromString)]
    public double? Step { get; init; }

    [JsonPropertyName("options")]
    public List<TuningOptionMetadata> Options { get; init; } = [];

    [JsonPropertyName("optionsOffset")]
    public int OptionsOffset { get; init; }

    [JsonPropertyName("nextOptionsOffset")]
    public int? NextOptionsOffset { get; init; }

    [JsonPropertyName("liveApply")]
    public bool CanLiveApply { get; init; }

    [JsonPropertyName("enabled")]
    public bool IsEnabled { get; init; } = true;

    [JsonPropertyName("hasValue")]
    public bool HasValue { get; init; }

    [JsonPropertyName("slider")]
    public bool HasSlider { get; init; }

    [JsonPropertyName("maxLength")]
    public int MaximumLength { get; init; }

    [JsonPropertyName("exactInteger")]
    public bool IsExactInteger { get; init; }
}

internal sealed record TuningOptionMetadata(
    [property: JsonPropertyName("value")] string Value,
    [property: JsonPropertyName("label")] string Label);

internal sealed record TuningActionMetadata
{
    [JsonPropertyName("id")]
    public string Id { get; init; } = string.Empty;

    [JsonPropertyName("category")]
    public string Category { get; init; } = string.Empty;

    [JsonPropertyName("label")]
    public string Label { get; init; } = string.Empty;

    [JsonPropertyName("description")]
    public string Description { get; init; } = string.Empty;

    [JsonPropertyName("enabled")]
    public bool IsEnabled { get; init; } = true;

    [JsonPropertyName("requiresConfirmation")]
    public bool RequiresConfirmation { get; init; }
}
