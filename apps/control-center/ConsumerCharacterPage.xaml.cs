using System.Collections.Specialized;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Imaging;

namespace AIFriendsControlCenter;

/// <summary>Lets users choose installed outfits and scenes through the shared settings draft.</summary>
public partial class ConsumerCharacterPage : UserControl
{
    #region Catalog lifecycle

    private readonly TuningViewModel _viewModel;
    private ConsumerCharacterChoice[] _appearanceChoiceArray = [];
    private ConsumerCharacterChoice[] _sceneChoiceArray = [];
    private TuningFieldViewModel? _sceneField;
    private CancellationTokenSource? _catalogCancellation;
    private string? _catalogSignature;
    private bool _isSubscribed;

    internal ConsumerCharacterPage(TuningViewModel viewModel)
    {
        InitializeComponent();
        _viewModel = viewModel;
        DataContext = viewModel;
    }

    private async void OnLoaded(object sender, RoutedEventArgs e)
    {
        if (_isSubscribed) return;
        _isSubscribed = true;
        _viewModel.PropertyChanged += OnViewModelChanged;
        if (_viewModel.Settings is SettingsSession settings) settings.PropertyChanged += OnSettingsChanged;
        UpdateSceneField();
        await RefreshCatalogAsync();
    }

    private void OnUnloaded(object sender, RoutedEventArgs e)
    {
        _isSubscribed = false;
        _catalogCancellation?.Cancel();
        _viewModel.PropertyChanged -= OnViewModelChanged;
        if (_viewModel.Settings is SettingsSession settings) settings.PropertyChanged -= OnSettingsChanged;
        UnsubscribeSceneField();
        _catalogSignature = null;
    }

    private async void OnViewModelChanged(object? sender, PropertyChangedEventArgs e)
    {
        UpdateSceneField();
        await RefreshCatalogAsync();
        RefreshSelection();
    }

    private void OnSettingsChanged(object? sender, PropertyChangedEventArgs e) => RefreshSelection();

    private void UpdateSceneField()
    {
        TuningFieldViewModel? sceneField = _viewModel.Groups.SelectMany(group => group.Fields)
            .FirstOrDefault(field => field.Key == "desktop.sceneId");
        if (ReferenceEquals(sceneField, _sceneField)) return;
        UnsubscribeSceneField();
        _sceneField = sceneField;
        if (_sceneField is null) return;
        _sceneField.PropertyChanged += OnSceneFieldChanged;
        _sceneField.Options.CollectionChanged += OnSceneOptionsChanged;
        _catalogSignature = null;
    }

    private void UnsubscribeSceneField()
    {
        if (_sceneField is null) return;
        _sceneField.PropertyChanged -= OnSceneFieldChanged;
        _sceneField.Options.CollectionChanged -= OnSceneOptionsChanged;
        _sceneField = null;
    }

    private void OnSceneFieldChanged(object? sender, PropertyChangedEventArgs e) => RefreshSelection();

    private async void OnSceneOptionsChanged(object? sender, NotifyCollectionChangedEventArgs e) => await RefreshCatalogAsync();

