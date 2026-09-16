using System;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace AIFriendsControlCenter;

/// <summary>Presents host-provided results and owns only the page's transient UI state.</summary>
internal sealed class DiagnosticsViewModel(ControlCenterClient client) : INotifyPropertyChanged
{
    #region Page state and bindings

    private readonly ControlCenterClient _client = client;
    private readonly Dictionary<string, object?> _notifiedState = new(StringComparer.Ordinal);
    private DiagnosticSummary? _summary;
    private string _failureMessage = string.Empty;
    private string _currentItem = string.Empty;
    private string _hostVersion = string.Empty;
    private string _lastRunText = "检查不会修改你的设置";
    private bool _hasCompleted;
    private int _totalCount;
    private string _exportMessage = string.Empty;

    public event PropertyChangedEventHandler? PropertyChanged;

    public ObservableCollection<DiagnosticItem> DiagnosticItems { get; } = [];
    public bool IsRunning { get; private set; }
    public bool IsConnecting { get; private set; }
    public bool IsExporting { get; private set; }
    public bool CanRun => !IsRunning && !IsExporting;
    public bool CanExport => !IsRunning && !IsExporting;
    public string ExportButtonText => IsExporting ? "正在导出…" : "导出诊断支持包";
    public string ExportMessage => _exportMessage;
    public bool HasExportMessage => _exportMessage.Length != 0;
    public bool HasFailure => _failureMessage.Length != 0;
    public bool IsEmpty => DiagnosticItems.Count == 0;
    public int CompletedCount { get; private set; }
    public int ProgressMaximum => Math.Max(1, _totalCount);
    public string FailureMessage => _failureMessage;
    public string LastRunText => _lastRunText;
    public string HostVersionText => _hostVersion.Length == 0 ? string.Empty : $"小棉运行版本 · {_hostVersion}";
    public string RunButtonText => IsRunning ? "正在检查…" : "重新运行诊断";
    public string ProgressText => _totalCount == 0 ? "等待开始" : $"{CompletedCount} / {_totalCount}";
    public string ResultCountText => _totalCount == 0 ? "等待检查结果" : $"已返回 {CompletedCount} 项";
    public string StatisticsText => _summary is null
        ? "结果会随着检查逐项显示"
        : $"{_summary.Normal} 项正常 · {_summary.Warning} 项警告 · {_summary.Error} 项错误";
    public string EmptyMessage => HasFailure
        ? "连接恢复后，重新运行诊断即可查看结果。"
        : "正在等待小棉返回第一项检查结果…";

    public string SummaryTitle
    {
        get
        {
            if (HasFailure)
            {
                return "检查尚未完成";
            }

            return _summary?.Conclusion ?? "正在准备检查";
        }
    }

    public string SummaryDescription
    {
        get
        {
            if (HasFailure)
            {
                return "已收到的结果保留在下方，完整结论需要重新运行诊断。";
            }

            return _hasCompleted
                ? "这是小棉当前运行状态的检查结果。"
                : "检查进行中，概览统计仅包含已完成的项目。";
        }
    }

    public string StatusCode
    {
        get
        {
            if (HasFailure)
            {
                return "warning";
            }

            return IsRunning ? "running" : _summary?.OverallStatus ?? "idle";
        }
    }

    public string StatusText => StatusCode switch
    {
        "running" => "检查中",
        "normal" => "正常",
        "warning" => HasFailure ? "未完成" : "需要注意",
        "error" => "发现错误",
        _ => "等待检查"
    };

    public string CurrentItemText
    {
        get
        {
            if (HasFailure)
            {
                return "本次检查已停止";
            }
            if (IsConnecting)
            {
                return "正在连接小棉…";
            }
            if (_hasCompleted)
            {
                return "所有项目检查完成";
            }

            return _currentItem.Length == 0 ? "等待检查开始…" : $"正在检查：{_currentItem}";
        }
    }

    #endregion

    #region Run lifecycle

