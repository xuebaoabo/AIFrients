using System.Threading;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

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

    private async void OnExportSupportClick(object sender, RoutedEventArgs e)
    {
        if (!_viewModel.CanExport) return;
        try
        {
            var dialog = new OpenFolderDialog { Title = "选择诊断支持包保存位置", Multiselect = false };
            Window? owner = Window.GetWindow(this);
            bool? selected = owner is null ? dialog.ShowDialog() : dialog.ShowDialog(owner);
            if (selected == true) await _viewModel.ExportSupportBundleAsync(dialog.FolderName, _windowCancellation);
        }
        catch (Exception) { _viewModel.ReportExportPickerFailure(); }
    }
}
