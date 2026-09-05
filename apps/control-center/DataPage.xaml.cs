using Microsoft.Win32;
using System.Windows;
using System.Windows.Controls;

namespace AIFriendsControlCenter;

public partial class DataPage : UserControl
{
    private readonly DataViewModel _viewModel;
    private readonly MainWindow _shell;
    private readonly CancellationToken _cancellationToken;

    internal DataPage(ControlCenterClient client, MainWindow shell, CancellationToken cancellationToken)
    {
        InitializeComponent();
        _viewModel = new DataViewModel(client);
        _shell = shell;
        _cancellationToken = cancellationToken;
        _viewModel.FeedbackRequested += shell.ShowFeedback;
        DataContext = _viewModel;
    }

    private async void OnLoaded(object sender, RoutedEventArgs e) => await _viewModel.LoadAsync(_cancellationToken);
    private async void OnRefresh(object sender, RoutedEventArgs e) => await _viewModel.LoadAsync(_cancellationToken);
    private async void OnOpenFolder(object sender, RoutedEventArgs e) => await _viewModel.OpenFolderAsync(_cancellationToken);

    private async void OnExport(object sender, RoutedEventArgs e)
    {
        try
        {
            var dialog = new OpenFolderDialog { Title = "选择备份保存位置", Multiselect = false };
            if (dialog.ShowDialog(_shell) == true)
                await _viewModel.ExportAsync(dialog.FolderName, _cancellationToken);
        }
        catch (Exception)
        {
            _shell.ShowFeedback("无法打开位置选择器，请稍后重试。", true);
        }
    }

    private async void OnClearConversation(object sender, RoutedEventArgs e)
    {
        if (await _shell.ConfirmAsync("清除最近对话", "确定清除最近对话吗？长期记忆、提醒和设置不会受影响。", "清除最近对话"))
            await _viewModel.ClearAsync("conversation", _cancellationToken);
    }

    private async void OnClearMemory(object sender, RoutedEventArgs e)
    {
        if (await _shell.ConfirmAsync("清除长期记忆", "确定清除长期记忆吗？最近对话、提醒和设置不会受影响。", "清除长期记忆"))
            await _viewModel.ClearAsync("memory", _cancellationToken);
    }

    private async void OnReset(object sender, RoutedEventArgs e)
    {
        if (!await _shell.ConfirmAsync("重置 AI Friends", "这会清除设置、对话、长期记忆、提醒、主动陪伴状态和本地用量记录。API Key 不会被删除。是否继续？", "继续")) return;
        if (!await _shell.ConfirmAsync("再次确认重置", "重置后小棉将关闭，下次启动会重新进入首次设置。此操作无法撤销。", "确认重置")) return;
        await _viewModel.ResetAsync(_cancellationToken);
    }
}
