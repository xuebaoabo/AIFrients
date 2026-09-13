using System.Reflection;
using System.Text.Json;
using AIFriendsControlCenter;

static class Program
{
    static int checkCount;

    static async Task Main()
    {
        var host = new FakeHost();
        var vm = new TuningViewModel(new ControlCenterClient(host.RequestAsync), "voice");
        await vm.ActivateAsync(CancellationToken.None);
        vm.VoiceVolumeField!.NumberValue = 117;
        await vm.ApplyVoicePresetAsync("cute");
        Check(vm.VoicePresetId == "cute", "Cute preset selected");
        Check(vm.VoiceModelField!.TextValue == FakeHost.StyleModel, "Capability-provided renamed model selected");
        Check(vm.VoiceVolumeField.NumberValue == 117, "Volume preserved");
        Check(vm["voice.temperature"]!.NumberValue == 0.9, "Sampling preserved");
        Check(vm.HasUnsavedChanges && host.PreviewCount == 0 && !host.Methods.Contains("tuning.save"), "Preset stages without playback or save");

        await vm.PreviewVoiceAsync();
        Check(vm.IsPreparingVoicePreview && host.Loading && host.PreviewCount == 0, "Cold model queues preview");
        host.Loading = false;
        host.Ready = true;
        await vm.RefreshAsync();
        SemaphoreSlim gate = GetSessionGate(vm);
        gate.Wait();
        await CompletePreview(vm);
        Check(host.PreviewCount == 0 && vm.IsPreparingVoicePreview, "Global settings gate blocks queued playback");
        gate.Release();
        await CompletePreview(vm);
        Check(host.PreviewCount == 1 && !vm.IsPreparingVoicePreview, "Ready model starts preview once");
        await CompletePreview(vm);
        Check(host.PreviewCount == 1, "Repeated status does not replay");
        host.FinishPreview();
        await vm.RefreshAsync();
        Check(vm.VoicePresetStatus.StartsWith("试听结束"), "Completed playback updates audition status");

        host.Ready = false;
        await vm.RefreshAsync();
        await vm.PreviewVoiceAsync();
        await vm.StopVoicePreviewAsync();
        host.Loading = false;
        host.Ready = true;
        await vm.RefreshAsync();
        await CompletePreview(vm);
        Check(host.PreviewCount == 1 && !vm.IsPreparingVoicePreview, "Stop cancels queued audio");

        host.Ready = false;
        await vm.RefreshAsync();
        await vm.PreviewVoiceAsync();
        typeof(TuningViewModel).GetMethod("ResetSessionDrafts", BindingFlags.Instance | BindingFlags.NonPublic)!
            .Invoke(vm, [false, null]);
        Check(!vm.IsPreparingVoicePreview, "Global draft reset clears queued audition state");
        host.Loading = false;
        host.Ready = true;
        await vm.RefreshAsync();

        host.Ready = false;
        await vm.RefreshAsync();
        await vm.PreviewVoiceAsync();
        vm.CancelPendingVoiceAudition();
        host.Loading = false;
        host.Ready = true;
        await vm.RefreshAsync();
        await CompletePreview(vm);
        Check(host.PreviewCount == 1 && !vm.IsPreparingVoicePreview, "Page unload cancels queued audio without deactivating shared settings");

        host.Ready = false;
        await vm.RefreshAsync();
        await vm.PreviewVoiceAsync();
        vm.Deactivate();
        host.Loading = false;
        host.Ready = true;
        await vm.ActivateAsync(CancellationToken.None);
        await CompletePreview(vm);
        Check(host.PreviewCount == 1, "Navigation cancels queued audio");

        host.HoldNextAction = true;
        Task choosing = vm.ApplyVoicePresetAsync("gentle");
        vm.VoiceVolumeField.NumberValue = 133;
        host.ReleaseHeldAction();
        await choosing;
        Check(vm.VoiceVolumeField.NumberValue == 133 && vm.VoiceVolumeField.IsDirty,
            "Newer draft survives earlier action acknowledgement");

        host.Ready = false;
        await vm.RefreshAsync();
        await vm.PreviewVoiceAsync();
        vm.VoiceModelField.TextValue = "changed-model";
        Check(!vm.IsPreparingVoicePreview, "Model edit cancels queued audio");
        await CheckDeferredModelLoadAsync(listRefresh: false);
        await CheckDeferredModelLoadAsync(listRefresh: true);
        await CheckFailedTargetDoesNotReloadAsync();
        await CheckDeferredCancellationAsync(timedOut: false);
        await CheckDeferredCancellationAsync(timedOut: true);
        Console.WriteLine($"PASS: {checkCount} voice mixer transaction and queue checks");
    }

