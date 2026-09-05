using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.IO.Pipes;
using System.Runtime.CompilerServices;
using System.Security.Principal;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace AIFriendsControlCenter;

/// <summary>Streams native diagnostics over a fresh, local-only pipe for each run.</summary>
internal sealed class ControlCenterClient(string instanceKey)
{
    #region Protocol and connection limits

    private const int ProtocolVersion = 1;
    private const int MaximumMessageBytes = 64 * 1024;
    private const int MaximumDiagnosticItems = 64;
    private const int ConnectionTimeoutMilliseconds = 4000;
    private static readonly TimeSpan _runTimeout = TimeSpan.FromSeconds(60);
    private static readonly TimeSpan _frameTimeout = TimeSpan.FromSeconds(15);
    private static readonly UTF8Encoding _strictUtf8 = new(false, true);
    private readonly string _pipeName = $"AIFriendsNext.ControlCenter.v1.{instanceKey}";
    private readonly SemaphoreSlim _requestGate = new(1, 1);

    public event Action<bool>? ConnectionChanged;
    public event Action<string>? SettingsChanged;

    /// <summary>Exchanges one domain command; the host owns validation and all mutations.</summary>
    public async Task<JsonElement> RequestAsync(
        string method, object? parameters, CancellationToken cancellationToken)
    {
        await _requestGate.WaitAsync(cancellationToken).ConfigureAwait(false);
        try
        {
            using var requestCancellation = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            requestCancellation.CancelAfter(_runTimeout);
            CancellationToken requestToken = requestCancellation.Token;
            await using var pipe = new NamedPipeClientStream(".", _pipeName, PipeDirection.InOut,
                PipeOptions.Asynchronous, TokenImpersonationLevel.Identification);
            await pipe.ConnectAsync(ConnectionTimeoutMilliseconds, requestToken).ConfigureAwait(false);
            int requestId = Random.Shared.Next(1, int.MaxValue);
            byte[] body = JsonSerializer.SerializeToUtf8Bytes(new
            {
                protocolVersion = ProtocolVersion, requestId, method, @params = parameters ?? new { }
            });
            if (body.Length > MaximumMessageBytes)
            {
                Array.Clear(body);
                throw new InvalidDataException("The request exceeds the frame limit.");
            }
            byte[] header = new byte[sizeof(uint)];
            BinaryPrimitives.WriteUInt32LittleEndian(header, (uint)body.Length);
            try
            {
                await pipe.WriteAsync(header, requestToken).ConfigureAwait(false);
                await pipe.WriteAsync(body, requestToken).ConfigureAwait(false);
            }
            finally
            {
                // The serialized command can contain a newly entered credential.
                Array.Clear(body);
            }
            using JsonDocument response = await ReadFrameAsync(pipe, requestToken).ConfigureAwait(false);
            JsonElement envelope = response.RootElement;
            ValidateEnvelope(envelope, requestId);
            ConnectionChanged?.Invoke(true);
            if (ReadString(envelope, "method", 64) != method + ".result")
                throw new InvalidDataException("Unexpected response method.");
            ValidateObject(envelope, "protocolVersion", "requestId", "method", "result");
            JsonElement result = ReadProperty(envelope, "result");
            ValidateObject(result);
            if (method == "data.reset" && result.TryGetProperty("hostWillExit", out JsonElement hostWillExit)
                && hostWillExit.ValueKind == JsonValueKind.True)
            {
                // Confirm that the complete result was consumed before Native closes its pipe.
                byte[] acknowledgement = JsonSerializer.SerializeToUtf8Bytes(new
                {
                    protocolVersion = ProtocolVersion, requestId, method = "data.reset.received"
                });
                BinaryPrimitives.WriteUInt32LittleEndian(header, (uint)acknowledgement.Length);
                using var acknowledgementTimeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
                acknowledgementTimeout.CancelAfter(TimeSpan.FromSeconds(2));
                try
                {
                    await pipe.WriteAsync(header, acknowledgementTimeout.Token).ConfigureAwait(false);
                    await pipe.WriteAsync(acknowledgement, acknowledgementTimeout.Token).ConfigureAwait(false);
                }
                catch (Exception exception) when (exception is IOException
                    || exception is OperationCanceledException && !cancellationToken.IsCancellationRequested)
                {
                    // The result is already authoritative; a lost acknowledgement cannot undo reset.
                    System.Diagnostics.Trace.TraceWarning("Reset result received; acknowledgement unavailable: {0}", exception.GetType().Name);
                }
            }
            if (method is "settings.save" or "tuning.save" or "tuning.reload" or "tuning.defaults")
                SettingsChanged?.Invoke(method);
            return result.Clone();
        }
        catch (ControlCenterServerException)
        {
            ConnectionChanged?.Invoke(true);
            throw;
        }
        catch (Exception) when (!cancellationToken.IsCancellationRequested)
        {
            ConnectionChanged?.Invoke(false);
            throw;
        }
        finally
        {
            _requestGate.Release();
        }
    }

