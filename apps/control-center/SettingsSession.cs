using System.ComponentModel;

namespace AIFriendsControlCenter;

/// <summary>Coordinates the window's drafts, preset ordering and confirmed save results.</summary>
internal sealed class SettingsSession : INotifyPropertyChanged
{
    #region Draft state

    private readonly CancellationToken _windowToken;
    private readonly TuningViewModel[] _tuningPageArray;
    private Task? _initializationTask;
    private string _operationMessage = string.Empty;
    private bool _hasFailure;
    private bool _isClosed;

    public SettingsSession(ControlCenterClient client, CancellationToken windowToken)
    {
        _windowToken = windowToken;
        General = new GeneralViewModel(client);
        Ai = new TuningViewModel(client, "ai") { Settings = this };
        Voice = new TuningViewModel(client, "voice") { Settings = this };
        Character = new TuningViewModel(client, "character") { Settings = this };
        _tuningPageArray = [Ai, Voice, Character];
        General.PropertyChanged += OnDraftChanged;
        foreach (TuningViewModel page in TuningPages) page.PropertyChanged += OnDraftChanged;
    }

    public event PropertyChangedEventHandler? PropertyChanged;
    public GeneralViewModel General { get; }
    public TuningViewModel Ai { get; }
    public TuningViewModel Voice { get; }
    public TuningViewModel Character { get; }
    private TuningViewModel[] TuningPages => _tuningPageArray;
    public bool IsBusy { get; private set; }
    public bool HasData => General.HasData && TuningPages.All(page => page.HasGroups);
    public bool CanEdit => HasData && !IsBusy && !_isClosed && !_windowToken.IsCancellationRequested;
    public bool HasChanges => General.IsDirty || TuningPages.Any(page => page.HasUnsavedChanges);
    public bool HasFailure => _hasFailure || General.HasError || TuningPages.Any(page => page.HasFailure);
    public bool CanSave => CanEdit && HasChanges && General.CanSave
        && TuningPages.All(page => !page.IsBusy && !page.IsSaveProtected && !page.HasInvalidValues);
    public bool CanUndo => CanEdit && HasChanges && TuningPages.All(page => !page.IsBusy);
    public string ChangeStatus
    {
        get
        {
            if (IsBusy) return "正在处理设置…";
            if (HasFailure) return "有操作未完成";
            if (!HasData) return "正在连接小棉…";
            if (General.IsSaveProtected || TuningPages.Any(page => page.IsSaveProtected)) return "设置处于恢复保护";
            return HasChanges ? "有未保存的更改" : "所有更改已保存";
        }
    }
    public string StatusMessage
    {
        get
        {
            if (_operationMessage.Length != 0) return _operationMessage;
            if (General.HasError) return General.StatusMessage;
            TuningViewModel? failedPage = TuningPages.FirstOrDefault(page => page.HasFailure);
            if (failedPage is not null) return failedPage.FailureMessage;
            if (General.IsSaveProtected || TuningPages.Any(page => page.IsSaveProtected))
                return "设置处于恢复保护状态，暂时无法保存。请重新启动小棉后重试。";
            TuningViewModel? invalidPage = TuningPages.FirstOrDefault(page => page.HasInvalidValues);
            if (invalidPage is not null) return $"请在「{invalidPage.Title}」中填写范围内的有效数值，再保存所有更改。";
            return "可实时预览的设置会立即应用；保存后在下次启动时保留。";
        }
    }
    public string ServiceName => Ai.HasGroups ? Ai.ProviderName : "等待连接";
    public string ServiceModel => Ai.HasGroups ? Ai.ServiceModel : "连接后显示当前对话模型";
    public string VoiceName => Voice.HasGroups ? Voice.ConsumerVoiceSelectionLabel : "小棉的声音";
    public string VoiceStatus => Voice.HasGroups ? Voice.NativeStatus : "连接后显示语音状态";
    public string VoiceBadge => Voice switch
    {
        { HasGroups: false } => "未连接", { IsVoiceEnabled: false } => "已关闭", { NeedsAttention: true } => "待配置", _ => "已就绪"
    };
    public string VoiceSeverity => Voice.NeedsAttention ? "warning" : "normal";
    public string ServiceBadge
    {
        get
        {
            if (!HasData) return "未连接";
            return Ai.HasCredential || Ai.ProviderName != "DeepSeek" ? "已配置" : "待配置";
        }
    }
    public string ServiceSeverity => ServiceBadge == "待配置" ? "warning" : "normal";

    #endregion

