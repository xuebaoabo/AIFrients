using System.Collections.ObjectModel;
using System.Globalization;
using System.IO;

namespace AIFriendsControlCenter;

internal sealed class UsageViewModel(ControlCenterClient client) : ManagementViewModel(client)
{
    private const int PageSize = 20;
    private int _offset;
    private int _nextOffset;
    private readonly Stack<int> _previousOffsets = [];
    private int _totalRecentCalls;
    private bool _hasMore;
    public string Provider { get; private set; } = "";
    public string Model { get; private set; } = "";
    public string OnlineStatus { get; private set; } = "等待连接";
    public string BalanceStatus { get; private set; } = "尚未查询";
    public string BalanceDetail { get; private set; } = "点击刷新余额，由小棉查询 DeepSeek。";
    public ulong SourceMaximum { get; private set; } = 1;
    public ObservableCollection<UsageMetric> Today { get; } = [];
    public ObservableCollection<UsageMetric> Month { get; } = [];
    public ObservableCollection<UsageSourceRow> Sources { get; } = [];
    public ObservableCollection<UsageCallRow> RecentCalls { get; } = [];
    public bool CanPrevious => CanEdit && _offset > 0;
    public bool CanNext => CanEdit && _hasMore;
    public bool CanRefreshBalance => CanEdit && BalanceState != "loading";
    public string BalanceState { get; private set; } = "idle";
    public string TodayEstimate { get; private set; } = "—";
    public string MonthEstimate { get; private set; } = "—";
    public string TodayCaption { get; private set; } = "等待连接";
    public string MonthCaption { get; private set; } = "等待连接";
    public string BalanceAmount { get; private set; } = "—";
    public string PageText => _totalRecentCalls == 0 ? "暂无调用记录" : $"第 {_offset + 1}–{_offset + RecentCalls.Count} 条 · 最近 {_totalRecentCalls} 条";

    public Task LoadAsync(CancellationToken cancellationToken, bool background = false) =>
        ExecuteAsync(() => RefreshAsync("usage.get", cancellationToken), cancellationToken,
            notifyFailure: !background);

    public Task RefreshBalanceAsync(CancellationToken cancellationToken) =>
        ExecuteAsync(() => RefreshAsync("usage.balance-refresh", cancellationToken), cancellationToken, "余额查询已提交。");

    public async Task ChangePageAsync(int direction, CancellationToken cancellationToken)
    {
        if (IsBusy || (direction > 0 && !_hasMore) || (direction < 0 && _offset == 0)) return;
        int previousOffset = _offset;
        _offset = direction > 0 ? _nextOffset : _previousOffsets.Count > 0 ? _previousOffsets.Peek() : 0;
        await LoadAsync(cancellationToken);
        if (HasError) { _offset = previousOffset; NotifyStateChanged(); }
        else if (direction > 0) _previousOffsets.Push(previousOffset);
        else if (_previousOffsets.Count > 0) _previousOffsets.Pop();
    }

