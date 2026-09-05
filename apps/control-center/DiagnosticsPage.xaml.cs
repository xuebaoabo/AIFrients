using System.Threading;
using System.Windows;
using System.Windows.Controls;

namespace AIFriendsControlCenter;

/// <summary>Connects page lifecycle and buttons to the small diagnostics view model.</summary>
public partial class DiagnosticsPage : UserControl
{
    private readonly DiagnosticsViewModel _viewModel;
    private readonly CancellationToken _windowCancellation;
    private bool _hasLoaded;

    internal DiagnosticsPage(ControlCenterClient client, CancellationToken windowCancellation)
    {
        InitializeComponent();
        _viewModel = new DiagnosticsViewModel(client);
        _windowCancellation = windowCancellation;
        DataContext = _viewModel;
    }

    private async void OnPageLoaded(object sender, RoutedEventArgs e)
    {
        if (_hasLoaded)
        {
            return;
        }

        _hasLoaded = true;
        await _viewModel.RunDiagnosticsAsync(_windowCancellation);
    }

    private async void OnRunDiagnosticsClick(object sender, RoutedEventArgs e)
    {
        await _viewModel.RunDiagnosticsAsync(_windowCancellation);
    }
}
