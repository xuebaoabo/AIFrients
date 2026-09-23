using System.ComponentModel;

namespace AIFriendsControlCenter;

internal sealed partial class TuningViewModel
{
    private bool _voicePreviewQueued;
    private bool _voicePreviewModelLoadRequested;
    private bool _isApplyingVoicePreset;
    private bool _lastVoicePreviewRunning;
    private string _queuedVoiceModel = string.Empty;
    private DateTimeOffset _voicePreviewDeadline;

    public TuningFieldViewModel? this[string key] => _fieldDictionary.GetValueOrDefault(key);
    public TuningFieldViewModel? VoiceEnabledField => this["voice.enabled"];
    public TuningFieldViewModel? VoiceModelField => this["voice.modelDir"];
    public TuningFieldViewModel? VoiceSpeakerField => this["voice.customVoiceSpeaker"];
    public TuningFieldViewModel? VoiceStyleField => this["voice.customVoiceInstruct"];
    public TuningFieldViewModel? VoiceVolumeField => this["voice.volume"];
    public TuningFieldViewModel? VoiceRateField => this["voice.playbackRate"];
    public TuningFieldViewModel? VoicePitchField => this["voice.pitchSemitones"];

    public IReadOnlyList<VoicePresetViewModel> VoicePresets { get; } =
    [
        new("cute", "可爱自然", "轻甜、亲切，带一点俏皮", "Serena",
            "用自然的普通话轻松聊天，声音轻甜可爱，语气亲切、略带俏皮，保持自然的气息与停顿。"),
        new("gentle", "温柔陪伴", "柔和、放松，像在身边聊天", "Serena",
            "用自然的普通话轻松聊天，语气温柔、亲切、放松，像在身边耐心陪伴，保持自然的气息与停顿。"),
        new("lively", "元气活泼", "明亮、轻快，多一点活力", "Vivian",
            "用自然的普通话轻松聊天，声音明亮可爱，语气轻快活泼，像开心地分享日常，保持自然的气息与停顿。"),
        new("thoughtful", "知性温和", "从容、柔和，适合安静交谈", "Ono_Anna",
            "用自然的普通话轻松聊天，声音成熟柔和，语气从容、温暖，像在安静地分享日常，保持自然的气息与停顿。")
    ];

    public string VoicePresetId => VoiceStyleSupported
        ? VoicePresets.FirstOrDefault(preset => preset.Speaker == VoiceSpeakerField?.TextValue
            && preset.Instruction == VoiceStyleField?.TextValue
            && VoiceRateField?.NumberValue == 1 && VoicePitchField?.NumberValue == 0)?.Id ?? string.Empty
        : string.Empty;
    public string VoicePresetStatus { get; private set; } = "先选一种风格，再点击「试听当前声音」。";
    public bool VoiceStyleSupported => VoiceStyleField?.IsEnabled == true;
    public string VoiceStyleHint => VoiceStyleSupported
        ? "直接描述希望听到的语气，试听后可继续修改。"
        : "风格描述需要 1.7B CustomVoice。选择上方预设可切换到本机支持的模型。";
    public string VoiceStyleHelp => VoiceStyleHint;
    public string VoiceModelSummary => VoiceModelField?.Options
        .FirstOrDefault(option => option.Value == VoiceModelField.TextValue)?.Label
        ?? VoiceModelField?.TextValue ?? "尚未选择模型";
    public bool IsPreparingVoicePreview => _voicePreviewQueued;
    public bool CanApplyVoicePreset => IsVoice && CanEdit && !_voicePreviewQueued;
    public bool CanPreviewVoice => IsVoice && CanEdit && !HasInvalidValues && !_voicePreviewQueued
        && !string.IsNullOrWhiteSpace(VoiceModelField?.TextValue);
    public bool CanStopVoicePreview => IsVoice && !IsBusy && (_voicePreviewQueued || _isVoicePreviewRunning);

