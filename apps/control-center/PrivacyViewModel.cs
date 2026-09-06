using System.Globalization;
using System.IO;

namespace AIFriendsControlCenter;

/// <summary>Displays native transparency facts and immediate companion commands, outside SettingsSession.</summary>
internal sealed class PrivacyViewModel(ControlCenterClient client) : ManagementViewModel(client)
{
    #region 页面状态

    public string ProviderDescription { get; private set; } = "连接小棉后显示当前 AI 数据边界。";
    public string PauseStatus { get; private set; } = "正在读取主动陪伴状态…";
    public string PauseUntil { get; private set; } = "";
    public string ProactiveDescription { get; private set; } = "";
    public string PersistenceMessage { get; private set; } = "";
    public bool PauseActive { get; private set; }
    public bool IsDeepSeek { get; private set; }
    public bool CanResume => CanEdit && PauseActive;

    #endregion

    #region 即时操作

    public Task LoadAsync(CancellationToken cancellationToken, bool background = false) =>
        ExecuteAsync(() => ReadSnapshotAsync("boundaries.get", null, cancellationToken), cancellationToken,
            notifyFailure: !background);

    public Task PauseAsync(string mode, CancellationToken cancellationToken) =>
        ExecuteAsync(() => ReadSnapshotAsync("boundaries.pause", new { mode }, cancellationToken), cancellationToken,
            "暂停已在本次运行中生效，提醒和你发起的聊天仍可使用。");

    public Task ResumeAsync(CancellationToken cancellationToken) =>
        ExecuteAsync(() => ReadSnapshotAsync("boundaries.resume", null, cancellationToken), cancellationToken,
            "临时暂停已解除，主动陪伴继续遵守原有设置。");

    #endregion

    #region 快照显示

    private async Task ReadSnapshotAsync(string method, object? parameters, CancellationToken cancellationToken)
    {
        BoundarySnapshot snapshot = ReadResult<BoundarySnapshot>(
            await Client.RequestAsync(method, parameters, cancellationToken));
        if (snapshot.Provider is not ("ollama" or "deepseek") || snapshot.PauseUntil is null)
            throw new InvalidDataException("Invalid companion boundary snapshot.");

        string pauseUntil = "";
        if (snapshot.PauseUntil.Length > 0)
        {
            if (!DateTimeOffset.TryParseExact(snapshot.PauseUntil, "yyyy-MM-dd'T'HH:mm:ss'Z'",
                CultureInfo.InvariantCulture, DateTimeStyles.AssumeUniversal, out DateTimeOffset until))
                throw new InvalidDataException("Invalid companion pause timestamp.");
            // Display conversion only. Native owns the absolute end time and active flag.
            if (snapshot.PauseActive) pauseUntil = $"直到：{until.ToLocalTime():yyyy年M月d日 HH:mm}";
        }
        else if (snapshot.PauseActive)
        {
            throw new InvalidDataException("Active companion pause has no end time.");
        }

        IsDeepSeek = snapshot.Provider == "deepseek";
        ProviderDescription = IsDeepSeek
            ? "使用 DeepSeek 时，为生成回复，当前消息以及必要的对话上下文会发送给在线模型。"
            : "当前对话由本机 Ollama 处理。";
        PauseActive = snapshot.PauseActive;
        PauseStatus = PauseActive ? "主动陪伴已暂停" : "主动陪伴状态：正常（未暂停）";
        PauseUntil = pauseUntil;
        if (!snapshot.ProactiveEnabled)
        {
            ProactiveDescription = "主动陪伴开关当前已关闭；恢复暂停不会打开该开关。";
        }
        else
        {
            ProactiveDescription = snapshot.ReturnGreetingEnabled
                ? "闲时主动陪聊和回来问候都会遵守暂停状态，以及原有安静时段和频率设置。"
                : "闲时主动陪聊会遵守暂停状态；回来问候开关当前已关闭。";
        }
        PersistenceMessage = snapshot.Persisted ? ""
            : "当前边界已在本次运行中生效，但未能保存到本机；重启后可能恢复上次保存的状态。可再次操作以重试保存。";
        HasData = true;
    }

    protected override void NotifyStateChanged()
    {
        base.NotifyStateChanged();
        NotifyStateValue(ProviderDescription, nameof(ProviderDescription));
        NotifyStateValue(IsDeepSeek, nameof(IsDeepSeek));
        NotifyStateValue(PauseStatus, nameof(PauseStatus));
        NotifyStateValue(PauseUntil, nameof(PauseUntil));
        NotifyStateValue(PauseActive, nameof(PauseActive));
        NotifyStateValue(CanResume, nameof(CanResume));
        NotifyStateValue(ProactiveDescription, nameof(ProactiveDescription));
        NotifyStateValue(PersistenceMessage, nameof(PersistenceMessage));
    }

    private sealed record BoundarySnapshot
    {
        public required string Provider { get; init; }
        public required bool PauseActive { get; init; }
        public required string PauseUntil { get; init; }
        public required bool ProactiveEnabled { get; init; }
        public required bool ReturnGreetingEnabled { get; init; }
        public required bool Persisted { get; init; }
    }

    #endregion
}