    static async Task CheckDeferredModelLoadAsync(bool listRefresh)
    {
        string scenario = listRefresh ? "Model list refresh" : "Previous Base model loading";
        var host = new FakeHost
        {
            Loading = !listRefresh,
            ModelListRefreshing = listRefresh,
            ReadyModel = FakeHost.BaseModel,
            Ready = listRefresh
        };
        var vm = new TuningViewModel(new ControlCenterClient(host.RequestAsync), "voice");
        await vm.ActivateAsync(CancellationToken.None);
        Check(vm.CanApplyVoicePreset, $"{scenario}: preset can be staged while busy");
        await vm.ApplyVoicePresetAsync("cute");
        Check(vm.VoiceModelField!.TextValue == FakeHost.StyleModel && host.AppliedModels.Count == 0,
            $"{scenario}: preset selects target without loading");
        await vm.PreviewVoiceAsync();
        Check(vm.IsPreparingVoicePreview && host.AppliedModels.Count == 0 && host.PreviewCount == 0,
            $"{scenario}: audition waits for existing work");

        if (listRefresh) host.ModelListRefreshing = false;
        else host.CompleteModelLoad(FakeHost.BaseModel);
        await vm.RefreshAsync();
        await CompletePreview(vm);
        Check(vm.IsPreparingVoicePreview && host.AppliedModels.SequenceEqual([FakeHost.StyleModel])
            && host.PreviewCount == 0, $"{scenario}: idle transition loads selected target once");
        await CompletePreview(vm);
        Check(vm.IsPreparingVoicePreview && host.AppliedModels.Count == 1,
            $"{scenario}: pending target load is not restarted");

        host.CompleteModelLoad(FakeHost.StyleModel);
        await vm.RefreshAsync();
        await CompletePreview(vm);
        await CompletePreview(vm);
        Check(!vm.IsPreparingVoicePreview && host.AppliedModels.Count == 1 && host.PreviewCount == 1,
            $"{scenario}: selected model automatically auditions exactly once");
        vm.Deactivate();
    }

    static async Task CheckFailedTargetDoesNotReloadAsync()
    {
        var host = new FakeHost { ReadyModel = FakeHost.BaseModel };
        var vm = new TuningViewModel(new ControlCenterClient(host.RequestAsync), "voice");
        await vm.ActivateAsync(CancellationToken.None);
        await vm.ApplyVoicePresetAsync("cute");
        await vm.PreviewVoiceAsync();
        Check(vm.IsPreparingVoicePreview && host.AppliedModels.Count == 1,
            "Target failure: audition starts one load attempt");
        host.FailModelLoad();
        await vm.RefreshAsync();
        await CompletePreview(vm);
        await CompletePreview(vm);
        Check(!vm.IsPreparingVoicePreview && host.AppliedModels.Count == 1 && host.PreviewCount == 0,
            "Target failure: failed load cancels audition without a reload loop");
        Check(vm.HasFailure && vm.FailureMessage.Contains("测试错误"),
            "Target failure: genuine readiness failure remains visible");
        vm.Deactivate();
    }

    static async Task CheckDeferredCancellationAsync(bool timedOut)
    {
        string scenario = timedOut ? "Preparation timeout" : "Stop during old model load";
        var host = new FakeHost { Loading = true, ReadyModel = FakeHost.BaseModel };
        var vm = new TuningViewModel(new ControlCenterClient(host.RequestAsync), "voice");
        await vm.ActivateAsync(CancellationToken.None);
        await vm.ApplyVoicePresetAsync("cute");
        await vm.PreviewVoiceAsync();
        Check(vm.IsPreparingVoicePreview, $"{scenario}: audition begins queued");
        if (timedOut)
        {
            typeof(TuningViewModel).GetField("_voicePreviewDeadline", BindingFlags.Instance | BindingFlags.NonPublic)!
                .SetValue(vm, DateTimeOffset.UtcNow.AddSeconds(-1));
            await CompletePreview(vm);
        }
        else await vm.StopVoicePreviewAsync();
        Check(!vm.IsPreparingVoicePreview, $"{scenario}: queued audition is cancelled");
        host.CompleteModelLoad(FakeHost.BaseModel);
        await vm.RefreshAsync();
        await CompletePreview(vm);
        host.CompleteModelLoad(FakeHost.StyleModel);
        await vm.RefreshAsync();
        await CompletePreview(vm);
        Check(host.AppliedModels.Count == 0 && host.PreviewCount == 0,
            $"{scenario}: later readiness does not load or play stale audition");
        vm.Deactivate();
    }