    private async Task RefreshCatalogAsync()
    {
        if (!_isSubscribed) return;
        TuningOptionMetadata[] appearanceOptionArray = _viewModel.CharacterAppearanceOptions.Where(IsFinishedChoice).ToArray();
        TuningOptionMetadata[] sceneOptionArray = _sceneField?.Options.Where(IsFinishedChoice).ToArray() ?? [];
        string signature = string.Join('\n', appearanceOptionArray.Concat(sceneOptionArray)
            .Select(option => option.Value + "|" + option.Label));
        if (signature == _catalogSignature)
        {
            RefreshSelection();
            return;
        }

        _catalogSignature = signature;
        _catalogCancellation?.Cancel();
        using var cancellation = new CancellationTokenSource();
        _catalogCancellation = cancellation;
        try
        {
            // The existing catalog and WPF decoder are synchronous. Load their local files away from the UI thread.
            (ConsumerCharacterChoice[] appearances, ConsumerCharacterChoice[] scenes) = await Task.Run(
                () => LoadChoices(appearanceOptionArray, sceneOptionArray, cancellation.Token), cancellation.Token);
            if (cancellation.IsCancellationRequested || !_isSubscribed) return;
            _appearanceChoiceArray = appearances;
            _sceneChoiceArray = scenes;
            AppearanceChoices.ItemsSource = appearances;
            SceneChoices.ItemsSource = scenes;
            AppearanceEmpty.Text = "当前还没有可选衣服。";
            AppearanceEmpty.Visibility = appearances.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
            SceneEmpty.Text = "当前还没有可选场景。";
            SceneEmpty.Visibility = scenes.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
            RefreshSelection();
        }
        catch (OperationCanceledException) when (cancellation.IsCancellationRequested) { }
        catch (Exception exception)
        {
            Trace.TraceWarning("Consumer character catalog could not be opened: {0}", exception.GetType().Name);
            if (cancellation.IsCancellationRequested || !_isSubscribed) return;
            _catalogSignature = null;
            AppearanceEmpty.Text = SceneEmpty.Text = "内容暂时无法打开，请重新进入此页面。";
            AppearanceEmpty.Visibility = SceneEmpty.Visibility = Visibility.Visible;
        }
        finally
        {
            if (ReferenceEquals(_catalogCancellation, cancellation)) _catalogCancellation = null;
        }
    }

    #endregion

    #region Content selection

    private void RefreshSelection()
    {
        string appearanceId = _viewModel.SelectedCharacterAppearanceId;
        string sceneId = _sceneField?.TextValue ?? string.Empty;
        string? appearanceLabel = _viewModel.CharacterAppearanceOptions.FirstOrDefault(option => option.Value == appearanceId)?.Label;
        string? sceneLabel = _sceneField?.Options.FirstOrDefault(option => option.Value == sceneId)?.Label;
        AppearanceSummary.Text = appearanceLabel is null ? "选择小棉的衣服" : $"当前穿着 · {appearanceLabel}";
        SceneSummary.Text = sceneLabel is null ? "选择陪伴场景" : $"当前场景 · {sceneLabel}";
        ExpressionSummary.Text = _viewModel.Actions.Any(action => action.Id == "emotion.open")
            ? "11 张原表情与 17 种组合心情。标注“组合”的选项复用基础表情；符号关闭或隐藏时，部分心情会显示相同脸部图。"
            : _viewModel.CharacterExtraActions.Any(action => action.Category == "effect")
                ? "选择表情，再搭配可用的情绪符号。恢复后继续自动陪伴。"
                : "选择表情，点击应用。当前外观没有独立情绪符号，恢复后继续自动陪伴。";
        foreach (ConsumerCharacterChoice choice in _appearanceChoiceArray)
            choice.UpdateSelection(choice.Value == appearanceId, _viewModel.CanSelectCharacterAppearance);
        bool canSelectScene = _viewModel.CanEdit && _viewModel.Settings?.CanEdit != false && _sceneField?.IsEnabled == true;
        foreach (ConsumerCharacterChoice choice in _sceneChoiceArray)
            choice.UpdateSelection(choice.Value == sceneId, canSelectScene);
    }

    private void OnAppearanceClick(object sender, RoutedEventArgs e)
    {
        if (sender is Button { DataContext: ConsumerCharacterChoice { CanChoose: true } choice })
            _viewModel.TrySelectCharacterAppearance(choice.Value);
        RefreshSelection();
    }

