using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.CompilerServices;
using System.Text.Json;
using System.Windows.Threading;

namespace AIFriendsControlCenter;

/// <summary>Owns editable presentation state while the native host validates, applies and persists tuning.</summary>
internal sealed partial class TuningViewModel : INotifyPropertyChanged
{
    #region Page state

    private const int PreviewDebounceMilliseconds = 280;
    private const int StatusPollMilliseconds = 800;
    private const int MaximumStatusPolls = 20;
    private static readonly ConditionalWeakTable<ControlCenterClient, TuningSessionState> _sessions = new();
    private readonly ControlCenterClient _client;
    private readonly string _page;
    private readonly TuningSessionState _session;
    private readonly DispatcherTimer _previewTimer;
    private readonly DispatcherTimer _statusTimer;
    private readonly HashSet<string> _pendingPreviewKeys = new(StringComparer.Ordinal);
    private readonly Dictionary<string, TuningFieldViewModel> _fieldDictionary = new(StringComparer.Ordinal);
    private readonly Dictionary<string, object?> _notifiedState = new(StringComparer.Ordinal);
    private CancellationToken _pageToken;
    private Task _operationTask = Task.CompletedTask;
    private Task _previewTask = Task.CompletedTask;
    private Task _statusTask = Task.CompletedTask;
    private bool _isActive;
    private bool _defaultsAreUnsaved;
    private int _remainingStatusPolls;
    private bool _isVoicePreviewRunning;