    #region Initialization and global operations

    public Task InitializeAsync()
    {
        if (_isClosed || _windowToken.IsCancellationRequested) return Task.CompletedTask;
        return _initializationTask ??= InitializeCoreAsync();
    }

    private async Task InitializeCoreAsync()
    {
        IsBusy = true;
        NotifyStateChanged();
        try
        {
            await General.LoadAsync(_windowToken);
            if (_isClosed) return;
            foreach (TuningViewModel page in TuningPages) await page.ActivateAsync(_windowToken);
        }
        finally
        {
            IsBusy = false;
            NotifyStateChanged();
        }
    }

    public async Task SaveAsync()
    {
        if (!CanSave) return;
        IsBusy = true;
        _hasFailure = false;
        _operationMessage = string.Empty;
        bool hadGeneralChanges = General.IsDirty;
        bool savedGeneral = false;
        NotifyStateChanged();
        try
        {
            // The tuning gate waits for in-flight previews and validates every page first.
            // Explicit detail edits are submitted after presets and therefore take precedence.
            await Ai.SaveAllAsync(async token =>
            {
                if (!General.IsDirty) return true;
                savedGeneral = await General.SaveAsync(token);
                return savedGeneral;
            });
            if (Ai.HasFailure)
            {
                _hasFailure = true;
                _operationMessage = hadGeneralChanges && savedGeneral
                    ? "常规与预设已保存；对话、声音与角色未全部保存，相关草稿已保留，请重试。 " + Ai.FailureMessage
                    : Ai.FailureMessage;
                return;
            }
            await RefreshSnapshotsAsync();
            _operationMessage = HasFailure ? "保存已提交，但状态同步未完成，请重新连接核对。" : string.Empty;
        }
        finally
        {
            IsBusy = false;
            NotifyStateChanged();
        }
    }

    public async Task UndoAsync()
    {
        if (!CanUndo) return;
        IsBusy = true;
        _hasFailure = false;
        _operationMessage = string.Empty;
        NotifyStateChanged();
        try
        {
            await Ai.ReloadAsync();
            if (Ai.HasFailure)
            {
                _hasFailure = true;
                _operationMessage = "撤销未确认完成，草稿仍保留；请重试撤销。";
                return;
            }
            await General.LoadAsync(_windowToken);
            await RefreshTuningSnapshotsAsync();
            _operationMessage = HasFailure ? "预览已回退，但状态同步未完成，请重新连接。" : "已恢复最近保存的设置，并回退实时预览。";
        }
        finally
        {
            IsBusy = false;
            NotifyStateChanged();
        }
    }

    public async Task RestoreDefaultsAsync()
    {
        if (!CanEdit) return;
        IsBusy = true;
        _hasFailure = false;
        _operationMessage = string.Empty;
        NotifyStateChanged();
        try
        {
            await Ai.RestoreDefaultsAsync();
            if (Ai.HasFailure) return;
            await RefreshTuningSnapshotsAsync();
            _operationMessage = "已预览对话、声音与角色的默认参数，保存后保留。桌面启动设置与密钥不受影响。";
        }
        finally
        {
            IsBusy = false;
            NotifyStateChanged();
        }
    }

    public async Task RefreshAsync()
    {
        if (IsBusy || _isClosed || _windowToken.IsCancellationRequested) return;
        IsBusy = true;
        _hasFailure = false;
        _operationMessage = string.Empty;
        NotifyStateChanged();
        try { await RefreshSnapshotsAsync(); }
        finally { IsBusy = false; NotifyStateChanged(); }
    }

    #endregion

    #region Snapshot synchronization and lifetime

    private async Task RefreshSnapshotsAsync()
    {
        await General.LoadAsync(_windowToken, preserveDrafts: true);
        await RefreshTuningSnapshotsAsync();
    }

    private async Task RefreshTuningSnapshotsAsync()
    {
        foreach (TuningViewModel page in TuningPages) await page.RefreshAsync();
    }

    public void Close()
    {
        if (_isClosed) return;
        _isClosed = true;
        foreach (TuningViewModel page in TuningPages)
        {
            page.Deactivate();
            page.ClearSecrets();
        }
        NotifyStateChanged();
    }

    private void OnDraftChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (!IsBusy && e.PropertyName is nameof(GeneralViewModel.IsDirty) or nameof(TuningViewModel.HasUnsavedChanges))
            _operationMessage = string.Empty;
        NotifyStateChanged();
    }

    private void NotifyStateChanged() => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(null));

    #endregion
}