    private void OnSceneClick(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { DataContext: ConsumerCharacterChoice { CanChoose: true } choice }
            || !_viewModel.CanEdit || _viewModel.Settings?.CanEdit == false || _sceneField?.IsEnabled != true
            || !_sceneField.Options.Any(option => option.Value == choice.Value)) return;
        _sceneField.TextValue = choice.Value;
        RefreshSelection();
    }

    private async void OnExpressionClick(object sender, RoutedEventArgs e) =>
        await InvokeDisplayActionAsync(_viewModel.SelectedExpression);

    private async void OnExtraClick(object sender, RoutedEventArgs e) =>
        await InvokeDisplayActionAsync(_viewModel.SelectedCharacterExtra);

    private async void OnResumeExpressionClick(object sender, RoutedEventArgs e) =>
        await InvokeDisplayActionAsync("resume");

    private async Task InvokeDisplayActionAsync(string id)
    {
        if (!_viewModel.CanEdit || _viewModel.Settings?.CanEdit == false) return;
        TuningActionMetadata? action = _viewModel.Actions.FirstOrDefault(action => action.Id == id && action.IsEnabled);
        if (action is not null) await _viewModel.InvokeActionAsync(action);
    }

    private async void OnCharacterSceneClick(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { DataContext: TuningActionMetadata { IsEnabled: true } action }
            || !_viewModel.CanEdit || _viewModel.Settings?.CanEdit == false
            || !_viewModel.CharacterSceneActions.Contains(action)) return;
        await _viewModel.InvokeActionAsync(action);
    }

    private async void OnCompanionStateClick(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { DataContext: TuningActionMetadata { IsEnabled: true } action }
            || !_viewModel.CanEdit || _viewModel.Settings?.CanEdit == false
            || !_viewModel.CompanionStateActions.Contains(action)) return;
        await _viewModel.InvokeActionAsync(action);
    }

    private static bool IsFinishedChoice(TuningOptionMetadata option) => option.Value != "walk_3d_trial_v1"
        && !option.Label.Contains("小样", StringComparison.Ordinal)
        && !option.Label.Contains("初版", StringComparison.Ordinal)
        && !option.Label.Contains("试验", StringComparison.Ordinal)
        && !option.Label.Contains("实验", StringComparison.Ordinal);

    #endregion

    #region Installed previews

    private static (ConsumerCharacterChoice[] Appearances, ConsumerCharacterChoice[] Scenes) LoadChoices(
        TuningOptionMetadata[] appearanceOptionArray,
        TuningOptionMetadata[] sceneOptionArray,
        CancellationToken cancellationToken)
    {
        string assetsRoot = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "assets"));
        string characterRoot = Path.Combine(assetsRoot, "characters", "xiaomian");
        IReadOnlyList<PixelWardrobePack> pixelPacks = PixelWardrobeCatalog.LoadPacks(characterRoot, appearanceOptionArray);
        var appearanceList = new List<ConsumerCharacterChoice>();
        foreach (TuningOptionMetadata option in appearanceOptionArray)
        {
            cancellationToken.ThrowIfCancellationRequested();
            PixelWardrobePack? pixelPack = pixelPacks.FirstOrDefault(pack => pack.AppearanceId == option.Value);
            string? previewPath = pixelPack is { IsAvailable: true }
                ? pixelPack.Expressions.GetValueOrDefault("idle")?.FilePath
                : ResolveAppearancePreview(characterRoot, option.Value);
            BitmapSource? preview = pixelPack is { IsAvailable: false } ? null : LoadPreview(previewPath);
            appearanceList.Add(new ConsumerCharacterChoice(option.Value, option.Label, preview));
        }
        var sceneList = new List<ConsumerCharacterChoice>();
        foreach (TuningOptionMetadata option in sceneOptionArray)
        {
            cancellationToken.ThrowIfCancellationRequested();
            string sceneFolder = option.Value == "static" ? "companion_space_v1" : option.Value;
            string? sceneDirectory = IsAssetId(sceneFolder) ? Path.Combine(assetsRoot, "scenes", sceneFolder) : null;
            string? previewPath = sceneDirectory is null ? null
                : Path.Combine(sceneDirectory, option.Value == "static" ? "background.png" : "poster.png");
            sceneList.Add(new ConsumerCharacterChoice(option.Value, option.Label, LoadPreview(previewPath))
            {
                HasRequiredAssets = sceneDirectory is not null && HasSceneAssets(sceneDirectory, option.Value)
            });
        }
        return (appearanceList.ToArray(), sceneList.ToArray());
    }

    private static string? ResolveAppearancePreview(string characterRoot, string appearanceId)
    {
        if (!IsAssetId(appearanceId)) return null;
        return appearanceId == "chibi_v1" || appearanceId.Contains("_pixel_", StringComparison.Ordinal)
            ? Path.Combine(characterRoot, appearanceId, "idle.png")
            : Path.Combine(characterRoot, "character_pack_v03", appearanceId, "idle.png");
    }

    private static bool IsAssetId(string value) => value.Length > 0
        && value.All(character => char.IsAsciiLetterOrDigit(character) || character == '_');

    private static bool HasSceneAssets(string sceneDirectory, string sceneId)
    {
        try
        {
            if (sceneId == "static")
                return HasLocalSceneFile(sceneDirectory, "background.png", ".png");

            using FileStream stream = File.OpenRead(Path.Combine(sceneDirectory, "manifest.json"));
            using JsonDocument document = JsonDocument.Parse(stream);
            JsonElement manifest = document.RootElement;
            if (manifest.GetProperty("schema_version").GetInt32() != 1
                || manifest.GetProperty("scene_id").GetString() != sceneId
                || !HasLocalSceneFile(sceneDirectory, manifest.GetProperty("poster").GetString(), ".png")
                || !HasLocalSceneFile(sceneDirectory, manifest.GetProperty("avatar").GetString(), ".png")) return false;
            JsonElement clips = manifest.GetProperty("clips");
            if (clips.ValueKind != JsonValueKind.Array || clips.GetArrayLength() == 0) return false;
            foreach (JsonElement clip in clips.EnumerateArray())
            {
                if (!HasLocalSceneFile(sceneDirectory, clip.GetProperty("file").GetString(), ".mp4")) return false;
            }
            return true;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException
            or InvalidOperationException or KeyNotFoundException or FormatException or ArgumentException or NotSupportedException)
        {
            Trace.TraceWarning("Consumer scene assets could not be verified ({0}): {1}", sceneId, exception.GetType().Name);
            return false;
        }
    }

    private static bool HasLocalSceneFile(string sceneDirectory, string? relativePath, string extension)
    {
        if (string.IsNullOrWhiteSpace(relativePath) || Path.IsPathRooted(relativePath) || relativePath.Contains(':')
            || !string.Equals(Path.GetExtension(relativePath), extension, StringComparison.OrdinalIgnoreCase)) return false;
        string[] segmentArray = relativePath.Split(['/', '\\']);
        if (segmentArray.Any(segment => string.IsNullOrWhiteSpace(segment) || segment is "." or "..")) return false;
        var file = new FileInfo(Path.Combine(sceneDirectory, Path.Combine(segmentArray)));
        return file.Exists && file.Length > 0;
    }

    private static BitmapSource? LoadPreview(string? previewPath)
    {
        if (previewPath is null || !File.Exists(previewPath)) return null;
        try
        {
            using FileStream stream = File.OpenRead(previewPath);
            var bitmap = new BitmapImage();
            bitmap.BeginInit();
            bitmap.CacheOption = BitmapCacheOption.OnLoad;
            bitmap.DecodePixelHeight = 320;
            bitmap.StreamSource = stream;
            bitmap.EndInit();
            bitmap.Freeze();
            return bitmap;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or NotSupportedException or FileFormatException
            or ArgumentException or InvalidOperationException or System.Runtime.InteropServices.COMException)
        {
            Trace.TraceWarning("Consumer character preview could not be decoded: {0}", exception.GetType().Name);
            return null;
        }
    }

    #endregion
}

/// <summary>A native-advertised content choice with a local still preview and explicit selection state.</summary>
internal sealed class ConsumerCharacterChoice(string value, string label, BitmapSource? preview) : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;
    public string Value { get; } = value;
    public string Label { get; } = label;
    public BitmapSource? Preview { get; } = preview;
    public bool HasRequiredAssets { get; init; } = true;
    public bool IsAvailable => Preview is not null && HasRequiredAssets;
    public bool IsSelected { get; private set; }
    public bool CanChoose { get; private set; }
    public string ChoiceStatus => (IsSelected, IsAvailable) switch
    {
        (_, false) => "内容暂不可用",
        (true, true) => "已选择",
        _ => "选择这款"
    };

    /// <summary>Updates presentation only; user clicks own all changes to the shared settings draft.</summary>
    public void UpdateSelection(bool isSelected, bool canEdit)
    {
        bool canChoose = canEdit && IsAvailable;
        if (IsSelected == isSelected && CanChoose == canChoose) return;
        IsSelected = isSelected;
        CanChoose = canChoose;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(null));
    }
}