    #endregion

    #region Diagnostics stream

    /// <summary>Yields validated, correlated events in server order without blocking the UI.</summary>
    public async IAsyncEnumerable<DiagnosticsEvent> RunDiagnosticsAsync(
        [EnumeratorCancellation] CancellationToken cancellationToken)
    {
        await _requestGate.WaitAsync(cancellationToken).ConfigureAwait(false);
        try
        {
            await using IAsyncEnumerator<DiagnosticsEvent> events = ReadDiagnosticsAsync(cancellationToken).GetAsyncEnumerator(cancellationToken);
            while (true)
            {
                bool hasNext;
                try { hasNext = await events.MoveNextAsync().ConfigureAwait(false); }
                catch (Exception) when (!cancellationToken.IsCancellationRequested)
                {
                    ConnectionChanged?.Invoke(false);
                    throw;
                }
                if (!hasNext) break;
                ConnectionChanged?.Invoke(true);
                yield return events.Current;
            }
        }
        finally
        {
            _requestGate.Release();
        }
    }

    private async IAsyncEnumerable<DiagnosticsEvent> ReadDiagnosticsAsync(
        [EnumeratorCancellation] CancellationToken cancellationToken)
    {
        using var runCancellation = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        runCancellation.CancelAfter(_runTimeout);
        CancellationToken runToken = runCancellation.Token;
        await using var pipe = new NamedPipeClientStream(
            ".",
            _pipeName,
            PipeDirection.InOut,
            PipeOptions.Asynchronous,
            TokenImpersonationLevel.Identification);
        await pipe.ConnectAsync(ConnectionTimeoutMilliseconds, runToken).ConfigureAwait(false);

        int requestId = Random.Shared.Next(1, int.MaxValue);
        byte[] requestBody = JsonSerializer.SerializeToUtf8Bytes(new
        {
            protocolVersion = ProtocolVersion,
            requestId,
            method = "diagnostics.run"
        });
        byte[] requestHeader = new byte[sizeof(uint)];
        BinaryPrimitives.WriteUInt32LittleEndian(requestHeader, (uint)requestBody.Length);
        await pipe.WriteAsync(requestHeader, runToken).ConfigureAwait(false);
        await pipe.WriteAsync(requestBody, runToken).ConfigureAwait(false);

        int total = 0;
        int completed = 0;
        var diagnosticIdSet = new HashSet<string>(StringComparer.Ordinal);
        // V1 has one started event, at most one progress/item pair per check and completion.
        for (int eventIndex = 0; eventIndex < MaximumDiagnosticItems * 2 + 2; eventIndex++)
        {
            DiagnosticsEvent diagnosticEvent = await ReadEventAsync(pipe, requestId, runToken).ConfigureAwait(false);
            if (diagnosticEvent.Method == "diagnostics.started")
            {
                if (eventIndex != 0)
                {
                    throw new InvalidDataException("Duplicate or out-of-order started event.");
                }

                total = diagnosticEvent.Total;
                yield return diagnosticEvent;
                continue;
            }

            if (total == 0 || diagnosticEvent.Total != total)
            {
                throw new InvalidDataException("Missing started event or inconsistent total.");
            }

            switch (diagnosticEvent.Method)
            {
                case "diagnostics.progress":
                    if (diagnosticEvent.Completed != completed || completed == total)
                    {
                        throw new InvalidDataException("Invalid progress sequence.");
                    }
                    break;
                case "diagnostics.item":
                    if (diagnosticEvent.Completed != completed + 1 || diagnosticEvent.Item is null
                        || !diagnosticIdSet.Add(diagnosticEvent.Item.Id))
                    {
                        throw new InvalidDataException("Invalid or duplicate diagnostic item.");
                    }
                    completed = diagnosticEvent.Completed;
                    break;
                case "diagnostics.completed":
                    if (diagnosticEvent.Completed != total || completed != total)
                    {
                        throw new InvalidDataException("Diagnostics completed before all items arrived.");
                    }
                    yield return diagnosticEvent;
                    yield break;
            }

            yield return diagnosticEvent;
        }

        throw new InvalidDataException("The diagnostics stream exceeded its event limit.");
    }

