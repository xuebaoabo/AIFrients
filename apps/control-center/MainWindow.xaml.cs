using System.Diagnostics;
using System.ComponentModel;
using System.Windows;
using Wpf.Ui.Controls;

namespace AIFriendsControlCenter;

/// <summary>Owns navigation, shared feedback and cancellation for the on-demand window.</summary>
public partial class MainWindow : FluentWindow, IServiceProvider
{
    private readonly CancellationTokenSource _windowCancellation = new();
    private readonly Dictionary<Type, object> _pages = [];
    private readonly ControlCenterClient _client;
    private readonly SettingsSession _settings;
    private bool _dialogOpen;
    private bool _closeConfirmed;
    private bool _isNavigating;
    private WindowState _lastWindowState = WindowState.Normal;
    private string _currentPage = "general";

    internal MainWindow(ControlCenterClient client, string initialPage)
    {
        _client = client;
        _settings = new SettingsSession(client, _windowCancellation.Token);
        InitializeComponent();
        DataContext = _settings;
        _client.ConnectionChanged += OnConnectionChanged;
        _settings.PropertyChanged += OnSessionChanged;
        Loaded += async (_, _) => { ActivatePage(initialPage); await _settings.InitializeAsync(); };
        StateChanged += (_, _) =>
        {
            if (WindowState != WindowState.Minimized) _lastWindowState = WindowState;
        };
    }

    public object? GetService(Type serviceType)
    {
        if (_pages.TryGetValue(serviceType, out object? page)) return page;
        CancellationToken token = _windowCancellation.Token;
        if (serviceType == typeof(GeneralPage)) page = new GeneralPage(_settings, this);
        else if (serviceType == typeof(ConsumerAiPage)) page = new ConsumerAiPage(_settings);
        else if (serviceType == typeof(ConsumerVoicePage)) page = new ConsumerVoicePage(_settings.Voice);
        else if (serviceType == typeof(ConsumerCharacterPage)) page = new ConsumerCharacterPage(_settings.Character);
        else if (serviceType == typeof(ConsumerUsagePage)) page = new ConsumerUsagePage(_client, this, token);
        else if (serviceType == typeof(DataPage)) page = new DataPage(_client, this, token);
        else if (serviceType == typeof(PrivacyPage)) page = new PrivacyPage(_client, this, token);
        else return null;
        _pages.Add(serviceType, page);
        return page;
    }

    internal void ActivatePage(string page)
    {
        if (_windowCancellation.IsCancellationRequested) return;
        if (WindowState == WindowState.Minimized) WindowState = _lastWindowState;
        Show();
        Activate();
        string targetPage = ControlCenterActivation.NormalizePage(page);
        _currentPage = targetPage;
        Type pageType = targetPage switch
        {
            "ai" => typeof(ConsumerAiPage), "voice" => typeof(ConsumerVoicePage), "character" => typeof(ConsumerCharacterPage),
            "data" => typeof(DataPage), "usage" => typeof(ConsumerUsagePage),
            "privacy" => typeof(PrivacyPage),
            _ => typeof(GeneralPage)
        };
        PageHost.Content = GetService(pageType);
        UpdateSaveBar();
        _isNavigating = true;
        try
        {
            foreach (System.Windows.Controls.RadioButton button in MenuPanel.Children
                .OfType<System.Windows.Controls.RadioButton>())
                button.IsChecked = (string)button.Tag == targetPage;
        }
        finally { _isNavigating = false; }
    }

    internal void ShowFeedback(string message, bool error)
    {
        // Successful operations already update the page's status text; do not animate an overlay.
        if (_windowCancellation.IsCancellationRequested || !error) return;
        var snackbar = new Snackbar(SnackbarHost)
        {
            Title = error ? "暂时未能完成" : "已完成",
            Content = new System.Windows.Controls.TextBlock { Text = message, TextWrapping = TextWrapping.Wrap },
            Appearance = error ? ControlAppearance.Caution : ControlAppearance.Success,
            Timeout = TimeSpan.FromSeconds(error ? 7 : 4)
        };
        snackbar.Show();
    }