    /// <summary>Stages a complete style choice through the existing native draft transaction.</summary>
    public async Task ApplyVoicePresetAsync(string presetId)
    {
        if (!CanApplyVoicePreset) return;
        VoicePresetViewModel? preset = VoicePresets.FirstOrDefault(candidate => candidate.Id == presetId);
        if (preset is null) return;

        // The host checks config.json, so renamed model folders work as well as official names.
        string modelDirectory = GetFieldText("voice.styleModelDir");
        if (string.IsNullOrWhiteSpace(modelDirectory))
        {
            VoicePresetStatus = "本机尚未发现支持风格描述的 1.7B CustomVoice，请在模型设置中刷新列表或选择模型文件夹。";
            NotifyPageChanged();
            return;
        }
        if (VoiceModelField is null || VoiceSpeakerField is null || VoiceStyleField is null) return;

        _isApplyingVoicePreset = true;
        try
        {
            if (!VoiceModelField.Options.Any(option => option.Value == modelDirectory))
                VoiceModelField.Options.Add(new TuningOptionMetadata(modelDirectory, modelDirectory));
            VoiceModelField.TextValue = modelDirectory;
            VoiceSpeakerField.TextValue = preset.Speaker;
            VoiceStyleField.TextValue = preset.Instruction;
            if (VoiceEnabledField is not null) VoiceEnabledField.BooleanValue = true;
            if (VoiceRateField is not null) VoiceRateField.NumberValue = 1;
            if (VoicePitchField is not null) VoicePitchField.NumberValue = 0;
        }
        finally
        {
            _isApplyingVoicePreset = false;
        }

        // This action accepts the selected path and all other dirty fields without loading
        // or saving. The snapshot acknowledges only submitted revisions, preserving edits.
        await RunOperationAsync("tuning.action", "selectModelFolder");
        VoicePresetStatus = HasFailure
            ? "预设更改已保留，请处理连接或参数问题后重试。"
            : $"已选择「{preset.Name}」，点击「试听当前声音」；满意后保存。";
        NotifyPageChanged();
    }

    /// <summary>Returns once preparation starts; the existing status timer starts audio when ready.</summary>
    public async Task PreviewVoiceAsync()
    {
        if (!CanPreviewVoice) return;
        if (VoiceEnabledField is not null) VoiceEnabledField.BooleanValue = true;
        _voicePreviewQueued = true;
        _voicePreviewModelLoadRequested = false;
        _queuedVoiceModel = VoiceModelField!.TextValue;
        _voicePreviewDeadline = DateTimeOffset.UtcNow.AddMinutes(3);
        VoicePresetStatus = "正在准备当前声音…";
        NotifyPageChanged();

        // Submit the draft first: the prior snapshot may describe a different model.
        await RunOperationAsync("tuning.action", "selectModelFolder");
        if (!_isActive || HasFailure || !_voicePreviewQueued)
        {
            CancelQueuedVoicePreview();
            NotifyPageChanged();
            return;
        }
        _queuedVoiceModel = VoiceModelField.TextValue;
        _remainingStatusPolls = MaximumStatusPolls;
        _statusTimer.Start();
        await CompleteQueuedVoicePreviewAsync();
    }

    public Task LoadAndPreviewVoiceAsync() => PreviewVoiceAsync();

    public void CancelPendingVoiceAudition()
    {
        if (!_voicePreviewQueued) return;
        CancelQueuedVoicePreview();
        VoicePresetStatus = "已取消自动试听。";
        NotifyPageChanged();
    }

    public async Task StopVoicePreviewAsync()
    {
        if (!CanStopVoicePreview) return;
        bool wasPreparing = _voicePreviewQueued;
        CancelQueuedVoicePreview();
        if (_isVoicePreviewRunning)
            await RunOperationAsync("tuning.action", "stopPreview");
        VoicePresetStatus = wasPreparing ? "已取消自动试听。" : "已停止试听。";
        NotifyPageChanged();
    }

    public void ResetVoicePlayback()
    {
        if (!CanEdit) return;
        if (VoiceVolumeField is not null) VoiceVolumeField.NumberValue = 100;
        if (VoiceRateField is not null) VoiceRateField.NumberValue = 1;
        if (VoicePitchField is not null) VoicePitchField.NumberValue = 0;
        VoicePresetStatus = "播放效果已复位，音色与风格保持当前设置。";
        NotifyPageChanged();
    }

