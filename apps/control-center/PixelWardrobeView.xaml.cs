using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace AIFriendsControlCenter;

/// <summary>Compares installed pixel outfits locally and stages explicit choices in the shared settings draft.</summary>
public partial class PixelWardrobeView : UserControl
{
    #region Preview state and lifecycle

    private static readonly TuningOptionMetadata[] ExpressionOptionArray =
    [
        new("idle", "自然"), new("smile", "微笑"), new("happy", "开心"), new("shy", "害羞"),
        new("thinking", "思考"), new("surprised", "惊讶"), new("sad", "难过"), new("sleepy", "困倦"),
        new("wink", "俏皮眨眼"), new("starry", "期待星星眼"), new("curious", "疑惑")
    ];
    private static readonly TuningOptionMetadata[] DirectionOptionArray =
    [
        new("", "静止"), new("front", "↓ 前方"), new("front_right", "↘ 右前方"), new("right", "→ 右侧"),
        new("back_right", "↗ 右后方"), new("back", "↑ 后方"), new("back_left", "↖ 左后方"),
        new("left", "← 左侧"), new("front_left", "↙ 左前方")
    ];
    private readonly DispatcherTimer _animationTimer = new() { Interval = TimeSpan.FromMilliseconds(33) };
    private readonly Stopwatch _playbackClock = new();
    private readonly Dictionary<string, BitmapSource> _bitmapDictionary = new(StringComparer.OrdinalIgnoreCase);
    private readonly HashSet<string> _failedPackIdSet = new(StringComparer.Ordinal);
    private IReadOnlyList<PixelWardrobePack> _packs = [];
    private TuningViewModel? _viewModel;
    private Window? _ownerWindow;
    private CancellationTokenSource? _loadCancellation;
    private bool _isUpdatingControls = true;
    private int _frameIndex;
    private double _playbackOffsetMilliseconds;
    private string _catalogSignature = string.Empty;

    /// <summary>Creates the local preview controls; installed assets are loaded when the page becomes visible.</summary>
    public PixelWardrobeView()
    {
        InitializeComponent();
        ExpressionPicker.ItemsSource = ExpressionOptionArray;
        ExpressionPicker.SelectedIndex = 0;
        DirectionPicker.ItemsSource = DirectionOptionArray;
        DirectionPicker.SelectedIndex = 0;
        BackgroundPicker.SelectedIndex = 0;
        _animationTimer.Tick += OnAnimationTick;
        IsVisibleChanged += (_, _) => { if (!IsVisible) PausePlayback(); };
        _isUpdatingControls = false;
    }

    private string SelectedDirection => DirectionPicker.SelectedValue as string ?? string.Empty;

    private async void OnLoaded(object sender, RoutedEventArgs e)
    {
        if (DataContext is not TuningViewModel viewModel) return;
        _viewModel = viewModel;
        _ownerWindow = Window.GetWindow(this);
        if (_ownerWindow is not null) _ownerWindow.StateChanged += OnWindowStateChanged;
        _viewModel.PropertyChanged += OnViewModelChanged;
        if (_viewModel.Settings is SettingsSession settings) settings.PropertyChanged += OnSettingsChanged;
        await LoadCatalogAsync();
    }

    private void OnUnloaded(object sender, RoutedEventArgs e)
    {
        PausePlayback();
        _loadCancellation?.Cancel();
        if (_viewModel is not null)
        {
            _viewModel.PropertyChanged -= OnViewModelChanged;
            if (_viewModel.Settings is SettingsSession settings) settings.PropertyChanged -= OnSettingsChanged;
        }
        _viewModel = null;
        if (_ownerWindow is not null) _ownerWindow.StateChanged -= OnWindowStateChanged;
        _ownerWindow = null;
        _bitmapDictionary.Clear();
        DetailedPreview.ClearFrame();
        SimplePreview.ClearFrame();
    }