    /// <summary>Consumes the async stream on the WPF context and maps failures to friendly UI.</summary>
    public async Task RunDiagnosticsAsync(CancellationToken cancellationToken)
    {
        if (!CanRun || cancellationToken.IsCancellationRequested)
        {
            return;
        }

        IsRunning = true;
        IsConnecting = true;
        CompletedCount = 0;
        _totalCount = 0;
        _summary = null;
        _hasCompleted = false;
        _failureMessage = string.Empty;
        _currentItem = string.Empty;
        _hostVersion = string.Empty;
        _lastRunText = "检查不会修改你的设置";
        DiagnosticItems.Clear();
        NotifyPageChanged();

        try
        {
            await foreach (DiagnosticsEvent diagnosticEvent in _client.RunDiagnosticsAsync(cancellationToken))
            {
                cancellationToken.ThrowIfCancellationRequested();
                IsConnecting = false;
                _totalCount = diagnosticEvent.Total;
                CompletedCount = diagnosticEvent.Completed;
                switch (diagnosticEvent.Method)
                {
                    case "diagnostics.progress":
                        _currentItem = diagnosticEvent.CurrentItem;
                        break;
                    case "diagnostics.item" when diagnosticEvent.Item is not null:
                        DiagnosticItems.Add(diagnosticEvent.Item);
                        _summary = diagnosticEvent.Summary;
                        break;
                    case "diagnostics.completed":
                        _summary = diagnosticEvent.Summary;
                        _hostVersion = diagnosticEvent.Version;
                        _hasCompleted = true;
                        _lastRunText = $"完成于 {DateTime.Now.ToString("HH:mm:ss", CultureInfo.CurrentCulture)}";
                        break;
                }

                NotifyPageChanged();
            }
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
        {
            // Closing the only window cancels and disposes the pipe; no dialog keeps the app alive.
        }
        catch (Exception exception)
        {
            _failureMessage = GetFriendlyFailure(exception);
            _lastRunText = "可以在小棉恢复运行后重试";
            Trace.TraceWarning("Control Center diagnostics failed: {0}", exception.GetType().Name);
        }
        finally
        {
            IsConnecting = false;
            IsRunning = false;
            NotifyPageChanged();
        }
    }

    private string GetFriendlyFailure(Exception exception)
    {
        return exception switch
        {
            ControlCenterServerException serverException
                when serverException.Code is "unsupported_version" or "unknown_method" =>
                "控制中心与小棉的版本暂不兼容。请使用同一安装目录中的程序后重试。",
            ControlCenterServerException serverException => serverException.Message,
            InvalidDataException or JsonException or DecoderFallbackException =>
                "收到的诊断结果暂时无法读取。请确认控制中心与小棉来自同一版本，然后重新运行诊断。",
            OperationCanceledException =>
                "小棉暂时没有返回完整的检查结果。请稍后重新运行诊断。",
            TimeoutException =>
                "无法连接到 AI Friends Next。请确认小棉正在运行，然后重新运行诊断。",
            IOException when !IsConnecting =>
                "与小棉的连接已中断。请确认小棉仍在运行，然后重新运行诊断。",
            IOException or UnauthorizedAccessException =>
                "无法连接到 AI Friends Next。请确认小棉正在运行，然后重新运行诊断。",
            _ => "诊断暂时无法完成。请稍后重新运行诊断。"
        };
    }

    // Native owns collection, filtering and the ZIP. WPF only selects a folder
    // and observes a bounded, manually requested export job over the existing IPC.
    public async Task ExportSupportBundleAsync(string parentDirectory, CancellationToken cancellationToken)
    {
        if (!CanExport || cancellationToken.IsCancellationRequested) return;
        IsExporting = true;
        _exportMessage = "正在生成本地诊断支持包…";
        NotifyPageChanged();
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        timeout.CancelAfter(TimeSpan.FromSeconds(60));
        try
        {
            JsonElement result = await _client.RequestAsync("diagnostics.export", new { parentDirectory }, timeout.Token);
            string jobId = ReadExportString(result, "jobId", 32);
            if (jobId.Length != 32 || jobId.Any(c => !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))))
                throw new InvalidDataException("Invalid export identifier.");
            while (ReadExportString(result, "status", 16) == "running")
            {
                await Task.Delay(400, timeout.Token);
                result = await _client.RequestAsync("diagnostics.export-status", new { jobId }, timeout.Token);
                if (ReadExportString(result, "jobId", 32) != jobId)
                    throw new InvalidDataException("Export identifier changed.");
            }
            string status = ReadExportString(result, "status", 16);
            if (status == "completed")
            {
                string path = ReadExportString(result, "path", 16384);
                if (path.Length == 0) throw new InvalidDataException("Export location missing.");
                bool incomplete = result.GetProperty("eventHistoryIncomplete").GetBoolean();
                _exportMessage = $"已导出：{path}" + (incomplete
                    ? "\n事件历史可能不完整，支持包中已标明记录状态与缺失情况。" : "\n支持包仅保存在所选位置，需要你自行决定是否分享。");
            }
            else if (status is "failed" or "cancelled")
                _exportMessage = "支持包未能导出，请检查保存位置和剩余空间后重试。";
            else throw new InvalidDataException("Unknown export status.");
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested) { }
        catch (OperationCanceledException)
        {
            _exportMessage = "暂时无法确认导出结果，请先检查所选文件夹；小棉的正常使用不受影响。";
        }
        catch (ControlCenterServerException exception)
        {
            _exportMessage = exception.Message;
        }
        catch (Exception)
        {
            _exportMessage = "未能获取导出结果，请确认小棉正在运行，并检查所选文件夹后重试。";
        }
        finally
        {
            IsExporting = false;
            NotifyPageChanged();
        }
    }

    public void ReportExportPickerFailure()
    {
        _exportMessage = "无法打开保存位置选择器，请稍后重试。";
        NotifyPageChanged();
    }

    private static string ReadExportString(JsonElement result, string name, int maximumLength)
    {
        string value = result.GetProperty(name).GetString() ?? throw new InvalidDataException("Missing export field.");
        if (value.Length > maximumLength) throw new InvalidDataException("Export field too long.");
        return value;
    }

    private void NotifyPageChanged()
    {
        NotifyStateValue(IsRunning, nameof(IsRunning));
        NotifyStateValue(IsConnecting, nameof(IsConnecting));
        NotifyStateValue(CanRun, nameof(CanRun));
        NotifyStateValue(IsExporting, nameof(IsExporting));
        NotifyStateValue(CanExport, nameof(CanExport));
        NotifyStateValue(ExportButtonText, nameof(ExportButtonText));
        NotifyStateValue(ExportMessage, nameof(ExportMessage));
        NotifyStateValue(HasExportMessage, nameof(HasExportMessage));
        NotifyStateValue(HasFailure, nameof(HasFailure));
        NotifyStateValue(IsEmpty, nameof(IsEmpty));
        NotifyStateValue(CompletedCount, nameof(CompletedCount));
        NotifyStateValue(ProgressMaximum, nameof(ProgressMaximum));
        NotifyStateValue(FailureMessage, nameof(FailureMessage));
        NotifyStateValue(LastRunText, nameof(LastRunText));
        NotifyStateValue(HostVersionText, nameof(HostVersionText));
        NotifyStateValue(RunButtonText, nameof(RunButtonText));
        NotifyStateValue(ProgressText, nameof(ProgressText));
        NotifyStateValue(ResultCountText, nameof(ResultCountText));
        NotifyStateValue(StatisticsText, nameof(StatisticsText));
        NotifyStateValue(EmptyMessage, nameof(EmptyMessage));
        NotifyStateValue(SummaryTitle, nameof(SummaryTitle));
        NotifyStateValue(SummaryDescription, nameof(SummaryDescription));
        NotifyStateValue(StatusCode, nameof(StatusCode));
        NotifyStateValue(StatusText, nameof(StatusText));
        NotifyStateValue(CurrentItemText, nameof(CurrentItemText));
    }

    private void NotifyStateValue<T>(T value, string name)
    {
        if (_notifiedState.TryGetValue(name, out object? previous) && Equals(previous, value)) return;
        _notifiedState[name] = value;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
    }

    #endregion
}
