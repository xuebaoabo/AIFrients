namespace AIFriendsControlCenter;

internal sealed class GeneralViewModel(ControlCenterClient client) : ManagementViewModel(client)
{
    private string _aiMode = "";
    private string _voiceMode = "";
    private string _proactiveLevel = "";
    private string _displayMode = "";
    private bool _startupEnabled;
    private bool _floatingAlwaysOnTop;
    private bool _nativeCanSave;
    private bool _loading;
    private GeneralSnapshot? _savedBaseline;

    public SettingOption[] AiModes { get; } = [new("local", "本机 AI · Ollama"), new("byok", "自己的 API · DeepSeek")];
    public SettingOption[] VoiceModes { get; } = [new("off", "关闭声音"), new("default", "默认声音"), new("custom", "自定义声音")];
    public SettingOption[] ProactiveLevels { get; } = [new("quiet", "安静"), new("normal", "普通"), new("active", "主动"), new("custom", "自定义")];
    public SettingOption[] DisplayModes { get; } = [new("floating", "浮窗模式"), new("desktop", "桌面模式")];
    public string AiMode { get => _aiMode; set { if (SetField(ref _aiMode, value)) Edited(); } }
    public string VoiceMode { get => _voiceMode; set { if (SetField(ref _voiceMode, value)) Edited(); } }
    public string ProactiveLevel { get => _proactiveLevel; set { if (SetField(ref _proactiveLevel, value)) Edited(); } }
    public string DisplayMode { get => _displayMode; set { if (SetField(ref _displayMode, value)) { Edited(); OnPropertyChanged(nameof(IsFloating)); OnPropertyChanged(nameof(IsDesktop)); } } }
    public bool StartupEnabled { get => _startupEnabled; set { if (SetField(ref _startupEnabled, value)) Edited(); } }
    public bool FloatingAlwaysOnTop { get => _floatingAlwaysOnTop; set { if (SetField(ref _floatingAlwaysOnTop, value)) Edited(); } }
    public bool HasKey { get; private set; }
    public bool IsDirty { get; private set; }
    public bool IsFloating => DisplayMode == "floating";
    public bool IsDesktop { get => DisplayMode == "desktop"; set { if (value) DisplayMode = "desktop"; } }
    public bool UseFloating { get => IsFloating; set { if (value) DisplayMode = "floating"; } }
    public bool CanSave => CanEdit && _nativeCanSave;
    public bool IsSaveProtected => HasData && !_nativeCanSave;
    public string CredentialText => HasKey ? "已配置 API Key" : "尚未配置 API Key";
    public string CredentialSeverity => HasKey ? "normal" : "warning";
    public string SaveHint => !HasData ? "连接小棉后可编辑设置。" : _nativeCanSave
        ? "保存后应用所选设置" : "当前设置受到恢复保护，暂时无法保存；请重新启动小棉后重试。";

    public Task LoadAsync(CancellationToken cancellationToken, bool preserveDrafts = false) => ExecuteAsync(async () =>
    {
        GeneralSnapshot submitted = CaptureValues();
        GeneralSnapshot? draftBaseline = preserveDrafts ? _savedBaseline : null;
        Apply(ReadResult<GeneralSnapshot>(await Client.RequestAsync("settings.get", null, cancellationToken)), submitted, draftBaseline);
    }, cancellationToken);

    public Task<bool> SaveAsync(CancellationToken cancellationToken) => ExecuteAsync(async () =>
    {
        GeneralSnapshot submitted = CaptureValues();
        // Omitted presets are inferred by Native from the current detailed settings.
        // Sending a stale, unchanged preset would overwrite edits made on another page.
        var parameters = new Dictionary<string, object>();
        if (submitted.AiMode != _savedBaseline?.AiMode) parameters.Add("aiMode", submitted.AiMode);
        if (submitted.VoiceMode != _savedBaseline?.VoiceMode) parameters.Add("voiceMode", submitted.VoiceMode);
        if (submitted.ProactiveLevel != _savedBaseline?.ProactiveLevel) parameters.Add("proactiveLevel", submitted.ProactiveLevel);
        if (submitted.DisplayMode != _savedBaseline?.DisplayMode) parameters.Add("displayMode", submitted.DisplayMode);
        if (submitted.StartupEnabled != _savedBaseline?.StartupEnabled) parameters.Add("startupEnabled", submitted.StartupEnabled);
        if (submitted.FloatingAlwaysOnTop != _savedBaseline?.FloatingAlwaysOnTop) parameters.Add("floatingAlwaysOnTop", submitted.FloatingAlwaysOnTop);
        Apply(ReadResult<GeneralSnapshot>(await Client.RequestAsync("settings.save", parameters, cancellationToken)), submitted);
    }, cancellationToken, "常规与预设已保存。" );

    private void Edited()
    {
        if (_loading) return;
        IsDirty = _savedBaseline is null || CaptureValues() != _savedBaseline;
        OnPropertyChanged(nameof(IsDirty));
        OnPropertyChanged(nameof(UseFloating));
    }

