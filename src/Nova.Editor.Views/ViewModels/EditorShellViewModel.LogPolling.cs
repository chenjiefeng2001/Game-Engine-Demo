using Avalonia.Threading;
using Nova.Editor.Native;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Services.Viewport;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Views.ViewModels;

public sealed partial class EditorShellViewModel
{
    private void StartEngineLogPolling()
    {
        _engineLogTimer = new DispatcherTimer(
            TimeSpan.FromMilliseconds(50),
            DispatcherPriority.Background,
            (_, _) => _ = PollEngineLogsAsync());
        _engineLogTimer.Start();
    }

    /// <summary>
    /// Drains the native ring off the UI thread, then applies the batch on the
    /// UI thread. The decode/string work is the expensive part; keeping the
    /// P/Invoke on the dispatcher made a busy engine compete with layout and
    /// the virtualizer for the same 50ms budget.
    /// </summary>
    private async Task PollEngineLogsAsync()
    {
        if (_disposed)
            return;

        if (Interlocked.CompareExchange(ref _engineLogPollInFlight, 1, 0) != 0)
            return;

        try
        {
            if (Console.SelectedLogSource is { Source: RemoteEngineLogSource remote } remoteOption)
            {
                await PollRemoteLogsAsync(remote, remoteOption);
                return;
            }

            var source = _workspace.ViewportFrameSource as NativeViewportFrameSource;
            var available = source?.IsAvailable == true;
            if (available != _localSourceAvailable)
            {
                _localSourceAvailable = available;
                _localLogSourceOption?.UpdateFromSource();
                Console.NotifyLogSourceStateChanged();
            }
            if (source is not null && !ReferenceEquals(source, _engineLogSource))
            {
                // A new host starts its sequence at 1. Keeping the old cursor
                // would make every poll look empty; reset all host-scoped state.
                _engineLogSource = source;
                _engineLogSequence = 0;
                _engineLogNewestSequence = 0;
                _engineLogFault = null;
            }

            if (source is null)
            {
                ReportBridgeFault(null);
                return;
            }

            var after = _engineLogSequence;
            var generation = Volatile.Read(ref _logGeneration);
            var poll = await Task.Run(() => TryPollOnWorker(source, after));
            if (_disposed)
                return;

            await Dispatcher.UIThread.InvokeAsync(
                () => ApplyEngineLogPoll(source, after, generation, poll));
        }
        catch (Exception ex)
        {
            if (_disposed)
                return;
            if (Dispatcher.UIThread.CheckAccess())
                ReportBridgeFault(ex.Message);
            else
                Dispatcher.UIThread.Post(() =>
                {
                    if (!_disposed)
                        ReportBridgeFault(ex.Message);
                });
        }
        finally
        {
            Interlocked.Exchange(ref _engineLogPollInFlight, 0);
        }
    }

    private static EngineLogPollResult TryPollOnWorker(
        NativeViewportFrameSource source,
        ulong afterSequence)
    {
        try
        {
            return source.TryPollEngineLogs(
                afterSequence,
                out var records,
                out var info,
                out var error)
                ? new EngineLogPollResult(records, info, error)
                : new EngineLogPollResult([], default, error);
        }
        catch (Exception ex)
        {
            return new EngineLogPollResult([], default, ex.Message);
        }
    }

    private async Task PollRemoteLogsAsync(
        RemoteEngineLogSource source,
        LogSourceOption option)
    {
        var after = option.Cursor;
        var generation = Volatile.Read(ref _logGeneration);
        var poll = await Task.Run(() => TryPollSourceOnWorker(source, after));
        if (_disposed)
            return;

        await Dispatcher.UIThread.InvokeAsync(
            () => ApplyRemoteLogPoll(source, option, after, generation, poll));
    }

    private static EngineLogPollResult TryPollSourceOnWorker(
        IEngineLogSource source,
        ulong afterSequence)
    {
        try
        {
            return source.TryPoll(
                afterSequence,
                out var records,
                out var info,
                out var error)
                ? new EngineLogPollResult(records, info, error)
                : new EngineLogPollResult([], default, error);
        }
        catch (Exception ex)
        {
            return new EngineLogPollResult([], default, ex.Message);
        }
    }

    private void ApplyRemoteLogPoll(
        RemoteEngineLogSource source,
        LogSourceOption option,
        ulong afterSequence,
        int generation,
        EngineLogPollResult poll)
    {
        if (_disposed
            || generation != Volatile.Read(ref _logGeneration)
            || !ReferenceEquals(Console.SelectedLogSource, option)
            || !ReferenceEquals(option.Source, source))
        {
            return;
        }

        if (poll.Records.Count > 0)
        {
            var batch = new List<EditorLogEntry>(poll.Records.Count);
            foreach (var record in poll.Records)
            {
                batch.Add(new EditorLogEntry(
                    ToTimestamp(record.TimestampUtcUs),
                    MapEngineLogLevel(record.Level),
                    record.Message,
                    Category: record.Category,
                    Source: record.Source,
                    IsVerbose: record.IsVerbose,
                    Flags: (EditorLogFlags)record.Flags,
                    FrameId: record.FrameId,
                    ThreadId: record.ThreadId,
                    ContextId: record.ContextId,
                    Stack: record.Stack));
            }

            BeginLogBatch();
            try
            {
                foreach (var entry in batch)
                    _workspace.Log.Write(entry);
            }
            finally
            {
                EndLogBatch();
            }
        }

        var lost = LostAfter(afterSequence, poll.Info);
        if (lost > 0)
        {
            _workspace.Log.Write(new EditorLogEntry(
                DateTimeOffset.Now,
                EditorLogLevel.Warning,
                NovaStrings.Format("console.engine.dropped", lost),
                Category: "Player",
                Source: "Player"));
        }

        option.Cursor = Math.Max(option.Cursor, poll.Info.NextSequence);
        option.NewestSequence = Math.Max(option.NewestSequence, poll.Info.NewestSequence);
        source.Commit(option.Cursor);
        var stateBefore = option.StateText;
        var nameBefore = option.DisplayName;
        option.UpdateFromSource();
        if (!string.Equals(stateBefore, option.StateText, StringComparison.Ordinal)
            || !string.Equals(nameBefore, option.DisplayName, StringComparison.Ordinal))
        {
            Console.NotifyLogSourceStateChanged();
        }

        if (poll.Error is not null)
        {
            if (!string.Equals(_remoteLogFault, poll.Error, StringComparison.Ordinal))
            {
                _remoteLogFault = poll.Error;
                var message = NovaStrings.Format("console.source.faulted", poll.Error);
                Console.SetRemoteLogStatus(message);
                _workspace.Log.Write(new EditorLogEntry(
                    DateTimeOffset.Now,
                    EditorLogLevel.Warning,
                    message,
                    Category: "Console",
                    Source: "Player"));
            }
            return;
        }

        if (source.State == EngineLogSourceState.Connected)
        {
            _remoteLogFault = null;
            Console.SetRemoteLogStatus(string.Empty);
        }
    }