    private async Task CompleteQueuedVoicePreviewAsync()
    {
        if (!_voicePreviewQueued || !CanEdit || IsPreviewing) return;
        if (HasFailure || !IsVoiceEnabled || VoiceModelField?.TextValue != _queuedVoiceModel)
        {
            CancelQueuedVoicePreview();
            NotifyPageChanged();
            return;
        }
        if (DateTimeOffset.UtcNow >= _voicePreviewDeadline)
        {
            CancelQueuedVoicePreview();
            VoicePresetStatus = "模型准备时间较长，自动试听已取消；就绪后可再次点击试听。";
        }
        else if (PreviewVoiceAction?.IsEnabled == true)
        {
            CancelQueuedVoicePreview();
            await RunOperationAsync("tuning.action", "previewVoice");
            VoicePresetStatus = HasFailure ? "试听未能开始，请查看语音状态。" : "正在试听当前声音，满意后点击保存。";
        }
        else if (IsLoadingModels)
        {
            VoicePresetStatus = _voicePreviewModelLoadRequested
                ? "正在加载并预热所选声音，就绪后会自动试听。"
                : "正在等待当前加载或刷新完成，随后会加载所选声音并试听。";
        }
        else if (!_voicePreviewModelLoadRequested && ApplyModelAction?.IsEnabled == true)
        {
            // modelsLoading also includes discovery and an older model's startup.
            // Waiting for those jobs must not consume this request's load attempt.
            // Each queued audition gets one explicit load of its selected model.
            _voicePreviewModelLoadRequested = true;
            VoicePresetStatus = "正在检查并加载所选声音…";
            await RunOperationAsync("tuning.action", "applyModel");
            if (!_isActive || HasFailure || !_voicePreviewQueued)
            {
                CancelQueuedVoicePreview();
                if (HasFailure) VoicePresetStatus = "所选声音加载失败，请查看上方具体原因。";
            }
            else
            {
                VoicePresetStatus = "正在加载并预热所选声音，就绪后会自动试听。";
                _remainingStatusPolls = MaximumStatusPolls;
                _statusTimer.Start();
            }
        }
        else
        {
            CancelQueuedVoicePreview();
            VoicePresetStatus = "所选声音未能加载成功，请查看上方具体原因。";
            FailureMessage = string.IsNullOrWhiteSpace(NativeStatus)
                ? "模型尚未就绪，请在模型页检查目录是否完整后重试。"
                : NativeStatus;
        }
        NotifyPageChanged();
    }

    private void CancelQueuedVoicePreview()
    {
        _voicePreviewQueued = false;
        _voicePreviewModelLoadRequested = false;
        _queuedVoiceModel = string.Empty;
    }

    private void OnVoiceMixerFieldEdited(TuningFieldViewModel field)
    {
        if (!IsVoice || _isApplyingVoicePreset) return;
        if (_voicePreviewQueued && (field.Key == "voice.modelDir"
            || field.Key == "voice.enabled" && !field.BooleanValue))
        {
            CancelQueuedVoicePreview();
            VoicePresetStatus = "设置已更改，请重新点击「试听当前声音」。";
        }
    }

    private void NotifyVoiceMixerChanged()
    {
        if (!IsVoice) return;
        if (_lastVoicePreviewRunning && !_isVoicePreviewRunning && !_voicePreviewQueued
            && !HasFailure && VoicePresetStatus.StartsWith("正在试听", StringComparison.Ordinal))
            VoicePresetStatus = "试听结束，可以继续微调；满意后点击保存。";
        _lastVoicePreviewRunning = _isVoicePreviewRunning;
        NotifyStateValue(VoiceEnabledField, nameof(VoiceEnabledField));
        NotifyStateValue(VoiceModelField, nameof(VoiceModelField));
        NotifyStateValue(VoiceSpeakerField, nameof(VoiceSpeakerField));
        NotifyStateValue(VoiceStyleField, nameof(VoiceStyleField));
        NotifyStateValue(VoiceVolumeField, nameof(VoiceVolumeField));
        NotifyStateValue(VoiceRateField, nameof(VoiceRateField));
        NotifyStateValue(VoicePitchField, nameof(VoicePitchField));
        NotifyStateValue(_fieldDictionary.Count, "Item[]");
        NotifyStateValue(VoicePresetId, nameof(VoicePresetId));
        foreach (VoicePresetViewModel preset in VoicePresets) preset.IsSelected = preset.Id == VoicePresetId;
        NotifyStateValue(VoicePresetStatus, nameof(VoicePresetStatus));
        NotifyStateValue(VoiceStyleSupported, nameof(VoiceStyleSupported));
        NotifyStateValue(VoiceStyleHint, nameof(VoiceStyleHint));
        NotifyStateValue(VoiceStyleHelp, nameof(VoiceStyleHelp));
        NotifyStateValue(VoiceModelSummary, nameof(VoiceModelSummary));
        NotifyStateValue(IsPreparingVoicePreview, nameof(IsPreparingVoicePreview));
        NotifyStateValue(CanApplyVoicePreset, nameof(CanApplyVoicePreset));
        NotifyStateValue(CanPreviewVoice, nameof(CanPreviewVoice));
        NotifyStateValue(CanStopVoicePreview, nameof(CanStopVoicePreview));
    }
}

internal sealed class VoicePresetViewModel(string id, string name, string description,
    string speaker, string instruction) : INotifyPropertyChanged
{
    private bool _isSelected;
    public string Id { get; } = id;
    public string Name { get; } = name;
    public string Description { get; } = description;
    internal string Speaker { get; } = speaker;
    internal string Instruction { get; } = instruction;
    public bool IsSelected
    {
        get => _isSelected;
        internal set
        {
            if (_isSelected == value) return;
            _isSelected = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(IsSelected)));
        }
    }
    public event PropertyChangedEventHandler? PropertyChanged;
}
