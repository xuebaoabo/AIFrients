using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

namespace AIFriendsControlCenter;

/// <summary>Keeps the everyday voice controls and audition transport visible together.</summary>
public partial class VoiceMixerPage : UserControl
{
    private readonly TuningViewModel _viewModel;

    internal VoiceMixerPage(TuningViewModel viewModel)
    {
        InitializeComponent();
        _viewModel = viewModel;
        DataContext = viewModel;
        Unloaded += (_, _) => _viewModel.CancelPendingVoiceAudition();
    }

    private async void OnPresetClick(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string preset }) await _viewModel.ApplyVoicePresetAsync(preset);
    }

    private async void OnPreviewClick(object sender, RoutedEventArgs e) => await _viewModel.LoadAndPreviewVoiceAsync();
    private async void OnStopClick(object sender, RoutedEventArgs e) => await _viewModel.StopVoicePreviewAsync();
    private async void OnRefreshModelsClick(object sender, RoutedEventArgs e) => await _viewModel.RefreshModelsAsync();

    private async void OnSelectModelFolderClick(object sender, RoutedEventArgs e)
    {
        if (!_viewModel.CanEdit) return;
        var dialog = new OpenFolderDialog { Title = "选择直接包含 config.json 的模型文件夹", Multiselect = false };
        if (dialog.ShowDialog(Window.GetWindow(this)) == true) await _viewModel.SelectModelFolderAsync(dialog.FolderName);
    }

    private async void OnActionClick(object sender, RoutedEventArgs e)
    {
        if (_viewModel.CanEdit && sender is FrameworkElement { DataContext: TuningActionMetadata { IsEnabled: true } action })
            await _viewModel.InvokeActionAsync(action);
    }

    private void OnSliderValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (sender is Slider { DataContext: TuningFieldViewModel field } slider
            && (slider.IsMouseCaptureWithin || slider.IsKeyboardFocusWithin)) field.SliderValue = e.NewValue;
    }

    private void OnResetFaderClick(object sender, RoutedEventArgs e)
    {
        if (!_viewModel.CanEdit || sender is not FrameworkElement { DataContext: TuningFieldViewModel field }) return;
        field.TextValue = field.Key switch
        {
            "voice.volume" => "100",
            "voice.playbackRate" => "1",
            "voice.pitchSemitones" => "0",
            _ => field.TextValue
        };
    }
}
