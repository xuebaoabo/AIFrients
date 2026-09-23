using System.Reflection;
using System.Buffers.Binary;
using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;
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
        await vm.ApplyVoicePresetAsync("thoughtful");
        Check(vm.VoicePresetId == "thoughtful" && vm.VoiceSpeakerField!.TextValue == "Ono_Anna",
            "Thoughtful preset selects the supported Ono_Anna voice");
        await vm.ApplyVoicePresetAsync("cute");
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
        CheckPixelWardrobeCatalog();
        await CheckPixelWardrobeSelectionAsync();
        await CheckPixelWardrobeSessionAsync();
        await CheckCharacterExpressionActionsAsync();
        await CheckDesktopLifeActionsAsync();
        await CheckDesktopSofaActionsAsync();
        await CheckDesktopSofaActionsAsync("realistic_xiaomian_sofa_v3");
        await CheckDesktopSofaActionsAsync("cartoon_xiaomian_sofa_v1");
        await CheckDesktopDisplayDraftAsync();
        await CheckDesktopDisplayDraftAsync("realistic_sofa_v1");
        await CheckDesktopDisplayDraftAsync("realistic_sofa_close_v2");
        await CheckDesktopDisplayDraftAsync("realistic_xiaomian_sofa_v3");
        await CheckDesktopDisplayDraftAsync("cartoon_xiaomian_sofa_v1");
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

    static async Task CheckPixelWardrobeSelectionAsync()
    {
        var host = new FakeWardrobeHost();
        var vm = new TuningViewModel(new ControlCenterClient(host.RequestAsync), "character");
        Check(!vm.CanSelectCharacterAppearance && !vm.TrySelectCharacterAppearance(FakeWardrobeHost.DetailedId),
            "Wardrobe: an inactive page cannot stage an appearance");
        await vm.ActivateAsync(CancellationToken.None);
        Check(vm.EditorCategories.First().IsPixelWardrobe && vm.SelectedCategory!.IsPixelWardrobe
            && vm.CharacterAppearanceOptions.Select(option => option.Value).SequenceEqual(
                new[] { FakeWardrobeHost.OriginalId, FakeWardrobeHost.DetailedId, FakeWardrobeHost.SimpleId }),
            "Wardrobe: native pixel choices expose the first wardrobe category and retain other appearances");
        CheckAllFieldsPresented(vm, "Wardrobe: adding the gallery keeps every native field accessible exactly once");
        int requestCount = host.RequestList.Count;
        vm.SelectedCategory = vm.EditorCategories.First(category => !category.IsPixelWardrobe);
        vm.SelectedCategory = vm.EditorCategories.First();
        await ApplyTuningPreview(vm);
        Check(host.RequestList.Count == requestCount && !vm.HasUnsavedChanges
            && vm.SelectedCharacterAppearanceId == FakeWardrobeHost.OriginalId,
            "Wardrobe: browsing categories does not preview, save or change the current appearance");

        Check(vm.TrySelectCharacterAppearance(FakeWardrobeHost.DetailedId)
            && vm.SelectedCharacterAppearanceId == FakeWardrobeHost.DetailedId
            && vm["character.appearanceId"]!.IsDirty && vm.HasUnsavedChanges
            && host.RequestList.Count == requestCount,
            "Wardrobe: trying a native appearance stages the existing field without saving");
        await ApplyTuningPreview(vm);
        JsonElement preview = host.RequestList.Last().Parameters;
        Check(host.RequestList.Last().Method == "tuning.preview"
            && preview.GetProperty("page").GetString() == "character"
            && preview.GetProperty("values").EnumerateObject().Count() == 1
            && preview.GetProperty("values").GetProperty("character.appearanceId").GetString() == FakeWardrobeHost.DetailedId
            && vm.HasUnsavedChanges,
            "Wardrobe: the normal debounced preview sends the exact chosen appearance id and remains unsaved");
        requestCount = host.RequestList.Count;
        long revision = vm["character.appearanceId"]!.Revision;
        Check(!vm.TrySelectCharacterAppearance("future_pixel_simple_v1")
            && !vm.TrySelectCharacterAppearance("../cafe_pixel_simple_v1")
            && !vm.TrySelectCharacterAppearance(string.Empty)
            && vm["character.appearanceId"]!.Revision == revision
            && vm.SelectedCharacterAppearanceId == FakeWardrobeHost.DetailedId,
            "Wardrobe: unknown and malformed ids cannot pollute the appearance draft");
        await ApplyTuningPreview(vm);
        Check(host.RequestList.Count == requestCount,
            "Wardrobe: rejected ids do not schedule a native request");

        vm["character.placement.x"]!.NumberValue = 37;
        await vm.RefreshAsync();
        Check(vm.SelectedCategory!.IsPixelWardrobe
            && vm.SelectedCharacterAppearanceId == FakeWardrobeHost.DetailedId
            && vm["character.placement.x"]!.NumberValue == 37 && vm["character.placement.x"]!.IsDirty,
            "Wardrobe: a metadata refresh preserves wardrobe selection and unrelated position drafts");
        host.HoldNextPreview = true;
        vm.TrySelectCharacterAppearance(FakeWardrobeHost.SimpleId);
        Task olderPreview = ApplyTuningPreview(vm);
        Check(!olderPreview.IsCompleted && vm.TrySelectCharacterAppearance(FakeWardrobeHost.DetailedId),
            "Wardrobe: a newer selection can be staged while an older preview awaits acknowledgement");
        host.ReleaseHeldRequest();
        await olderPreview;
        Check(vm.SelectedCharacterAppearanceId == FakeWardrobeHost.DetailedId
            && vm["character.appearanceId"]!.IsDirty && vm["character.placement.x"]!.NumberValue == 37,
            "Wardrobe: a late preview acknowledgement cannot overwrite the newer choice or other draft");
        await ApplyTuningPreview(vm);

        host.IsAppearanceEnabled = false;
        await vm.RefreshAsync();
        Check(!vm.CanSelectCharacterAppearance && !vm.TrySelectCharacterAppearance(FakeWardrobeHost.SimpleId)
            && vm.SelectedCharacterAppearanceId == FakeWardrobeHost.DetailedId,
            "Wardrobe: native-disabled appearance editing rejects try-on without changing the draft");
        host.IncludePixelOptions = false;
        await vm.RefreshAsync();
        Check(vm.EditorCategories.All(category => !category.IsPixelWardrobe)
            && vm.EditorCategories.Contains(vm.SelectedCategory!),
            "Wardrobe: hosts without pixel choices remove the gallery and select a valid category");
        vm.Deactivate();

        var voiceVm = new TuningViewModel(new ControlCenterClient(host.RequestAsync), "voice");
        await voiceVm.ActivateAsync(CancellationToken.None);
        Check(!voiceVm.CanSelectCharacterAppearance
            && !voiceVm.TrySelectCharacterAppearance(FakeWardrobeHost.DetailedId)
            && voiceVm.EditorCategories.All(category => !category.IsPixelWardrobe),
            "Wardrobe: non-character pages cannot stage appearance changes");
        voiceVm.Deactivate();
    }

    static async Task CheckPixelWardrobeSessionAsync()
    {
        var host = new FakeWardrobeHost();
        var session = new SettingsSession(new ControlCenterClient(host.RequestAsync), CancellationToken.None);
        await session.Character.ActivateAsync(CancellationToken.None);
        Check(session.Character.CanEdit && !session.CanEdit
            && !session.Character.CanSelectCharacterAppearance
            && !session.Character.TrySelectCharacterAppearance(FakeWardrobeHost.DetailedId),
            "Wardrobe: a character page cannot bypass an unready settings session");
        await session.InitializeAsync();
        session.Voice["voice.volume"]!.NumberValue = 127;
        Check(session.Character.TrySelectCharacterAppearance(FakeWardrobeHost.SimpleId)
            && session.CanSave && session.Voice["voice.volume"]!.IsDirty,
            "Wardrobe: try-on enables the real Save gate and keeps an unrelated voice draft");
        host.HoldNextSave = true;
        Task saving = session.SaveAsync();
        Check(!saving.IsCompleted && session.IsBusy && !session.Character.CanSelectCharacterAppearance
            && !session.Character.TrySelectCharacterAppearance(FakeWardrobeHost.DetailedId),
            "Wardrobe: try-on respects the global settings transaction while saving");
        host.ReleaseHeldRequest();
        await saving;
        Check(!session.HasFailure && !session.HasChanges
            && host.SavedAppearanceId == FakeWardrobeHost.SimpleId && host.SavedVoiceVolume == 127
            && session.Character.SelectedCharacterAppearanceId == FakeWardrobeHost.SimpleId,
            "Wardrobe: the existing unified Save persists the chosen appearance and other page drafts");
        session.Character.TrySelectCharacterAppearance(FakeWardrobeHost.DetailedId);
        session.Voice["voice.volume"]!.NumberValue = 111;
        await ApplyTuningPreview(session.Character);
        Check(session.HasChanges && session.Character.SelectedCharacterAppearanceId == FakeWardrobeHost.DetailedId,
            "Wardrobe: a second try-on remains an unsaved preview after the first outfit was saved");
        await session.UndoAsync();
        Check(!session.HasFailure && !session.HasChanges
            && session.Character.SelectedCharacterAppearanceId == FakeWardrobeHost.SimpleId
            && session.Voice["voice.volume"]!.NumberValue == 127
            && host.RequestList.Any(request => request.Method == "tuning.reload"),
            "Wardrobe: unified Undo restores the saved outfit and unrelated settings drafts");
        session.Close();
    }

    static void CheckPixelWardrobeCatalog()
    {
        DirectoryInfo? repository = new(AppContext.BaseDirectory);
        while (repository is not null && !File.Exists(Path.Combine(repository.FullName, "scripts", "pixel-theme-packs.json")))
            repository = repository.Parent;
        if (repository is null) throw new InvalidOperationException("The pixel wardrobe asset repository was not found.");
        string characterRoot = Path.Combine(repository.FullName, "assets", "characters", "xiaomian");
        using JsonDocument catalogue = JsonDocument.Parse(File.ReadAllText(Path.Combine(repository.FullName, "scripts", "pixel-theme-packs.json")));
        TuningOptionMetadata[] optionArray = catalogue.RootElement.EnumerateArray()
            .Select(pack => new TuningOptionMetadata(pack.GetProperty("id").GetString()!, pack.GetProperty("label").GetString()!))
            .ToArray();
        IReadOnlyList<PixelWardrobePack> packs = PixelWardrobeCatalog.LoadPacks(characterRoot, optionArray);
        Check(packs.Count == 16 && packs.All(pack => pack.IsAvailable)
            && packs.Sum(pack => pack.Expressions.Count) == 176
            && packs.Sum(pack => pack.Walks.Values.Sum(walk => walk.Frames.Count)) == 1024,
            "Wardrobe catalog: all sixteen installed packs expose 176 expressions and 1024 measured animation frames");
        Check(packs.SelectMany(pack => pack.Walks.Values).All(walk => walk.Frames.Sum(frame => frame.DurationMilliseconds) == 1420)
            && packs.SelectMany(pack => pack.Walks.Values).Any(walk => walk.Size[0] % 4 != 0 || walk.Size[1] % 2 != 0),
            "Wardrobe catalog: authored timing and irregular atlas dimensions survive loading without uniform-grid assumptions");
        Check(PixelWardrobeCatalog.LoadPacks(characterRoot,
                [optionArray[0], optionArray[0], new("cream_knit_v1", "Original"), new("../cafe_pixel_simple_v1", "Escape")]).Count == 1,
            "Wardrobe catalog: only valid, unique native pixel appearance options become packs");

        string temporaryRoot = Path.Combine(Path.GetTempPath(), "AIFriendsPixelWardrobeTests-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(temporaryRoot);
        try
        {
            TuningOptionMetadata goodOption = optionArray.First(option => option.Value == FakeWardrobeHost.DetailedId);
            TuningOptionMetadata changedOption = optionArray.First(option => option.Value == FakeWardrobeHost.SimpleId);
            CreateWardrobeHeaderFixture(characterRoot, temporaryRoot, goodOption.Value);
            JsonNode originalManifest = CreateWardrobeHeaderFixture(characterRoot, temporaryRoot, changedOption.Value);
            string changedManifestPath = Path.Combine(temporaryRoot, changedOption.Value, "manifest.json");
            TuningOptionMetadata[] fixtureOptions = [goodOption, changedOption];
            Check(PixelWardrobeCatalog.LoadPacks(temporaryRoot, fixtureOptions).All(pack => pack.IsAvailable),
                "Wardrobe catalog: isolated header fixtures satisfy the manifest contract before corruption");

            void CheckRejectedManifest(Action<JsonNode> corrupt, string message)
            {
                JsonNode changed = originalManifest.DeepClone();
                corrupt(changed);
                File.WriteAllText(changedManifestPath, changed.ToJsonString());
                IReadOnlyList<PixelWardrobePack> loaded = PixelWardrobeCatalog.LoadPacks(temporaryRoot, fixtureOptions);
                Check(loaded[0].IsAvailable && !loaded[1].IsAvailable && loaded[1].ErrorMessage.Length != 0
                    && loaded[1].Expressions.Count == 0 && loaded[1].Walks.Count == 0, message);
            }

            CheckRejectedManifest(manifest => manifest["schema_version"] = 99,
                "Wardrobe catalog: an incompatible manifest is isolated from other available outfits");
            CheckRejectedManifest(manifest => manifest["appearance_id"] = goodOption.Value,
                "Wardrobe catalog: a manifest cannot impersonate another native appearance");
            CheckRejectedManifest(manifest => manifest["assets"]![0]!["file"] = "../" + goodOption.Value + "/idle.png",
                "Wardrobe catalog: a relative asset path cannot escape into another pack");
            CheckRejectedManifest(manifest => manifest["assets"]![0]!["file"] = Path.Combine(temporaryRoot, goodOption.Value, "idle.png"),
                "Wardrobe catalog: an absolute asset path is rejected even when its target exists");
            CheckRejectedManifest(manifest => manifest["assets"]![11]!["frames"]![0]!["source_rect"]![2] = int.MaxValue,
                "Wardrobe catalog: a source crop outside the atlas cannot reach rendering");
            CheckRejectedManifest(manifest => manifest["assets"]![11]!["frames"]![0]!["duration_ms"] = 0,
                "Wardrobe catalog: invalid frame timing marks only that outfit unavailable");
            CheckRejectedManifest(manifest => manifest["assets"]![0]!["size"]![0] = 1025,
                "Wardrobe catalog: image dimensions must agree with the logical canvas and PNG header");

            JsonNode negativeDestination = originalManifest.DeepClone();
            negativeDestination["assets"]![11]!["frames"]![0]!["destination_rect"]![0] = -12.5;
            File.WriteAllText(changedManifestPath, negativeDestination.ToJsonString());
            PixelWardrobePack clippedPack = PixelWardrobeCatalog.LoadPacks(temporaryRoot, [changedOption]).Single();
            Check(clippedPack.IsAvailable && clippedPack.Walks["front"].Frames[0].DestinationRect[0] == -12.5,
                "Wardrobe catalog: valid negative destination origins preserve native foot alignment");
            File.WriteAllText(changedManifestPath, "{");
            Check(!PixelWardrobeCatalog.LoadPacks(temporaryRoot, [changedOption]).Single().IsAvailable,
                "Wardrobe catalog: malformed JSON becomes a local availability error");
            Check(!PixelWardrobeCatalog.LoadPacks(temporaryRoot, [optionArray[0]]).Single().IsAvailable,
                "Wardrobe catalog: a missing installed pack leaves settings usable");
        }
        finally
        {
            string actualParent = Directory.GetParent(Path.GetFullPath(temporaryRoot))!.FullName;
            if (!string.Equals(actualParent, Path.TrimEndingDirectorySeparator(Path.GetFullPath(Path.GetTempPath())), StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("The fixture cleanup path escaped the temporary directory.");
            Directory.Delete(temporaryRoot, recursive: true);
        }
    }

    static JsonNode CreateWardrobeHeaderFixture(string characterRoot, string fixtureRoot, string appearanceId)
    {
        JsonNode manifest = JsonNode.Parse(File.ReadAllText(Path.Combine(characterRoot, appearanceId, "manifest.json")))!;
        string packDirectory = Path.Combine(fixtureRoot, appearanceId);
        Directory.CreateDirectory(packDirectory);
        foreach (JsonNode? asset in manifest["assets"]!.AsArray())
        {
            string imagePath = Path.Combine(packDirectory, asset!["file"]!.GetValue<string>());
            Directory.CreateDirectory(Path.GetDirectoryName(imagePath)!);
            // The catalog checks headers only. Full PNG decoding belongs to WPF/native rendering checks.
            byte[] header = new byte[24];
            new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 }.CopyTo(header, 0);
            BinaryPrimitives.WriteInt32BigEndian(header.AsSpan(8, 4), 13);
            "IHDR"u8.CopyTo(header.AsSpan(12, 4));
            BinaryPrimitives.WriteInt32BigEndian(header.AsSpan(16, 4), asset["size"]![0]!.GetValue<int>());
            BinaryPrimitives.WriteInt32BigEndian(header.AsSpan(20, 4), asset["size"]![1]!.GetValue<int>());
            File.WriteAllBytes(imagePath, header);
        }
        File.WriteAllText(Path.Combine(packDirectory, "manifest.json"), manifest.ToJsonString());
        return manifest;
    }

    static async Task CheckCharacterExpressionActionsAsync()
    {
        var host = new FakeCharacterActionsHost();
        var vm = new TuningViewModel(new ControlCenterClient(host.RequestAsync), "character");
        await vm.ActivateAsync(CancellationToken.None);
        Check(!vm.HasFailure && vm.CharacterExpressionActions.Count == 28
            && vm.CharacterExpressionActions.Select(action => action.Id).SequenceEqual(FakeCharacterActionsHost.ExpressionIds),
            "Character: all 28 native expression actions survive snapshot presentation in native order");
        Check(vm.CharacterExtraActions.Select(action => action.Id).SequenceEqual(new[] { "pose.welcome", "effect.blush" })
            && vm.CharacterWalkActions.Select(action => action.Id).SequenceEqual(new[] { "animation:walk_front" })
            && vm.CharacterExpressionActions.All(action => action.Category == "expression")
            && vm.Actions.Any(action => action.Id == "resume")
            && vm.StopWalkPreviewAction?.Id == "animation:stop",
            "Character: poses, effects, walking and recovery controls remain outside the expression list");
        Check(vm.CharacterExpressionActions.Single(action => action.Id == "angry").Label == "生气（来自 native）",
            "Character: the expression list keeps native labels");

        vm.SelectedExpression = "angry";
        await vm.RefreshAsync();
        Check(!vm.HasFailure && vm.SelectedExpression == "angry",
            "Character: refreshing the snapshot preserves a newly added expression selection");
        await vm.InvokeActionAsync(vm.CharacterExpressionActions.Single(action => action.Id == vm.SelectedExpression));
        Check(!vm.HasFailure && host.ActionRequests.Count == 1
            && host.ActionRequests[0].GetProperty("page").GetString() == "character"
            && host.ActionRequests[0].GetProperty("action").GetString() == "angry",
            "Character: previewing a newly added expression sends its exact native action id");

        host.IncludeFutureExpression = true;
        await vm.RefreshAsync();
        Check(!vm.HasFailure && vm.CharacterExpressionActions.Count == 29
            && vm.CharacterExpressionActions.Any(action => action.Id == "future_expression")
            && vm.SelectedExpression == "angry",
            "Character: native expression metadata admits a future id without a client whitelist update");

        host.Legacy = true;
        host.ExpressionCount = 6;
        host.IncludeFutureExpression = false;
        await vm.RefreshAsync();
        Check(!vm.HasFailure && vm.CharacterExpressionActions.Select(action => action.Id)
                .SequenceEqual(FakeCharacterActionsHost.ExpressionIds.Take(6))
            && vm.SelectedExpression == "smile",
            "Character: switching to a six-expression legacy appearance removes unavailable choices and restores a valid selection");
        vm.Deactivate();

        var legacyHost = new FakeCharacterActionsHost
        {
            Legacy = true, ExpressionCount = 11, IncludeFutureExpression = true
        };
        var legacyVm = new TuningViewModel(new ControlCenterClient(legacyHost.RequestAsync), "character");
        await legacyVm.ActivateAsync(CancellationToken.None);
        Check(!legacyVm.HasFailure && legacyVm.CharacterExpressionActions.Select(action => action.Id)
                .SequenceEqual(FakeCharacterActionsHost.ExpressionIds.Take(11))
            && legacyVm.CharacterExpressionActions.All(action => action.Category.Length == 0),
            "Character: old hosts without category metadata retain their eleven known expressions and exclude unknown actions");
        legacyHost.ExpressionCount = 28;
        await legacyVm.RefreshAsync();
        Check(!legacyVm.HasFailure && legacyVm.CharacterExpressionActions.Select(action => action.Id)
                .SequenceEqual(FakeCharacterActionsHost.ExpressionIds)
            && legacyVm.CharacterExpressionActions.All(action => action.Category.Length == 0),
            "Character: the previous 28-expression host remains compatible without category metadata");
        legacyHost.CategoryOverrides["smile"] = "maintenance";
        await legacyVm.RefreshAsync();
        Check(!legacyVm.HasFailure && legacyVm.CharacterExpressionActions.Count == 27
            && legacyVm.CharacterExpressionActions.All(action => action.Id != "smile")
            && legacyVm.Actions.Any(action => action.Id == "smile" && action.Category == "maintenance")
            && legacyVm.SelectedExpression == "idle",
            "Character: an explicit non-expression category overrides a legacy id and invalidates its selection");
        legacyVm.Deactivate();
    }

    static async Task CheckDesktopLifeActionsAsync()
    {
        var host = new FakeDesktopLifeHost();
        var vm = new TuningViewModel(new ControlCenterClient(host.RequestAsync), "character");
        await vm.ActivateAsync(CancellationToken.None);
        Check(!vm.HasFailure && vm.EditorCategories.Any(category => category.Title == "桌面生活"
            && category.Sections.Single().HasDesktopLifeActions
            && category.Sections.Single().Fields.Select(field => field.Key)
                .SequenceEqual(new[] { "desktop.sceneId", "desktop.videoAutoplay" })),
            "Desktop life: scene selection and playback preferences appear in an independent settings category");
        Check(vm.DesktopLifeActions.Count == 12
            && vm.DesktopLifeActions.Where(action => action.IsEnabled).Select(action => action.Id)
                .SequenceEqual(new[] { "desktop.openControls" })
            && !vm["desktop.videoAutoplay"]!.IsEnabled && !vm.HasUnsavedChanges,
            "Desktop life: the static scene keeps opening available while its playback interactions are disabled");
        Check(vm.CharacterExpressionActions.Select(action => action.Id).SequenceEqual(new[] { "smile" })
            && vm.CharacterExtraActions.Count == 0 && vm.CharacterWalkActions.Count == 0,
            "Desktop life: categorized interactions never enter expression, pose or walk controls");

        await vm.InvokeActionAsync(vm.DesktopLifeActions.Single(action => action.Id == "desktop.openControls"));
        Check(!vm.HasFailure && host.ActionRequests.Count == 1
            && host.ActionRequests[0].GetProperty("page").GetString() == "character"
            && host.ActionRequests[0].GetProperty("action").GetString() == "desktop.openControls"
            && host.ActionRequests[0].GetProperty("values").GetProperty("desktop.sceneId").GetString() == "realistic_reading_v1"
            && vm["desktop.sceneId"]!.TextValue == "realistic_reading_v1"
            && vm["desktop.sceneId"]!.IsDirty && vm.HasUnsavedChanges && vm.CanSave
            && vm["desktop.videoAutoplay"]!.IsEnabled && vm.DesktopLifeActions.All(action => action.IsEnabled),
            "Desktop life: opening controls submits an explicit scene draft and retains an enabled Save path after acknowledgement");

        vm["desktop.videoAutoplay"]!.BooleanValue = false;
        await ApplyTuningPreview(vm);
        Check(!vm.HasFailure && !host.VideoAutoplay && vm.HasUnsavedChanges,
            "Desktop life: autoplay changes preview immediately and remain an unsaved preference");
        await vm.InvokeActionAsync(vm.DesktopLifeActions.Single(action => action.Id == "desktop.pageTurn"));
        Check(!vm.HasFailure && host.ActionRequests.Count == 2
            && host.ActionRequests[1].GetProperty("action").GetString() == "desktop.pageTurn"
            && host.ActionRequests[1].GetProperty("page").GetString() == "character",
            "Desktop life: an interactive clip action keeps its exact native identifier");

        vm["desktop.sceneId"]!.TextValue = "static";
        await ApplyTuningPreview(vm);
        Check(!vm.HasFailure && host.SceneId == "static" && !host.VideoAutoplay
            && !vm["desktop.videoAutoplay"]!.BooleanValue && !vm["desktop.videoAutoplay"]!.IsEnabled
            && vm.DesktopLifeActions.All(action => action.IsEnabled == (action.Id == "desktop.openControls"))
            && vm.CharacterExpressionActions.Single().Id == "smile",
            "Desktop life: returning to static disables playback interactions while retaining autoplay and expression preferences");
        vm.Deactivate();

        var secondDesktopHost = new FakeDesktopLifeHost();
        var voiceHost = new FakeHost();
        var sharedClient = new ControlCenterClient((method, parameters, token) =>
            JsonSerializer.SerializeToElement(parameters).GetProperty("page").GetString() == "voice"
                ? voiceHost.RequestAsync(method, parameters, token)
                : secondDesktopHost.RequestAsync(method, parameters, token));
        var voiceVm = new TuningViewModel(sharedClient, "voice");
        var characterVm = new TuningViewModel(sharedClient, "character");
        await voiceVm.ActivateAsync(CancellationToken.None);
        await characterVm.ActivateAsync(CancellationToken.None);
        voiceVm.VoiceVolumeField!.NumberValue = 127;
        await characterVm.InvokeActionAsync(characterVm.DesktopLifeActions.Single(action => action.Id == "desktop.openControls"));
        Check(!characterVm.HasFailure && !voiceVm.HasFailure
            && characterVm["desktop.sceneId"]!.IsDirty && characterVm.HasUnsavedChanges && characterVm.CanSave
            && voiceVm.VoiceVolumeField.NumberValue == 127 && voiceVm.VoiceVolumeField.IsDirty && voiceVm.HasUnsavedChanges
            && !voiceHost.Methods.Contains("tuning.save") && !voiceHost.Methods.Contains("tuning.preview")
            && secondDesktopHost.ActionRequests.Single().GetProperty("values").EnumerateObject()
                .All(field => field.Name == "desktop.sceneId"),
            "Desktop life: opening controls stages only its scene choice and preserves unrelated voice drafts without applying or saving them");
        voiceVm.Deactivate();
        characterVm.Deactivate();

        var delayedHost = new FakeDesktopLifeHost { SceneId = "realistic_reading_v1", HoldNextPreview = true };
        var delayedVm = new TuningViewModel(new ControlCenterClient(delayedHost.RequestAsync), "character");
        await delayedVm.ActivateAsync(CancellationToken.None);
        delayedVm["desktop.sceneId"]!.TextValue = "static";
        typeof(TuningViewModel).GetMethod("OnPreviewTimerTick", BindingFlags.Instance | BindingFlags.NonPublic)!
            .Invoke(delayedVm, [null, EventArgs.Empty]);
        Task opening = delayedVm.InvokeActionAsync(delayedVm.DesktopLifeActions.Single(action => action.Id == "desktop.openControls"));
        Check(!opening.IsCompleted && delayedHost.ActionRequests.Count == 0,
            "Desktop life: opening waits for an already-running preview before submitting the newer scene choice");
        delayedHost.ReleasePreview();
        await opening;
        Check(!delayedVm.HasFailure && delayedVm["desktop.sceneId"]!.TextValue == "realistic_reading_v1"
            && delayedVm["desktop.sceneId"]!.IsDirty && delayedVm.HasUnsavedChanges && delayedVm.CanSave
            && delayedHost.ActionRequests.Single().GetProperty("values").GetProperty("desktop.sceneId").GetString() == "realistic_reading_v1",
            "Desktop life: an older static preview acknowledgement cannot erase or submit over the newer unsaved scene selection");
        delayedVm.Deactivate();
    }

    static async Task CheckDesktopSofaActionsAsync(string sceneId = "realistic_sofa_v1")
    {
        bool isXiaomian = sceneId is "realistic_xiaomian_sofa_v3" or "cartoon_xiaomian_sofa_v1";
        string sceneLabel = sceneId == "cartoon_xiaomian_sofa_v1" ? "卡通小棉·沙发生活（小样）"
            : isXiaomian ? "真人小棉·奶油针织（小样）" : "真人沙发客厅（小样）";
        var host = new FakeDesktopLifeHost { AvailableActions = ["desktop.sofaStand", "desktop.sofaLeave"] };
        var vm = new TuningViewModel(new ControlCenterClient(host.RequestAsync), "character");
        await vm.ActivateAsync(CancellationToken.None);
        Check(vm["desktop.sceneId"]!.Options.Any(option => option.Value == sceneId
            && option.Label == sceneLabel),
            "Desktop sofa: the scene selector presents the named sofa sample");
        vm["desktop.sceneId"]!.TextValue = sceneId;
        await vm.InvokeActionAsync(vm.DesktopLifeActions.Single(action => action.Id == "desktop.openControls"));
        Check(!vm.HasFailure && host.SceneId == sceneId
            && host.ActionRequests.Single().GetProperty("values").GetProperty("desktop.sceneId").GetString() == sceneId
            && vm["desktop.sceneId"]!.IsDirty && vm.HasUnsavedChanges && vm.CanSave,
            "Desktop sofa: opening controls preserves the selected sofa draft and its normal Save path");
        Check(vm.DesktopLifeActions.Count == (isXiaomian ? 10 : 9)
            && vm.DesktopLifeActions.Where(action => action.Id.StartsWith("desktop.sofa", StringComparison.Ordinal))
                .Select(action => action.Id).SequenceEqual(new[]
                { "desktop.sofaSit", "desktop.sofaStand", "desktop.sofaLeave", "desktop.sofaReturn", "desktop.sofaChange" })
            && vm.DesktopLifeActions.Where(action => action.Id.StartsWith("desktop.sofa", StringComparison.Ordinal) && action.IsEnabled)
                .Select(action => action.Id).SequenceEqual(new[] { "desktop.sofaStand", "desktop.sofaLeave" })
            && !vm.DesktopLifeActions.Any(action => action.Id == "desktop.read")
            && !vm["desktop.videoAutoplay"]!.IsEnabled && vm.CharacterExpressionActions.Single().Id == "smile",
            "Desktop sofa: scene-specific controls retain disabled unreachable actions without mixing desk or expression actions");

        host.AvailableActions = ["desktop.read"];
        await vm.RefreshAsync();
        Check(vm.DesktopLifeActions.Where(action => action.IsEnabled).Select(action => action.Id)
            .SequenceEqual(new[] { "desktop.openControls", "desktop.chat" }),
            "Desktop sofa: missing sofa resources and stale desk availability never enable video playback actions");

        host.AvailableActions = ["desktop.sofaReturn", "desktop.sofaChange"];
        await vm.RefreshAsync();
        await vm.InvokeActionAsync(vm.DesktopLifeActions.Single(action => action.Id == "desktop.sofaChange"));
        Check(!vm.HasFailure && host.ActionRequests.Last().GetProperty("action").GetString() == "desktop.sofaChange"
            && vm["desktop.sceneId"]!.TextValue == sceneId && vm["desktop.sceneId"]!.IsDirty,
            "Desktop sofa: refreshed reachable actions submit their exact native IDs while preserving the scene draft");
        vm.Deactivate();

        var delayedHost = new FakeDesktopLifeHost { SceneId = "realistic_reading_v1", HoldNextPreview = true };
        var delayedVm = new TuningViewModel(new ControlCenterClient(delayedHost.RequestAsync), "character");
        await delayedVm.ActivateAsync(CancellationToken.None);
        delayedVm["desktop.sceneId"]!.TextValue = "static";
        typeof(TuningViewModel).GetMethod("OnPreviewTimerTick", BindingFlags.Instance | BindingFlags.NonPublic)!
            .Invoke(delayedVm, [null, EventArgs.Empty]);
        delayedVm["desktop.sceneId"]!.TextValue = sceneId;
        Task opening = delayedVm.InvokeActionAsync(delayedVm.DesktopLifeActions.Single(action => action.Id == "desktop.openControls"));
        delayedHost.ReleasePreview();
        await opening;
        Check(!delayedVm.HasFailure && delayedVm["desktop.sceneId"]!.TextValue == sceneId
            && delayedVm["desktop.sceneId"]!.IsDirty && delayedVm.CanSave
            && delayedHost.ActionRequests.Single().GetProperty("values").GetProperty("desktop.sceneId").GetString() == sceneId,
            "Desktop sofa: an older static preview cannot replace the newer sofa selection when opening controls");
        delayedVm.Deactivate();
    }

    static async Task CheckDesktopDisplayDraftAsync(string sceneId = "realistic_reading_v1")
    {
        var desktopHost = new FakeDesktopLifeHost { SceneId = sceneId };
        var voiceHost = new FakeHost();
        var aiHost = new FakeSettingsHost("ai");
        var settingsMethods = new List<string>();
        var generalSaveRequests = new List<JsonElement>();
        var client = new ControlCenterClient((method, parameters, token) =>
        {
            if (method.StartsWith("settings.", StringComparison.Ordinal))
            {
                settingsMethods.Add(method);
                if (method == "settings.save") generalSaveRequests.Add(JsonSerializer.SerializeToElement(parameters));
                return Task.FromResult(JsonSerializer.SerializeToElement(new GeneralSnapshot(
                    "local", "off", "normal", method == "settings.save" ? "desktop" : "floating", false, false, false, true)));
            }
            return JsonSerializer.SerializeToElement(parameters).GetProperty("page").GetString() switch
            {
                "voice" => voiceHost.RequestAsync(method, parameters, token),
                "ai" => aiHost.RequestAsync(method, parameters, token),
                _ => desktopHost.RequestAsync(method, parameters, token)
            };
        });
        var session = new SettingsSession(client, CancellationToken.None);
        await session.InitializeAsync();
        Check(session.HasData && !session.HasChanges && !session.CanSave
            && session.General.DisplayMode == "floating"
            && session.Character["desktop.sceneId"]!.TextValue == sceneId,
            "Desktop life: the real settings session starts clean with a saved realistic scene and Floating mode");
        if (sceneId == "realistic_sofa_close_v2")
            Check(session.Character.DesktopLifeActions.Select(action => action.Id).SequenceEqual(
                    new[] { "desktop.openControls", "desktop.pause", "desktop.resume", "desktop.greet", "desktop.chat" })
                && !session.Character["desktop.videoAutoplay"]!.IsEnabled,
                "Close sofa: the panel retains its single greeting and manual-only playback metadata");
        await session.Character.InvokeActionAsync(session.Character.DesktopLifeActions.Single(action => action.Id == "desktop.openControls"));
        Check(!session.HasFailure && session.General.DisplayMode == "desktop" && session.General.IsDirty
            && session.HasChanges && session.CanSave && !session.Character.HasUnsavedChanges
            && session.Character["desktop.sceneId"]!.TextValue == sceneId
            && settingsMethods.SequenceEqual(new[] { "settings.get" }),
            "Desktop life: opening an already-saved realistic scene stages the display-mode change and enables the actual Save button gate");

        session.General.DisplayMode = "floating";
        session.Voice.VoiceVolumeField!.NumberValue = 127;
        await session.Character.InvokeActionAsync(session.Character.DesktopLifeActions.Single(action => action.Id == "desktop.openControls"));
        Check(session.General.DisplayMode == "desktop" && session.General.IsDirty && session.CanSave
            && session.Voice.VoiceVolumeField.NumberValue == 127 && session.Voice.VoiceVolumeField.IsDirty
            && !voiceHost.Methods.Contains("tuning.preview") && !voiceHost.Methods.Contains("tuning.save")
            && settingsMethods.SequenceEqual(new[] { "settings.get" }),
            "Desktop life: staging Desktop mode leaves unrelated voice drafts intact without automatic saving or preview");
        Check(await session.General.SaveAsync(CancellationToken.None)
            && generalSaveRequests.Single().EnumerateObject().Select(field => field.Name).SequenceEqual(new[] { "displayMode" })
            && generalSaveRequests.Single().GetProperty("displayMode").GetString() == "desktop"
            && !session.General.IsDirty && session.Voice.VoiceVolumeField.IsDirty
            && !voiceHost.Methods.Contains("tuning.preview") && !voiceHost.Methods.Contains("tuning.save"),
            "Desktop life: explicit General save persists only the changed display mode and leaves detailed voice drafts untouched");
        session.Close();
    }

    static Task ApplyTuningPreview(TuningViewModel vm) => (Task)typeof(TuningViewModel)
        .GetMethod("ApplyPendingPreviewAsync", BindingFlags.Instance | BindingFlags.NonPublic)!
        .Invoke(vm, [CancellationToken.None])!;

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
                : pair.Key == "voice.customVoiceSpeaker" ? new[] { new { value = "Serena", label = "Serena" }, new { value = "Vivian", label = "Vivian" }, new { value = "Ono_Anna", label = "Ono_Anna" } } : []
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

sealed class FakeWardrobeHost
{
    public const string OriginalId = "cream_knit_v1";
    public const string DetailedId = "cafe_pixel_detailed_v1";
    public const string SimpleId = "cafe_pixel_simple_v1";
    private Dictionary<string, object> _valueDictionary = new(StringComparer.Ordinal)
    {
        ["character.appearanceId"] = OriginalId,
        ["character.placement.x"] = 0d,
        ["voice.volume"] = 100d,
        ["dialogue.provider"] = "ollama"
    };
    private Dictionary<string, object> _savedValueDictionary;
    private TaskCompletionSource<JsonElement>? _heldRequest;
    private JsonElement _heldSnapshot;

    public FakeWardrobeHost() => _savedValueDictionary = new(_valueDictionary, StringComparer.Ordinal);
    public bool IncludePixelOptions { get; set; } = true;
    public bool IsAppearanceEnabled { get; set; } = true;
    public bool HoldNextPreview { get; set; }
    public bool HoldNextSave { get; set; }
    public List<(string Method, JsonElement Parameters)> RequestList { get; } = [];
    public string SavedAppearanceId => (string)_savedValueDictionary["character.appearanceId"];
    public double SavedVoiceVolume => (double)_savedValueDictionary["voice.volume"];

    public void ReleaseHeldRequest() => _heldRequest!.SetResult(_heldSnapshot);

    public Task<JsonElement> RequestAsync(string method, object? parameters, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        JsonElement request = JsonSerializer.SerializeToElement(parameters);
        RequestList.Add((method, request));
        if (method == "settings.get")
            return Task.FromResult(JsonSerializer.SerializeToElement(
                new GeneralSnapshot("local", "off", "normal", "floating", false, false, false, true)));
        if (method is not ("tuning.get" or "tuning.preview" or "tuning.save" or "tuning.reload"))
            throw new InvalidOperationException($"Unexpected wardrobe request: {method}");
        if (request.TryGetProperty("values", out JsonElement values))
        {
            foreach (JsonProperty field in values.EnumerateObject())
            {
                if (field.Name is "character.appearanceId" or "dialogue.provider")
                    _valueDictionary[field.Name] = field.Value.GetString()!;
                else
                    _valueDictionary[field.Name] = field.Value.ValueKind == JsonValueKind.String
                        ? double.Parse(field.Value.GetString()!, CultureInfo.InvariantCulture) : field.Value.GetDouble();
            }
        }
        if (method == "tuning.save")
            _savedValueDictionary = new(_valueDictionary, StringComparer.Ordinal);
        if (method == "tuning.reload")
            _valueDictionary = new(_savedValueDictionary, StringComparer.Ordinal);
        string page = request.GetProperty("page").GetString()!;
        JsonElement snapshot = Snapshot(page, method == "tuning.reload");
        if (method == "tuning.preview" && HoldNextPreview || method == "tuning.save" && HoldNextSave)
        {
            HoldNextPreview = false;
            HoldNextSave = false;
            _heldSnapshot = snapshot;
            _heldRequest = new();
            return _heldRequest.Task;
        }
        return Task.FromResult(snapshot);
    }

    private JsonElement Snapshot(string page, bool shouldReset) => JsonSerializer.SerializeToElement(new TuningSnapshot
    {
        Page = page, ShouldResetDrafts = shouldReset, ResetScope = shouldReset ? "all" : "",
        Groups = page switch
        {
            "character" =>
            [
                new() { Id = "appearance", Title = "外观与表情", Fields = [CreateField("character.appearanceId")] },
                new() { Id = "placement", Title = "桌面位置", Fields = [CreateField("character.placement.x")] }
            ],
            "voice" => [new() { Id = "voice", Title = "声音", Fields = [CreateField("voice.volume")] }],
            _ => [new() { Id = "provider", Title = "对话服务", Fields = [CreateField("dialogue.provider")] }]
        }
    });

    private TuningFieldMetadata CreateField(string key)
    {
        object value = _valueDictionary[key];
        List<TuningOptionMetadata> optionList = [];
        if (key == "character.appearanceId")
        {
            optionList.Add(new(OriginalId, "奶油针织"));
            if (IncludePixelOptions)
            {
                optionList.Add(new(DetailedId, "咖啡店员 · 细腻像素"));
                optionList.Add(new(SimpleId, "咖啡店员 · 简约像素"));
            }
        }
        else if (key == "dialogue.provider") optionList.Add(new("ollama", "本地对话"));
        return new TuningFieldMetadata
        {
            Key = key, Label = key, Kind = value is string ? "choice" : "number",
            Value = JsonSerializer.SerializeToElement(value), Minimum = 0, Maximum = 150,
            CanLiveApply = true, IsEnabled = key != "character.appearanceId" || IsAppearanceEnabled,
            Options = optionList
        };
    }
}

sealed class FakeCharacterActionsHost
{
    public static readonly string[] ExpressionIds =
    [
        "idle", "smile", "happy", "shy", "thinking", "surprised", "sad", "sleepy", "wink", "starry", "curious",
        "laughing", "excited", "proud", "relieved", "touched", "worried", "embarrassed", "pouting", "angry",
        "determined", "serious", "skeptical", "bored", "tired", "crying", "mischievous", "speechless"
    ];
    public int ExpressionCount = 28;
    public bool Legacy;
    public bool IncludeFutureExpression;
    public List<JsonElement> ActionRequests { get; } = [];
    public Dictionary<string, string> CategoryOverrides { get; } = new(StringComparer.Ordinal);

    public Task<JsonElement> RequestAsync(string method, object? parameters, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        if (method == "tuning.action") ActionRequests.Add(JsonSerializer.SerializeToElement(parameters));
        else if (method != "tuning.get") throw new InvalidOperationException($"Unexpected character request: {method}");

        var actions = new List<Dictionary<string, object>>();
        foreach (string id in ExpressionIds.Take(ExpressionCount)) AddAction(id, expression: true);
        if (IncludeFutureExpression) AddAction("future_expression", expression: true);
        foreach (string id in new[] { "pose.welcome", "effect.blush", "animation:walk_front", "animation:stop", "resume" })
            AddAction(id, expression: false);
        string appearanceId = ExpressionCount <= 6 ? "chibi_v1" : "cream_knit_v1";
        return Task.FromResult(JsonSerializer.SerializeToElement(new
        {
            page = "character",
            groups = new[]
            {
                new TuningGroupMetadata
                {
                    Id = "appearance", Title = "外观与表情",
                    Fields = [new TuningFieldMetadata
                    {
                        Key = "character.appearanceId", Label = "外观", Kind = "choice",
                        Value = JsonSerializer.SerializeToElement(appearanceId),
                        Options = [new TuningOptionMetadata(appearanceId, appearanceId)]
                    }]
                }
            },
            actions
        }));

        void AddAction(string id, bool expression)
        {
            var action = new Dictionary<string, object>
            {
                ["id"] = id, ["label"] = id == "angry" ? "生气（来自 native）" : id, ["enabled"] = true
            };
            // Omit the field entirely for legacy snapshots to exercise the transport default.
            if (CategoryOverrides.TryGetValue(id, out string? category)) action["category"] = category;
            else if (!Legacy) action["category"] = expression ? "expression" : string.Empty;
            actions.Add(action);
        }
    }
}

sealed class FakeDesktopLifeHost
{
    public string SceneId = "static";
    public bool VideoAutoplay = true;
    public HashSet<string>? AvailableActions;
    public bool HoldNextPreview;
    TaskCompletionSource<JsonElement>? heldPreview;
    JsonElement heldPreviewSnapshot;
    public List<JsonElement> ActionRequests { get; } = [];

    public void ReleasePreview() => heldPreview!.SetResult(heldPreviewSnapshot);

    public Task<JsonElement> RequestAsync(string method, object? parameters, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        JsonElement request = JsonSerializer.SerializeToElement(parameters);
        if (request.TryGetProperty("values", out JsonElement values))
        {
            if (values.TryGetProperty("desktop.sceneId", out JsonElement scene)) SceneId = scene.GetString()!;
            if (values.TryGetProperty("desktop.videoAutoplay", out JsonElement autoplay)) VideoAutoplay = autoplay.GetBoolean();
        }
        if (method == "tuning.action")
        {
            ActionRequests.Add(request);
        }
        else if (method is not ("tuning.get" or "tuning.preview"))
            throw new InvalidOperationException($"Unexpected desktop life request: {method}");

        bool enabled = SceneId is "realistic_reading_v1" or "realistic_sofa_v1" or "realistic_sofa_close_v2"
            or "realistic_xiaomian_sofa_v3" or "cartoon_xiaomian_sofa_v1";
        string[] clips = SceneId == "realistic_sofa_v1"
            ? ["desktop.sofaSit", "desktop.sofaStand", "desktop.sofaLeave", "desktop.sofaReturn", "desktop.sofaChange"]
            : SceneId == "realistic_sofa_close_v2" ? ["desktop.greet"]
            : SceneId is "realistic_xiaomian_sofa_v3" or "cartoon_xiaomian_sofa_v1"
                ? ["desktop.greet", "desktop.sofaSit", "desktop.sofaStand", "desktop.sofaLeave", "desktop.sofaReturn", "desktop.sofaChange"]
            : ["desktop.read", "desktop.greet", "desktop.blink", "desktop.tea", "desktop.pageTurn", "desktop.smile", "desktop.rest", "desktop.listen"];
        bool available(string id) => AvailableActions is null || AvailableActions.Contains(id);
        bool hasAvailableActions = enabled && clips.Any(available);
        List<TuningActionMetadata> actions = new[] { "desktop.openControls", "desktop.pause", "desktop.resume" }
            .Concat(clips).Append("desktop.chat").Select(id => new TuningActionMetadata
        {
            Id = id, Label = id, Category = "desktopLife", IsEnabled = id switch
            {
                "desktop.openControls" => true,
                "desktop.chat" => enabled,
                "desktop.pause" or "desktop.resume" => hasAvailableActions,
                _ => enabled && available(id)
            }
        }).ToList();
        actions.Add(new TuningActionMetadata { Id = "smile", Label = "微笑", Category = "expression" });
        JsonElement snapshot = JsonSerializer.SerializeToElement(new TuningSnapshot
        {
            Page = "character", Actions = actions,
            Groups = [new TuningGroupMetadata
            {
                Id = "desktopLife", Title = "桌面生活",
                Fields =
                [
                    new TuningFieldMetadata
                    {
                        Key = "desktop.sceneId", Label = "桌面场景", Kind = "choice", CanLiveApply = true,
                        Value = JsonSerializer.SerializeToElement(SceneId),
                        Options = [new("static", "静态陪伴"), new("realistic_reading_v1", "真人窗边书桌"),
                            new("realistic_sofa_v1", "真人沙发客厅（小样）"),
                            new("realistic_sofa_close_v2", "真人近景沙发（初版）"),
                            new("realistic_xiaomian_sofa_v3", "真人小棉·奶油针织（小样）"),
                            new("cartoon_xiaomian_sofa_v1", "卡通小棉·沙发生活（小样）")]
                    },
                    new TuningFieldMetadata
                    {
                        Key = "desktop.videoAutoplay", Label = "自动安静阅读", Kind = "boolean",
                        CanLiveApply = true, IsEnabled = SceneId == "realistic_reading_v1", Value = JsonSerializer.SerializeToElement(VideoAutoplay)
                    }
                ]
            }]
        });
        if (method == "tuning.preview" && HoldNextPreview)
        {
            HoldNextPreview = false;
            heldPreviewSnapshot = snapshot;
            heldPreview = new();
            return heldPreview.Task;
        }
        return Task.FromResult(snapshot);
    }
}

namespace AIFriendsControlCenter
{
    internal sealed class ControlCenterClient(Func<string, object?, CancellationToken, Task<JsonElement>> request)
    {
        public Task<JsonElement> RequestAsync(string method, object? parameters, CancellationToken token) => request(method, parameters, token);
    }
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