    #endregion

    #region Framing and schema validation

    private static async Task<DiagnosticsEvent> ReadEventAsync(
        NamedPipeClientStream pipe,
        int requestId,
        CancellationToken cancellationToken)
    {
        using JsonDocument document = await ReadFrameAsync(pipe, cancellationToken).ConfigureAwait(false);
        JsonElement envelope = document.RootElement;
        ValidateEnvelope(envelope, requestId);
        string method = ReadString(envelope, "method", 64);

        int total = ReadInt32(envelope, "total", 1, MaximumDiagnosticItems);
        if (method == "diagnostics.started")
        {
            ValidateObject(envelope, "protocolVersion", "requestId", "method", "total");
            return new DiagnosticsEvent(method, total);
        }

        int completed = ReadInt32(envelope, "completed", 0, total);
        switch (method)
        {
            case "diagnostics.progress":
                ValidateObject(envelope, "protocolVersion", "requestId", "method", "total", "completed", "currentItem");
                return new DiagnosticsEvent(method, total, completed,
                    CurrentItem: ReadString(envelope, "currentItem", 256));
            case "diagnostics.item":
                ValidateObject(envelope, "protocolVersion", "requestId", "method", "total", "completed", "item", "summary");
                JsonElement item = ReadProperty(envelope, "item");
                ValidateObject(item, "id", "name", "severity", "summary", "detail");
                var diagnosticItem = new DiagnosticItem(
                    ReadString(item, "id", 128), ReadString(item, "name", 256), ReadSeverity(item, "severity"),
                    ReadString(item, "summary", 4096), ReadString(item, "detail", 16384, allowEmpty: true));
                return new DiagnosticsEvent(method, total, completed, Item: diagnosticItem,
                    Summary: ReadSummary(envelope, completed));
            case "diagnostics.completed":
                ValidateObject(envelope, "protocolVersion", "requestId", "method", "total", "completed", "version", "summary");
                return new DiagnosticsEvent(method, total, completed,
                    Summary: ReadSummary(envelope, completed), Version: ReadString(envelope, "version", 256));
            default:
                throw new InvalidDataException("Unsupported event method.");
        }
    }

    private static async Task<JsonDocument> ReadFrameAsync(NamedPipeClientStream pipe, CancellationToken cancellationToken)
    {
        using var frameCancellation = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        frameCancellation.CancelAfter(_frameTimeout);
        byte[] header = new byte[sizeof(uint)];
        await pipe.ReadExactlyAsync(header, frameCancellation.Token).ConfigureAwait(false);
        uint messageLength = BinaryPrimitives.ReadUInt32LittleEndian(header);
        if (messageLength is 0 or > MaximumMessageBytes)
        {
            throw new InvalidDataException("Invalid frame length.");
        }

        byte[] messageBody = new byte[(int)messageLength];
        await pipe.ReadExactlyAsync(messageBody, frameCancellation.Token).ConfigureAwait(false);
        string messageJson = _strictUtf8.GetString(messageBody);
        return JsonDocument.Parse(messageJson, new JsonDocumentOptions { MaxDepth = 16 });
    }

