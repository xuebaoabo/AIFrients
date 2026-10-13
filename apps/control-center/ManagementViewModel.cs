using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Text.Json;

namespace AIFriendsControlCenter;

/// <summary>Shared transient state for management requests; no native configuration logic.</summary>
internal abstract class ManagementViewModel(ControlCenterClient client) : INotifyPropertyChanged
{
    private readonly Dictionary<string, object?> _notifiedState = new(StringComparer.Ordinal);
    protected ControlCenterClient Client { get; } = client;
    public event PropertyChangedEventHandler? PropertyChanged;
    public event Action<string, bool>? FeedbackRequested;
    public bool IsBusy { get; private set; }
    public bool HasData { get; protected set; }
    public bool HasError { get; private set; }
    public string StatusMessage { get; protected set; } = "正在连接小棉…";
    public virtual bool CanEdit => HasData && !IsBusy;
    public bool CanRefresh => !IsBusy;

    protected bool SetField<T>(ref T field, T value, [CallerMemberName] string? name = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value)) return false;
        field = value;
        OnPropertyChanged(name);
        return true;
    }

    protected void OnPropertyChanged([CallerMemberName] string? name = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));

    protected async Task<bool> ExecuteAsync(Func<Task> operation, CancellationToken cancellationToken, string? successMessage = null,
        bool notifyFailure = true)
    {
        if (IsBusy || cancellationToken.IsCancellationRequested) return false;
        IsBusy = true;
        NotifyStateChanged();
        try
        {
            await operation();
            HasError = false;
            StatusMessage = successMessage ?? "已与小棉同步";
            if (successMessage is not null) FeedbackRequested?.Invoke(successMessage, false);
            return true;
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
        {
            StatusMessage = "操作已停止，可重新加载。";
            return false;
        }
        catch (Exception exception)
        {
            Trace.TraceWarning("Control Center management request failed: {0}", exception.GetType().Name);
            HasError = true;
            StatusMessage = exception switch
            {
                ControlCenterServerException => exception.Message,
                OperationCanceledException or TimeoutException => "小棉暂时没有响应。输入已保留，可以稍后重试。",
                System.IO.InvalidDataException or JsonException => "暂时无法读取小棉返回的设置，请确认程序版本一致后重试。",
                _ => "无法连接到 AI Friends Next。请确认小棉正在运行，然后重试。"
            };
            if (notifyFailure) FeedbackRequested?.Invoke(StatusMessage, true);
            return false;
        }
        finally
        {
            IsBusy = false;
            NotifyStateChanged();
        }
    }

    protected virtual void NotifyStateChanged()
    {
        NotifyStateValue(IsBusy, nameof(IsBusy));
        NotifyStateValue(HasData, nameof(HasData));
        NotifyStateValue(HasError, nameof(HasError));
        NotifyStateValue(StatusMessage, nameof(StatusMessage));
        NotifyStateValue(CanEdit, nameof(CanEdit));
        NotifyStateValue(CanRefresh, nameof(CanRefresh));
    }

    protected void NotifyStateValue<T>(T value, string name)
    {
        if (_notifiedState.TryGetValue(name, out object? previous) && Equals(previous, value)) return;
        _notifiedState[name] = value;
        OnPropertyChanged(name);
    }

    protected static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNameCaseInsensitive = true,
        NumberHandling = System.Text.Json.Serialization.JsonNumberHandling.AllowReadingFromString,
        MaxDepth = 16
    };

    protected static T ReadResult<T>(JsonElement result) =>
        result.Deserialize<T>(JsonOptions) ?? throw new System.IO.InvalidDataException("Missing response data.");
}

internal sealed record SettingOption(string Value, string Label);
