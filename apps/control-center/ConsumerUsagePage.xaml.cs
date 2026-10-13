using System.Windows;
using System.Windows.Controls;

namespace AIFriendsControlCenter;

/// <summary>Shows everyday cost estimates and an explicitly refreshed account balance.</summary>
public partial class ConsumerUsagePage : UserControl
{
    private const int RefreshIntervalSeconds = 3;
    private readonly UsageViewModel _viewModel;
    private readonly CancellationToken _windowCancellation;
    private CancellationTokenSource? _visibleCancellation;

    internal ConsumerUsagePage(ControlCenterClient client, MainWindow shell, CancellationToken cancellationToken)
    {
        InitializeComponent();
        _viewModel = new UsageViewModel(client);
        _viewModel.FeedbackRequested += shell.ShowFeedback;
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
                await Task.Delay(TimeSpan.FromSeconds(RefreshIntervalSeconds), visibleCancellation.Token);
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

    private async void OnRefresh(object sender, RoutedEventArgs e) =>
        await _viewModel.LoadAsync(_visibleCancellation?.Token ?? _windowCancellation);

    private async void OnRefreshBalance(object sender, RoutedEventArgs e) =>
        await _viewModel.RefreshBalanceAsync(_visibleCancellation?.Token ?? _windowCancellation);
}
