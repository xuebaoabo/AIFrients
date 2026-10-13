using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using AIFriendsPackageStudio.Core;
using Microsoft.Win32;

namespace AIFriendsPackageStudio;

/// <summary>按选择、版本、内容、确认和领取五个步骤引导制作安装包。</summary>
public partial class MainWindow : Window
{
    private readonly ProjectService _projects = new();
    private readonly PreflightService _preflight = new();
    private readonly PackagingService _packaging = new();
    private readonly PayloadDiscoveryService _payloadDiscovery = new();
    private readonly SettingsStore _settings = new();
    private readonly DispatcherTimer _elapsedTimer;
    private readonly Stopwatch _elapsed = new();
    private readonly bool _selfTest;
    private CancellationTokenSource? _cancellation;
    private bool _initializing = true;
    private bool _busy;
    private bool _closeAfterCancel;
    private int _operation;
    private string? _lastResolvedProject;
    private string? _artifactDirectory;
    private string? _completeLogPath;
    private string? _lastSourceVersion;
    private int _missingPayloadInputCount;
    private bool _hasPreparedPayload;
    private bool _packageCompleted;
    private WizardStep _wizardStep;
    private WizardStep _recoveryStep = WizardStep.Confirm;

    /// <summary>加载发布配置并发现可用语音来源；自检模式不保存配置或启动构建。</summary>
    public MainWindow(string? projectPath = null, bool selfTest = false)
    {
        _selfTest = selfTest;
        InitializeComponent();
        _elapsedTimer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1) };
        _elapsedTimer.Tick += (_, _) => UpdateElapsed();

        PackageSettings settings = new();
        string? loadWarning = null;
        if (!selfTest)
        {
            try { settings = _settings.Load(); }
            catch (Exception exception) { loadWarning = $"上次的设置未能读取：{exception.Message}"; }
        }
        settings.ProjectRoot = projectPath ?? settings.ProjectRoot;
        if (string.IsNullOrWhiteSpace(settings.ProjectRoot))
        {
            settings.ProjectRoot = _projects.FindProjectRoot(Environment.CurrentDirectory)
                ?? _projects.FindProjectRoot(AppContext.BaseDirectory)
                ?? string.Empty;
        }
        ApplySettings(settings);
        _initializing = false;
        ResolveProject(refreshVersion: true, replaceOutput: false);
        DiscoverPayloadInputs(writeLog: false);
        RefreshPackageKind();
        UpdateButtons();
        SetWizardStep(WizardStep.Delivery);
        AppendLog("欢迎使用 AI Friends 打包工坊。按步骤选择交付、设置版本、准备内容，确认后即可生成。");
        if (loadWarning is not null) AppendLog(loadWarning);
    }

    private void ApplySettings(PackageSettings settings)
    {
        ProjectPathBox.Text = settings.ProjectRoot;
        VersionBox.Text = settings.ProductVersion;
        OutputPathBox.Text = settings.OutputDirectory;
        PythonPathBox.Text = settings.PythonRoot;
        PackagesPathBox.Text = settings.SitePackages;
        BenchmarkPathBox.Text = settings.BenchmarkDirectory;
        VoicePathBox.Text = settings.VoiceWav;
        BenchmarkLicenseBox.Text = settings.BenchmarkLicensePath;
        VoiceLicenseBox.Text = settings.VoiceLicensePath;
        BaselinePathBox.Text = settings.BaseManifestPath;
        UpdateOption.IsChecked = settings.PackageKind == PackageKind.IncrementalUpdate;
        InstallerOption.IsChecked = settings.PackageKind != PackageKind.IncrementalUpdate;
    }

    private PackageSettings ReadSettings() => new()
    {
        ProjectRoot = ProjectPathBox.Text.Trim(),
        ProductVersion = VersionBox.Text.Trim(),
        OutputDirectory = OutputPathBox.Text.Trim(),
        PackageKind = UpdateOption.IsChecked == true ? PackageKind.IncrementalUpdate : PackageKind.FullInstaller,
        BaseManifestPath = BaselinePathBox.Text.Trim(),
        PythonRoot = PythonPathBox.Text.Trim(),
        SitePackages = PackagesPathBox.Text.Trim(),
        BenchmarkDirectory = BenchmarkPathBox.Text.Trim(),
        VoiceWav = VoicePathBox.Text.Trim(),
        BenchmarkLicensePath = BenchmarkLicenseBox.Text.Trim(),
        VoiceLicensePath = VoiceLicenseBox.Text.Trim()
    };

    private void OnConfigurationChanged(object sender, TextChangedEventArgs e)
    {
        if (_initializing || _busy) return;
        InvalidateChecks();
        WizardIssue.Visibility = Visibility.Collapsed;
        UpdatePayloadHint(ReadSettings());
        UpdateButtons();
    }

    private void OnProjectPathLostFocus(object sender, KeyboardFocusChangedEventArgs e)
    {
        if (!_initializing && !_busy) ResolveProject(refreshVersion: true, replaceOutput: false);
    }

    private void ResolveProject(bool refreshVersion, bool replaceOutput)
    {
        string selected = ProjectPathBox.Text.Trim();
        if (string.IsNullOrWhiteSpace(selected))
        {
            _lastSourceVersion = null;
            SourceVersionBadge.Text = "未选择项目";
            SelectedProjectLabel.Text = "先选择要制作安装包的 AI Friends 项目";
            ProjectHint.Text = "请选择包含 CMakeLists.txt 的 AI Friends 源代码目录。";
            return;
        }

        try
        {
            string root = _projects.FindProjectRoot(selected)
                ?? throw new InvalidOperationException("此目录中未找到 AI Friends 项目，请选择源代码根目录。");
            string version = _projects.ReadVersion(root);
            bool changed = !string.Equals(root, _lastResolvedProject, StringComparison.OrdinalIgnoreCase);
            bool useDefaultOutput = replaceOutput || string.IsNullOrWhiteSpace(OutputPathBox.Text)
                || (_lastResolvedProject is not null && string.Equals(OutputPathBox.Text.Trim(),
                    Path.Combine(_lastResolvedProject, "build", "installer"), StringComparison.OrdinalIgnoreCase));
            _initializing = true;
            ProjectPathBox.Text = root;
            if (refreshVersion && (changed || string.IsNullOrWhiteSpace(VersionBox.Text))) VersionBox.Text = version;
            if (useDefaultOutput) OutputPathBox.Text = Path.Combine(root, "build", "installer");
            _lastResolvedProject = root;
            _lastSourceVersion = version;
            SourceVersionBadge.Text = $"源码 v{version}";
            ProjectHint.Text = "项目已识别。安装器、应用和控制中心使用同一产品版本。";
            SelectedProjectLabel.Text = "已找到 AI Friends 项目";
            ProjectHint.Foreground = (Brush)FindResource("MutedBrush");
            if (changed) DiscoverPayloadInputs(writeLog: false);
        }
        catch (Exception exception)
        {
            _lastSourceVersion = null;
            SourceVersionBadge.Text = "项目待确认";
            ProjectHint.Text = exception.Message;
            SelectedProjectLabel.Text = "先选择要制作安装包的 AI Friends 项目";
            ProjectHint.Foreground = Brushes.Sienna;
        }
        finally
        {
            _initializing = false;
            UpdateButtons();
        }
    }

    private void OnPackageKindChanged(object sender, RoutedEventArgs e)
    {
        if (_initializing) return;
        RefreshPackageKind();
        InvalidateChecks();
        UpdateButtons();
    }

    private void InvalidateChecks()
    {
        _packageCompleted = false;
        ChecksList.ItemsSource = null;
        CheckSummary.Text = "配置有变化 · 请重新检查";
        CheckEmptyHint.Text = "配置已更新。重新检查后，这里会显示当前配置的依赖状态与准备方法。";
        CheckEmptyHint.Visibility = Visibility.Visible;
        ResultCard.Visibility = Visibility.Collapsed;
        StageTitle.Text = "配置已更新";
        StageDescription.Text = "生成前会重新检查本次选择。";
        TaskStateBadge.Text = "待检查";
        TaskProgress.Value = 0;
        ProgressLabel.Text = "等待重新检查";
    }

    private void RefreshPackageKind()
    {
        BaselinePanel.Visibility = UpdateOption.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        RefreshBaselineHint();
    }

    private void OnBaselineChanged(object sender, TextChangedEventArgs e)
    {
        if (_initializing || _busy) return;
        RefreshBaselineHint();
        OnConfigurationChanged(sender, e);
    }

    private void RefreshBaselineHint()
    {
        string path = BaselinePathBox.Text.Trim();
        if (string.IsNullOrWhiteSpace(path))
        {
            BaselineHint.Text = "选择上次打包生成的 .aifrelease 清单。更新包包含新增、变化文件和删除记录，使用者须已安装对应基线版本。";
            BaselineHint.Foreground = (Brush)FindResource("MutedBrush");
            return;
        }
        try
        {
            string version = _projects.ReadBaseVersion(path);
            BaselineHint.Text = $"基线版本 v{version} · 更新时将核对已安装版本与基线。请保留本次生成的新发布清单。";
            BaselineHint.Foreground = (Brush)FindResource("AccentBrush");
        }
        catch (Exception exception)
        {
            BaselineHint.Text = exception.Message;
            BaselineHint.Foreground = Brushes.Sienna;
        }
    }

    private void OnDiscoverPayload(object sender, RoutedEventArgs e)
    {
        if (_busy) return;
        ResolveProject(refreshVersion: false, replaceOutput: false);
        DiscoverPayloadInputs(writeLog: true);
        InvalidateChecks();
        UpdateButtons();
        SaveSettings(ReadSettings());
    }

    private void OnShowPayload(object sender, RoutedEventArgs e)
    {
        if (_busy) return;
        SetWizardStep(WizardStep.Content);
        PayloadExpander.IsExpanded = true;
        PayloadExpander.BringIntoView();
    }

    private void DiscoverPayloadInputs(bool writeLog)
    {
        PackageSettings current = ReadSettings();
        PackageSettings discovered = _payloadDiscovery.Discover(current);
        bool wasInitializing = _initializing;
        _initializing = true;
        try
        {
            PythonPathBox.Text = discovered.PythonRoot;
            PackagesPathBox.Text = discovered.SitePackages;
            BenchmarkPathBox.Text = discovered.BenchmarkDirectory;
            VoicePathBox.Text = discovered.VoiceWav;
            BenchmarkLicenseBox.Text = discovered.BenchmarkLicensePath;
            VoiceLicenseBox.Text = discovered.VoiceLicensePath;
        }
        finally { _initializing = wasInitializing; }
        UpdatePayloadHint(discovered);
        if (writeLog) AppendLog(PayloadHint.Text);
    }

    private void UpdatePayloadHint(PackageSettings settings)
    {
        bool hasPreparedPayload = false;
        if (!string.IsNullOrWhiteSpace(settings.ProjectRoot))
        {
            try { PreflightService.ValidatePreparedPayload(settings.ProjectRoot); hasPreparedPayload = true; }
            catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException or System.Text.Json.JsonException or InvalidOperationException or KeyNotFoundException or FormatException or ArgumentException)
            {
                // An incomplete payload is displayed as needing preparation; the preflight
                // report supplies its precise error when the user starts the task.
            }
        }
        _hasPreparedPayload = hasPreparedPayload;
        SourceMaterialsPanel.Visibility = hasPreparedPayload ? Visibility.Collapsed : Visibility.Visible;
        if (hasPreparedPayload)
        {
            _missingPayloadInputCount = 0;
            PayloadSummary.Text = "声音内容已准备好";
            PayloadStatusButton.Content = "语音载荷已就绪 · 查看来源";
            PayloadHint.Text = "本次会沿用已准备的声音内容，可以直接进入下一步。只有声音依赖变化时才需要重新准备。";
            return;
        }
        IReadOnlyList<string> missingInputs = PayloadDiscoveryService.DescribeMissingInputs(settings);
        _missingPayloadInputCount = missingInputs.Count;
        PayloadSummary.Text = missingInputs.Count == 0 ? "声音来源已齐全" : $"还需要补齐 {missingInputs.Count} 项内容";
        PayloadStatusButton.Content = missingInputs.Count == 0 ? "语音来源已填写 · 查看来源" : $"首次准备还差 {missingInputs.Count} 项 · 点击填写";
        PayloadHint.Text = missingInputs.Count == 0
            ? "已有内容已自动识别。确认生成后，我们会准备声音文件，再继续制作安装包。"
            : "已自动识别本机已有内容。还需提供：" + string.Join("、", missingInputs) + "。补齐后进入下一步。";
    }

    private void RefreshArtifactPreview()
    {
        string version = VersionBox.Text.Trim();
        if (_projects.ValidateVersion(version) is not null)
        {
            ArtifactPreview.Text = "填写有效的产品版本后显示文件名";
            ManifestPreview.Text = "";
            return;
        }
        string fileName = $"AIFriendsNext-Setup-{version}.exe";
        if (UpdateOption.IsChecked == true)
        {
            try { fileName = $"AIFriendsNext-Update-{_projects.ReadBaseVersion(BaselinePathBox.Text.Trim())}-to-{version}.exe"; }
            catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException)
            {
                ArtifactPreview.Text = "选择上一版本的发布清单后显示更新包文件名";
                ManifestPreview.Text = $"AIFriendsNext-Release-{version}.aifrelease";
                return;
            }
        }
        ArtifactPreview.Text = fileName;
        ManifestPreview.Text = $"AIFriendsNext-Release-{version}.aifrelease";
    }

    private void OnNextVersion(object sender, RoutedEventArgs e)
    {
        if (_busy) return;
        try
        {
            string current = VersionBox.Text.Trim();
            if (_lastSourceVersion is not null && Version.Parse(_lastSourceVersion) > Version.Parse(current)) current = _lastSourceVersion;
            if (UpdateOption.IsChecked == true && !string.IsNullOrWhiteSpace(BaselinePathBox.Text))
            {
                string baseline = _projects.ReadBaseVersion(BaselinePathBox.Text.Trim());
                if (Version.Parse(baseline) > Version.Parse(current)) current = baseline;
            }
            VersionBox.Text = _projects.GetNextVersion(current);
        }
        catch (Exception exception) { AppendLog("版本号未能递增：" + exception.Message); }
    }

    private void UpdateButtons()
    {
        if (_initializing) return;
        bool hasProject = !string.IsNullOrWhiteSpace(ProjectPathBox.Text);
        string? issue = GetBuildInputIssue();
        CheckButton.IsEnabled = !_busy;
        PrepareButton.IsEnabled = !_busy && hasProject;
        BuildButton.IsEnabled = !_busy && issue is null;
        BuildButton.Content = UpdateOption.IsChecked == true ? "确认生成更新包" : "确认生成安装包";
        BuildButton.Visibility = _wizardStep == WizardStep.Confirm && !_busy ? Visibility.Visible : Visibility.Collapsed;
        NextVersionButton.IsEnabled = !_busy && _projects.ValidateVersion(VersionBox.Text.Trim()) is null;
        RefreshArtifactPreview();
        RefreshReview();
        WizardBackButton.Visibility = _wizardStep == WizardStep.Delivery || (_wizardStep == WizardStep.Result && !_packageCompleted) ? Visibility.Collapsed : Visibility.Visible;
        WizardBackButton.IsEnabled = !_busy;
        WizardBackButton.Content = _wizardStep == WizardStep.Result ? "再制作一份" : "上一步";
        WizardNextButton.Visibility = _wizardStep == WizardStep.Confirm || _busy ? Visibility.Collapsed : Visibility.Visible;
        WizardNextButton.IsEnabled = !_busy;
        WizardNextButton.Content = _wizardStep switch
        {
            WizardStep.Delivery => "下一步：设置版本",
            WizardStep.Version => "下一步：准备内容",
            WizardStep.Content => "下一步：确认生成",
            WizardStep.Result when _packageCompleted => "打开安装包位置",
            WizardStep.Result => "返回并调整",
            _ => "下一步"
        };
        CancelButton.Visibility = _busy ? Visibility.Visible : Visibility.Collapsed;
        CancelButton.IsEnabled = _busy && _cancellation?.IsCancellationRequested != true;
        ConfigurationPanel.IsEnabled = !_busy;
        PayloadPanel.IsEnabled = !_busy;
        if (_busy)
        {
            ActionHint.Text = _cancellation?.IsCancellationRequested == true ? "正在停止，请稍候…" : "正在处理本次选择，请稍候。";
            ActionSubHint.Text = "完成后会显示可以交付的文件。";
            return;
        }
        ActionHint.Text = _wizardStep switch
        {
            WizardStep.Delivery => "先选择这次要交付的文件。",
            WizardStep.Version => "设置新版本和保存位置。",
            WizardStep.Content => _missingPayloadInputCount > 0 ? "补齐本页提示的内容后继续。" : "内容已就绪，可以继续。",
            WizardStep.Confirm => "确认后开始制作。",
            WizardStep.Result when _packageCompleted => "安装包已完成，可以交付给使用者。",
            _ => "可以返回修改，然后重新生成。"
        };
        ActionSubHint.Text = _wizardStep == WizardStep.Confirm ? "会自动完成准备、编译、检查和打包。" : "每一步只需要处理当前页面的内容。";
    }

    #region 制作向导

    private void SetWizardStep(WizardStep step)
    {
        _wizardStep = step;
        FrameworkElement[] pageArray = [PageDelivery, PageVersion, PageContent, PageBuild, PageResult];
        TextBlock[] labelArray = [StepDeliveryLabel, StepVersionLabel, StepContentLabel, StepBuildLabel, StepResultLabel];
        string[] titleArray = ["选择交付", "设置版本", "准备内容", "确认生成", "领取安装包"];
        for (int index = 0; index < pageArray.Length; index++)
        {
            pageArray[index].Visibility = index == (int)step ? Visibility.Visible : Visibility.Collapsed;
            labelArray[index].Text = (index < (int)step ? "✓" : (index + 1).ToString()) + "  " + titleArray[index];
            labelArray[index].Foreground = (Brush)FindResource(index <= (int)step ? "AccentBrush" : "MutedBrush");
            labelArray[index].FontWeight = index == (int)step ? FontWeights.SemiBold : FontWeights.Normal;
        }
        (WizardStepTitle.Text, WizardStepDescription.Text) = step switch
        {
            WizardStep.Delivery => ("这次想交付什么？", "选择首次安装用的完整包，或已安装用户使用的更新包。"),
            WizardStep.Version => ("设置这次发布的版本", "确认版本编号，并选择安装包保存的位置。"),
            WizardStep.Content => ("准备要带上的内容", "已有内容会自动识别，只需补齐本页提示的材料。"),
            WizardStep.Confirm => ("确认后就可以生成了", "核对本次选择。点击确认后，剩下的步骤会自动完成。"),
            _ => ("领取本次安装包", "制作进度和最终交付文件会显示在这里。")
        };
        WizardIssue.Visibility = Visibility.Collapsed;
        WorkspaceScroll.ScrollToTop();
        UpdateButtons();
    }

    private void OnWizardBack(object sender, RoutedEventArgs e)
    {
        if (_busy || _wizardStep == WizardStep.Delivery) return;
        if (_wizardStep == WizardStep.Result)
        {
            _packageCompleted = false;
            SetWizardStep(WizardStep.Delivery);
            return;
        }
        SetWizardStep((WizardStep)((int)_wizardStep - 1));
    }

    private void OnWizardNext(object sender, RoutedEventArgs e)
    {
        if (_busy) return;
        if (_wizardStep == WizardStep.Result)
        {
            if (_packageCompleted)
            {
                OnOpenOutput(sender, e);
                return;
            }
            _packageCompleted = false;
            SetWizardStep(_recoveryStep);
            return;
        }
        if (_wizardStep == WizardStep.Confirm) return;
        if (_wizardStep == WizardStep.Delivery) ResolveProject(refreshVersion: false, replaceOutput: false);
        if (_wizardStep == WizardStep.Content) DiscoverPayloadInputs(writeLog: false);
        string? issue = GetWizardStepIssue(_wizardStep);
        if (issue is not null)
        {
            ShowWizardIssue(issue);
            if (_wizardStep == WizardStep.Delivery && _lastSourceVersion is null) ProjectOptionsExpander.IsExpanded = true;
            if (_wizardStep == WizardStep.Content && PayloadDiscoveryService.DescribeMissingInputs(ReadSettings()).Any(name => name is not "算法许可/来源文件" and not "参考音频与文本许可/来源文件"))
                PayloadExpander.IsExpanded = true;
            return;
        }
        SetWizardStep((WizardStep)((int)_wizardStep + 1));
    }

    private string? GetWizardStepIssue(WizardStep step)
    {
        try
        {
            if (step == WizardStep.Delivery)
            {
                if (_lastSourceVersion is null || _projects.FindProjectRoot(ProjectPathBox.Text.Trim()) is null)
                    return "请选择包含 AI Friends 源代码的项目目录。";
                if (UpdateOption.IsChecked == true)
                {
                    if (string.IsNullOrWhiteSpace(BaselinePathBox.Text)) return "请先选择上一次发布保存的清单文件。";
                    _ = _projects.ReadBaseVersion(BaselinePathBox.Text.Trim());
                }
            }
            if (step == WizardStep.Version)
            {
                if (_projects.ValidateVersion(VersionBox.Text.Trim()) is { } error) return error;
                if (string.IsNullOrWhiteSpace(OutputPathBox.Text) || !Path.IsPathFullyQualified(OutputPathBox.Text.Trim()))
                    return "请选择一个完整的安装包保存位置。";
                if (UpdateOption.IsChecked == true && Version.Parse(VersionBox.Text.Trim()) <= Version.Parse(_projects.ReadBaseVersion(BaselinePathBox.Text.Trim())))
                    return "更新包的版本需要高于上一次发布的版本，可以点击“使用下一个版本”。";
            }
            if (step == WizardStep.Content && !_hasPreparedPayload)
            {
                IReadOnlyList<string> missingInputs = PayloadDiscoveryService.DescribeMissingInputs(ReadSettings());
                if (missingInputs.Count > 0) return "还需要提供：" + string.Join("、", missingInputs) + "。已有选择会保留，补齐后再继续。";
            }
            return null;
        }
        catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException)
        {
            return exception.Message;
        }
    }

    private void ShowWizardIssue(string message)
    {
        WizardIssue.Text = message;
        WizardIssue.Visibility = Visibility.Visible;
    }

    private void RefreshReview()
    {
        ReviewPackageLabel.Text = UpdateOption.IsChecked == true ? "更新包 · 面向已安装上一版本的用户" : "完整安装包 · 用于首次安装和修复";
        ReviewVersionLabel.Text = "v" + VersionBox.Text.Trim();
        ReviewOutputLabel.Text = OutputPathBox.Text.Trim();
        ReviewContentLabel.Text = _hasPreparedPayload ? "沿用已准备的声音与角色内容" : "生成时自动准备声音内容，并加入角色资源";
    }

    private enum WizardStep { Delivery, Version, Content, Confirm, Result }

    #endregion

    private string? GetBuildInputIssue()
    {
        if (string.IsNullOrWhiteSpace(ProjectPathBox.Text)) return "请先选择 AI Friends 项目目录。";
        string? versionError = _projects.ValidateVersion(VersionBox.Text.Trim());
        if (versionError is not null) return versionError;
        if (string.IsNullOrWhiteSpace(OutputPathBox.Text)) return "请选择安装包的输出目录。";
        if (UpdateOption.IsChecked == true && string.IsNullOrWhiteSpace(BaselinePathBox.Text)) return "增量更新需要上一版本的 .aifrelease 发布清单。";
        return null;
    }

    private async void OnCheckEnvironment(object sender, RoutedEventArgs e)
    {
        if (_busy) return;
        ResolveProject(refreshVersion: true, replaceOutput: false);
        PackageSettings settings = ReadSettings();
        await RunOperationAsync("正在检查环境", "确认工具链、项目文件和本次发布需要的资源。", async token =>
        {
            PreflightReport report = await _preflight.CheckAsync(settings, preparingPayload: false, token);
            ShowChecks(report);
            FinishStatus(report.CanProceed ? "环境已就绪" : "还需要准备一些依赖",
                report.CanProceed ? "可以开始构建本次发布包。" : DescribeFirstCheckError(report),
                report.CanProceed ? "检查通过" : "需要处理", report.CanProceed);
        });
    }

    private async void OnPreparePayload(object sender, RoutedEventArgs e)
    {
        if (_busy) return;
        PayloadExpander.IsExpanded = true;
        ResolveProject(refreshVersion: true, replaceOutput: false);
        DiscoverPayloadInputs(writeLog: false);
        SourceMaterialsPanel.Visibility = Visibility.Visible;
        PackageSettings settings = ReadSettings();
        await RunOperationAsync("正在检查语音依赖源", "确认 Python、语音算法、参考音频与许可证。", async token =>
        {
            PreflightReport report = await _preflight.CheckAsync(settings, preparingPayload: true, token);
            ShowChecks(report, preparingPayload: true);
            if (!report.CanProceed)
            {
                FinishStatus("语音依赖尚未准备完整", DescribeFirstCheckError(report, preparingPayload: true), "需要处理", false);
                return;
            }
            SaveSettings(settings);
            BuildResult result = await _packaging.PreparePayloadAsync(settings, MakeProgressCallback(), token);
            RecordLogPath(result.LogPath);
            PreflightReport buildReport = await _preflight.CheckAsync(settings, preparingPayload: false, token);
            ShowChecks(buildReport);
            FinishStatus("语音载荷准备完成", buildReport.CanProceed
                ? "语音载荷与构建环境已通过检查，可以开始打包。"
                : "语音载荷已准备好。" + DescribeFirstCheckError(buildReport),
                buildReport.CanProceed ? "环境就绪" : "仍需处理", buildReport.CanProceed);
            AppendLog("语音依赖准备成功。再次发布时，依赖未变化就无需重复准备。");
        });
    }

    private async void OnBuildPackage(object sender, RoutedEventArgs e)
    {
        if (_busy || _selfTest || _wizardStep != WizardStep.Confirm) return;
        ResolveProject(refreshVersion: true, replaceOutput: false);
        DiscoverPayloadInputs(writeLog: false);
        if (GetBuildInputIssue() is { } inputIssue) { ShowWizardIssue(inputIssue); UpdateButtons(); return; }
        PackageSettings settings = ReadSettings();
        _recoveryStep = WizardStep.Confirm;
        _packageCompleted = false;
        SetWizardStep(WizardStep.Result);
        await RunOperationAsync("正在准备本次安装包", "我们会检查本次选择，然后自动完成准备、制作和校验。首次制作可能需要更久。", async token =>
        {
            SaveSettings(settings);
            int operation = _operation;
            void ShowWorkflowChecks(PreflightReport report, bool preparingPayload)
            {
                Dispatcher.BeginInvoke(DispatcherPriority.Normal, new Action(() =>
                {
                    if (!_busy || operation != _operation) return;
                    ShowChecks(report, preparingPayload);
                    if (preparingPayload && !report.CanProceed) PayloadExpander.IsExpanded = true;
                }));
            }
            BuildResult result = await _packaging.BuildWithPreparationAsync(settings, MakeProgressCallback(), ShowWorkflowChecks, token);
            RecordLogPath(result.LogPath);
            ShowResult(result);
            string title = settings.PackageKind == PackageKind.IncrementalUpdate ? "增量更新包已就绪" : "安装包已就绪";
            FinishStatus(title, "构建与包体校验已完成。请保留交付文件和发布清单。", "打包成功", true);
            ResolveProject(refreshVersion: false, replaceOutput: false);
        });
    }

    private async Task RunOperationAsync(string title, string description, Func<CancellationToken, Task> action)
    {
        if (_busy || _selfTest) return;
        _busy = true;
        _operation++;
        _cancellation = new CancellationTokenSource();
        ResultCard.Visibility = Visibility.Collapsed;
        _artifactDirectory = null;
        _completeLogPath = null;
        LogHint.Text = "执行期间可以随时复制或保存日志。";
        LogBox.Clear();
        StageTitle.Text = title;
        StageDescription.Text = description;
        TaskStateBadge.Text = "进行中";
        TaskProgress.Value = 0;
        TaskProgress.IsIndeterminate = true;
        ProgressLabel.Text = "正在执行 · 进度由构建工具报告";
        _elapsed.Restart();
        _elapsedTimer.Start();
        UpdateElapsed();
        UpdateButtons();
        AppendLog(title);
        try
        {
            await action(_cancellation.Token);
        }
        catch (OperationCanceledException)
        {
            FinishStatus("任务已取消", "本次任务已停止。可以调整配置后重新开始。", "已取消", false);
            AppendLog("任务已取消。");
            RefreshSourceBadge();
        }
        catch (Exception exception)
        {
            string message = _wizardStep == WizardStep.Result
                ? "暂时未能完成制作。点击“返回并调整”处理需要补齐的内容，具体原因可查看下方详情。"
                : exception.Message;
            FinishStatus("这次任务未能完成", message, "需要处理", false);
            AppendLog($"错误：{exception.Message}");
            RefreshSourceBadge();
        }
        finally
        {
            _busy = false;
            _elapsed.Stop();
            _elapsedTimer.Stop();
            UpdateElapsed();
            TaskProgress.IsIndeterminate = false;
            _cancellation.Dispose();
            _cancellation = null;
            UpdateButtons();
            if (_closeAfterCancel) Close();
        }
    }

    private Action<BuildEvent> MakeProgressCallback()
    {
        int operation = _operation;
        return buildEvent => Dispatcher.BeginInvoke(DispatcherPriority.Normal, new Action(() =>
        {
            if (!_busy || operation != _operation) return;
            if (!string.IsNullOrWhiteSpace(buildEvent.Message)) AppendLog(buildEvent.Message);
            bool stageEvent = !string.IsNullOrWhiteSpace(buildEvent.Stage) && buildEvent.Stage != "output";
            if (stageEvent)
            {
                if (buildEvent.Stage is "build" or "configure" or "packaging") _recoveryStep = WizardStep.Confirm;
                (string title, string description) = DescribeStage(buildEvent.Stage);
                StageTitle.Text = title;
                StageDescription.Text = description;
            }
            if (buildEvent.IsError)
            {
                StageDescription.Text = "构建工具报告了错误，详细信息请查看日志。";
                LogExpander.IsExpanded = true;
            }
            if (buildEvent.Progress is double progress)
            {
                TaskProgress.IsIndeterminate = false;
                TaskProgress.Value = Math.Clamp(progress, 0, 100);
                ProgressLabel.Text = $"当前阶段 {TaskProgress.Value:0}%";
            }
            else if (stageEvent)
            {
                TaskProgress.IsIndeterminate = true;
                ProgressLabel.Text = "正在执行 · 暂无可用的百分比进度";
            }
        }));
    }

    private void ShowChecks(PreflightReport report, bool preparingPayload = false)
    {
        PreflightCheck? firstError = report.Checks.FirstOrDefault(check => check.Severity == CheckSeverity.Error);
        if (firstError is not null)
        {
            _recoveryStep = preparingPayload ? WizardStep.Content : firstError.Name switch
            {
                "项目目录" or "增量基线" => WizardStep.Delivery,
                "发布版本" or "输出目录" => WizardStep.Version,
                "已准备的语音载荷" => WizardStep.Content,
                _ => WizardStep.Confirm
            };
            if (_wizardStep != WizardStep.Result) ShowWizardIssue(DescribeFirstCheckError(report, preparingPayload));
        }
        // Keep actionable items first, even when the full report extends below the viewport.
        ChecksList.ItemsSource = report.Checks.OrderByDescending(check => check.Severity == CheckSeverity.Error)
            .ThenByDescending(check => check.Severity == CheckSeverity.Warning)
            .Select(check => new CheckRow(check)).ToList();
        CheckEmptyHint.Visibility = report.Checks.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        int errors = report.Checks.Count(check => check.Severity == CheckSeverity.Error);
        int warnings = report.Checks.Count(check => check.Severity == CheckSeverity.Warning);
        CheckSummary.Text = errors > 0 ? $"{errors} 项需要处理" : warnings > 0 ? $"已通过 · {warnings} 项提示" : "全部通过";
        ChecksExpander.IsExpanded = errors > 0;
        if (report.Checks.Any(check => check.Name == "已准备的语音载荷" && check.Severity == CheckSeverity.Error))
            PayloadExpander.IsExpanded = true;
        if (preparingPayload && firstError is not null) SourceMaterialsPanel.Visibility = Visibility.Visible;
        foreach (PreflightCheck check in report.Checks)
            AppendLog($"[{(check.Severity == CheckSeverity.Success ? "通过" : check.Severity == CheckSeverity.Warning ? "提示" : "缺失")}] {check.Name}：{check.Message}");
    }

    private static string DescribeFirstCheckError(PreflightReport report, bool preparingPayload = false)
    {
        PreflightCheck? error = report.Checks.FirstOrDefault(check => check.Severity == CheckSeverity.Error);
        if (error is null) return "请检查环境列表中的提示后重试。";
        if (error.Name == "已准备的语音载荷")
            return "首次制作需要准备声音内容。返回“准备内容”补齐提示的材料，再继续生成。";
        if (preparingPayload)
            return $"首个待处理项：{error.Name}。语音准备表单已展开，请补齐对应路径；详细原因可查看环境检查与日志。";
        return $"首个待处理项：{error.Name}。请根据环境检查或日志中的说明补齐，再点击“检查环境”。";
    }

    private void FinishStatus(string title, string description, string badge, bool success)
    {
        StageTitle.Text = title;
        StageDescription.Text = description;
        TaskStateBadge.Text = badge;
        TaskProgress.IsIndeterminate = false;
        TaskProgress.Value = success ? 100 : 0;
        ProgressLabel.Text = success ? "已完成" : "已停止";
        if (_wizardStep != WizardStep.Result) ShowWizardIssue(description);
        if (badge == "需要处理") LogExpander.IsExpanded = true;
    }

    private static (string Title, string Description) DescribeStage(string stage) => stage.ToLowerInvariant() switch
    {
        "preflight" => ("正在检查本次选择", "确认所需内容和保存位置，确保可以继续制作。"),
        "version" => ("正在确认发布版本", "让应用和安装包使用相同的版本编号。"),
        "baseline" => ("正在读取上一版本", "对比基线清单，确定本次新增、变化和删除的文件。"),
        "prepare" => ("正在准备声音内容", "整理声音所需文件，完成后会自动继续制作安装包。"),
        "configure" => ("正在准备制作", "根据本次选择准备应用和安装包。"),
        "build" => ("正在制作新版本", "生成应用和安装程序。首次制作可能需要更久。"),
        "tests" => ("正在运行测试", "验证核心功能与安装包逻辑，确保这次交付可靠。"),
        "staging" => ("正在收集发布文件", "整理程序、角色资源和语音载荷。"),
        "validation" => ("正在校验发布内容", "核对文件结构、依赖和包体完整性。"),
        "packaging" => ("正在制作交付文件", "压缩并生成安装包，增量模式会对比上一版本清单。"),
        "python" => ("正在准备 Python 环境", "复制并检查语音运行需要的 Python 与依赖。"),
        "algorithms" => ("正在准备语音算法", "整理算法文件和相应许可证。"),
        "voice" => ("正在准备参考音频", "整理参考音频和相应许可证。"),
        "hashing" => ("正在核对声音文件", "记录并检查声音内容的完整性。"),
        "verify" => ("正在检查交付文件", "核对版本和文件完整性。"),
        "export" => ("正在导出交付文件", "将安装包和发布清单保存到指定输出目录。"),
        "cancelled" => ("正在取消任务", "构建进程正在停止，请等待收尾完成。"),
        "failed" => ("任务遇到问题", "请根据日志检查具体原因，修正后可重新打包。"),
        "complete" => ("当前步骤已完成", "正在完成本次制作的后续步骤。"),
        _ => (stage, "构建工具正在执行，详细输出请查看实时日志。")
    };

    private void ShowResult(BuildResult result)
    {
        if (string.IsNullOrWhiteSpace(result.ArtifactPath) || !File.Exists(result.ArtifactPath))
            throw new InvalidOperationException("构建结束后未找到交付文件，请查看日志中的输出路径。");
        FileInfo artifact = new(result.ArtifactPath);
        _artifactDirectory = artifact.DirectoryName;
        ResultName.Text = artifact.Name;
        ResultPath.Text = artifact.FullName;
        ResultHash.Text = result.Sha256 ?? "构建结果未返回校验值，请查看发布记录。";
        string size = artifact.Length >= 1024L * 1024 * 1024
            ? $"{artifact.Length / (1024d * 1024 * 1024):0.00} GiB"
            : $"{artifact.Length / (1024d * 1024):0.00} MiB";
        string version = result.PackageKind == PackageKind.IncrementalUpdate
            ? $"v{result.BaseVersion} → v{result.Version}"
            : $"v{result.Version}";
        ResultDetails.Text = $"{version}  ·  {size}  ·  {artifact.Length:N0} 字节";
        ResultManifest.Text = !string.IsNullOrWhiteSpace(result.ReleaseManifestPath)
            ? $"下次更新使用的发布清单：\n{result.ReleaseManifestPath}"
            : "请保留输出目录中的 .aifrelease 发布清单。";
        ResultCard.Visibility = Visibility.Visible;
        _packageCompleted = true;
        AppendLog($"交付文件：{artifact.FullName}");
        if (result.ReleaseManifestPath is not null) AppendLog($"发布清单：{result.ReleaseManifestPath}");
    }

    private void RefreshSourceBadge()
    {
        try
        {
            _lastSourceVersion = _projects.ReadVersion(ProjectPathBox.Text.Trim());
            SourceVersionBadge.Text = $"源码 v{_lastSourceVersion}";
        }
        catch { SourceVersionBadge.Text = "版本待检查"; }
    }

    private void RecordLogPath(string path)
    {
        _completeLogPath = path;
        LogHint.Text = $"完整日志：{path}";
    }

    private void SaveSettings(PackageSettings settings)
    {
        if (_selfTest) return;
        try { _settings.Save(settings); }
        catch (Exception exception) { AppendLog($"设置未能保存，本次任务仍可继续：{exception.Message}"); }
    }

    private void AppendLog(string message)
    {
        const int maximumVisibleLogCharacters = 500_000;
        if (LogBox.Text.Length > maximumVisibleLogCharacters)
        {
            int keepFrom = LogBox.Text.IndexOf('\n', LogBox.Text.Length - maximumVisibleLogCharacters / 2);
            LogBox.Text = "较早的日志已从界面隐藏，完整内容请查看任务日志文件。\n" + LogBox.Text[(keepFrom + 1)..];
        }
        LogBox.AppendText($"[{DateTime.Now:HH:mm:ss}] {message}{Environment.NewLine}");
        LogBox.ScrollToEnd();
    }

    private void UpdateElapsed()
    {
        TimeSpan value = _elapsed.Elapsed;
        ElapsedLabel.Text = value.TotalHours >= 1 ? value.ToString(@"hh\:mm\:ss") : value.ToString(@"mm\:ss");
    }

    private void OnCancelTask(object sender, RoutedEventArgs e)
    {
        _cancellation?.Cancel();
        UpdateButtons();
        StageDescription.Text = "正在停止构建进程并收尾，请稍候。";
    }

    private void OnBrowseProject(object sender, RoutedEventArgs e)
    {
        string? chosen = PickFolder("选择 AI Friends 源代码目录", ProjectPathBox.Text);
        if (chosen is null) return;
        ProjectPathBox.Text = chosen;
        ResolveProject(refreshVersion: true, replaceOutput: false);
    }

    private void OnBrowseOutput(object sender, RoutedEventArgs e)
    {
        string? chosen = PickFolder("选择安装包输出目录", OutputPathBox.Text);
        if (chosen is not null) OutputPathBox.Text = chosen;
    }

    private void OnBrowseBaseline(object sender, RoutedEventArgs e)
    {
        string? chosen = PickFile("选择上一版本的发布清单", "AI Friends 发布清单 (*.aifrelease)|*.aifrelease", BaselinePathBox.Text);
        if (chosen is not null) BaselinePathBox.Text = chosen;
    }

    private void OnBrowsePayload(object sender, RoutedEventArgs e)
    {
        if (sender is not Button button) return;
        (TextBox? target, bool directory, string title) = (button.Tag as string) switch
        {
            "Python" => (PythonPathBox, true, "选择 Python 运行环境目录"),
            "Packages" => (PackagesPathBox, true, "选择 site-packages 依赖目录"),
            "Benchmark" => (BenchmarkPathBox, true, "选择语音算法目录"),
            "Voice" => (VoicePathBox, false, "选择参考音频 WAV 文件"),
            "BenchmarkLicense" => (BenchmarkLicenseBox, false, "选择语音算法许可证文件"),
            "VoiceLicense" => (VoiceLicenseBox, false, "选择参考音频许可证文件"),
            _ => ((TextBox?)null, false, string.Empty)
        };
        if (target is null) return;
        string filter = (button.Tag as string) == "Voice" ? "WAV 音频 (*.wav)|*.wav|所有文件 (*.*)|*.*" : "所有文件 (*.*)|*.*";
        string? chosen = directory ? PickFolder(title, target.Text) : PickFile(title, filter, target.Text);
        if (chosen is not null) target.Text = chosen;
    }

    private string? PickFolder(string title, string current)
    {
        OpenFolderDialog dialog = new() { Title = title, Multiselect = false };
        if (Directory.Exists(current)) dialog.InitialDirectory = current;
        return dialog.ShowDialog(this) == true ? dialog.FolderName : null;
    }

    private string? PickFile(string title, string filter, string current)
    {
        OpenFileDialog dialog = new() { Title = title, Filter = filter, Multiselect = false, CheckFileExists = true };
        if (File.Exists(current)) dialog.InitialDirectory = Path.GetDirectoryName(current);
        else if (Directory.Exists(OutputPathBox.Text)) dialog.InitialDirectory = OutputPathBox.Text;
        return dialog.ShowDialog(this) == true ? dialog.FileName : null;
    }

    private void OnCopyLog(object sender, RoutedEventArgs e)
    {
        try { Clipboard.SetText(LogBox.Text); LogHint.Text = "已复制当前显示的日志。"; }
        catch (Exception exception) { LogHint.Text = $"复制失败：{exception.Message}"; }
    }

    private void OnSaveLog(object sender, RoutedEventArgs e)
    {
        SaveFileDialog dialog = new() { Title = "保存构建日志", FileName = $"AI-Friends-build-{DateTime.Now:yyyyMMdd-HHmmss}.log", Filter = "日志文件 (*.log)|*.log|文本文件 (*.txt)|*.txt" };
        if (dialog.ShowDialog(this) != true) return;
        try
        {
            if (_completeLogPath is not null && File.Exists(_completeLogPath))
            {
                if (!string.Equals(Path.GetFullPath(_completeLogPath), Path.GetFullPath(dialog.FileName), StringComparison.OrdinalIgnoreCase))
                    File.Copy(_completeLogPath, dialog.FileName, overwrite: true);
            }
            else File.WriteAllText(dialog.FileName, LogBox.Text, new UTF8Encoding(false));
            LogHint.Text = $"日志已保存：{dialog.FileName}";
        }
        catch (Exception exception) { LogHint.Text = $"保存失败：{exception.Message}"; }
    }

    private void OnOpenOutput(object sender, RoutedEventArgs e)
    {
        if (_selfTest) return;
        string directory = _artifactDirectory ?? OutputPathBox.Text.Trim();
        try
        {
            if (!Directory.Exists(directory)) throw new DirectoryNotFoundException("输出目录尚不存在。");
            Process.Start(new ProcessStartInfo { FileName = directory, UseShellExecute = true });
        }
        catch (Exception exception) { LogHint.Text = $"目录未能打开：{exception.Message}"; }
    }

    private void OnClosing(object? sender, CancelEventArgs e)
    {
        if (_busy)
        {
            e.Cancel = true;
            _closeAfterCancel = true;
            _cancellation?.Cancel();
            StageDescription.Text = "正在停止任务；收尾完成后，打包工坊会自动关闭。";
            UpdateButtons();
            return;
        }
        SaveSettings(ReadSettings());
        _elapsedTimer.Stop();
    }

    internal bool ValidateLayout(string? outputDirectory = null)
    {
        // Exercise real navigation and rendering without preparation, builds or saved settings.
        bool valid = ValidateWizardNavigation();
        SetWizardStep(WizardStep.Delivery);
        if (outputDirectory is not null)
        {
            Directory.CreateDirectory(outputDirectory);
            CapturePreview(Path.Combine(outputDirectory, "package-studio-ready.png"));
            File.WriteAllText(Path.Combine(outputDirectory, "ui-state.json"), System.Text.Json.JsonSerializer.Serialize(new
            {
                project = ProjectPathBox.Text, version = VersionBox.Text, output = OutputPathBox.Text,
                python = PythonPathBox.Text, packages = PackagesPathBox.Text, algorithms = BenchmarkPathBox.Text,
                voice = VoicePathBox.Text, payloadSummary = PayloadSummary.Text,
                expectedArtifact = ArtifactPreview.Text, expectedManifest = ManifestPreview.Text,
                missingInputs = PayloadDiscoveryService.DescribeMissingInputs(ReadSettings())
            }, SettingsStore.JsonOptions));
        }
        foreach ((double width, double height, string size) in new[] { (1100d, 800d, "normal"), (900d, 680d, "compact") })
        {
            foreach (WizardStep step in Enum.GetValues<WizardStep>())
            {
                SetWizardStep(step);
                if (step == WizardStep.Result)
                {
                    // Layout-only sample: no artifact is created, installed or marked as a build result.
                    ResultName.Text = ArtifactPreview.Text;
                    ResultDetails.Text = "领取页布局预览 · 示例文件";
                    ResultCard.Visibility = Visibility.Visible;
                    _packageCompleted = true;
                    FinishStatus("安装包已就绪", "此处展示领取页布局，未执行真实打包。", "界面自检", true);
                    UpdateButtons();
                }
                valid = CheckLayoutAt(width, height) && valid;
                if (outputDirectory is not null) CapturePreview(Path.Combine(outputDirectory, $"wizard-{(int)step + 1:D2}-{size}.png"));
            }
        }
        _packageCompleted = false;
        ResultCard.Visibility = Visibility.Collapsed;
        SetWizardStep(WizardStep.Delivery);
        return valid;
    }

    private bool ValidateWizardNavigation()
    {
        PackageSettings original = ReadSettings();
        bool valid = true;
        try
        {
            InstallerOption.IsChecked = true;
            SetWizardStep(WizardStep.Delivery);
            OnWizardNext(this, new RoutedEventArgs());
            valid &= _wizardStep == WizardStep.Version;
            VersionBox.Text = "invalid-version";
            OnWizardNext(this, new RoutedEventArgs());
            valid &= _wizardStep == WizardStep.Version && WizardIssue.Visibility == Visibility.Visible;
            VersionBox.Text = original.ProductVersion;
            OnWizardNext(this, new RoutedEventArgs());
            valid &= _wizardStep == WizardStep.Content;
            if (!_hasPreparedPayload)
            {
                BenchmarkLicenseBox.Text = Path.Combine(original.ProjectRoot, "build", "package-studio", Guid.NewGuid().ToString("N") + "-missing-ui-material.txt");
                OnWizardNext(this, new RoutedEventArgs());
                valid &= _wizardStep == WizardStep.Content && WizardIssue.Visibility == Visibility.Visible;
            }
            SetWizardStep(WizardStep.Confirm);
            _busy = true;
            UpdateButtons();
            OnWizardBack(this, new RoutedEventArgs());
            valid &= _wizardStep == WizardStep.Confirm && !WizardBackButton.IsEnabled;
            _busy = false;
            SetWizardStep(WizardStep.Result);
            _recoveryStep = WizardStep.Content;
            OnWizardNext(this, new RoutedEventArgs());
            valid &= _wizardStep == WizardStep.Content && VersionBox.Text == original.ProductVersion;
            _packageCompleted = true;
            SetWizardStep(WizardStep.Result);
            valid &= (string)WizardNextButton.Content == "打开安装包位置";
            OnWizardBack(this, new RoutedEventArgs());
            valid &= _wizardStep == WizardStep.Delivery;
            UpdateOption.IsChecked = true;
            BaselinePathBox.Text = Path.Combine(original.ProjectRoot, "CMakeLists.txt");
            OnWizardNext(this, new RoutedEventArgs());
            valid &= _wizardStep == WizardStep.Delivery && WizardIssue.Visibility == Visibility.Visible;
            return valid;
        }
        finally
        {
            _busy = false;
            _initializing = true;
            ApplySettings(original);
            _initializing = false;
            UpdatePayloadHint(original);
            RefreshPackageKind();
            SetWizardStep(WizardStep.Delivery);
        }
    }

    private void CapturePreview(string path)
    {
        UpdateLayout();
        var content = (FrameworkElement)Content;
        var bitmap = new RenderTargetBitmap((int)Math.Ceiling(content.ActualWidth), (int)Math.Ceiling(content.ActualHeight), 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(content);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using var output = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None);
        encoder.Save(output);
    }

    private bool CheckLayoutAt(double width, double height)
    {
        Width = width;
        Height = height;
        UpdateLayout();
        Button primary = _wizardStep == WizardStep.Confirm ? BuildButton : WizardNextButton;
        Point buttonEnd = primary.TranslatePoint(new Point(primary.ActualWidth, primary.ActualHeight), this);
        FrameworkElement[] pageArray = [PageDelivery, PageVersion, PageContent, PageBuild, PageResult];
        return pageArray.Count(page => page.Visibility == Visibility.Visible) == 1
            && primary.ActualWidth > 100
            && WorkspaceScroll.ViewportHeight > 300
            && buttonEnd.X <= ActualWidth
            && buttonEnd.Y <= ActualHeight;
    }

    private sealed class CheckRow
    {
        public CheckRow(PreflightCheck check)
        {
            Name = check.Name;
            Message = check.Message;
            (Symbol, Color, Tint) = check.Severity switch
            {
                CheckSeverity.Success => ("✓", "#4E765A", "#E6F0E4"),
                CheckSeverity.Warning => ("!", "#976C35", "#F5ECD8"),
                _ => ("!", "#A35646", "#F8E7DF")
            };
        }
        public string Name { get; }
        public string Message { get; }
        public string Symbol { get; }
        public string Color { get; }
        public string Tint { get; }
    }
}