    static Task CompletePreview(TuningViewModel vm) => (Task)typeof(TuningViewModel)
        .GetMethod("CompleteQueuedVoicePreviewAsync", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(vm, null)!;
    static SemaphoreSlim GetSessionGate(TuningViewModel vm)
    {
        object session = typeof(TuningViewModel).GetField("_session", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(vm)!;
        return (SemaphoreSlim)session.GetType().GetProperty("OperationGate")!.GetValue(session)!;
    }
    static void Check(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
        checkCount++;
        Console.WriteLine("PASS: " + message);
    }
}

sealed class FakeHost
{
    public const string BaseModel = @"C:\Models\Base";
    public const string StyleModel = @"C:\Models\renamed-style-model";
    readonly Dictionary<string, object> values = new()
    {
        ["voice.enabled"] = false, ["voice.modelDir"] = BaseModel,
        ["voice.customVoiceSpeaker"] = "Serena", ["voice.customVoiceInstruct"] = "",
        ["voice.volume"] = 100d, ["voice.playbackRate"] = 1.05, ["voice.pitchSemitones"] = 0.3,
        ["voice.temperature"] = 0.9, ["voice.styleModelDir"] = StyleModel,
    };
    public bool Loading;
    public bool ModelListRefreshing;
    public bool Ready;
    public string? ReadyModel;
    public string? FailureStatus;
    bool previewRunning;
    public bool HoldNextAction;
    TaskCompletionSource<JsonElement>? heldAction;
    JsonElement heldSnapshot;
    public int PreviewCount;
    public List<string> Methods = [];
    public List<string> AppliedModels = [];
    bool CanPreview => Ready && (ReadyModel is null || ReadyModel == (string)values["voice.modelDir"]);

    public Task<JsonElement> RequestAsync(string method, object? parameters, CancellationToken token)
    {
        Methods.Add(method);
        JsonElement args = JsonSerializer.SerializeToElement(parameters);
        if (args.TryGetProperty("values", out JsonElement changes))
            foreach (JsonProperty field in changes.EnumerateObject())
            {
                object value = field.Value.ValueKind switch
                {
                    JsonValueKind.String => field.Value.GetString()!,
                    JsonValueKind.Number => field.Value.GetDouble(),
                    _ => field.Value.GetBoolean()
                };
                values[field.Name] = value;
            }
        if (args.TryGetProperty("action", out JsonElement action))
            switch (action.GetString())
            {
                case "applyModel":
                    AppliedModels.Add((string)values["voice.modelDir"]);
                    Loading = true; Ready = false; FailureStatus = null; break;
                case "previewVoice":
                    if (!CanPreview) throw new InvalidOperationException("Not ready");
                    PreviewCount++; previewRunning = true; break;
                case "stopPreview": previewRunning = false; break;
            }
        JsonElement snapshot = Snapshot();
        if (HoldNextAction && method == "tuning.action")
        {
            HoldNextAction = false;
            heldSnapshot = snapshot;
            heldAction = new();
            return heldAction.Task;
        }
        return Task.FromResult(snapshot);
    }
    public void ReleaseHeldAction() => heldAction!.SetResult(heldSnapshot);
    public void FinishPreview() => previewRunning = false;
    public void CompleteModelLoad(string model)
    {
        Loading = false;
        Ready = true;
        ReadyModel = model;
        FailureStatus = null;
    }
    public void FailModelLoad()
    {
        Loading = false;
        Ready = false;
        FailureStatus = "语音模型加载失败：测试错误";
    }
    JsonElement Snapshot() => JsonSerializer.SerializeToElement(new
    {
        page = "voice", status = FailureStatus ?? (Ready ? "语音服务已就绪" : "正在加载语音模型"),
        modelsLoading = Loading || ModelListRefreshing, voicePreviewRunning = previewRunning,
        groups = new[] { new { id = "voice", title = "声音", description = "", fields = values.Select(pair => new
        {
            key = pair.Key, label = pair.Key, description = "", value = pair.Value,
            kind = pair.Key == "voice.styleModelDir" ? "readonly" : pair.Value is bool ? "boolean"
                : pair.Value is double ? "number" : pair.Key is "voice.modelDir" or "voice.customVoiceSpeaker" ? "choice" : "text",
            min = 0, max = 150, liveApply = true,
            enabled = pair.Key != "voice.customVoiceInstruct" || (string)values["voice.modelDir"] == StyleModel,
            options = pair.Key == "voice.modelDir" ? new[] { new { value = StyleModel, label = "Renamed style model" } }
                : pair.Key == "voice.customVoiceSpeaker" ? new[] { new { value = "Serena", label = "Serena" }, new { value = "Vivian", label = "Vivian" } } : []
        }).ToArray() } },
        actions = new[]
        {
            new { id = "applyModel", label = "加载", enabled = !Loading && !ModelListRefreshing },
            new { id = "previewVoice", label = "试听", enabled = CanPreview && (bool)values["voice.enabled"] },
            new { id = "stopPreview", label = "停止", enabled = previewRunning }
        }
    });
}

namespace AIFriendsControlCenter
{
    internal sealed class ControlCenterClient(Func<string, object?, CancellationToken, Task<JsonElement>> request)
    {
        public Task<JsonElement> RequestAsync(string method, object? parameters, CancellationToken token) => request(method, parameters, token);
    }
    internal sealed class SettingsSession { }
    internal sealed class ControlCenterServerException(string message) : Exception(message)
    {
        public string Code => "test";
    }
}

namespace System.Windows.Threading
{
    public sealed class DispatcherTimer
    {
        public TimeSpan Interval { get; set; }
        public event EventHandler? Tick;
        public void Start() { }
        public void Stop() { }
        public void Fire() => Tick?.Invoke(this, EventArgs.Empty);
    }
}