    public TuningViewModel(ControlCenterClient client, string page)
    {
        _client = client;
        _page = page;
        _session = _sessions.GetValue(client, static _ => new TuningSessionState());
        Title = page switch
        {
            "ai" => "对话与陪伴",
            "voice" => "声音",
            "character" => "角色与外观",
            _ => throw new ArgumentOutOfRangeException(nameof(page))
        };
        _previewTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(PreviewDebounceMilliseconds) };
        _statusTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(StatusPollMilliseconds) };
        _previewTimer.Tick += OnPreviewTimerTick;
        _statusTimer.Tick += OnStatusTimerTick;
        _session.Pages.Add(new WeakReference<TuningViewModel>(this));
    }

    public event PropertyChangedEventHandler? PropertyChanged;
    public SettingsSession? Settings { get; set; }

    public ObservableCollection<TuningGroupViewModel> Groups { get; } = [];
    public ObservableCollection<TuningSectionViewModel> PrimarySections { get; } = [];
    public ObservableCollection<TuningSectionViewModel> AdvancedSections { get; } = [];
    public ObservableCollection<TuningCategoryViewModel> EditorCategories { get; } = [];
    private TuningCategoryViewModel? _selectedCategory;
    public TuningCategoryViewModel? SelectedCategory
    {
        get => _selectedCategory;
        set
        {
            if (ReferenceEquals(_selectedCategory, value)) return;
            _selectedCategory = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(SelectedCategory)));
        }
    }
    public ObservableCollection<TuningActionMetadata> Actions { get; } = [];
    public ObservableCollection<TuningActionMetadata> CharacterExpressionActions { get; } = [];
    public ObservableCollection<TuningActionMetadata> CharacterExtraActions { get; } = [];
    public ObservableCollection<TuningActionMetadata> CharacterWalkActions { get; } = [];
    public ObservableCollection<TuningActionMetadata> CharacterSceneActions { get; } = [];
    public bool HasCharacterSceneActions => CharacterSceneActions.Count != 0;
    public ObservableCollection<TuningActionMetadata> CompanionStateActions { get; } = [];
    public ObservableCollection<TuningFieldViewModel> CompanionRoutineFields { get; } = [];
    public ObservableCollection<TuningFieldViewModel> CharacterFeedbackFields { get; } = [];
    public ObservableCollection<TuningSectionViewModel> CharacterMotionSections { get; } = [];
    public bool HasCompanionRoutine => CompanionRoutineFields.Count != 0 || CompanionStateActions.Count != 0;
    public bool IsDailyCompanionRoutine => GetFieldText("companionRoutine.mode") == "daily";
    public bool IsCycleCompanionRoutine => GetFieldText("companionRoutine.mode") == "cycle";
    public ObservableCollection<TuningActionMetadata> DesktopLifeActions { get; } = [];
    public ObservableCollection<TuningActionMetadata> MoreActions { get; } = [];
    public bool HasMoreActions => MoreActions.Count != 0;
    public string SelectedExpression { get; set; } = "smile";
    public string SelectedCharacterExtra { get; set; } = "pose.welcome";
    public bool IsAi => _page == "ai";
    public bool IsVoice => _page == "voice";
    public bool IsCharacter => _page == "character";
    /// <summary>Appearance choices remain owned by the native host, including availability.</summary>
    public IReadOnlyList<TuningOptionMetadata> CharacterAppearanceOptions =>
        _fieldDictionary.TryGetValue("character.appearanceId", out TuningFieldViewModel? appearanceField)
            ? appearanceField.Options : [];
    public string SelectedCharacterAppearanceId => GetFieldText("character.appearanceId");
    public bool CanSelectCharacterAppearance => IsCharacter && CanEdit && Settings?.CanEdit != false
        && _fieldDictionary.TryGetValue("character.appearanceId", out TuningFieldViewModel? appearanceField) && appearanceField.IsEnabled;
    public bool IsVoiceEnabled => _fieldDictionary.TryGetValue("voice.enabled", out TuningFieldViewModel? editor) && editor.BooleanValue;
    public bool HasCredential => _fieldDictionary.TryGetValue("dialogue.deepSeek.apiKey", out TuningFieldViewModel? editor) && editor.HasStoredValue;
    public bool HasAdvancedSections => AdvancedSections.Count != 0;
    public string AdvancedTitle => IsCharacter ? "可选姿势与高级设置" : "高级语音设置";
    public bool HasNativeStatus => !string.IsNullOrWhiteSpace(NativeStatus);
    public bool NeedsAttention => HasGroups && !IsLoadingModels && (IsVoice
        ? IsVoiceEnabled && !NativeStatus.Contains("语音服务已就绪", StringComparison.Ordinal)
        : IsAi && HasNativeStatus && NativeStatus != "配置由小棉管理");
    public TuningActionMetadata? ApplyModelAction => Actions.FirstOrDefault(action => action.Id == "applyModel");
    public TuningActionMetadata? PreviewVoiceAction => Actions.FirstOrDefault(action => action.Id == "previewVoice");
    public TuningActionMetadata? StopPreviewAction => Actions.FirstOrDefault(action => action.Id == "stopPreview");
    public TuningActionMetadata? StopWalkPreviewAction => Actions.FirstOrDefault(action => action.Id == "animation:stop");
    public bool HasInvalidValues => _fieldDictionary.Values.Any(editor => editor.HasValidationError);
    public string ServiceModel => GetFieldText(IsVoice ? "voice.voiceProfile" : "dialogue.effectiveModel");
    public string ProviderName => GetFieldText("dialogue.provider") == "deepseek" ? "DeepSeek" : "Ollama · 本地模型";
    public string Title { get; private set; }
    public string Description { get; private set; } = "正在读取小棉的当前设置…";
    public string NativeStatus { get; private set; } = string.Empty;
    public string StatusMessage { get; private set; } = "正在连接小棉…";
    public string FailureMessage { get; private set; } = string.Empty;
    public bool IsBusy { get; private set; }
    public bool IsPreviewing { get; private set; }
    public bool IsLoadingModels { get; private set; }
    public bool IsSaveProtected { get; private set; }
    public bool HasFailure => FailureMessage.Length != 0;
    public bool HasGroups => Groups.Count != 0;
    public bool HasActions => Actions.Count != 0;
    public bool IsEmpty => !HasGroups;
    public bool CanEdit => _isActive && HasGroups && !IsBusy && _session.OperationGate.CurrentCount != 0;
    public bool CanRefresh => _isActive && !IsBusy;
    public bool CanRefreshModels => CanEdit && _page != "character" && !IsLoadingModels;
    public bool SupportsModelRefresh => _page != "character";
    public bool CanSave => CanEdit && !IsSaveProtected && !_fieldDictionary.Values.Any(item => item.HasValidationError);
    public bool HasUnsavedChanges => _defaultsAreUnsaved || _fieldDictionary.Values.Any(item => item.IsDirty);
    public string ChangeStatus => HasUnsavedChanges ? "有未保存的更改" : "设置已同步";
    public string PreviewStatus => "支持实时生效的设置会自动预览";

    #endregion

    #region Lifecycle and page operations

    public async Task ActivateAsync(CancellationToken cancellationToken)
    {
        // A cached page may re-enter before its cancelled previous request has unwound.
        await Task.WhenAll(_operationTask, _previewTask, _statusTask);
        if (cancellationToken.IsCancellationRequested)
        {
            return;
        }

        _pageToken = cancellationToken;
        _isActive = true;
        await RunOperationAsync("tuning.get");
        foreach (TuningFieldViewModel field in _fieldDictionary.Values)
        {
            if (field.IsDirty && field.CanLiveApply)
            {
                _pendingPreviewKeys.Add(field.Key);
            }
        }
        SchedulePreview();
    }

    public void Deactivate()
    {
        _isActive = false;
        CancelQueuedVoicePreview();
        _previewTimer.Stop();
        _statusTimer.Stop();
        NotifyPageChanged();
    }

    public Task RefreshAsync() => RunOperationAsync("tuning.get");
    public Task SaveAsync() => RunOperationAsync("tuning.save");
    internal Task SaveAllAsync(Func<CancellationToken, Task<bool>> saveGeneral) =>
        RunOperationAsync("tuning.save", saveGeneral: saveGeneral);
    public Task ReloadAsync() => RunOperationAsync("tuning.reload");
    public Task RestoreDefaultsAsync() => RunOperationAsync("tuning.defaults");
    public Task RefreshModelsAsync() => RunOperationAsync("tuning.models");
    public Task InvokeActionAsync(TuningActionMetadata action)
    {
        if (CanEdit && action.IsEnabled && IsCharacter && action.Id == "desktop.openControls")
        {
            // The scene choice is an explicit unsaved edit. Starting the action
            // immediately stops its debounce timer and submits this revision
            // after any already-running preview, retaining the normal Save flow.
            // Preserve the selected realistic scene, including unsaved drafts.
            if (_fieldDictionary.TryGetValue("desktop.sceneId", out TuningFieldViewModel? scene)
                && scene.TextValue == "static")
                scene.TextValue = "realistic_reading_v1";
            // Entering the scene also changes the display mode, even when the
            // realistic scene itself was already saved on a previous visit.
            if (Settings?.General is { HasData: true } general)
                general.DisplayMode = "desktop";
        }
        return RunOperationAsync("tuning.action", action.Id);
    }
    /// <summary>Submits only the chosen path; native code owns checks, loading and persistence.</summary>
    public async Task SelectModelFolderAsync(string modelDirectory)
    {
        if (!CanEdit || !_fieldDictionary.TryGetValue("voice.modelDir", out TuningFieldViewModel? field)) return;
        if (!field.Options.Any(option => option.Value == modelDirectory))
            field.Options.Add(new TuningOptionMetadata(modelDirectory, modelDirectory));
        field.TextValue = modelDirectory;
        await RunOperationAsync("tuning.action", "selectModelFolder");
    }
    public Task LoadMoreOptionsAsync(TuningFieldViewModel field) => field.HasMoreOptions
        ? RunOperationAsync("tuning.get", optionField: field.Key, optionOffset: field.NextOptionsOffset)
        : Task.CompletedTask;

    private Task RunOperationAsync(
        string method,
        string? action = null,
        string? optionField = null,
        int? optionOffset = null,
        Func<CancellationToken, Task<bool>>? saveGeneral = null)
    {
        if (!_isActive || IsBusy || _pageToken.IsCancellationRequested)
        {
            return Task.CompletedTask;
        }

        _operationTask = RunOperationCoreAsync(method, action, optionField, optionOffset, _pageToken, saveGeneral);
        return _operationTask;
    }

    private async Task RunOperationCoreAsync(
        string method,
        string? action,
        string? optionField,
        int? optionOffset,
        CancellationToken cancellationToken,
        Func<CancellationToken, Task<bool>>? saveGeneral = null)
    {
        if (method is "tuning.reload" or "tuning.defaults") CancelQueuedVoicePreview();
        IsBusy = true;
        bool ownsGlobalOperation = false;
        Dictionary<TuningViewModel, Dictionary<string, long>>? draftRevisions = null;
        _previewTimer.Stop();
        _statusTimer.Stop();
        NotifyPageChanged();

        try
        {
            // Let a sent preview finish before save/reload/defaults. Unsent previews are
            // represented by the draft submitted below and cannot race a later operation.
            if (method is "tuning.save" or "tuning.reload" or "tuning.defaults")
            {
                await _session.OperationGate.WaitAsync(cancellationToken);
                ownsGlobalOperation = true;
                if (method is "tuning.reload" or "tuning.defaults") _session.IsPreviewPaused = true;
                foreach (TuningViewModel peer in GetSessionPages())
                {
                    peer.NotifyPageChanged();
                }
                foreach (TuningViewModel peer in GetSessionPages())
                {
                    if (!ReferenceEquals(peer, this))
                    {
                        await Task.WhenAll(peer._previewTask, peer._statusTask).WaitAsync(cancellationToken);
                    }
                }
            }
            await Task.WhenAll(_previewTask, _statusTask).WaitAsync(cancellationToken);
            cancellationToken.ThrowIfCancellationRequested();
            draftRevisions = GetSessionPages().ToDictionary(page => page,
                page => page._fieldDictionary.ToDictionary(pair => pair.Key, pair => pair.Value.Revision));
            if (method == "tuning.save")
            {
                TuningViewModel? invalidPage = GetSessionPages().FirstOrDefault(page => page.HasInvalidValues || page.IsSaveProtected);
                if (invalidPage is not null)
                {
                    FailureMessage = $"请检查「{invalidPage.Title}」的数值或保存保护状态，更改尚未保存。";
                    return;
                }
                if (saveGeneral is not null && !await saveGeneral(cancellationToken))
                {
                    FailureMessage = "常规或预设保存失败，全部未提交的更改已保留，请重试。";
                    return;
                }
            }
            if (method == "tuning.save" && !await FlushOtherPageDraftsAsync(draftRevisions, cancellationToken))
            {
                return;
            }
            var changedValues = new Dictionary<string, object>(StringComparer.Ordinal);
            bool isCompanionStateAction = method == "tuning.action" && CompanionStateActions.Any(candidate => candidate.Id == action);
            if ((method is "tuning.save" or "tuning.action" or "tuning.models")
                && action is not ("stopPreview" or "animation:stop") && !isCompanionStateAction)
            {
                foreach (TuningFieldViewModel field in _fieldDictionary.Values)
                {
                    if (field.Key.StartsWith("companionRoutine.", StringComparison.Ordinal)) continue;
                    bool canSubmitSecret = method == "tuning.save" && field.TextValue.Length != 0;
                    if ((field.IsDirty || _defaultsAreUnsaved) && field.IsEditable && (!field.IsSecret || canSubmitSecret))
                    {
                        if (field.HasValidationError)
                        {
                            FailureMessage = "请先填写有效的设置，再保存或预览。";
                            return;
                        }
                        changedValues.Add(field.Key, field.GetTransportValue());
                    }
                }
            }

            // Current-page values are captured after peer previews; later edits belong to the next save.
            draftRevisions[this] = _fieldDictionary.ToDictionary(pair => pair.Key, pair => pair.Value.Revision);
            var parameters = new Dictionary<string, object> { ["page"] = _page, ["values"] = changedValues };
            if (method == "tuning.save")
            {
                // Deferred schedules join the final save so peer previews cannot acknowledge or apply them.
                var routineValueDictionary = new Dictionary<string, object>(StringComparer.Ordinal);
                foreach (TuningViewModel page in GetSessionPages().Where(page => page.IsCharacter))
                {
                    foreach (TuningFieldViewModel field in page.CompanionRoutineFields)
                    {
                        if (!field.IsEditable || (!field.IsDirty && !page._defaultsAreUnsaved)) continue;
                        routineValueDictionary[field.Key] = field.GetTransportValue();
                        draftRevisions[page][field.Key] = field.Revision;
                    }
                }
                if (routineValueDictionary.Count != 0) parameters.Add("routineValues", routineValueDictionary);
            }
            if (action is not null)
            {
                parameters.Add("action", action);
            }
            if (optionField is not null && optionOffset.HasValue)
            {
                parameters.Add("optionField", optionField);
                parameters.Add("optionOffset", optionOffset.Value);
            }
            if (method == "tuning.models")
            {
                foreach (TuningFieldViewModel field in _fieldDictionary.Values)
                {
                    field.ResetOptionCache();
                }
            }
            JsonElement response = await _client.RequestAsync(method, parameters, cancellationToken);
            if (method is not ("tuning.save" or "tuning.reload" or "tuning.defaults"))
            {
                cancellationToken.ThrowIfCancellationRequested();
            }
            bool replaceDrafts = method is "tuning.save" or "tuning.reload" or "tuning.defaults";
            TuningSnapshot snapshot = ApplySnapshot(response, replaceDrafts, draftRevisions[this],
                changedValues.Keys.ToHashSet(StringComparer.Ordinal), valuesOnly: replaceDrafts, ignoreNativeReset: action == "clearDeepSeekKey");
            FailureMessage = string.Empty;
            if (replaceDrafts) _session.IsPreviewPaused = false;
            bool didResetDrafts = replaceDrafts || (snapshot.ShouldResetDrafts && action != "clearDeepSeekKey");
            if (didResetDrafts)
            {
                _pendingPreviewKeys.RemoveWhere(key => draftRevisions[this].TryGetValue(key, out long revision)
                    && _fieldDictionary.TryGetValue(key, out TuningFieldViewModel? item) && item.Revision == revision);
                _defaultsAreUnsaved = method == "tuning.defaults" || action == "restoreBaseline";
            }
            if (method == "tuning.save" || snapshot.ResetScope == "all")
            {
                ResetSessionDrafts(hasUnsavedDefaults: method == "tuning.defaults", draftRevisions);
            }

            StatusMessage = method switch
            {
                "tuning.save" => "设置已保存。",
                "tuning.reload" => "已重新加载保存的设置。",
                "tuning.defaults" => "已恢复默认并应用预览，点击保存后保留。",
                "tuning.models" => "已开始刷新模型列表。",
                "tuning.action" => "操作已提交。",
                _ => "已读取当前设置。"
            };
            if (method is "tuning.action" or "tuning.models" || IsLoadingModels || _isVoicePreviewRunning)
            {
                _remainingStatusPolls = MaximumStatusPolls;
                _statusTimer.Start();
            }
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
        {
            FailureMessage = "操作未确认完成。更改仍保留，请重新连接后重试。";
        }
        catch (Exception exception)
        {
            ReportFailure(exception);
        }
        finally
        {
            if (ownsGlobalOperation)
            {
                _session.OperationGate.Release();
                foreach (TuningViewModel peer in GetSessionPages())
                {
                    peer.NotifyPageChanged();
                    peer.SchedulePreview();
                }
            }
            IsBusy = false;
            NotifyPageChanged();
            SchedulePreview();
        }
    }

    #endregion

    #region Shared transient drafts

    private List<TuningViewModel> GetSessionPages()
    {
        // The registry contains only UI drafts and is confined to the WPF dispatcher.
        // Weak entries do not retain navigation pages after their owning window closes.
        List<WeakReference<TuningViewModel>> references = _session.Pages;
        var pageList = new List<TuningViewModel>();
        references.RemoveAll(reference => !reference.TryGetTarget(out _));
        foreach (WeakReference<TuningViewModel> reference in references)
        {
            if (reference.TryGetTarget(out TuningViewModel? page))
            {
                pageList.Add(page);
            }
        }
        return pageList;
    }

    private async Task<bool> FlushOtherPageDraftsAsync(
        Dictionary<TuningViewModel, Dictionary<string, long>> draftRevisions, CancellationToken cancellationToken)
    {
        List<TuningViewModel> pageList = GetSessionPages();
        foreach (TuningViewModel page in pageList)
        {
            if (page._fieldDictionary.Values.Any(field => field.IsDirty && field.HasValidationError))
            {
                FailureMessage = $"请先在「{page.Title}」页面填写有效数值，再保存全部设置。";
                return false;
            }
        }

        foreach (TuningViewModel page in pageList)
        {
            if (ReferenceEquals(page, this))
            {
                continue;
            }

            var changedValues = new Dictionary<string, object>(StringComparer.Ordinal);
            var submittedRevisions = new Dictionary<string, long>(StringComparer.Ordinal);
            draftRevisions[page] = page._fieldDictionary.ToDictionary(pair => pair.Key, pair => pair.Value.Revision);
            foreach (TuningFieldViewModel field in page._fieldDictionary.Values)
            {
                if (field.Key.StartsWith("companionRoutine.", StringComparison.Ordinal)) continue;
                if ((field.IsDirty || page._defaultsAreUnsaved) && field.IsEditable && !field.IsSecret)
                {
                    changedValues.Add(field.Key, field.GetTransportValue());
                    submittedRevisions.Add(field.Key, field.Revision);
                }
            }
            if (changedValues.Count == 0)
            {
                continue;
            }

            JsonElement response = await _client.RequestAsync("tuning.preview",
                new { page = page._page, values = changedValues }, cancellationToken);
            cancellationToken.ThrowIfCancellationRequested();
            page.ApplySnapshot(response, replaceDrafts: false, submittedRevisions, valuesOnly: true);
            page._pendingPreviewKeys.RemoveWhere(key => submittedRevisions.TryGetValue(key, out long revision)
                && page._fieldDictionary.TryGetValue(key, out TuningFieldViewModel? item) && item.Revision == revision);
            page.NotifyPageChanged();
        }
        return true;
    }

    private void ResetSessionDrafts(bool hasUnsavedDefaults,
        IReadOnlyDictionary<TuningViewModel, Dictionary<string, long>>? draftRevisions = null)
    {
        foreach (TuningViewModel page in GetSessionPages())
        {
            page._previewTimer.Stop();
            page._statusTimer.Stop();
            page.CancelPendingVoiceAudition();
            page._defaultsAreUnsaved = hasUnsavedDefaults;
            foreach (TuningFieldViewModel field in page._fieldDictionary.Values)
            {
                if (draftRevisions is not null && (!draftRevisions.TryGetValue(page, out Dictionary<string, long>? revisions)
                    || !revisions.TryGetValue(field.Key, out long revision) || revision != field.Revision)) continue;
                page._pendingPreviewKeys.Remove(field.Key);
                field.ClearDraftState();
            }
            page.NotifyPageChanged();
        }
    }

    #endregion

    #region Debounced native preview and status refresh

    private void OnFieldEdited(object? sender, EventArgs e)
    {
        if (sender is not TuningFieldViewModel field)
        {
            return;
        }

        FailureMessage = string.Empty;
        OnVoiceMixerFieldEdited(field);
        if (field.CanLiveApply && !field.IsSecret)
        {
            _pendingPreviewKeys.Add(field.Key);
            SchedulePreview();
        }
        NotifyPageChanged();
    }

    private void SchedulePreview()
    {
        _previewTimer.Stop();
        if (CanEdit && !_session.IsPreviewPaused && !IsPreviewing && !HasFailure && _pendingPreviewKeys.Count != 0)
        {
            _previewTimer.Start();
        }
    }

    private async void OnPreviewTimerTick(object? sender, EventArgs e)
    {
        _previewTimer.Stop();
        if (!CanEdit || IsPreviewing)
        {
            return;
        }

        _previewTask = ApplyPendingPreviewAsync(_pageToken);
        await _previewTask;
    }

    private async Task ApplyPendingPreviewAsync(CancellationToken cancellationToken)
    {
        var changedValues = new Dictionary<string, object>(StringComparer.Ordinal);
        var submittedRevisionDictionary = new Dictionary<string, long>(StringComparer.Ordinal);
        foreach (string key in _pendingPreviewKeys)
        {
            if (_fieldDictionary.TryGetValue(key, out TuningFieldViewModel? field)
                && field.CanLiveApply && !field.IsSecret && !field.HasValidationError)
            {
                changedValues.Add(key, field.GetTransportValue());
                submittedRevisionDictionary.Add(key, field.Revision);
            }
        }
        _pendingPreviewKeys.ExceptWith(changedValues.Keys);
        if (changedValues.Count == 0)
        {
            return;
        }

        IsPreviewing = true;
        NotifyPageChanged();
        try
        {
            JsonElement response = await _client.RequestAsync("tuning.preview",
                new { page = _page, values = changedValues }, cancellationToken);
            cancellationToken.ThrowIfCancellationRequested();
            ApplySnapshot(response, replaceDrafts: false, submittedRevisionDictionary, valuesOnly: true);
            StatusMessage = "实时预览已应用，点击保存后保留。";
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
        {
            _pendingPreviewKeys.UnionWith(changedValues.Keys);
        }
        catch (Exception exception)
        {
            _pendingPreviewKeys.UnionWith(changedValues.Keys);
            ReportFailure(exception);
        }
        finally
        {
            IsPreviewing = false;
            NotifyPageChanged();
            SchedulePreview();
        }
    }

    private async void OnStatusTimerTick(object? sender, EventArgs e)
    {
        if (!_isActive || (_remainingStatusPolls <= 0 && !IsLoadingModels && !_isVoicePreviewRunning && !_voicePreviewQueued))
        {
            _statusTimer.Stop();
            return;
        }
        if (!CanEdit || IsPreviewing || !_statusTask.IsCompleted)
        {
            return;
        }

        if (_remainingStatusPolls > 0) _remainingStatusPolls--;
        _statusTask = RefreshStatusAsync(_pageToken);
        await _statusTask;
        await CompleteQueuedVoicePreviewAsync();
    }

    private async Task RefreshStatusAsync(CancellationToken cancellationToken)
    {
        try
        {
            JsonElement response = await _client.RequestAsync("tuning.get", new { page = _page }, cancellationToken);
            cancellationToken.ThrowIfCancellationRequested();
            ApplySnapshot(response, replaceDrafts: false);
            NotifyPageChanged();
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
        {
            // A hidden page has no polling work to finish.
        }
        catch (Exception exception)
        {
            _statusTimer.Stop();
            ReportFailure(exception);
            NotifyPageChanged();
        }
    }

    #endregion

    #region Snapshot reconciliation and failures

    internal string GetFieldText(string key) => _fieldDictionary.TryGetValue(key, out TuningFieldViewModel? field)
        ? field.TextValue : string.Empty;

    /// <summary>Stages a known appearance through the existing live preview and global save pipeline.</summary>
    internal bool TrySelectCharacterAppearance(string appearanceId)
    {
        if (!CanSelectCharacterAppearance || !CharacterAppearanceOptions.Any(option => option.Value == appearanceId))
            return false;
        _fieldDictionary["character.appearanceId"].TextValue = appearanceId;
        return true;
    }

    internal void ClearSecrets()
    {
        foreach (TuningFieldViewModel field in _fieldDictionary.Values) field.ClearSecret();
        NotifyPageChanged();
    }

    private void BuildPresentationSections()
    {
        string? selectedTitle = SelectedCategory?.Title;
        PrimarySections.Clear();
        AdvancedSections.Clear();
        CharacterFeedbackFields.Clear();
        CharacterMotionSections.Clear();
        foreach (TuningGroupViewModel group in Groups)
        {
            TuningFieldViewModel[] fields = group.Fields.ToArray();
            if (IsCharacter && group.Id == "appearance")
            {
                foreach (TuningFieldViewModel field in fields.Where(field => field.Key is "character.effectsEnabled" or "character.posesEnabled"))
                    CharacterFeedbackFields.Add(field);
                CharacterMotionSections.Add(new TuningSectionViewModel("轻量动态", "启用后轻轻左右移动、上下漂浮；行走和互动会接管动作。",
                    fields.Where(field => field.Key == "character.ambientMotionEnabled")));
            }
            if (IsAi && group.Id == "provider")
            {
                string[] primaryKeys = ["dialogue.provider", "dialogue.ollama.model", "dialogue.deepSeek.model"];
                var section = new TuningSectionViewModel("对话服务", "在线 API 或本地模型", fields.Where(field => primaryKeys.Contains(field.Key)));
                section.Details.Add(new TuningSectionViewModel("凭据与服务详情", "留空保留已保存的密钥", fields.Where(field => !primaryKeys.Contains(field.Key))));
                PrimarySections.Add(section);
            }
            else if (IsAi && group.Id == "proactive")
            {
                string[] frequencyKeys = ["proactive.idleMinutes", "proactive.cooldownMinutes", "proactive.maxPerDay"];
                TuningFieldViewModel[] quietFields = fields.Where(field => field.Key.StartsWith("proactive.quiet", StringComparison.Ordinal)).ToArray();
                var section = new TuningSectionViewModel("主动陪伴", "在合适的时候，让小棉主动和你聊聊。",
                    fields.Where(field => !frequencyKeys.Contains(field.Key) && !quietFields.Contains(field))) { HasProactivePreset = true };
                section.Details.Add(new TuningSectionViewModel("自定义频率", "空闲间隔、冷却时间与每日上限", fields.Where(field => frequencyKeys.Contains(field.Key))));
                PrimarySections.Add(section);
                PrimarySections.Add(new TuningSectionViewModel("免打扰", "安静时段暂停主动陪伴，可跨越午夜。", quietFields));
            }
            else if (IsVoice && group.Id == "voice")
            {
                string[] detailKeys = ["voice.engine", "voice.effectiveModel", "voice.customVoiceInstruct", "voice.customVoiceSpeaker"];
                var section = new TuningSectionViewModel("小棉的声音", "选择模型与音色，再听听是否合你心意。", fields.Where(field => !detailKeys.Contains(field.Key) && field.Key != "voice.enabled"))
                {
                    HasVoiceActions = true,
                    HeaderToggle = fields.FirstOrDefault(field => field.Key == "voice.enabled")
                };
                section.Details.Add(new TuningSectionViewModel("模型与风格详情", "当前运行模型及风格指令", fields.Where(field => detailKeys.Contains(field.Key))));
                PrimarySections.Add(section);
            }
            else if (IsCharacter && group.Id == "desktopLife")
            {
                PrimarySections.Add(new TuningSectionViewModel(group.Title, group.Description, fields)
                {
                    HasDesktopLifeActions = true
                });
            }
            else if (IsCharacter && group.Id == "appearance")
            {
                string[] extraKeys = ["character.posesEnabled", "character.ambientMotionEnabled"];
                PrimarySections.Add(new TuningSectionViewModel(group.Title, group.Description,
                    fields.Where(field => !extraKeys.Contains(field.Key))) { HasCharacterActions = true });
                AdvancedSections.Add(new TuningSectionViewModel("互动反馈与素材预览", "选择是否显示互动反馈，也可单独预览现有姿势和特效。",
                    fields.Where(field => field.Key == "character.posesEnabled")) { HasCharacterExtraActions = true });
                AdvancedSections.Add(new TuningSectionViewModel("轻量动态", "调整呼吸起伏与轻微摇摆。",
                    fields.Where(field => field.Key == "character.ambientMotionEnabled")));
            }
            else if (IsCharacter && group.Id == "walkingPreview")
            {
                PrimarySections.Add(new TuningSectionViewModel(group.Title, group.Description, fields)
                {
                    HasCharacterWalkActions = true
                });
            }
            else if (IsCharacter && group.Id == "characterScene")
            {
                PrimarySections.Add(new TuningSectionViewModel(group.Title, group.Description, fields)
                {
                    HasCharacterSceneActions = true
                });
            }
            else if (IsCharacter && group.Id == "placement")
            {
                string[] positionKeys = ["character.placement.x", "character.placement.y"];
                var section = new TuningSectionViewModel("桌面位置", "选择显示器，调整小棉在桌面上的大小。",
                    fields.Where(field => !positionKeys.Contains(field.Key)).OrderBy(field => field.Key == "desktop.targetMonitorDevice" ? 0 : 1));
                section.Details.Add(new TuningSectionViewModel("精确位置", "使用原生坐标；真实位置与动作请在桌面查看。", fields.Where(field => positionKeys.Contains(field.Key))));
                PrimarySections.Add(section);
            }
            else if (IsCharacter && group.Id == "life")
            {
                AdvancedSections.Add(new TuningSectionViewModel("呼吸与待机细节", "调整节奏与动作强度", fields));
            }
            else if ((IsVoice && group.Id is "sampling" or "streaming" or "segmentation")
                || (IsCharacter && group.Id is "roam" or "idle" or "thinking" or "reacting"))
            {
                AdvancedSections.Add(new TuningSectionViewModel(group.Title, group.Description, fields));
            }
            else
            {
                // Unknown groups stay visible, with every field and native editor intact.
                PrimarySections.Add(new TuningSectionViewModel(group.Title, group.Description, fields));
            }
        }

        // Put the visible floating loop next to its switch; retain every advanced editor below it.
        if (IsCharacter)
            foreach (string id in new[] { "idle", "life", "roam", "thinking", "reacting" })
                if (Groups.FirstOrDefault(group => group.Id == id) is TuningGroupViewModel group)
                    CharacterMotionSections.Add(new TuningSectionViewModel(group.Title, group.Description, group.Fields));

        // Tabs expose every section directly; reuse the existing editors so drafts and previews survive navigation.
        EditorCategories.Clear();
        if (IsCharacter && CharacterAppearanceOptions.Any(option => option.Value.Contains("_pixel_", StringComparison.Ordinal)))
            EditorCategories.Add(new TuningCategoryViewModel("像素衣橱", [], IsPixelWardrobe: true));
        foreach (TuningSectionViewModel section in PrimarySections)
            EditorCategories.Add(new TuningCategoryViewModel(section.Title, [section, .. section.Details]));
        if (AdvancedSections.Count != 0)
            EditorCategories.Add(new TuningCategoryViewModel(IsCharacter ? "动作与互动" : "高级参数", AdvancedSections.ToArray()));
        SelectedCategory = EditorCategories.FirstOrDefault(category => category.Title == selectedTitle) ?? EditorCategories.FirstOrDefault();
    }

    private TuningSnapshot ApplySnapshot(
        JsonElement response,
        bool replaceDrafts,
        IReadOnlyDictionary<string, long>? submittedRevisions = null,
        IReadOnlySet<string>? acknowledgedKeys = null,
        bool valuesOnly = false,
        bool ignoreNativeReset = false)
    {
        TuningSnapshot snapshot = response.Deserialize<TuningSnapshot>()
            ?? throw new InvalidDataException("Missing tuning snapshot.");
        if (snapshot.Page != _page || snapshot.Groups is null || snapshot.Actions is null)
        {
            throw new InvalidDataException("Unexpected tuning page snapshot.");
        }
        // Deleting a credential is immediate, but must not acknowledge unrelated drafts.
        replaceDrafts |= snapshot.ShouldResetDrafts && !ignoreNativeReset;
        bool updateForm = !valuesOnly || !HasGroups;
        if (IsLoadingModels && !snapshot.IsLoadingModels)
        {
            foreach (TuningFieldViewModel field in _fieldDictionary.Values)
            {
                field.ResetOptionCache();
            }
        }

        var receivedKeySet = new HashSet<string>(StringComparer.Ordinal);
        bool sameLayout = Groups.Select(group => group.Id).SequenceEqual(snapshot.Groups.Select(group => group.Id));
        foreach (TuningGroupMetadata group in snapshot.Groups)
        {
            if (group.Fields is null || string.IsNullOrWhiteSpace(group.Id))
            {
                throw new InvalidDataException("Invalid tuning group metadata.");
            }
            TuningGroupViewModel? existingGroup = Groups.FirstOrDefault(candidate => candidate.Id == group.Id);
            sameLayout &= existingGroup is not null
                && existingGroup.Fields.Select(field => field.Key).SequenceEqual(group.Fields.Select(field => field.Key));
            foreach (TuningFieldMetadata metadata in group.Fields)
            {
                if (string.IsNullOrWhiteSpace(metadata.Key) || !receivedKeySet.Add(metadata.Key))
                {
                    throw new InvalidDataException("Invalid or repeated tuning field.");
                }

                if (!_fieldDictionary.TryGetValue(metadata.Key, out TuningFieldViewModel? field))
                {
                    if (!updateForm) continue;
                    field = new TuningFieldViewModel(metadata);
                    field.Edited += OnFieldEdited;
                    _fieldDictionary.Add(metadata.Key, field);
                }
                else
                {
                    bool matchesSubmission = submittedRevisions is not null
                        && submittedRevisions.TryGetValue(metadata.Key, out long revision)
                        && revision == field.Revision
                        && (acknowledgedKeys is null || acknowledgedKeys.Contains(metadata.Key));
                    bool hasNewerDraft = submittedRevisions is not null
                        && submittedRevisions.TryGetValue(metadata.Key, out long submittedRevision)
                        && submittedRevision != field.Revision;
                    bool resetDraft = replaceDrafts && !hasNewerDraft;
                    field.UpdateMetadata(metadata, resetDraft || !field.IsDirty || matchesSubmission, resetDraft);
                }
            }
        }

        if (updateForm)
        {
            foreach (string removedKey in _fieldDictionary.Keys.Except(receivedKeySet).ToArray())
            {
                _fieldDictionary[removedKey].Edited -= OnFieldEdited;
                _fieldDictionary[removedKey].ClearSecret();
                _fieldDictionary.Remove(removedKey);
                _pendingPreviewKeys.Remove(removedKey);
            }
        }

        // Keep field instances during previews so editing focus and newer drafts survive replies.
        if (updateForm && !sameLayout)
        {
            Groups.Clear();
            foreach (TuningGroupMetadata group in snapshot.Groups)
            {
                Groups.Add(new TuningGroupViewModel(group, group.Fields.Select(field => _fieldDictionary[field.Key])));
            }
            BuildPresentationSections();
        }

        if (IsCharacter && EditorCategories.Any(category => category.IsPixelWardrobe)
            != CharacterAppearanceOptions.Any(option => option.Value.Contains("_pixel_", StringComparison.Ordinal)))
            BuildPresentationSections();

        // Option availability and action enabled state may depend on the acknowledged values.
        // Their collections already suppress unchanged entries; keep those dependencies current.
        CollectionUpdates.Apply(Actions, snapshot.Actions);
        CollectionUpdates.Apply(DesktopLifeActions, snapshot.Actions.Where(action => IsCharacter
            && action.Category == "desktopLife").ToArray());
        CollectionUpdates.Apply(CharacterExpressionActions, snapshot.Actions.Where(action => IsCharacter
            && (action.Category == "expression"
                // Compatibility with hosts published before action categories.
                // New hosts own the catalog; new expressions need no UI allowlist change.
                || (string.IsNullOrEmpty(action.Category) && action.Id is
                    ("idle" or "smile" or "happy" or "shy" or "thinking" or "surprised"
                    or "sad" or "sleepy" or "wink" or "starry" or "curious"
                    or "laughing" or "excited" or "proud" or "relieved" or "touched"
                    or "worried" or "embarrassed" or "pouting" or "angry" or "determined"
                    or "serious" or "skeptical" or "bored" or "tired" or "crying"
                    or "mischievous" or "speechless")))).ToArray());
        CollectionUpdates.Apply(CharacterExtraActions, snapshot.Actions.Where(action => IsCharacter
            && action.Id != "emotion.open"
            && (action.Category == "effect"
                || action.Id.StartsWith("pose.", StringComparison.Ordinal)
                || action.Id.StartsWith("effect.", StringComparison.Ordinal))).ToArray());
        CollectionUpdates.Apply(CharacterWalkActions, snapshot.Actions.Where(action => IsCharacter
            && action.Id.StartsWith("animation:walk_", StringComparison.Ordinal)).ToArray());
        CollectionUpdates.Apply(CharacterSceneActions, snapshot.Actions.Where(action => IsCharacter
            && action.Category == "characterScene").ToArray());
        CollectionUpdates.Apply(CompanionStateActions, snapshot.Actions.Where(action => IsCharacter
            && action.Category == "companionState").ToArray());
        CollectionUpdates.Apply(CompanionRoutineFields, Groups.Where(group => IsCharacter && group.Id == "companionRoutine")
            .SelectMany(group => group.Fields).ToArray());
        if (!CharacterExpressionActions.Any(action => action.Id == SelectedExpression))
            SelectedExpression = CharacterExpressionActions.FirstOrDefault(action => action.Id == "smile")?.Id
                ?? CharacterExpressionActions.FirstOrDefault()?.Id ?? string.Empty;
        if (!CharacterExtraActions.Any(action => action.Id == SelectedCharacterExtra))
            SelectedCharacterExtra = CharacterExtraActions.FirstOrDefault(action => action.Id == "emotion.auto")?.Id
                ?? CharacterExtraActions.FirstOrDefault()?.Id ?? string.Empty;
        CollectionUpdates.Apply(MoreActions, snapshot.Actions.Where(action => action.Id is "clearDeepSeekKey" or "restoreBaseline"
            || (IsVoice && action.Id is not ("applyModel" or "previewVoice" or "stopPreview"))).ToArray());
        if (updateForm)
        {
            Description = _page switch
            {
                "ai" => "选择对话服务，让陪伴在合适的时候发生。",
                "voice" => "让小棉的声音，听起来更合你心意。",
                _ => "选择外观与表情，让小棉在聊天和互动中表达心情。"
            };
        }
        NativeStatus = snapshot.Status;
        IsLoadingModels = snapshot.IsLoadingModels;
        _isVoicePreviewRunning = snapshot.IsVoicePreviewRunning;
        IsSaveProtected = !snapshot.CanSave;
        return snapshot;
    }

    private void ReportFailure(Exception exception)
    {
        FailureMessage = exception switch
        {
            ControlCenterServerException serverException
                when serverException.Code is "unsupported_version" or "unknown_method" =>
                "控制中心与小棉的版本暂不兼容，请使用同一安装目录中的程序。",
            ControlCenterServerException serverException => serverException.Message,
            InvalidDataException or JsonException => "暂时无法读取小棉返回的设置，请确认程序版本一致后重试。",
            OperationCanceledException or TimeoutException => "小棉暂时没有响应。输入已保留，可以稍后重试。",
            IOException or UnauthorizedAccessException => "与小棉的连接已中断。请确认小棉仍在运行，然后点击重新连接。",
            _ => "操作暂时无法完成。输入已保留，请稍后重试。"
        };
        StatusMessage = "本次操作未完成。";
        Trace.TraceWarning("Control Center tuning request failed: {0}", exception.GetType().Name);
    }

    private void NotifyPageChanged()
    {
        NotifyStateValue(Title, nameof(Title));
        NotifyStateValue(Description, nameof(Description));
        NotifyStateValue(NativeStatus, nameof(NativeStatus));
        NotifyStateValue(StatusMessage, nameof(StatusMessage));
        NotifyStateValue(FailureMessage, nameof(FailureMessage));
        NotifyStateValue(IsBusy, nameof(IsBusy));
        NotifyStateValue(IsPreviewing, nameof(IsPreviewing));
        NotifyStateValue(IsLoadingModels, nameof(IsLoadingModels));
        NotifyStateValue(IsSaveProtected, nameof(IsSaveProtected));
        NotifyStateValue(HasFailure, nameof(HasFailure));
        NotifyStateValue(HasGroups, nameof(HasGroups));
        NotifyStateValue(HasActions, nameof(HasActions));
        NotifyStateValue(IsEmpty, nameof(IsEmpty));
        NotifyStateValue(CanEdit, nameof(CanEdit));
        NotifyStateValue(CanRefresh, nameof(CanRefresh));
        NotifyStateValue(CanRefreshModels, nameof(CanRefreshModels));
        NotifyStateValue(CanSave, nameof(CanSave));
        NotifyStateValue(HasUnsavedChanges, nameof(HasUnsavedChanges));
        NotifyStateValue(ChangeStatus, nameof(ChangeStatus));
        NotifyStateValue(PreviewStatus, nameof(PreviewStatus));
        NotifyStateValue(HasAdvancedSections, nameof(HasAdvancedSections));
        NotifyStateValue(HasNativeStatus, nameof(HasNativeStatus));
        NotifyStateValue(NeedsAttention, nameof(NeedsAttention));
        NotifyStateValue(ApplyModelAction, nameof(ApplyModelAction));
        NotifyStateValue(PreviewVoiceAction, nameof(PreviewVoiceAction));
        NotifyStateValue(StopPreviewAction, nameof(StopPreviewAction));
        NotifyStateValue(StopWalkPreviewAction, nameof(StopWalkPreviewAction));
        NotifyStateValue(HasCharacterSceneActions, nameof(HasCharacterSceneActions));
        NotifyStateValue(HasCompanionRoutine, nameof(HasCompanionRoutine));
        NotifyStateValue(IsDailyCompanionRoutine, nameof(IsDailyCompanionRoutine));
        NotifyStateValue(IsCycleCompanionRoutine, nameof(IsCycleCompanionRoutine));
        NotifyStateValue(HasInvalidValues, nameof(HasInvalidValues));
        NotifyStateValue(ServiceModel, nameof(ServiceModel));
        NotifyStateValue(ProviderName, nameof(ProviderName));
        NotifyStateValue(HasMoreActions, nameof(HasMoreActions));
        NotifyStateValue(SelectedExpression, nameof(SelectedExpression));
        NotifyStateValue(SelectedCharacterExtra, nameof(SelectedCharacterExtra));
        NotifyStateValue(IsVoiceEnabled, nameof(IsVoiceEnabled));
        NotifyStateValue(HasCredential, nameof(HasCredential));
        NotifyStateValue(SelectedCharacterAppearanceId, nameof(SelectedCharacterAppearanceId));
        NotifyStateValue(CanSelectCharacterAppearance, nameof(CanSelectCharacterAppearance));
        NotifyStateValue(string.Join('\n', CharacterAppearanceOptions.Select(option => option.Value + "|" + option.Label)),
            nameof(CharacterAppearanceOptions));
        NotifyVoiceMixerChanged();
        NotifyConsumerVoiceChanged();
        NotifyConsumerAiChanged();
    }

    private void NotifyStateValue<T>(T value, string name)
    {
        if (_notifiedState.TryGetValue(name, out object? previous) && Equals(previous, value)) return;
        _notifiedState[name] = value;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
    }

    #endregion

    /// <summary>Serializes global operations across cached pages; draft ownership stays with each page.</summary>
    private sealed class TuningSessionState
    {
        public List<WeakReference<TuningViewModel>> Pages { get; } = [];
        public SemaphoreSlim OperationGate { get; } = new(1, 1);
        public bool IsPreviewPaused { get; set; }
    }
}

/// <summary>Groups bound fields in the order supplied by the native host.</summary>
internal sealed class TuningGroupViewModel(TuningGroupMetadata metadata, IEnumerable<TuningFieldViewModel> fields)
{
    public string Id { get; } = metadata.Id;
    public string Title { get; } = metadata.Title;
    public string Description { get; } = metadata.Description;
    public bool HasDescription => Description.Length != 0;
    public ObservableCollection<TuningFieldViewModel> Fields { get; } = new(fields);
}

/// <summary>Organizes existing field instances without changing their native keys or values.</summary>
internal sealed class TuningSectionViewModel(string title, string description, IEnumerable<TuningFieldViewModel> fields)
{
    public string Title { get; } = title;
    public string Description { get; } = description;
    public bool HasDescription => Description.Length != 0;
    public TuningFieldViewModel[] Fields { get; } = fields.ToArray();
    public List<TuningSectionViewModel> Details { get; } = [];
    public bool HasVoiceActions { get; init; }
    public bool HasCharacterActions { get; init; }
    public bool HasCharacterExtraActions { get; init; }
    public bool HasCharacterWalkActions { get; init; }
    public bool HasCharacterSceneActions { get; init; }
    public bool HasDesktopLifeActions { get; init; }
    public bool HasProactivePreset { get; init; }
    public TuningFieldViewModel? HeaderToggle { get; init; }
    public bool HasHeaderToggle => HeaderToggle is not null;
}

internal sealed record TuningCategoryViewModel(string Title, TuningSectionViewModel[] Sections, bool IsPixelWardrobe = false);

/// <summary>Adapts one metadata value to WPF editors without knowing any runtime configuration keys.</summary>
internal sealed class TuningFieldViewModel : INotifyPropertyChanged
{
    #region Field bindings

    private TuningFieldMetadata _metadata;
    private string _textValue = string.Empty;
    private bool _booleanValue;
    private bool _isUpdating;
    private bool _hasLoadedMoreOptions;
    private int? _nextOptionsOffset;

    public TuningFieldViewModel(TuningFieldMetadata metadata)
    {
        _metadata = metadata;
        UpdateMetadata(metadata, replaceValue: true, clearDirty: true);
    }

    public event PropertyChangedEventHandler? PropertyChanged;
    public event EventHandler? Edited;
    public event EventHandler? SecretCleared;

    public string Key => _metadata.Key;
    public string Label => _metadata.Label;
    public string DisplayLabel
    {
        get
        {
            if (Key == "character.placement.scale") return "桌面角色大小";
            if (Key == "desktop.targetMonitorDevice") return "显示器";
            int unitStart = IsNumber ? Label.LastIndexOf('（') : -1;
            return unitStart > 0 && Label.EndsWith('）') ? Label[..unitStart] : Label;
        }
    }
    public string Unit
    {
        get
        {
            if (Key is "character.placement.scale" or "character.floatingScale" or "voice.playbackRate") return "×";
            int unitStart = IsNumber ? Label.LastIndexOf('（') : -1;
            return unitStart > 0 && Label.EndsWith('）') ? Label[(unitStart + 1)..^1] : string.Empty;
        }
    }
    public bool HasUnit => Unit.Length != 0;
    public string Description => _metadata.Description;
    public string Kind => _metadata.Kind;
    public bool HasDescription => Description.Length != 0;
    public bool IsEnabled => Kind == "readonly" || _metadata.IsEnabled;
    public bool IsEditable => Kind is "number" or "integer" or "boolean" or "choice" or "text" or "secret";
    public bool IsNumber => Kind is "number" or "integer";
    public bool IsDailyCompanionRoutineField => IsCompanionRoutineTime;
    public bool IsCycleCompanionRoutineField => Key is "companionRoutine.focusState" or "companionRoutine.focusMinutes" or "companionRoutine.restMinutes";
    public bool IsExactInteger => _metadata.IsExactInteger;
    public bool IsSecret => Kind == "secret";
    public bool HasStoredValue => _metadata.HasValue;
    public bool CanLiveApply => _metadata.CanLiveApply;
    public bool IsDirty { get; private set; }
    public long Revision { get; private set; }
    public double Minimum => _metadata.Minimum ?? double.MinValue;
    public double Maximum => _metadata.Maximum ?? double.MaxValue;
    public double Step => _metadata.Step is > 0 ? _metadata.Step.Value : 1;
    public int DecimalPlaces => Kind == "integer" ? 0 : 6;
    public bool HasSlider => _metadata.HasSlider && IsNumber && _metadata.Minimum.HasValue && _metadata.Maximum.HasValue;
    public int MaximumLength => _metadata.MaximumLength;
    private bool IsCompanionRoutineTime => Key is "companionRoutine.workStart" or "companionRoutine.studyStart" or "companionRoutine.restStart";
    public bool HasValidationError
    {
        get
        {
            if (IsCompanionRoutineTime)
                return !TimeOnly.TryParseExact(_textValue, "HH:mm", CultureInfo.InvariantCulture, DateTimeStyles.None, out _);
            if (IsExactInteger)
                return !long.TryParse(_textValue, NumberStyles.Integer, CultureInfo.InvariantCulture, out long integer)
                    || integer < Minimum || integer > Maximum;
            return IsNumber && (NumberValue is not double number || number < Minimum || number > Maximum
                || (Kind == "integer" && Math.Truncate(number) != number));
        }
    }
    public string ValidationMessage
    {
        get
        {
            if (!HasValidationError) return string.Empty;
            return IsCompanionRoutineTime ? "请输入 24 小时制时间，如 09:00。" : "请输入范围内的有效数值。";
        }
    }
    public string ApplyHint => CanLiveApply ? "实时生效" : "保存后生效";
    public bool RequiresSaveHint => IsEditable && !CanLiveApply;
    public string SecretHint => _metadata.HasValue
        ? "已保存密钥；留空保留，新密钥随所有更改一起保存。"
        : "尚未保存密钥；输入后点击「保存所有更改」。";
    public ObservableCollection<TuningOptionMetadata> Options { get; } = [];
    public int? NextOptionsOffset => _nextOptionsOffset;
    public bool HasMoreOptions => _nextOptionsOffset.HasValue;
    public bool UsesInlineChoices => Kind == "choice" && !HasMoreOptions && Options.Count is > 0 and <= 6
        && Options.All(option => option.Label.Length <= 24);

    public string TextValue
    {
        get => _textValue;
        set
        {
            if (_isUpdating || value is null || _textValue == value)
            {
                return;
            }
            _textValue = value;
            MarkEdited(nameof(TextValue));
        }
    }

    public bool BooleanValue
    {
        get => _booleanValue;
        set
        {
            if (_isUpdating || _booleanValue == value)
            {
                return;
            }
            _booleanValue = value;
            MarkEdited(nameof(BooleanValue));
        }
    }

    public double? NumberValue
    {
        get => double.TryParse(_textValue, NumberStyles.Float, CultureInfo.InvariantCulture, out double number)
            && double.IsFinite(number) ? number : null;
        set
        {
            if (NumberValue == value)
            {
                return;
            }
            TextValue = value.HasValue && double.IsFinite(value.Value)
                ? value.Value.ToString(Kind == "integer" ? "0" : "G17", CultureInfo.InvariantCulture) : string.Empty;
        }
    }

    public double SliderValue
    {
        get => NumberValue ?? Minimum;
        set => NumberValue = value;
    }

    #endregion

    #region Native value reconciliation

    public object GetTransportValue() => Kind == "boolean" ? _booleanValue : _textValue;

    public void UpdateMetadata(TuningFieldMetadata metadata, bool replaceValue, bool clearDirty)
    {
        if (metadata.Options is null || metadata.Minimum > metadata.Maximum
            || (metadata.Minimum.HasValue && !double.IsFinite(metadata.Minimum.Value))
            || (metadata.Maximum.HasValue && !double.IsFinite(metadata.Maximum.Value)))
        {
            throw new InvalidDataException("Invalid tuning editor metadata.");
        }

        TuningFieldMetadata previousMetadata = _metadata;
        string previousText = _textValue;
        bool previousBoolean = _booleanValue;
        bool wasDirty = IsDirty;
        bool usedInlineChoices = UsesInlineChoices;
        _isUpdating = true;
        try
        {
            _metadata = metadata;
            bool optionsChanged = UpdateOptions(metadata);
            if (replaceValue)
            {
                _booleanValue = metadata.Value.ValueKind == JsonValueKind.True;
                string nativeText = metadata.Value.ValueKind switch
                {
                    JsonValueKind.String => metadata.Value.GetString() ?? string.Empty,
                    JsonValueKind.Number => metadata.Value.GetRawText(),
                    _ => string.Empty
                };
                // Keep equivalent numeric formatting so an acknowledgement does not move the caret.
                bool sameNumber = IsNumber && (IsExactInteger
                    ? long.TryParse(nativeText, NumberStyles.Integer, CultureInfo.InvariantCulture, out long nativeInteger)
                        && long.TryParse(_textValue, NumberStyles.Integer, CultureInfo.InvariantCulture, out long currentInteger)
                        && nativeInteger == currentInteger
                    : double.TryParse(nativeText, NumberStyles.Float, CultureInfo.InvariantCulture, out double nativeNumber)
                        && NumberValue == nativeNumber);
                if (!sameNumber) _textValue = nativeText;
                if (IsSecret)
                {
                    _textValue = string.Empty;
                    if (previousText.Length != 0) SecretCleared?.Invoke(this, EventArgs.Empty);
                }
            }
            if (clearDirty)
            {
                IsDirty = false;
            }
            NotifyMetadataChanged(previousMetadata);
            NotifyIfChanged(usedInlineChoices, UsesInlineChoices, nameof(UsesInlineChoices));
            if (previousText != _textValue || optionsChanged) NotifyTextChanged();
            NotifyIfChanged(previousBoolean, _booleanValue, nameof(BooleanValue));
            NotifyIfChanged(wasDirty, IsDirty, nameof(IsDirty));
        }
        finally
        {
            _isUpdating = false;
        }
    }

    public void ClearSecret()
    {
        if (!IsSecret || (_textValue.Length == 0 && !IsDirty))
        {
            return;
        }
        _textValue = string.Empty;
        IsDirty = false;
        SecretCleared?.Invoke(this, EventArgs.Empty);
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(TextValue)));
    }

    public void ClearDraftState()
    {
        bool wasDirty = IsDirty;
        IsDirty = false;
        ClearSecret();
        NotifyIfChanged(wasDirty, IsDirty, nameof(IsDirty));
    }

    public void ResetOptionCache()
    {
        // Keep the displayed list and paging state until a replacement snapshot arrives.
        _hasLoadedMoreOptions = false;
    }

    private bool UpdateOptions(TuningFieldMetadata metadata)
    {
        if (metadata.Kind != "choice")
        {
            return false;
        }

        int? previousOffset = _nextOptionsOffset;
        if (metadata.OptionsOffset == 0 && (!_hasLoadedMoreOptions || metadata.NextOptionsOffset is null))
        {
            bool changed = CollectionUpdates.Apply(Options, metadata.Options);
            _hasLoadedMoreOptions = false;
            _nextOptionsOffset = metadata.NextOptionsOffset;
            NotifyIfChanged(previousOffset, _nextOptionsOffset, nameof(HasMoreOptions));
            return changed;
        }
        else if (metadata.OptionsOffset > 0)
        {
            _hasLoadedMoreOptions = true;
            _nextOptionsOffset = metadata.NextOptionsOffset;
        }

        // First-page previews must not throw away pages explicitly loaded by the user.
        // Each page can repeat the selected option, so merge by its native value.
        bool optionsChanged = false;
        foreach (TuningOptionMetadata option in metadata.Options)
        {
            TuningOptionMetadata? existingOption = Options.FirstOrDefault(candidate => candidate.Value == option.Value);
            if (existingOption is null)
            {
                Options.Add(option);
                optionsChanged = true;
            }
            else if (existingOption.Label != option.Label)
            {
                Options[Options.IndexOf(existingOption)] = option;
                optionsChanged = true;
            }
        }
        NotifyIfChanged(previousOffset, _nextOptionsOffset, nameof(HasMoreOptions));
        return optionsChanged;
    }

    private void NotifyIfChanged<T>(T previous, T current, string name)
    {
        if (!EqualityComparer<T>.Default.Equals(previous, current))
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
    }

    private void NotifyMetadataChanged(TuningFieldMetadata previous)
    {
        NotifyIfChanged(previous.Label, Label, nameof(Label));
        if (previous.Label != Label || previous.Kind != Kind)
        {
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(DisplayLabel)));
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(Unit)));
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(HasUnit)));
        }
        NotifyIfChanged(previous.Description, Description, nameof(Description));
        NotifyIfChanged(previous.Description.Length != 0, HasDescription, nameof(HasDescription));
        NotifyIfChanged(previous.Kind == "readonly" || previous.IsEnabled, IsEnabled, nameof(IsEnabled));
        NotifyIfChanged(previous.Minimum, _metadata.Minimum, nameof(Minimum));
        NotifyIfChanged(previous.Maximum, _metadata.Maximum, nameof(Maximum));
        NotifyIfChanged(previous.Step, _metadata.Step, nameof(Step));
        NotifyIfChanged(previous.HasSlider && (previous.Kind is "number" or "integer")
            && previous.Minimum.HasValue && previous.Maximum.HasValue, HasSlider, nameof(HasSlider));
        NotifyIfChanged(previous.MaximumLength, MaximumLength, nameof(MaximumLength));
        NotifyIfChanged(previous.CanLiveApply, CanLiveApply, nameof(CanLiveApply));
        NotifyIfChanged(previous.CanLiveApply, CanLiveApply, nameof(ApplyHint));
        NotifyIfChanged(previous.HasValue, _metadata.HasValue, nameof(SecretHint));
        NotifyIfChanged(previous.HasValue, _metadata.HasValue, nameof(HasStoredValue));
        if (previous.Kind != Kind || previous.IsExactInteger != IsExactInteger)
        {
            string[] names = [nameof(Kind), nameof(IsEditable), nameof(IsNumber), nameof(IsExactInteger),
                nameof(IsSecret), nameof(DecimalPlaces), nameof(HasSlider), nameof(HasValidationError), nameof(ValidationMessage)];
            foreach (string name in names) PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
        }
    }

    private void NotifyTextChanged()
    {
        string[] names = [nameof(TextValue), nameof(NumberValue), nameof(SliderValue),
            nameof(HasValidationError), nameof(ValidationMessage)];
        foreach (string name in names) PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
    }

    private void MarkEdited(string name)
    {
        Revision++;
        IsDirty = true;
        if (name == nameof(TextValue)) NotifyTextChanged();
        else PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(IsDirty)));
        Edited?.Invoke(this, EventArgs.Empty);
    }

    #endregion
}
