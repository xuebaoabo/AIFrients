using System.Windows;
using System.Windows.Controls;

namespace AIFriendsControlCenter;

/// <summary>Offers finished voice choices and everyday listening controls.</summary>
public partial class ConsumerVoicePage : UserControl
{
    private readonly TuningViewModel _viewModel;
    private CancellationTokenSource? _visibleCancellation;

    internal ConsumerVoicePage(TuningViewModel viewModel)
    {
        _viewModel = viewModel;
        InitializeComponent();
        DataContext = viewModel;
        Loaded += OnLoaded;
        Unloaded += OnUnloaded;
    }

    private void OnLoaded(object sender, RoutedEventArgs e) => _visibleCancellation ??= new CancellationTokenSource();

    private void OnUnloaded(object sender, RoutedEventArgs e)
    {
        _visibleCancellation?.Cancel();
        _visibleCancellation?.Dispose();
        _visibleCancellation = null;
        _viewModel.CancelPendingVoiceAudition();
    }

    private async void OnPresetClick(object sender, RoutedEventArgs e)
    {
        if (sender is Button { DataContext: VoicePresetViewModel preset }
            && _visibleCancellation is { } visibleCancellation)
            await _viewModel.SelectAndPreviewConsumerVoiceAsync(preset.Id, visibleCancellation.Token);
    }

    private async void OnPreviewClick(object sender, RoutedEventArgs e) => await _viewModel.PreviewVoiceAsync();
    private async void OnStartVoiceClick(object sender, RoutedEventArgs e)
    {
        try
        {
            await _viewModel.StartConsumerVoiceAsync();
        }
        catch (Exception exception)
        {
            System.Diagnostics.Trace.TraceWarning("Voice startup event failed: {0}", exception.GetType().Name);
            MessageBox.Show("语音启动未完成，请重新打开声音页后再试。", "声音陪伴", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }
    private async void OnStopClick(object sender, RoutedEventArgs e) => await _viewModel.StopVoicePreviewAsync();

    private void OnVolumeChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (_viewModel.CanEdit && sender is Slider { DataContext: TuningFieldViewModel field } slider
            && (slider.IsMouseCaptureWithin || slider.IsKeyboardFocusWithin)) field.SliderValue = e.NewValue;
    }
}