    internal async Task<bool> ConfirmAsync(string title, string message, string confirmText)
    {
        if (_dialogOpen || _windowCancellation.IsCancellationRequested) return false;
        _dialogOpen = true;
        try
        {
            var dialog = new ContentDialog(DialogHost)
            {
                Title = title,
                Content = new System.Windows.Controls.TextBlock { Text = message, TextWrapping = TextWrapping.Wrap, MaxWidth = 460 },
                PrimaryButtonText = confirmText,
                CloseButtonText = "取消",
                DefaultButton = ContentDialogButton.Close
            };
            return await dialog.ShowAsync(_windowCancellation.Token) == ContentDialogResult.Primary;
        }
        catch (OperationCanceledException) when (_windowCancellation.IsCancellationRequested) { return false; }
        catch (Exception exception)
        {
            Trace.TraceWarning("Control Center confirmation failed: {0}", exception.GetType().Name);
            ShowFeedback("确认窗口暂时无法打开，请稍后重试。", true);
            return false;
        }
        finally { _dialogOpen = false; }
    }

    private void OnConnectionChanged(bool connected)
    {
        if (_windowCancellation.IsCancellationRequested || Dispatcher.HasShutdownStarted) return;
        Dispatcher.InvokeAsync(() =>
        {
            if (_windowCancellation.IsCancellationRequested) return;
            ConnectionBanner.Visibility = connected ? Visibility.Collapsed : Visibility.Visible;
        });
    }

    private void OnSessionChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (_windowCancellation.IsCancellationRequested || Dispatcher.HasShutdownStarted) return;
        Dispatcher.InvokeAsync(UpdateSaveBar);
    }

    private void UpdateSaveBar()
    {
        bool settingsPage = _currentPage is "general" or "ai" or "voice" or "character";
        bool visible = _settings.HasChanges || (settingsPage && _settings.HasFailure);
        SaveBar.Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
        SnackbarHost.Margin = new Thickness(24, 0, 24, visible ? 64 : 24);
        ConnectionBanner.Margin = new Thickness(20, 0, 24, visible ? 68 : 16);
    }

    private void OnNavigate(object sender, RoutedEventArgs e)
    {
        if (!_isNavigating && sender is System.Windows.Controls.RadioButton { Tag: string page } && IsLoaded) ActivatePage(page);
    }

    private async void OnSaveAll(object sender, RoutedEventArgs e) => await _settings.SaveAsync();
    private async void OnUndo(object sender, RoutedEventArgs e) => await _settings.UndoAsync();
    private async void OnReconnect(object sender, RoutedEventArgs e) => await _settings.RefreshAsync();

    protected override async void OnClosing(CancelEventArgs e)
    {
        base.OnClosing(e);
        if (_closeConfirmed || (!_settings.HasChanges && (!_settings.IsBusy || !_settings.HasData))) return;
        e.Cancel = true;
        if (_settings.IsBusy)
        {
            ShowFeedback("设置正在处理，请稍后再关闭。", true);
            return;
        }
        if (!await ConfirmAsync("放弃未保存的更改？", "关闭前将恢复最近保存值，并回退本窗口的实时预览。已执行的数据操作和密钥清除不会撤销。", "撤销并关闭")) return;
        await _settings.UndoAsync();
        if ((_settings.HasChanges || _settings.HasFailure)
            && !await ConfirmAsync("未能确认预览已回退", "小棉暂时没有响应。继续关闭会丢弃本窗口的草稿，已发生的预览可能仍在运行；重新连接后可撤销或重新加载保存值。", "仍然关闭")) return;
        _closeConfirmed = true;
        Close();
    }

    protected override void OnClosed(EventArgs e)
    {
        _client.ConnectionChanged -= OnConnectionChanged;
        _settings.PropertyChanged -= OnSessionChanged;
        _settings.Close();
        _windowCancellation.Cancel();
        _windowCancellation.Dispose();
        base.OnClosed(e);
    }
}