    private static void ValidateEnvelope(JsonElement envelope, int requestId)
    {
        ValidateObject(envelope);
        int version = ReadInt32(envelope, "protocolVersion", 1, int.MaxValue);
        if (version != ProtocolVersion)
        {
            throw new InvalidDataException("Unsupported protocol version.");
        }

        string method = ReadString(envelope, "method", 64);
        int receivedRequestId = ReadInt32(envelope, "requestId", 0, int.MaxValue);
        if (receivedRequestId != requestId && !(method == "error" && receivedRequestId == 0))
        {
            throw new InvalidDataException("The event request ID does not match.");
        }

        if (method == "error")
        {
            ValidateObject(envelope, "protocolVersion", "requestId", "method", "code", "message");
            throw new ControlCenterServerException(
                ReadString(envelope, "code", 128),
                ReadString(envelope, "message", 4096));
        }

    }

    private static DiagnosticSummary ReadSummary(JsonElement envelope, int completed)
    {
        JsonElement summary = ReadProperty(envelope, "summary");
        ValidateObject(summary, "normal", "warning", "error", "overallStatus", "conclusion");
        int normal = ReadInt32(summary, "normal", 0, completed);
        int warning = ReadInt32(summary, "warning", 0, completed);
        int error = ReadInt32(summary, "error", 0, completed);
        if (normal + warning + error != completed)
        {
            throw new InvalidDataException("The summary count does not match progress.");
        }

        // These are integrity checks only. The host remains the sole source of
        // diagnostic decisions, severity, totals and the overall conclusion.
        return new DiagnosticSummary(normal, warning, error,
            ReadSeverity(summary, "overallStatus"), ReadString(summary, "conclusion", 4096));
    }

    private static void ValidateObject(JsonElement element, params string[] allowedProperties)
    {
        if (element.ValueKind != JsonValueKind.Object)
        {
            throw new InvalidDataException("A JSON object was required.");
        }

        var propertyNameSet = new HashSet<string>(StringComparer.Ordinal);
        foreach (JsonProperty property in element.EnumerateObject())
        {
            if (!propertyNameSet.Add(property.Name)
                || (allowedProperties.Length != 0 && Array.IndexOf(allowedProperties, property.Name) < 0))
            {
                throw new InvalidDataException("Duplicate or unknown JSON property.");
            }
        }
    }

    private static JsonElement ReadProperty(JsonElement element, string name)
    {
        if (!element.TryGetProperty(name, out JsonElement property))
        {
            throw new InvalidDataException($"Required property is missing: {name}.");
        }

        return property;
    }

    private static int ReadInt32(JsonElement element, string name, int minimum, int maximum)
    {
        JsonElement property = ReadProperty(element, name);
        if (property.ValueKind != JsonValueKind.Number || !property.TryGetInt32(out int number)
            || number < minimum || number > maximum)
        {
            throw new InvalidDataException($"Invalid integer property: {name}.");
        }

        return number;
    }

    private static string ReadString(JsonElement element, string name, int maximumLength, bool allowEmpty = false)
    {
        JsonElement property = ReadProperty(element, name);
        if (property.ValueKind != JsonValueKind.String)
        {
            throw new InvalidDataException($"Invalid string property: {name}.");
        }

        string text = property.GetString() ?? string.Empty;
        if (text.Length > maximumLength || (!allowEmpty && string.IsNullOrWhiteSpace(text)))
        {
            throw new InvalidDataException($"Invalid string length: {name}.");
        }

        return text;
    }

    private static string ReadSeverity(JsonElement element, string name)
    {
        string severity = ReadString(element, name, 16);
        if (severity is not ("normal" or "warning" or "error"))
        {
            throw new InvalidDataException("Unsupported diagnostic severity.");
        }

        return severity;
    }

    #endregion
}

// Small protocol models stay with the client; they contain no runtime checks or configuration access.
internal sealed record DiagnosticsEvent(
    string Method,
    int Total,
    int Completed = 0,
    string CurrentItem = "",
    DiagnosticItem? Item = null,
    DiagnosticSummary? Summary = null,
    string Version = "");

internal sealed record DiagnosticSummary(int Normal, int Warning, int Error, string OverallStatus, string Conclusion);

internal sealed record DiagnosticItem(string Id, string Name, string Severity, string Summary, string Detail)
{
    public string StatusText => Severity switch
    {
        "normal" => "正常",
        "warning" => "警告",
        "error" => "错误",
        _ => "未知"
    };
}

internal sealed class ControlCenterServerException(string code, string message) : Exception(message)
{
    public string Code { get; } = code;
}
