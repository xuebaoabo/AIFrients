using System.Windows;
using System.Windows.Controls;

namespace AIFriendsControlCenter;

/// <summary>Displays the same native-provided form contract for AI, voice and character tuning.</summary>
public partial class TuningPage : UserControl
{
    #region Page lifecycle

    private readonly TuningViewModel _viewModel;
    private readonly Dictionary<PasswordBox, EventHandler> _secretHandlerDictionary = [];
    private bool _isClearingEditor;

    internal TuningPage(TuningViewModel viewModel)
    {
        InitializeComponent();
        _viewModel = viewModel;
        DataContext = _viewModel;
    }

    #endregion

    #region User actions

    private async void OnReconnectClick(object sender, RoutedEventArgs e)
    {
        if (_viewModel.Settings is SettingsSession settings) await settings.RefreshAsync();
    }
    private async void OnDefaultsClick(object sender, RoutedEventArgs e)
    {
        if (Window.GetWindow(this) is MainWindow shell && _viewModel.Settings is SettingsSession settings
            && await shell.ConfirmAsync("恢复默认参数？", "将恢复对话、声音与角色的默认参数并立即预览，保存后保留。桌面启动设置与密钥不变。可以用「撤销更改」恢复最近保存值。", "恢复默认"))
            await settings.RestoreDefaultsAsync();
    }
    private async void OnRefreshModelsClick(object sender, RoutedEventArgs e) => await _viewModel.RefreshModelsAsync();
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
        TuningActionMetadata? action = _viewModel.Actions.FirstOrDefault(action => action.Id == _viewModel.SelectedExpression);
        if (action is not null) await _viewModel.InvokeActionAsync(action);
    }
    private async void OnResumeExpressionClick(object sender, RoutedEventArgs e)
    {
        TuningActionMetadata? action = _viewModel.Actions.FirstOrDefault(action => action.Id == "resume");
        if (action is not null) await _viewModel.InvokeActionAsync(action);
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
public sealed class VoicePage : TuningPage
{
    internal VoicePage(TuningViewModel viewModel) : base(viewModel) { }
}

/// <summary>Navigation target for character tuning.</summary>
public sealed class CharacterPage : TuningPage
{
    internal CharacterPage(TuningViewModel viewModel) : base(viewModel) { }
}