    private async Task RefreshAsync(string method, CancellationToken cancellationToken)
    {
        UsageSnapshot snapshot = ReadResult<UsageSnapshot>(await Client.RequestAsync(method,
            new { offset = _offset, limit = PageSize }, cancellationToken));
        if (snapshot.Today is null || snapshot.CurrentMonth is null || snapshot.RecentCalls is null
            || snapshot.CurrentMonthBySource is null || snapshot.Balance is null || snapshot.RecentCalls.Length > PageSize)
            throw new InvalidDataException("Incomplete usage snapshot.");
        Provider = snapshot.Provider;
        Model = snapshot.Model;
        OnlineStatus = snapshot.OnlineEnabled ? "在线 API 已启用" : "当前使用本机 AI";
        FillSummary(Today, snapshot.Today);
        FillSummary(Month, snapshot.CurrentMonth);
        TodayEstimate = FormatEstimate(snapshot.Today.EstimatedCostUsd);
        MonthEstimate = FormatEstimate(snapshot.CurrentMonth.EstimatedCostUsd);
        TodayCaption = $"{snapshot.Today.CallCount:N0} 次调用 · 美元" + (snapshot.Today.HasUnavailableEstimate ? " · 部分无估价" : "");
        MonthCaption = $"{snapshot.CurrentMonth.CallCount:N0} 次调用 · 美元" + (snapshot.CurrentMonth.HasUnavailableEstimate ? " · 部分无估价" : "");
        SourceMaximum = Math.Max(1UL, snapshot.CurrentMonth.CallCount);
        CollectionUpdates.Apply(Sources, snapshot.CurrentMonthBySource);
        CollectionUpdates.Apply(RecentCalls, snapshot.RecentCalls);
        _offset = snapshot.Offset;
        _nextOffset = snapshot.NextOffset;
        _totalRecentCalls = snapshot.TotalRecentCalls;
        _hasMore = snapshot.HasMore;
        BalanceState = snapshot.Balance.State;
        BalanceStatus = BalanceState switch
        {
            "loading" => "正在查询余额…",
            "ready" or "success" => snapshot.Balance.IsAvailable ? "余额已更新" : "账户暂不可用",
            "missingCredential" => "尚未配置 DeepSeek API Key",
            "httpError" => $"余额查询失败 · HTTP {snapshot.Balance.HttpStatus}",
            "invalidResponse" => "余额返回内容暂时无法读取",
            "networkError" => "暂时无法连接 DeepSeek，请稍后手动重试",
            _ => "尚未查询余额"
        };
        BalanceDetail = snapshot.Balance.Balances is { Length: > 0 }
            ? string.Join("\n", snapshot.Balance.Balances.Select(item => $"{item.Currency}   总额 {item.TotalBalance} · 赠送 {item.GrantedBalance} · 充值 {item.ToppedUpBalance}"))
            : "余额仅在手动刷新时查询。请确认已配置有效的 DeepSeek API Key。";
        BalanceAmount = snapshot.Balance.Balances is { Length: > 0 }
            ? string.Join(" · ", snapshot.Balance.Balances.Select(balance => $"{balance.Currency} {balance.TotalBalance}")) : "—";
        HasData = true;
    }

    private static string FormatEstimate(decimal amount)
    {
        if (amount > 0 && amount < 0.001m) return "< US$ 0.001";
        return $"US$ {amount:0.###}";
    }

    private static void FillSummary(ObservableCollection<UsageMetric> rows, UsageSummary summary)
    {
        CollectionUpdates.Apply<UsageMetric>(rows,
        [
            new("调用次数", summary.CallCount.ToString("N0")),
            new("成功 / 失败", $"{summary.SuccessCount:N0} / {summary.FailureCount:N0}"),
            new("输入 tokens", summary.PromptTokens.ToString("N0")),
            new("缓存命中", summary.PromptCacheHitTokens.ToString("N0")),
            new("缓存未命中", summary.PromptCacheMissTokens.ToString("N0")),
            new("输出 tokens", summary.CompletionTokens.ToString("N0")),
            new("总 tokens", summary.TotalTokens.ToString("N0")),
            new("总耗时", $"{summary.TotalLatencyMilliseconds:N0} ms"),
            new("估算费用", $"US$ {summary.EstimatedCostUsd:0.00000000}" + (summary.HasUnavailableEstimate ? "（部分调用无估价）" : ""))
        ]);
    }

