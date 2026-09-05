using System.Collections.ObjectModel;
using System.IO;

namespace AIFriendsControlCenter;

internal sealed class DataViewModel(ControlCenterClient client) : ManagementViewModel(client)
{
    public string RootDirectory { get; private set; } = "";
    public ObservableCollection<DataFileRow> Files { get; } = [];
    public bool NativeBusy { get; private set; }
    public string LastOperation { get; private set; } = "";
    public bool CanChangeData => CanEdit && !NativeBusy;

    public Task LoadAsync(CancellationToken cancellationToken) => ExecuteAsync(() => RefreshAsync(cancellationToken), cancellationToken);

    public Task OpenFolderAsync(CancellationToken cancellationToken) => ExecuteAsync(async () =>
    {
        await Client.RequestAsync("data.open-folder", null, cancellationToken);
    }, cancellationToken, "已打开用户数据文件夹。");

    public Task ExportAsync(string parentDirectory, CancellationToken cancellationToken) => ExecuteAsync(async () =>
    {
        DataOperationResult report = ReadResult<DataOperationResult>(await Client.RequestAsync("data.export", new { parentDirectory }, cancellationToken));
        LastOperation = $"导出位置：{report.Directory}\n完成 {report.CompletedFileCount} 项 · 跳过 {report.SkippedFileCount} 项 · 失败 {report.FailedFileCount} 项";
        if (!report.Success) throw new ControlCenterServerException("export_failed", "导出未完整完成。原始数据没有被修改，请选择其他位置重试。");
    }, cancellationToken, "数据已导出；API Key 和恢复数据未包含在导出中。");

    public Task ClearAsync(string target, CancellationToken cancellationToken) => ExecuteAsync(async () =>
    {
        DataOperationResult report = ReadResult<DataOperationResult>(await Client.RequestAsync("data.clear", new { target, confirmed = true }, cancellationToken));
        if (!report.Success) throw new ControlCenterServerException("clear_failed", "暂时无法清除，请等待小棉处理完当前消息后重试。");
        await RefreshAsync(cancellationToken);
    }, cancellationToken, target == "conversation" ? "最近对话已清除。" : "长期记忆已清除。");

    public Task ResetAsync(CancellationToken cancellationToken) => ExecuteAsync(async () =>
    {
        DataOperationResult report = ReadResult<DataOperationResult>(await Client.RequestAsync("data.reset", new { confirmed = true }, cancellationToken));
        HasData = false;
        Files.Clear();
        LastOperation = report.Success
            ? "小棉已重置并关闭。下次启动将进入首次设置；API Key 保留在 Windows 凭据管理器中。"
            : "重置未完整完成，小棉将关闭以避免数据被重新写入。请重新启动后重试。";
        if (!report.Success) throw new ControlCenterServerException("reset_incomplete", LastOperation);
    }, cancellationToken, "重置完成，小棉将关闭。下次启动会重新进入首次设置。");

    private async Task RefreshAsync(CancellationToken cancellationToken)
    {
        DataSnapshot snapshot = ReadResult<DataSnapshot>(await Client.RequestAsync("data.get", null, cancellationToken));
        if (string.IsNullOrWhiteSpace(snapshot.RootDirectory) || snapshot.Files is null)
            throw new InvalidDataException("Incomplete data snapshot.");
        RootDirectory = snapshot.RootDirectory;
        NativeBusy = snapshot.Busy;
        CollectionUpdates.Apply(Files, snapshot.Files);
        HasData = true;
    }

    protected override void NotifyStateChanged()
    {
        base.NotifyStateChanged();
        NotifyStateValue(RootDirectory, nameof(RootDirectory));
        NotifyStateValue(NativeBusy, nameof(NativeBusy));
        NotifyStateValue(LastOperation, nameof(LastOperation));
        NotifyStateValue(CanChangeData, nameof(CanChangeData));
    }
}

internal sealed record DataSnapshot(string RootDirectory, DataFileRow[] Files, bool Busy);
internal sealed record DataFileRow(string Name, string Path, bool Exists, ulong SizeBytes)
{
    public string Status => Exists ? $"{SizeBytes:N0} 字节" : "尚未生成";
}
internal sealed record DataOperationResult(bool Success, int CompletedFileCount, int SkippedFileCount,
    int FailedFileCount, string Directory, bool HostWillExit);
