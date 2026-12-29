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
    private long _connectionGeneration;
    private volatile bool _disposed;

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
            if (_disposed)
                return false;
            if (_state == EngineLogSourceState.Connected)
                return true;
            if (_state == EngineLogSourceState.Connecting)
                return false;
            _state = EngineLogSourceState.Connecting;
            _lastError = null;
        }
        if (!_disposed)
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

            TcpClient? oldClient = null;
            StreamReader? oldReader = null;
            CancellationTokenSource? oldCts = null;
            Task? oldTask = null;
            lock (_gate)
            {
                if (_disposed)
                {
                    reader.Dispose();
                    client.Dispose();
                    return false;
                }

                oldClient = _client;
                oldReader = _reader;
                oldCts = _readCts;
                oldTask = _readTask;
                var readCts = new CancellationTokenSource();
                var token = readCts.Token;
                var generation = ++_connectionGeneration;
                _client = client;
                _reader = reader;
                _readCts = readCts;
                _state = EngineLogSourceState.Connected;
                _lastError = null;
                _readTask = Task.Run(
                    () => ReadLoopAsync(reader, token, generation),
                    CancellationToken.None);
            }

            try { oldCts?.Cancel(); } catch { }
            try { oldReader?.Dispose(); } catch { }
            try { oldClient?.Dispose(); } catch { }
            ObserveFaults(oldTask);
            if (!_disposed)
                RaiseStateChanged();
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
                if (!_disposed)
                {
                    _state = EngineLogSourceState.Faulted;
                    _lastError = ex is OperationCanceledException
                        ? "connection timed out"
                        : ex.Message;
                }
            }
            if (!_disposed)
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

    private async Task ReadLoopAsync(StreamReader reader,
        CancellationToken cancellationToken, long generation)
    {
        try
        {
            var bounded = new BoundedLineReader(reader, PlayerLogProtocol.MaxLineChars);
            while (!cancellationToken.IsCancellationRequested && !_disposed)
            {
                var line = await bounded.ReadLineAsync(cancellationToken).ConfigureAwait(false);
                if (line is null)
                    break;

                if (!PlayerLogProtocol.TryParseLine(line, out var message, out var parseError))
                {
                    SetTransientError(parseError ?? "invalid player log line", generation);
                    continue;
                }

                switch (message.Kind)
                {
                    case PlayerLogLineKind.Hello:
                        {
                            var notify = false;
                            lock (_gate)
                            {
                                if (!_disposed && generation == _connectionGeneration)
                                {
                                    _sessionId = message.SessionId;
                                    _sessionName = string.IsNullOrWhiteSpace(message.SessionName)
                                        ? _sessionName
                                        : message.SessionName;
                                    notify = true;
                                }
                            }
                            if (notify)
                                RaiseStateChanged();
                            break;
                        }

                    case PlayerLogLineKind.Bye:
                        return;

                    case PlayerLogLineKind.Log:
                        Enqueue(message.Record, generation);
                        break;
                }
            }

            if (!cancellationToken.IsCancellationRequested && !_disposed)
                Fault("player closed the log endpoint", generation);
        }
        catch (OperationCanceledException)
        {
            // Disposal or a caller-requested cancellation is not a fault.
        }
        catch (InvalidDataException ex)
        {
            if (!_disposed)
                Fault(ex.Message, generation);
        }
        catch (Exception ex) when (ex is IOException
                                       or SocketException
                                       or ObjectDisposedException)
        {
            if (!_disposed)
                Fault(ex.Message, generation);
        }
        catch (Exception ex)
        {
            if (!_disposed)
                Fault(ex.Message, generation);
        }
        finally
        {
            var notify = false;
            lock (_gate)
            {
                if (!_disposed && generation == _connectionGeneration &&
                    _state == EngineLogSourceState.Connected)
                {
                    _state = EngineLogSourceState.Disconnected;
                    notify = true;
                }
            }
            if (notify)
                RaiseStateChanged();
        }
    }

    /// <summary>
    /// Reads newline-delimited UTF-8 text while enforcing a hard per-line
    /// character limit before appending, so a malicious or broken peer
    /// cannot force unbounded buffering with a stream lacking newlines.
    /// </summary>
    private sealed class BoundedLineReader
    {
        private readonly StreamReader _reader;
        private readonly int _maxChars;
        private readonly char[] _buffer = new char[4096];
        private readonly StringBuilder _line = new();
        private int _position;
        private int _length;

        public BoundedLineReader(StreamReader reader, int maxChars)
        {
            _reader = reader;
            _maxChars = maxChars;
        }

        public async ValueTask<string?> ReadLineAsync(CancellationToken cancellationToken)
        {
            _line.Clear();
            while (true)
            {
                if (_position >= _length)
                {
                    _length = await _reader.ReadAsync(_buffer.AsMemory(), cancellationToken)
                        .ConfigureAwait(false);
                    _position = 0;
                    if (_length == 0)
                        return _line.Length > 0 ? _line.ToString() : null;
                }

                var ch = _buffer[_position++];
                if (ch == '\n')
                {
                    if (_line.Length > 0 && _line[^1] == '\r')
                        _line.Length--;
                    return _line.ToString();
                }
                if (_line.Length >= _maxChars)
                {
                    throw new InvalidDataException(
                        $"player log line exceeds {_maxChars} characters");
                }
                _line.Append(ch);
            }
        }
    }

    private void Enqueue(EngineLogRecordView record, long generation)
    {
        lock (_gate)
        {
            if (_disposed || generation != _connectionGeneration)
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

    private void SetTransientError(string error, long generation)
    {
        lock (_gate)
        {
            if (!_disposed && generation == _connectionGeneration)
                _lastError = error;
        }
    }

    private void Fault(string error, long generation)
    {
        lock (_gate)
        {
            if (_disposed || generation != _connectionGeneration)
                return;
            _state = EngineLogSourceState.Faulted;
            _lastError = error;
        }
        RaiseStateChanged();
    }

    private void RaiseStateChanged()
    {
        if (_disposed)
            return;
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
        Task? readTask;
        lock (_gate)
        {
            if (_disposed)
                return;
            _disposed = true;
            _connectionGeneration++;
            _pending.Clear();
            client = _client;
            reader = _reader;
            cts = _readCts;
            readTask = _readTask;
            _client = null;
            _reader = null;
            _readCts = null;
            _readTask = null;
            _state = EngineLogSourceState.Disconnected;
        }

        try { cts?.Cancel(); } catch { }
        try { reader?.Dispose(); } catch { }
        try { client?.Dispose(); } catch { }
        ObserveFaults(readTask);
        try { cts?.Dispose(); } catch { }
    }

    private static void ObserveFaults(Task? task)
    {
        if (task is null)
            return;
        _ = task.ContinueWith(
            static completed => _ = completed.Exception,
            CancellationToken.None,
            TaskContinuationOptions.OnlyOnFaulted |
                TaskContinuationOptions.ExecuteSynchronously,
            TaskScheduler.Default);
    }
}
