using System.Net.Sockets;
using System.Text;
using Nova.Editor.Native;

namespace Nova.Editor.Services.Diagnostics;

/// <summary>
/// Tail of one player's NDJSON log endpoint. A background reader owns the
/// socket; the UI thread only drains a bounded queue in <see cref="TryPoll"/>.
/// A slow or disconnected player can therefore never block the console poll.
/// </summary>
public sealed class RemoteEngineLogSource : IEngineLogSource
{
    private readonly object _gate = new();
    private readonly PlayerLogEndpoint _endpoint;
    private readonly Queue<EngineLogRecordView> _pending = new();
    private TcpClient? _client;
    private StreamReader? _reader;
    private CancellationTokenSource? _readCts;
    private Task? _readTask;
    private EngineLogSourceState _state = EngineLogSourceState.Disconnected;
    private string? _lastError;
    private string? _sessionId;
    private string? _sessionName;
    private ulong _newestSequence;
    private ulong _droppedTotal;
    private bool _disposed;

    public RemoteEngineLogSource(PlayerLogEndpoint endpoint, string? displayName = null)
    {
        _endpoint = endpoint;
        _sessionName = string.IsNullOrWhiteSpace(displayName) ? null : displayName.Trim();
    }

    public string Id { get; } = "player:" + Guid.NewGuid().ToString("N");

    public string DisplayName
    {
        get
        {
            lock (_gate)
            {
                return string.IsNullOrWhiteSpace(_sessionName)
                    ? $"{_endpoint.Host}:{_endpoint.Port}"
                    : _sessionName!;
            }
        }
    }

    public EngineLogSourceKind Kind => EngineLogSourceKind.Player;

    public EngineLogSourceState State
    {
        get
        {
            lock (_gate)
                return _state;
        }
    }

    public string? LastError
    {
        get
        {
            lock (_gate)
                return _lastError;
        }
    }

    public PlayerLogEndpoint Endpoint => _endpoint;

    public string? SessionId
    {
        get
        {
            lock (_gate)
                return _sessionId;
        }
    }

    public ulong NewestSequence
    {
        get
        {
            lock (_gate)
                return _newestSequence;
        }
    }

    public event EventHandler? StateChanged;

    public async Task<bool> ConnectAsync(CancellationToken cancellationToken = default)
    {
        if (_disposed)
            return false;

        lock (_gate)
        {
            if (_state == EngineLogSourceState.Connected)
                return true;
            _state = EngineLogSourceState.Connecting;
            _lastError = null;
        }
        RaiseStateChanged();

        TcpClient? client = null;
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromSeconds(5));
            client = new TcpClient
            {
                NoDelay = true,
            };
            await client.ConnectAsync(_endpoint.Host, _endpoint.Port, timeout.Token)
                .ConfigureAwait(false);

            var reader = new StreamReader(
                client.GetStream(),
                new UTF8Encoding(encoderShouldEmitUTF8Identifier: false),
                detectEncodingFromByteOrderMarks: false,
                bufferSize: 4096,
                leaveOpen: false);

            CancellationTokenSource readCts;
            lock (_gate)
            {
                if (_disposed)
                {
                    reader.Dispose();
                    client.Dispose();
                    return false;
                }

                _client = client;
                _reader = reader;
                _readCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
                readCts = _readCts;
                _state = EngineLogSourceState.Connected;
                _lastError = null;
            }

