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
        await CheckSettingsCategoriesAsync();
        CheckInlineChoiceEditors();
        Console.WriteLine($"PASS: {checkCount} settings presentation and voice mixer checks");
    }

    static async Task CheckSettingsCategoriesAsync()
    {
        foreach (string page in new[] { "ai", "character" })
        {
            var host = new FakeSettingsHost(page);
            var vm = new TuningViewModel(new ControlCenterClient(host.RequestAsync), page);
            await vm.ActivateAsync(CancellationToken.None);
            Check(!vm.HasFailure && vm.SelectedCategory == vm.EditorCategories.First(),
                $"{page}: initial category is available without expanding groups");
            CheckAllFieldsPresented(vm, $"{page}: every native field appears exactly once in category cards");

            string draftKey = page == "ai" ? "proactive.idleMinutes" : "character.placement.x";
            TuningFieldViewModel draft = vm[draftKey]!;
            TuningCategoryViewModel selected = vm.EditorCategories.Single(category =>
                category.Sections.Any(section => section.Fields.Contains(draft)));
            vm.SelectedCategory = selected;
            draft.TextValue = "37";
            TuningFieldViewModel? secret = vm["dialogue.deepSeek.apiKey"];
            if (secret is not null) secret.TextValue = "pending-test-key";
            vm.SelectedCategory = vm.EditorCategories.First();
            vm.SelectedCategory = selected;
            await vm.RefreshAsync();
            Check(ReferenceEquals(vm.SelectedCategory, selected) && ReferenceEquals(vm[draftKey], draft)
                && draft.TextValue == "37" && draft.IsDirty,
                $"{page}: category switching and unchanged-layout refresh preserve selection and field drafts");

            host.IncludeExtension = true;
            await vm.RefreshAsync();
            Check(vm.SelectedCategory?.Title == selected.Title && vm.EditorCategories.Contains(vm.SelectedCategory)
                && ReferenceEquals(vm[draftKey], draft) && draft.TextValue == "37" && draft.IsDirty,
                $"{page}: changed native layout retains the selected category and existing draft editor");
            CheckAllFieldsPresented(vm, $"{page}: unknown native groups remain accessible after rebuilding categories");
            if (secret is not null)
                Check(ReferenceEquals(vm[secret.Key], secret) && secret.TextValue == "pending-test-key" && secret.IsDirty,
                    "AI: category changes and refresh preserve an unsaved credential");

            if (page == "character")
            {
                vm.SelectedCategory = vm.EditorCategories.Single(category =>
                    category.Sections.Any(section => section.HasCharacterWalkActions));
                host.IncludeWalking = false;
                await vm.RefreshAsync();
                Check(vm.SelectedCategory == vm.EditorCategories.First()
                    && vm.EditorCategories.All(category => category.Sections.All(section => !section.HasCharacterWalkActions)),
                    "Character: removing an appearance-specific category selects a valid fallback");
                Check(ReferenceEquals(vm[draftKey], draft) && draft.TextValue == "37" && draft.IsDirty,
                    "Character: removing a category preserves unrelated position drafts");
                CheckAllFieldsPresented(vm, "Character: remaining fields are accessible after a category disappears");
            }
            vm.Deactivate();
        }
    }

    static void CheckAllFieldsPresented(TuningViewModel vm, string message)
    {
        TuningFieldViewModel[] nativeFields = vm.Groups.SelectMany(group => group.Fields).ToArray();
        TuningFieldViewModel[] presentedFields = vm.EditorCategories.SelectMany(category => category.Sections)
            .SelectMany(section => section.HeaderToggle is { } toggle ? section.Fields.Append(toggle) : section.Fields)
            .ToArray();
        Check(presentedFields.Length == nativeFields.Length
            && nativeFields.All(field => presentedFields.Count(candidate => ReferenceEquals(candidate, field)) == 1), message);
    }

    static void CheckInlineChoiceEditors()
    {
        static TuningFieldMetadata Metadata(int count = 2, int labelLength = 8, int? nextOffset = null,
            string kind = "choice", int offset = 0) => new()
        {
            Key = "test.choice", Label = "Choice", Kind = kind,
            Value = JsonSerializer.SerializeToElement("value-0"),
            Options = Enumerable.Range(offset, count).Select(index =>
                new TuningOptionMetadata($"value-{index}", new string('x', labelLength))).ToList(),
            OptionsOffset = offset, NextOptionsOffset = nextOffset
        };

        var field = new TuningFieldViewModel(Metadata());
        Check(field.UsesInlineChoices, "Short choice lists use directly visible selections");
        Check(new TuningFieldViewModel(Metadata(count: 6, labelLength: 24)).UsesInlineChoices,
            "Inline choices support the six-option and 24-character boundaries");
        Check(!new TuningFieldViewModel(Metadata(count: 7)).UsesInlineChoices
            && !new TuningFieldViewModel(Metadata(labelLength: 25)).UsesInlineChoices
            && !new TuningFieldViewModel(Metadata(count: 0)).UsesInlineChoices
            && !new TuningFieldViewModel(Metadata(kind: "readonly")).UsesInlineChoices,
            "Long lists, long labels, empty lists and non-choice fields keep their appropriate editors");
        Check(!new TuningFieldViewModel(Metadata(nextOffset: 2)).UsesInlineChoices,
            "A short first page does not incorrectly turn a paginated list into inline choices");

        int inlineNotifications = 0;
        field.PropertyChanged += (_, args) =>
        {
            if (args.PropertyName == nameof(TuningFieldViewModel.UsesInlineChoices)) inlineNotifications++;
        };
        field.TextValue = "value-1";
        field.UpdateMetadata(Metadata(labelLength: 25), replaceValue: false, clearDirty: false);
        Check(!field.UsesInlineChoices && inlineNotifications == 1 && field.TextValue == "value-1" && field.IsDirty,
            "Longer native labels notify the editor switch without replacing the selected draft");
        field.UpdateMetadata(Metadata(), replaceValue: false, clearDirty: false);
        Check(field.UsesInlineChoices && inlineNotifications == 2,
            "Shortened labels notify the switch back to inline selections");
        field.UpdateMetadata(Metadata(), replaceValue: false, clearDirty: false);
        Check(inlineNotifications == 2, "Unchanged option metadata does not unnecessarily replace an editor");
        field.UpdateMetadata(Metadata(nextOffset: 2), replaceValue: false, clearDirty: false);
        Check(!field.UsesInlineChoices && field.HasMoreOptions && inlineNotifications == 3,
            "Pagination becoming available notifies the editor even when option labels are unchanged");
        field.UpdateMetadata(Metadata(count: 5, offset: 2), replaceValue: false, clearDirty: false);
        Check(!field.UsesInlineChoices && !field.HasMoreOptions && field.Options.Count == 7
            && field.TextValue == "value-1" && field.IsDirty,
            "Loaded option pages remain merged and retain the current choice draft");
        field.UpdateMetadata(Metadata(), replaceValue: false, clearDirty: false);
        Check(field.UsesInlineChoices && inlineNotifications == 4,
            "A replacement short list notifies the switch after a paginated list is refreshed");
        field.UpdateMetadata(Metadata(kind: "readonly"), replaceValue: false, clearDirty: false);
        Check(!field.UsesInlineChoices && inlineNotifications == 5,
            "Native field-kind changes notify inline-editor availability");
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

sealed class FakeSettingsHost(string page)
{
    public bool IncludeExtension;
    public bool IncludeWalking = true;

    public Task<JsonElement> RequestAsync(string method, object? parameters, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        if (method != "tuning.get") throw new InvalidOperationException($"Unexpected presentation request: {method}");
        List<TuningGroupMetadata> groups = page == "ai"
            ? [
                Group("provider", "对话服务", Field("dialogue.provider", "ollama", "choice"),
                    Field("dialogue.ollama.model", "local-model", "choice"), Field("dialogue.deepSeek.model", "cloud-model", "choice"),
                    Field("dialogue.ollama.endpoint", "http://localhost", "readonly"),
                    Field("dialogue.deepSeek.apiKey", "", "secret"), Field("dialogue.effectiveModel", "local-model", "readonly")),
                Group("proactive", "主动陪伴", Field("proactive.enabled", true), Field("proactive.returnGreetingEnabled", true),
                    Field("proactive.voiceEnabled", true), Field("proactive.idleMinutes", 15),
                    Field("proactive.cooldownMinutes", 30), Field("proactive.maxPerDay", 8),
                    Field("proactive.quietHoursEnabled", true), Field("proactive.quietStartHour", 23), Field("proactive.quietEndHour", 8)),
                Group("reminder", "提醒", Field("reminder.voiceEnabled", true))
            ]
            : [
                Group("appearance", "外观与表情", Field("character.appearanceId", "cream", "choice"),
                    Field("character.posesEnabled", true), Field("character.effectsEnabled", true), Field("character.ambientMotionEnabled", true)),
                Group("floatingPlacement", "悬浮模式", Field("character.floatingScale", 1)),
                Group("placement", "桌面位置与显示器", Field("character.placement.x", 0), Field("character.placement.y", 0),
                    Field("character.placement.scale", 1), Field("desktop.targetMonitorDevice", "primary", "choice")),
                Group("life", "生命动画", Field("life.enabled", true), Field("life.breathStrength", 1)),
                Group("roam", "漫游", Field("roam.speedMinDipPerSecond", 5)),
                Group("idle", "待机动作", Field("motion.idle.periodSeconds", 3)),
                Group("thinking", "思考动作", Field("motion.thinking.periodSeconds", 4)),
                Group("reacting", "回应动作", Field("motion.reacting.durationSeconds", 2))
            ];
        if (page == "character" && IncludeWalking)
            groups.Insert(1, Group("walkingPreview", "八方向行走", Field("character.walkingProfile", "八方向", "readonly")));
        if (IncludeExtension) groups.Add(Group("futureGroup", "新增分组", Field("future.enabled", true)));
        return Task.FromResult(JsonSerializer.SerializeToElement(new TuningSnapshot { Page = page, Groups = groups }));
    }

    static TuningGroupMetadata Group(string id, string title, params TuningFieldMetadata[] fields) =>
        new() { Id = id, Title = title, Fields = fields.ToList() };

    static TuningFieldMetadata Field(string key, object value, string? kind = null) => new()
    {
        Key = key, Label = key, Kind = kind ?? (value is bool ? "boolean" : "number"),
        Value = JsonSerializer.SerializeToElement(value), Minimum = 0, Maximum = 1000,
        Options = kind == "choice" ? [new TuningOptionMetadata((string)value, (string)value)] : []
    };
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