    private async Task LoadCatalogAsync()
    {
        if (_viewModel is null) return;
        TuningOptionMetadata[] optionArray = _viewModel.CharacterAppearanceOptions.ToArray();
        string signature = string.Join('\n', optionArray.Select(option => option.Value + "|" + option.Label));
        _loadCancellation?.Cancel();
        if (_catalogSignature == signature && _packs.Count != 0 && _packs.All(pack => pack.IsAvailable))
        {
            RenderPreviews();
            return;
        }

        using var cancellation = new CancellationTokenSource();
        _loadCancellation = cancellation;
        PausePlayback();
        WardrobeStatus.Text = "正在打开小棉的衣橱…";
        try
        {
            // The deployed control center is a sibling of assets. Never depend on the development preview server.
            string characterRoot = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "assets", "characters", "xiaomian"));
            IReadOnlyList<PixelWardrobePack> packs = await Task.Run(
                () => PixelWardrobeCatalog.LoadPacks(characterRoot, optionArray), cancellation.Token);
            if (cancellation.IsCancellationRequested || !IsLoaded || _viewModel is null) return;
            string? themeId = ThemePicker.SelectedValue as string
                ?? packs.FirstOrDefault(pack => pack.AppearanceId == _viewModel.SelectedCharacterAppearanceId)?.ThemeId;
            _packs = packs;
            _catalogSignature = signature;
            _bitmapDictionary.Clear();
            _failedPackIdSet.Clear();
            _isUpdatingControls = true;
            try
            {
                ThemePicker.ItemsSource = packs.GroupBy(pack => pack.ThemeId)
                    .Select(group => new TuningOptionMetadata(group.Key, group.First().ThemeLabel)).ToArray();
                ThemePicker.SelectedValue = themeId;
                if (ThemePicker.SelectedIndex < 0) ThemePicker.SelectedIndex = 0;
            }
            finally { _isUpdatingControls = false; }
            WardrobeStatus.Text = packs.Count == 0 ? "当前没有可预览的像素套装。仍可在外观分区选择其他角色。"
                : "浏览只改变这里的预览。穿上后可在底部保存或撤销更改。";
            RenderPreviews();
        }
        catch (OperationCanceledException) when (cancellation.IsCancellationRequested) { }
        catch (Exception exception)
        {
            Trace.TraceWarning("Pixel wardrobe catalog could not be loaded: {0}", exception.GetType().Name);
            if (IsLoaded && !cancellation.IsCancellationRequested)
            {
                WardrobeStatus.Text = "衣橱暂时无法打开，请重新进入此分区。其他设置仍可使用。";
                ApplyDetailedButton.IsEnabled = ApplySimpleButton.IsEnabled = false;
            }
        }
        finally
        {
            if (ReferenceEquals(_loadCancellation, cancellation)) _loadCancellation = null;
        }
    }

    private async void OnViewModelChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(TuningViewModel.CharacterAppearanceOptions)) await LoadCatalogAsync();
        if (!IsLoaded) return;
        RefreshApplyButtons();
        if (_viewModel is { HasFailure: true }) WardrobeStatus.Text = _viewModel.FailureMessage;
    }

    private void OnSettingsChanged(object? sender, PropertyChangedEventArgs e) => RefreshApplyButtons();

    private void OnWindowStateChanged(object? sender, EventArgs e)
    {
        if (_ownerWindow?.WindowState == WindowState.Minimized) PausePlayback();
    }

    #endregion

    #region Local browsing and playback

    private void OnThemeChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_isUpdatingControls) return;
        _isUpdatingControls = true;
        ExpressionPicker.SelectedIndex = DirectionPicker.SelectedIndex = 0;
        _isUpdatingControls = false;
        ResetPreview();
    }

    private void OnExpressionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_isUpdatingControls) return;
        _isUpdatingControls = true;
        DirectionPicker.SelectedIndex = 0;
        _isUpdatingControls = false;
        ResetPreview();
    }

    private void OnDirectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!_isUpdatingControls) ResetPreview();
    }

    private void ResetPreview()
    {
        PausePlayback();
        _frameIndex = 0;
        _bitmapDictionary.Clear();
        RenderPreviews();
    }

    private void OnBackgroundChanged(object sender, SelectionChangedEventArgs e)
    {
        if (DetailedStage is null || SimpleStage is null) return;
        Brush background = BackgroundPicker.SelectedIndex switch
        {
            1 => Brushes.White,
            2 => new SolidColorBrush(Color.FromRgb(48, 43, 42)),
            _ => (Brush)FindResource("CheckerBrush")
        };
        DetailedStage.Background = SimpleStage.Background = background;
    }

    private void OnPlayClick(object sender, RoutedEventArgs e)
    {
        if (_animationTimer.IsEnabled) { PausePlayback(); return; }
        PixelWardrobeAsset? walk = FindTimingWalk();
        if (walk is null) return;
        _playbackOffsetMilliseconds = walk.Frames.Take(_frameIndex).Sum(frame => frame.DurationMilliseconds);
        _playbackClock.Restart();
        _animationTimer.Start();
        PlayButton.Content = "暂停";
    }

    private void PausePlayback()
    {
        _animationTimer.Stop();
        _playbackClock.Stop();
        PlayButton.Content = "播放";
    }

    private void OnAnimationTick(object? sender, EventArgs e)
    {
        PixelWardrobeAsset? walk = FindTimingWalk();
        if (walk is null) { PausePlayback(); return; }
        double remaining = (_playbackClock.Elapsed.TotalMilliseconds + _playbackOffsetMilliseconds)
            % walk.Frames.Sum(frame => frame.DurationMilliseconds);
        int index = 0;
        while (index < walk.Frames.Count - 1 && remaining >= walk.Frames[index].DurationMilliseconds)
            remaining -= walk.Frames[index++].DurationMilliseconds;
        if (index == _frameIndex) return;
        _frameIndex = index;
        RenderPreviews();
    }

    private void OnFrameChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (_isUpdatingControls) return;
        PausePlayback();
        _frameIndex = (int)Math.Round(e.NewValue);
        RenderPreviews();
    }

    private PixelWardrobePack? FindPack(string style) => _packs.FirstOrDefault(pack =>
        pack.ThemeId == ThemePicker.SelectedValue as string && pack.Style == style);

    private PixelWardrobeAsset? FindTimingWalk() => _packs.FirstOrDefault(pack => pack.IsAvailable
        && pack.ThemeId == ThemePicker.SelectedValue as string && !_failedPackIdSet.Contains(pack.AppearanceId))
        ?.Walks.GetValueOrDefault(SelectedDirection);

    #endregion

    #region Rendering and explicit outfit selection

    private void RenderPreviews()
    {
        RenderCard(FindPack("detailed"), DetailedPreview, DetailedError);
        RenderCard(FindPack("simple"), SimplePreview, SimpleError);
        bool hasWalk = FindTimingWalk() is not null;
        PlayButton.IsEnabled = FrameSlider.IsEnabled = hasWalk;
        _isUpdatingControls = true;
        FrameSlider.Value = _frameIndex;
        _isUpdatingControls = false;
        FrameLabel.Text = SelectedDirection.Length == 0 ? "静止" : $"帧 {_frameIndex + 1} / 8";
        RefreshApplyButtons();
    }

    private void RenderCard(PixelWardrobePack? pack, PixelWardrobeSprite preview, TextBlock errorLabel)
    {
        preview.ClearFrame();
        errorLabel.Visibility = Visibility.Collapsed;
        string? error = pack?.ErrorMessage;
        if (pack is null) error = "这一画风的套装暂不可用。";
        if (!string.IsNullOrEmpty(error))
        {
            errorLabel.Text = error;
            errorLabel.Visibility = Visibility.Visible;
            return;
        }
        if (pack is null) return;
        try
        {
            PixelWardrobeAsset asset = SelectedDirection.Length == 0
                ? pack.Expressions[(string)ExpressionPicker.SelectedValue]
                : pack.Walks[SelectedDirection];
            if (!_bitmapDictionary.TryGetValue(asset.FilePath, out BitmapSource? bitmap))
            {
                using FileStream stream = File.OpenRead(asset.FilePath);
                var image = new BitmapImage();
                image.BeginInit();
                image.CacheOption = BitmapCacheOption.OnLoad;
                image.StreamSource = stream;
                image.EndInit();
                if (image.PixelWidth != asset.Size[0] || image.PixelHeight != asset.Size[1])
                    throw new InvalidDataException("Installed sprite dimensions changed.");
                image.Freeze();
                bitmap = image;
                _bitmapDictionary.Add(asset.FilePath, bitmap);
            }
            preview.ShowFrame(bitmap, pack, SelectedDirection.Length == 0 ? null : asset.Frames[_frameIndex]);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or NotSupportedException
            or InvalidDataException or FileFormatException or System.Runtime.InteropServices.COMException
            or ArgumentException or InvalidOperationException)
        {
            if (_failedPackIdSet.Add(pack.AppearanceId))
                Trace.TraceWarning("Pixel wardrobe image could not be decoded ({0}): {1}", pack.AppearanceId, exception.GetType().Name);
            errorLabel.Text = "这套素材暂时无法显示，请检查安装文件后重新打开设置。";
            errorLabel.Visibility = Visibility.Visible;
        }
    }

    private void RefreshApplyButtons()
    {
        UpdateCardSelection(FindPack("detailed"), ApplyDetailedButton, DetailedStatus, DetailedCard);
        UpdateCardSelection(FindPack("simple"), ApplySimpleButton, SimpleStatus, SimpleCard);
    }

    private void UpdateCardSelection(PixelWardrobePack? pack, Button button, TextBlock statusLabel, Border card)
    {
        bool selected = pack is not null && pack.AppearanceId == _viewModel?.SelectedCharacterAppearanceId;
        button.Content = selected ? "已选择" : "穿上这套";
        button.IsEnabled = pack is { IsAvailable: true } && !_failedPackIdSet.Contains(pack.AppearanceId)
            && !selected && _viewModel?.CanSelectCharacterAppearance == true;
        statusLabel.Text = selected ? "当前选择" : pack?.ThemeLabel ?? "暂无套装";
        card.SetResourceReference(Border.BorderBrushProperty, selected ? "AccentBrush" : "BorderBrush");
        card.BorderThickness = new Thickness(selected ? 2 : 1);
    }

    private void OnApplyClick(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string style }) return;
        PixelWardrobePack? pack = FindPack(style);
        if (pack is not { IsAvailable: true } || _failedPackIdSet.Contains(pack.AppearanceId)) return;
        if (_viewModel?.TrySelectCharacterAppearance(pack.AppearanceId) == true)
            WardrobeStatus.Text = $"已选择「{pack.Label}」。保存后下次启动仍会保留，也可在底部撤销。";
        RefreshApplyButtons();
    }

    #endregion
}