    private void ApplyEngineLogPoll(
        NativeViewportFrameSource source,
        ulong afterSequence,
        int generation,
        EngineLogPollResult poll)
    {
        if (_disposed
            || generation != Volatile.Read(ref _logGeneration)
            || !ReferenceEquals(_workspace.ViewportFrameSource, source))
        {
            return;
        }

        if (poll.Error is not null)
        {
            ReportBridgeFault(poll.Error);
            return;
        }

        ReportBridgeFault(null);

        if (poll.Records.Count > 0)
        {
            var batch = new List<EditorLogEntry>(poll.Records.Count);
            foreach (var record in poll.Records)
            {
                batch.Add(new EditorLogEntry(
                    ToTimestamp(record.TimestampUtcUs),
                    MapEngineLogLevel(record.Level),
                    record.Message,
                    Category: record.Category,
                    Source: record.Source,
                    IsVerbose: record.IsVerbose,
                    Flags: (EditorLogFlags)record.Flags,
                    FrameId: record.FrameId,
                    ThreadId: record.ThreadId,
                    ContextId: record.ContextId,
                    Stack: record.Stack));
            }

            // Write through the service so snapshot replay and the dropped-line
            // channel stay authoritative; BeginLogBatch coalesces the whole
            // tick into one UI list notification instead of 32.
            BeginLogBatch();
            try
            {
                foreach (var entry in batch)
                    _workspace.Log.Write(entry);
            }
            finally
            {
                EndLogBatch();
            }
        }

        // droppedTotal is the native ring's cumulative overwrite counter; it
        // increments for every push after the ring first fills, even when the
        // overwritten record was already consumed. Report only the range the
        // cursor actually skipped.
        var lost = LostAfter(afterSequence, poll.Info);
        if (lost > 0)
        {
            _workspace.Log.Write(new EditorLogEntry(
                DateTimeOffset.Now,
                EditorLogLevel.Warning,
                NovaStrings.Format("console.engine.dropped", lost),
                Category: "Bridge",
                Source: "Engine"));
        }

        _engineLogSequence = Math.Max(
            _engineLogSequence,
            poll.Info.NextSequence);
        _engineLogNewestSequence = Math.Max(
            _engineLogNewestSequence,
            poll.Info.NewestSequence);
        foreach (var record in poll.Records)
            _engineLogSequence = Math.Max(_engineLogSequence, record.Sequence);
    }

    private static ulong LostAfter(ulong afterSequence, EngineLogPollInfo info)
    {
        if (afterSequence == 0 || info.OldestSequence == 0)
            return 0;

        var wanted = afterSequence + 1;
        if (wanted == 0 || info.OldestSequence <= wanted)
            return 0;

        return info.OldestSequence - wanted;
    }

    /// <summary>
    /// Edge-triggered bridge fault line: one entry per fault/recovery transition,
    /// never per 50 ms poll, and never through <c>ReportError</c>.
    /// </summary>
    private void ReportBridgeFault(string? error)
    {
        if (string.Equals(error, _engineLogFault, StringComparison.Ordinal))
            return;

        _engineLogFault = error;
        if (error is null)
        {
            _workspace.Log.Write(new EditorLogEntry(
                DateTimeOffset.Now,
                EditorLogLevel.Info,
                NovaStrings.Get("console.engine.recovered"),
                Category: "Bridge",
                Source: "Engine"));
            return;
        }

        _workspace.Log.Write(new EditorLogEntry(
            DateTimeOffset.Now,
            EditorLogLevel.Warning,
            NovaStrings.Format("console.engine.faulted", error),
            Category: "Bridge",
            Source: "Engine"));
    }

    /// <summary>Native microsecond UTC timestamp; display it in local time to match managed logs.</summary>
    private static DateTimeOffset ToTimestamp(long timestampUtcUs)
    {
        if (timestampUtcUs <= 0)
            return DateTimeOffset.Now;
        try
        {
            return DateTimeOffset.UnixEpoch
                .AddTicks(timestampUtcUs * 10L)
                .ToLocalTime();
        }
        catch (ArgumentOutOfRangeException)
        {
            return DateTimeOffset.Now;
        }
    }

    private static EditorLogLevel MapEngineLogLevel(byte level) => level switch
    {
        <= 2 => EditorLogLevel.Info,   // Trace / Debug / Info
        3 => EditorLogLevel.Warning,
        _ => EditorLogLevel.Error,     // Error / Critical / out-of-range
    };
}
