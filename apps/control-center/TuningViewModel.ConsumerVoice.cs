namespace AIFriendsControlCenter;

internal sealed partial class TuningViewModel
{
    /// <summary>Uses native capability discovery to offer only voices supported by installed resources.</summary>
    public bool HasConsumerVoicePresets => IsVoice
        && !string.IsNullOrWhiteSpace(GetFieldText("voice.styleModelDir"));

    public bool CanSelectConsumerVoice => CanApplyVoicePreset && HasConsumerVoicePresets && !HasInvalidValues;
    public bool CanPreviewConsumerVoice => CanPreviewVoice && !_isVoicePreviewRunning;
    /// <summary>Allows one explicit engine load when no loading or audition is in progress.</summary>
    public bool CanStartConsumerVoice => CanEdit && !HasInvalidValues && !IsPreparingVoicePreview
        && !_isVoicePreviewRunning && ApplyModelAction is { IsEnabled: true };
    public bool HasConsumerVoiceIssue => HasFailure || HasInvalidValues || NeedsAttention || HasGroups && !HasConsumerVoicePresets;
    public string ConsumerVoiceSelectionLabel => VoicePresets
        .FirstOrDefault(preset => preset.Id == VoicePresetId)?.Name ?? "当前声音";

    /// <summary>Reports engine readiness and actionable startup failures separately from voice choices.</summary>
    public string ConsumerVoiceEngineStatus
    {
        get
        {
            if (!HasGroups) return "正在读取语音状态…";
            if (IsLoadingModels) return "正在加载本地语音，首次启动可能需要约一分钟。准备好后会自动接话。";
            if (NativeStatus.Contains("语音服务已就绪", StringComparison.Ordinal)) return "语音已就绪，可以朗读与试听。";
            if (HasFailure) return FailureMessage;
            return HasNativeStatus ? NativeStatus : "语音未启动，请点击右侧按钮。";
        }
    }

    /// <summary>Reports audition progress and actionable native startup failures.</summary>
    public string ConsumerVoiceStatus
    {
        get
        {
            if (HasFailure) return "声音暂时无法使用，请稍后重试。你的选择已保留。";
            if (HasInvalidValues) return "当前声音配置暂不可用，请撤销更改后重新选择声音。";
            if (!HasGroups) return "正在读取声音…";
            if (IsPreparingVoicePreview) return "正在准备声音，准备好后会开始试听…";
            if (IsLoadingModels) return "正在准备声音，请稍候…";
            if (_isVoicePreviewRunning) return "正在试听，找到喜欢的声音后保存即可。";
            if (HasNativeStatus && !NativeStatus.Contains("语音服务已就绪", StringComparison.Ordinal))
                return NativeStatus;
            if (!HasConsumerVoicePresets) return "新的声音选项暂不可用，请检查声音资源是否已安装。当前选择会保留。";
            if (!IsVoiceEnabled) return "语音陪伴已关闭。选择喜欢的声音即可开启并试听。";
            return VoicePresetId.Length == 0
                ? "正在使用已配置的声音，也可以选择其他声音。"
                : $"已选择「{ConsumerVoiceSelectionLabel}」，保存后用于日常陪伴。";
        }
    }

    /// <summary>Selects an existing voice preset and prepares a real audition using the shared draft lifecycle.</summary>
    public async Task SelectAndPreviewConsumerVoiceAsync(string presetId, CancellationToken cancellationToken = default)
    {
        if (cancellationToken.IsCancellationRequested || !CanSelectConsumerVoice
            || !VoicePresets.Any(preset => preset.Id == presetId)) return;
        await ApplyVoicePresetAsync(presetId);
        // Keep the draft transaction intact, but do not start audio after the user leaves this page.
        if (!cancellationToken.IsCancellationRequested && !HasFailure && VoicePresetId == presetId)
            await PreviewVoiceAsync();
    }

    /// <summary>Loads the selected engine through the existing draft action without saving or starting playback.</summary>
    public Task StartConsumerVoiceAsync()
    {
        if (!CanStartConsumerVoice) return Task.CompletedTask;
        return RunOperationAsync("tuning.action", "applyModel");
    }

    private void NotifyConsumerVoiceChanged()
    {
        if (!IsVoice) return;
        NotifyStateValue(HasConsumerVoicePresets, nameof(HasConsumerVoicePresets));
        NotifyStateValue(CanSelectConsumerVoice, nameof(CanSelectConsumerVoice));
        NotifyStateValue(CanPreviewConsumerVoice, nameof(CanPreviewConsumerVoice));
        NotifyStateValue(CanStartConsumerVoice, nameof(CanStartConsumerVoice));
        NotifyStateValue(HasConsumerVoiceIssue, nameof(HasConsumerVoiceIssue));
        NotifyStateValue(ConsumerVoiceSelectionLabel, nameof(ConsumerVoiceSelectionLabel));
        NotifyStateValue(ConsumerVoiceStatus, nameof(ConsumerVoiceStatus));
        NotifyStateValue(ConsumerVoiceEngineStatus, nameof(ConsumerVoiceEngineStatus));
    }
}