    protected override void NotifyStateChanged()
    {
        base.NotifyStateChanged();
        NotifyStateValue(Provider, nameof(Provider));
        NotifyStateValue(Model, nameof(Model));
        NotifyStateValue(OnlineStatus, nameof(OnlineStatus));
        NotifyStateValue(BalanceStatus, nameof(BalanceStatus));
        NotifyStateValue(BalanceDetail, nameof(BalanceDetail));
        NotifyStateValue(BalanceState, nameof(BalanceState));
        NotifyStateValue(SourceMaximum, nameof(SourceMaximum));
        NotifyStateValue(CanPrevious, nameof(CanPrevious));
        NotifyStateValue(CanNext, nameof(CanNext));
        NotifyStateValue(CanRefreshBalance, nameof(CanRefreshBalance));
        NotifyStateValue(PageText, nameof(PageText));
        NotifyStateValue(TodayEstimate, nameof(TodayEstimate));
        NotifyStateValue(MonthEstimate, nameof(MonthEstimate));
        NotifyStateValue(TodayCaption, nameof(TodayCaption));
        NotifyStateValue(MonthCaption, nameof(MonthCaption));
        NotifyStateValue(BalanceAmount, nameof(BalanceAmount));
    }
}

internal sealed record UsageMetric(string Label, string Value);
internal sealed record UsageSnapshot(string Provider, string Model, bool OnlineEnabled, UsageSummary Today,
    UsageSummary CurrentMonth, UsageSourceRow[] CurrentMonthBySource, UsageCallRow[] RecentCalls,
    int Offset, int Limit, int NextOffset, int TotalRecentCalls, bool HasMore, UsageBalance Balance);
internal sealed record UsageSummary(ulong CallCount, ulong SuccessCount, ulong FailureCount, ulong PromptTokens,
    ulong PromptCacheHitTokens, ulong PromptCacheMissTokens, ulong CompletionTokens, ulong TotalTokens,
    ulong TotalLatencyMilliseconds, decimal EstimatedCostUsd, bool HasUnavailableEstimate);
internal sealed record UsageSourceRow(string Source, ulong CallCount)
{
    public string Label => Source switch
    {
        "conversation" => "普通对话", "long_term_memory" or "longTermMemory" => "长期记忆",
        "reminder" => "提醒", "proactive" => "主动陪伴", _ => "其他"
    };
}
internal sealed record UsageBalance(string State, bool IsAvailable, int HttpStatus, UsageBalanceRow[] Balances);
internal sealed record UsageBalanceRow(string Currency, string TotalBalance, string GrantedBalance, string ToppedUpBalance);
internal sealed record UsageCallRow(ulong TimestampFileTimeUtc, string Provider, string Model, string Source,
    bool Success, int HttpStatus, ulong LatencyMilliseconds, ulong PromptTokens, ulong PromptCacheHitTokens,
    ulong PromptCacheMissTokens, bool PromptCacheDetailsAvailable, ulong CompletionTokens, ulong TotalTokens,
    bool HasEstimate, decimal EstimatedCostUsd, string PricingProfileId, string ErrorCategory)
{
    public string TimeText
    {
        get
        {
            try { return DateTime.FromFileTimeUtc(checked((long)TimestampFileTimeUtc)).ToLocalTime().ToString("MM-dd HH:mm:ss", CultureInfo.CurrentCulture); }
            catch (Exception exception) when (exception is ArgumentOutOfRangeException or OverflowException) { return "时间不可用"; }
        }
    }
    public string SourceLabel => new UsageSourceRow(Source, 0).Label;
    public string Status => Success ? "成功" : "失败";
    public string Severity => Success ? "normal" : "error";
    public string LatencyText => $"{LatencyMilliseconds:N0} ms";
    public string PromptText => Success ? PromptTokens.ToString("N0") : "—";
    public string CompletionText => Success ? CompletionTokens.ToString("N0") : "—";
    public string TotalText => Success ? TotalTokens.ToString("N0") : "—";
    public string EstimateText => Success && HasEstimate ? $"US$ {EstimatedCostUsd:0.00000000}" : "—";
    public string CacheText => !Success ? "—" : PromptCacheDetailsAvailable
        ? $"命中 {PromptCacheHitTokens:N0} / 未命中 {PromptCacheMissTokens:N0}" : "未提供缓存明细";
}