    private GeneralSnapshot CaptureValues() => new(AiMode, VoiceMode, ProactiveLevel,
        DisplayMode, StartupEnabled, FloatingAlwaysOnTop, HasKey, _nativeCanSave);

    protected override void NotifyStateChanged()
    {
        base.NotifyStateChanged();
        NotifyStateValue(CanSave, nameof(CanSave));
        NotifyStateValue(SaveHint, nameof(SaveHint));
        NotifyStateValue(IsSaveProtected, nameof(IsSaveProtected));
    }

    private void Apply(GeneralSnapshot snapshot, GeneralSnapshot submitted, GeneralSnapshot? draftBaseline = null)
    {
        if (snapshot.AiMode is not ("local" or "byok") || snapshot.VoiceMode is not ("off" or "default" or "custom")
            || snapshot.ProactiveLevel is not ("quiet" or "normal" or "active" or "custom")
            || snapshot.DisplayMode is not ("floating" or "desktop"))
            throw new System.IO.InvalidDataException("Invalid settings response.");
        GeneralSnapshot current = CaptureValues();
        _loading = true;
        try
        {
            // A reply acknowledges only the submitted values; preserve edits made while awaiting it.
            // Reconnection also retains drafts that already differed from the prior baseline.
            if (AiMode == submitted.AiMode
                && (draftBaseline is null || submitted.AiMode == draftBaseline.AiMode)) AiMode = snapshot.AiMode;
            if (VoiceMode == submitted.VoiceMode
                && (draftBaseline is null || submitted.VoiceMode == draftBaseline.VoiceMode)) VoiceMode = snapshot.VoiceMode;
            if (ProactiveLevel == submitted.ProactiveLevel
                && (draftBaseline is null || submitted.ProactiveLevel == draftBaseline.ProactiveLevel)) ProactiveLevel = snapshot.ProactiveLevel;
            if (DisplayMode == submitted.DisplayMode
                && (draftBaseline is null || submitted.DisplayMode == draftBaseline.DisplayMode)) DisplayMode = snapshot.DisplayMode;
            if (StartupEnabled == submitted.StartupEnabled
                && (draftBaseline is null || submitted.StartupEnabled == draftBaseline.StartupEnabled)) StartupEnabled = snapshot.StartupEnabled;
            if (FloatingAlwaysOnTop == submitted.FloatingAlwaysOnTop
                && (draftBaseline is null || submitted.FloatingAlwaysOnTop == draftBaseline.FloatingAlwaysOnTop)) FloatingAlwaysOnTop = snapshot.FloatingAlwaysOnTop;
            if (HasKey != snapshot.HasKey)
            {
                HasKey = snapshot.HasKey;
                OnPropertyChanged(nameof(HasKey));
                OnPropertyChanged(nameof(CredentialText));
                OnPropertyChanged(nameof(CredentialSeverity));
            }
            _nativeCanSave = snapshot.CanSave;
            HasData = true;
            // A read reports current previews, not a confirmed save. Keep the
            // original baseline for every retained draft until save or undo succeeds.
            _savedBaseline = draftBaseline is null ? snapshot : snapshot with
            {
                AiMode = submitted.AiMode != draftBaseline.AiMode || current.AiMode != submitted.AiMode
                    ? draftBaseline.AiMode : snapshot.AiMode,
                VoiceMode = submitted.VoiceMode != draftBaseline.VoiceMode || current.VoiceMode != submitted.VoiceMode
                    ? draftBaseline.VoiceMode : snapshot.VoiceMode,
                ProactiveLevel = submitted.ProactiveLevel != draftBaseline.ProactiveLevel || current.ProactiveLevel != submitted.ProactiveLevel
                    ? draftBaseline.ProactiveLevel : snapshot.ProactiveLevel,
                DisplayMode = submitted.DisplayMode != draftBaseline.DisplayMode || current.DisplayMode != submitted.DisplayMode
                    ? draftBaseline.DisplayMode : snapshot.DisplayMode,
                StartupEnabled = submitted.StartupEnabled != draftBaseline.StartupEnabled || current.StartupEnabled != submitted.StartupEnabled
                    ? draftBaseline.StartupEnabled : snapshot.StartupEnabled,
                FloatingAlwaysOnTop = submitted.FloatingAlwaysOnTop != draftBaseline.FloatingAlwaysOnTop || current.FloatingAlwaysOnTop != submitted.FloatingAlwaysOnTop
                    ? draftBaseline.FloatingAlwaysOnTop : snapshot.FloatingAlwaysOnTop,
            };
            IsDirty = CaptureValues() != _savedBaseline;
            OnPropertyChanged(nameof(IsDirty));
        }
        finally { _loading = false; }
    }
}

internal sealed record GeneralSnapshot(string AiMode, string VoiceMode, string ProactiveLevel,
    string DisplayMode, bool StartupEnabled, bool FloatingAlwaysOnTop, bool HasKey, bool CanSave);
