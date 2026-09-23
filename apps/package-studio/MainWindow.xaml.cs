using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using AIFriendsPackageStudio.Core;
using Microsoft.Win32;

namespace AIFriendsPackageStudio;

public partial class MainWindow : Window
{
    private readonly ProjectService _projects = new();
    private readonly PreflightService _preflight = new();
    private readonly PackagingService _packaging = new();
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
    private PreflightCheck? _buildPreflightError;
    private bool _buildPreflightPassed;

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
        RefreshPackageKind();
        UpdateButtons();
        AppendLog("欢迎使用 AI Friends 打包工坊。选择项目后，先检查环境再开始打包。");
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
            SourceVersionBadge.Text = "未选择项目";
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
            ProjectHint.Foreground = (Brush)FindResource("MutedBrush");
        }
        catch (Exception exception)
        {
            _lastSourceVersion = null;
            SourceVersionBadge.Text = "项目待确认";
            ProjectHint.Text = exception.Message;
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
        _buildPreflightError = null;
        _buildPreflightPassed = false;
        ChecksList.ItemsSource = null;
        CheckSummary.Text = "配置有变化 · 请重新检查";
        CheckEmptyHint.Text = "配置已更新。重新检查后，这里会显示当前配置的依赖状态与准备方法。";
        CheckEmptyHint.Visibility = Visibility.Visible;
        ResultCard.Visibility = Visibility.Collapsed;
        StageTitle.Text = "配置已更新";
        StageDescription.Text = "请重新检查环境，确认当前配置可以开始构建。";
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

    private void UpdateButtons()
    {
        if (_initializing) return;
        bool hasProject = !string.IsNullOrWhiteSpace(ProjectPathBox.Text);
        string? issue = GetBuildInputIssue();
        CheckButton.IsEnabled = !_busy;
        PrepareButton.IsEnabled = !_busy && hasProject;
        BuildButton.IsEnabled = !_busy && issue is null && _buildPreflightError is null;
        CancelButton.Visibility = _busy ? Visibility.Visible : Visibility.Collapsed;
        CancelButton.IsEnabled = _busy && _cancellation?.IsCancellationRequested != true;
        ConfigurationPanel.IsEnabled = !_busy;
        PayloadPanel.IsEnabled = !_busy;
        if (!_busy)
        {
            if (_buildPreflightError is not null)
            {
                ActionHint.Text = _buildPreflightError.Name == "已准备的语音载荷"
                    ? "先准备语音依赖，再开始打包。"
                    : $"请先处理“{_buildPreflightError.Name}”，再重新检查。";
                ActionSubHint.Text = "当前环境检查未通过，补齐后点击“检查环境”解锁打包。";
            }
            else
            {
                ActionHint.Text = issue ?? (_buildPreflightPassed
                    ? "环境检查已通过，可以开始打包。"
                    : "发布配置已填写，建议先检查环境。");
                ActionSubHint.Text = issue is null
                    ? "打包前会再次检查环境，完成后自动生成发布清单。"
                    : "“检查环境”始终可用，可查看缺失项与准备方法。";
            }
        }
        else
        {
            ActionHint.Text = _cancellation?.IsCancellationRequested == true ? "正在停止任务，请稍候…" : "任务进行中，发布配置已锁定。";
            ActionSubHint.Text = "可查看实时日志；取消时会停止本次构建进程。";
        }
    }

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
        if (_busy) return;
        ResolveProject(refreshVersion: true, replaceOutput: false);
        if (GetBuildInputIssue() is not null || _buildPreflightError is not null) { UpdateButtons(); return; }
        PackageSettings settings = ReadSettings();
        await RunOperationAsync("正在检查发布环境", "确认配置后开始编译。完成时间取决于代码改动和语音载荷大小。", async token =>
        {
            PreflightReport report = await _preflight.CheckAsync(settings, preparingPayload: false, token);
            ShowChecks(report);
            if (!report.CanProceed)
            {
                FinishStatus("打包前还需要准备", DescribeFirstCheckError(report), "需要处理", false);
                return;
            }
            SaveSettings(settings);
            BuildResult result = await _packaging.BuildAsync(settings, MakeProgressCallback(), token);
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
            FinishStatus("这次任务未能完成", exception.Message, "需要处理", false);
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
        if (!preparingPayload)
        {
            _buildPreflightError = report.Checks.FirstOrDefault(check => check.Severity == CheckSeverity.Error);
            _buildPreflightPassed = report.CanProceed;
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
        foreach (PreflightCheck check in report.Checks)
            AppendLog($"[{(check.Severity == CheckSeverity.Success ? "通过" : check.Severity == CheckSeverity.Warning ? "提示" : "缺失")}] {check.Name}：{check.Message}");
    }

    private static string DescribeFirstCheckError(PreflightReport report, bool preparingPayload = false)
    {
        PreflightCheck? error = report.Checks.FirstOrDefault(check => check.Severity == CheckSeverity.Error);
        if (error is null) return "请检查环境列表中的提示后重试。";
        if (error.Name == "已准备的语音载荷")
            return "语音载荷尚未准备好。展开“语音载荷准备”，填写依赖路径，再点击“准备语音依赖”。";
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
        if (badge == "需要处理") LogExpander.IsExpanded = true;
    }

    private static (string Title, string Description) DescribeStage(string stage) => stage.ToLowerInvariant() switch
    {
        "preflight" => ("正在检查发布环境", "检查项目、依赖和发布配置，确保构建可以继续。"),
        "version" => ("正在同步发布版本", "将本次产品版本同步到项目设置。"),
        "baseline" => ("正在读取上一版本", "对比基线清单，确定本次新增、变化和删除的文件。"),
        "prepare" => ("正在准备语音载荷", "收集并验证后续发布需要的语音运行环境。"),
        "configure" => ("正在配置构建", "读取项目设置，准备 Release 构建环境。"),
        "build" => ("正在编译新版本", "编译应用、安装器和相关组件。首次编译可能需要更久。"),
        "tests" => ("正在运行测试", "验证核心功能与安装包逻辑，确保这次交付可靠。"),
        "staging" => ("正在收集发布文件", "整理程序、角色资源和语音载荷。"),
        "validation" => ("正在校验发布内容", "核对文件结构、依赖和包体完整性。"),
        "packaging" => ("正在制作交付文件", "压缩并生成安装包，增量模式会对比上一版本清单。"),
        "python" => ("正在准备 Python 环境", "复制并检查语音运行需要的 Python 与依赖。"),
        "algorithms" => ("正在准备语音算法", "整理算法文件和相应许可证。"),
        "voice" => ("正在准备参考音频", "整理参考音频和相应许可证。"),
        "hashing" => ("正在计算文件校验值", "为语音载荷生成可校验的文件记录。"),
        "verify" => ("正在校验交付文件", "核对本次产物的版本、来源与 SHA-256 校验值。"),
        "export" => ("正在导出交付文件", "将安装包和发布清单保存到指定输出目录。"),
        "cancelled" => ("正在取消任务", "构建进程正在停止，请等待收尾完成。"),
        "failed" => ("任务遇到问题", "请根据日志检查具体原因，修正后可重新打包。"),
        "complete" => ("正在完成最后校验", "即将返回交付结果与完整日志。"),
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

    internal bool ValidateLayout()
    {
        // This mode only checks WPF layout; it never invokes preparation or packaging.
        UpdateOption.IsChecked = true;
        PayloadExpander.IsExpanded = true;
        ChecksExpander.IsExpanded = true;
        LogExpander.IsExpanded = true;
        CancelButton.Visibility = Visibility.Visible;
        bool valid = CheckLayoutAt(1200, 850);
        return CheckLayoutAt(960, 680) && valid;
    }

    private bool CheckLayoutAt(double width, double height)
    {
        Width = width;
        Height = height;
        UpdateLayout();
        Point buttonEnd = BuildButton.TranslatePoint(new Point(BuildButton.ActualWidth, BuildButton.ActualHeight), this);
        return ProjectPathBox.ActualWidth > 150
            && TaskProgress.ActualWidth > 150
            && LogBox.ActualWidth > 200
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
