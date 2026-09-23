using System.Windows;
using System.Windows.Controls;
using System.Diagnostics;
using System.ComponentModel;
using Microsoft.Win32;

namespace AIFriendsControlCenter;

/// <summary>Displays the same native-provided form contract for AI, voice and character tuning.</summary>
public partial class TuningPage : UserControl
{
    #region Page lifecycle

    private readonly TuningViewModel _viewModel;
    private readonly Dictionary<PasswordBox, EventHandler> _secretHandlerDictionary = [];
    private bool _isClearingEditor;
    private PixelWardrobeView? _wardrobeView;

    internal TuningPage(TuningViewModel viewModel)
    {
        InitializeComponent();
        _viewModel = viewModel;
        DataContext = _viewModel;
    }

    /// <summary>Keeps the local wardrobe selection when switching settings categories.</summary>
    public PixelWardrobeView Wardrobe => _wardrobeView ??= new PixelWardrobeView { DataContext = _viewModel };

    #endregion

    #region User actions

    private void OnCategoryChanged(object sender, DependencyPropertyChangedEventArgs e)
    {
        if (sender is ScrollViewer scrollViewer) scrollViewer.ScrollToTop();
    }

    private async void OnDefaultsClick(object sender, RoutedEventArgs e)
    {
        if (Window.GetWindow(this) is MainWindow shell && _viewModel.Settings is SettingsSession settings
            && await shell.ConfirmAsync("恢复默认参数？", "将恢复对话、声音与角色默认参数，清除模型路径草稿（不删除模型文件），保存后保留。桌面启动设置与密钥不变。可以用「撤销更改」恢复最近保存值；模型需重新选择并加载。", "恢复默认"))
            await settings.RestoreDefaultsAsync();
    }
    private async void OnRefreshModelsClick(object sender, RoutedEventArgs e) => await _viewModel.RefreshModelsAsync();
    private async void OnSelectModelFolderClick(object sender, RoutedEventArgs e)
    {
        if (!_viewModel.CanEdit) return;
        var dialog = new OpenFolderDialog
        {
            Title = "选择完整模型文件夹（直接包含 config.json）",
            Multiselect = false
        };
        if (dialog.ShowDialog() == true)
            await _viewModel.SelectModelFolderAsync(dialog.FolderName);
    }

    private void OnOpenModelPageClick(object sender, RoutedEventArgs e)
    {
        try
        {
            Process.Start(new ProcessStartInfo("https://huggingface.co/Qwen/Qwen3-TTS-12Hz-1.7B-Base")
            {
                UseShellExecute = true
            });
        }
        catch (Exception exception) when (exception is Win32Exception or InvalidOperationException)
        {
            MessageBox.Show("无法打开浏览器。官方地址：https://huggingface.co/Qwen/Qwen3-TTS-12Hz-1.7B-Base",
                "模型下载", MessageBoxButton.OK, MessageBoxImage.Information);
        }
    }
    private void OnSliderValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (sender is Slider { DataContext: TuningFieldViewModel editor } slider
            && (slider.IsMouseCaptureWithin || slider.IsKeyboardFocusWithin))
            editor.SliderValue = e.NewValue;
    }
    private void OnDiagnosticsClick(object sender, RoutedEventArgs e)
    {
        if (Window.GetWindow(this) is MainWindow shell) shell.ActivatePage("diagnostics");
    }
    private async void OnPreviewExpressionClick(object sender, RoutedEventArgs e)
    {
        TuningActionMetadata? action = _viewModel.CharacterExpressionActions.FirstOrDefault(action => action.Id == _viewModel.SelectedExpression);
        if (action is { IsEnabled: true }) await _viewModel.InvokeActionAsync(action);
    }
    private async void OnResumeExpressionClick(object sender, RoutedEventArgs e)
    {
        TuningActionMetadata? action = _viewModel.Actions.FirstOrDefault(action => action.Id == "resume");
        if (action is not null) await _viewModel.InvokeActionAsync(action);
    }
    private async void OnPreviewCharacterExtraClick(object sender, RoutedEventArgs e)
    {
        TuningActionMetadata? action = _viewModel.CharacterExtraActions.FirstOrDefault(action => action.Id == _viewModel.SelectedCharacterExtra);
        if (action is { IsEnabled: true }) await _viewModel.InvokeActionAsync(action);
    }

    private async void OnLoadMoreOptionsClick(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { DataContext: TuningFieldViewModel field })
        {
            await _viewModel.LoadMoreOptionsAsync(field);
        }
    }

    private async void OnActionClick(object sender, RoutedEventArgs e)
    {
        if (sender is not FrameworkElement { DataContext: TuningActionMetadata action } || !action.IsEnabled)
        {
            return;
        }
        if (action.RequiresConfirmation)
        {
            if (Window.GetWindow(this) is not MainWindow shell
                || !await shell.ConfirmAsync(action.Label, action.Description, "确认执行"))
            {
                return;
            }
        }
        await _viewModel.InvokeActionAsync(action);
        if (action.Id == "clearDeepSeekKey" && !_viewModel.HasFailure) _viewModel.ClearSecrets();
    }

    #endregion

    #region Secret editor lifecycle

    private void OnSecretLoaded(object sender, RoutedEventArgs e)
    {
        if (sender is not PasswordBox passwordBox || passwordBox.DataContext is not TuningFieldViewModel field
            || _secretHandlerDictionary.ContainsKey(passwordBox))
        {
            return;
        }

        // The editor is transient; the window's pending secret survives navigation.
        passwordBox.Password = field.TextValue;
        EventHandler clearHandler = (_, _) => passwordBox.Clear();
        _secretHandlerDictionary.Add(passwordBox, clearHandler);
        field.SecretCleared += clearHandler;
    }

    private void OnSecretUnloaded(object sender, RoutedEventArgs e)
    {
        if (sender is not PasswordBox passwordBox || passwordBox.DataContext is not TuningFieldViewModel field)
        {
            return;
        }
        if (_secretHandlerDictionary.Remove(passwordBox, out EventHandler? clearHandler))
        {
            field.SecretCleared -= clearHandler;
        }
        _isClearingEditor = true;
        try { passwordBox.Clear(); }
        finally { _isClearingEditor = false; }
    }

    private void OnSecretChanged(object sender, RoutedEventArgs e)
    {
        if (!_isClearingEditor && sender is PasswordBox passwordBox && passwordBox.DataContext is TuningFieldViewModel field)
        {
            field.TextValue = passwordBox.Password;
        }
    }

    #endregion
}

/// <summary>Navigation target for AI tuning.</summary>
public sealed class AiPage : TuningPage
{
    internal AiPage(TuningViewModel viewModel) : base(viewModel) { }
}

/// <summary>Navigation target for voice tuning.</summary>
public sealed class VoicePage : VoiceMixerPage
{
    internal VoicePage(TuningViewModel viewModel) : base(viewModel) { }
}

/// <summary>Navigation target for character tuning.</summary>
public sealed class CharacterPage : TuningPage
{
    internal CharacterPage(TuningViewModel viewModel) : base(viewModel) { }
}
