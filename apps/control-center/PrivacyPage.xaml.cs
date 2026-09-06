using System.Windows;
using System.Windows.Controls;

namespace AIFriendsControlCenter;

/// <summary>Cached management page; only its visible snapshot refresh is cancelled on navigation.</summary>
public partial class PrivacyPage : UserControl
{
    private readonly PrivacyViewModel _viewModel;
    private readonly MainWindow _shell;
    private readonly CancellationToken _windowCancellation;
    private CancellationTokenSource? _visibleCancellation;

    internal PrivacyPage(ControlCenterClient client, MainWindow shell, CancellationToken cancellationToken)
    {
        InitializeComponent();
        _viewModel = new PrivacyViewModel(client);
        _viewModel.FeedbackRequested += shell.ShowFeedback;
        _shell = shell;
        _windowCancellation = cancellationToken;
        DataContext = _viewModel;
    }

    private async void OnLoaded(object sender, RoutedEventArgs e)
    {
        if (_visibleCancellation is not null) return;
        var visibleCancellation = CancellationTokenSource.CreateLinkedTokenSource(_windowCancellation);
        _visibleCancellation = visibleCancellation;
        try
        {
            await _viewModel.LoadAsync(visibleCancellation.Token);
            while (!visibleCancellation.IsCancellationRequested)
            {
                await Task.Delay(TimeSpan.FromSeconds(3), visibleCancellation.Token);
                await _viewModel.LoadAsync(visibleCancellation.Token, background: true);
            }
        }
        catch (OperationCanceledException) when (visibleCancellation.IsCancellationRequested) { }
        finally
        {
            if (ReferenceEquals(_visibleCancellation, visibleCancellation)) _visibleCancellation = null;
            visibleCancellation.Dispose();
        }
    }

    private void OnUnloaded(object sender, RoutedEventArgs e)
    {
        _visibleCancellation?.Cancel();
        _visibleCancellation = null;
    }

    private async void OnPause(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string mode }) await _viewModel.PauseAsync(mode, _windowCancellation);
    }

    private async void OnResume(object sender, RoutedEventArgs e) => await _viewModel.ResumeAsync(_windowCancellation);
    private async void OnRefresh(object sender, RoutedEventArgs e) => await _viewModel.LoadAsync(_windowCancellation);
    private void OnOpenData(object sender, RoutedEventArgs e) => _shell.ActivatePage("data");
    private void OnOpenAi(object sender, RoutedEventArgs e) => _shell.ActivatePage("ai");
}
