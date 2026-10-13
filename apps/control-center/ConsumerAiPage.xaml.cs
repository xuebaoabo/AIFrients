using System.Windows;
using System.Windows.Controls;

namespace AIFriendsControlCenter;

/// <summary>Offers ready companion plans and account connection without model tuning.</summary>
public partial class ConsumerAiPage : UserControl
{
    private readonly SettingsSession _settings;
    private readonly Dictionary<PasswordBox, EventHandler> _secretHandlerDictionary = [];
    private bool _isClearingEditor;

    internal ConsumerAiPage(SettingsSession settings)
    {
        _settings = settings;
        InitializeComponent();
        DataContext = settings;
    }

    private void OnOpenPage(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { Tag: string page } && Window.GetWindow(this) is MainWindow shell)
            shell.ActivatePage(page);
    }

    private async void OnClearKey(object sender, RoutedEventArgs e)
    {
        TuningActionMetadata? action = _settings.Ai.Actions.FirstOrDefault(action => action.Id == "clearDeepSeekKey");
        if (action is not { IsEnabled: true } || Window.GetWindow(this) is not MainWindow shell
            || !await shell.ConfirmAsync("移除对话密钥？", "移除后，云端对话需要重新填写密钥才能使用。此操作立即生效。", "移除密钥")) return;
        await _settings.Ai.InvokeActionAsync(action);
        if (!_settings.Ai.HasFailure) _settings.Ai.ClearSecrets();
    }

    private void OnSecretLoaded(object sender, RoutedEventArgs e)
    {
        if (sender is not PasswordBox { DataContext: TuningFieldViewModel field } passwordBox
            || _secretHandlerDictionary.ContainsKey(passwordBox)) return;
        passwordBox.Password = field.TextValue;
        EventHandler clearHandler = (_, _) => passwordBox.Clear();
        _secretHandlerDictionary.Add(passwordBox, clearHandler);
        field.SecretCleared += clearHandler;
    }

    private void OnSecretUnloaded(object sender, RoutedEventArgs e)
    {
        if (sender is not PasswordBox { DataContext: TuningFieldViewModel field } passwordBox) return;
        if (_secretHandlerDictionary.Remove(passwordBox, out EventHandler? clearHandler))
            field.SecretCleared -= clearHandler;
        _isClearingEditor = true;
        try { passwordBox.Clear(); }
        finally { _isClearingEditor = false; }
    }

    private void OnSecretChanged(object sender, RoutedEventArgs e)
    {
        if (!_isClearingEditor && sender is PasswordBox { DataContext: TuningFieldViewModel field } passwordBox)
            field.TextValue = passwordBox.Password;
    }
}