            RaiseStateChanged();
            _readTask = Task.Run(() => ReadLoopAsync(reader, readCts.Token), CancellationToken.None);
            return true;
        }
        catch (Exception ex) when (ex is SocketException
                                       or IOException
                                       or OperationCanceledException
                                       or ObjectDisposedException)
        {
            client?.Dispose();
            lock (_gate)
            {
                _state = EngineLogSourceState.Faulted;
                _lastError = ex is OperationCanceledException
                    ? "connection timed out"
                    : ex.Message;
            }
            RaiseStateChanged();
            return false;
        }
    }

    public bool TryPoll(
        ulong afterSequence,
        out IReadOnlyList<EngineLogRecordView> records,
        out EngineLogPollInfo info,
        out string? error)
    {
        lock (_gate)
        {
            records = [];
            error = null;

            if (_pending.Count > 0)
            {
                var batch = new List<EngineLogRecordView>(
                    Math.Min(_pending.Count, PlayerLogProtocol.MaxBatch));
                foreach (var record in _pending)
                {
                    if (record.Sequence <= afterSequence)
                        continue;
                    if (batch.Count >= PlayerLogProtocol.MaxBatch)
                        break;
                    batch.Add(record);
                }

                if (batch.Count > 0)
                {
                    records = batch;
                    info = new EngineLogPollInfo(
                        batch[^1].Sequence,
                        _droppedTotal,
                        _pending.Peek().Sequence,
                        _newestSequence);
                    return true;
                }
            }

            info = new EngineLogPollInfo(
                afterSequence,
                _droppedTotal,
                _pending.Count > 0 ? _pending.Peek().Sequence : 0,
                _newestSequence);

            if (_state == EngineLogSourceState.Faulted)
            {
                error = _lastError ?? "player log endpoint faulted";
                return false;
            }

            return _state == EngineLogSourceState.Connected;
        }
    }

    public void Commit(ulong sequence)
    {
        lock (_gate)
        {
            while (_pending.Count > 0 && _pending.Peek().Sequence <= sequence)
                _pending.Dequeue();
        }
    }

    /// <summary>Drops queued records when the reader clears the console.</summary>
    public void DiscardPending()
    {
        lock (_gate)
        {
            _pending.Clear();
            _droppedTotal = 0;
        }
    }

    private async Task ReadLoopAsync(StreamReader reader, CancellationToken cancellationToken)
    {
        try
        {
            while (!cancellationToken.IsCancellationRequested)
            {
                var line = await reader.ReadLineAsync(cancellationToken).ConfigureAwait(false);
                if (line is null)
                    break;

                if (!PlayerLogProtocol.TryParseLine(line, out var message, out var parseError))
                {
                    SetTransientError(parseError ?? "invalid player log line");
                    continue;
                }

                switch (message.Kind)
                {
                    case PlayerLogLineKind.Hello:
                        lock (_gate)
                        {
                            _sessionId = message.SessionId;
                            _sessionName = string.IsNullOrWhiteSpace(message.SessionName)
                                ? _sessionName
                                : message.SessionName;
                        }
                        RaiseStateChanged();
                        break;

                    case PlayerLogLineKind.Bye:
                        return;

                    case PlayerLogLineKind.Log:
                        Enqueue(message.Record);
                        break;
                }
            }

            if (!cancellationToken.IsCancellationRequested && !_disposed)
                Fault("player closed the log endpoint");
        }
        catch (OperationCanceledException)
        {
            // Disposal or a caller-requested cancellation is not a fault.
        }
        catch (Exception ex) when (ex is IOException
                                       or SocketException
                                       or ObjectDisposedException)
        {
            if (!_disposed)
                Fault(ex.Message);
        }
        finally
        {
            lock (_gate)
            {
                if (!_disposed && _state == EngineLogSourceState.Connected)
                    _state = EngineLogSourceState.Disconnected;
            }
            RaiseStateChanged();
        }
    }

    private void Enqueue(EngineLogRecordView record)
    {
        lock (_gate)
        {
            if (_disposed)
                return;

            if (record.Sequence == 0)
                record = record with { Sequence = _newestSequence + 1 };
            if (record.Sequence <= _newestSequence)
                return;

            _newestSequence = record.Sequence;
            _pending.Enqueue(record);
            while (_pending.Count > PlayerLogProtocol.MaxPendingRecords)
            {
                _pending.Dequeue();
                ++_droppedTotal;
            }
        }
    }

    private void SetTransientError(string error)
    {
        lock (_gate)
        {
            if (!_disposed)
                _lastError = error;
        }
    }

    private void Fault(string error)
    {
        lock (_gate)
        {
            if (_disposed)
                return;
            _state = EngineLogSourceState.Faulted;
            _lastError = error;
        }
        RaiseStateChanged();
    }

    private void RaiseStateChanged()
    {
        var handlers = StateChanged;
        if (handlers is null)
            return;
        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler)handler)(this, EventArgs.Empty);
            }
            catch
            {
                // A diagnostic subscriber must never take down the reader.
            }
        }
    }

    public void Dispose()
    {
        TcpClient? client;
        StreamReader? reader;
        CancellationTokenSource? cts;
        lock (_gate)
        {
            if (_disposed)
                return;
            _disposed = true;
            _pending.Clear();
            client = _client;
            reader = _reader;
            cts = _readCts;
            _client = null;
            _reader = null;
            _readCts = null;
            _state = EngineLogSourceState.Disconnected;
        }

        try
        {
            cts?.Cancel();
        }
        catch (ObjectDisposedException)
        {
        }

        reader?.Dispose();
        client?.Dispose();
        cts?.Dispose();
        _ = _readTask;
    }
}
