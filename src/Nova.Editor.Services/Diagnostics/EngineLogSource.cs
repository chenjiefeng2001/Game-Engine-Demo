using Nova.Editor.Native;
using Nova.Editor.Services.Viewport;

namespace Nova.Editor.Services.Diagnostics;

/// <summary>Where a console stream comes from. The wire format is shared; only
/// the transport differs.</summary>
public enum EngineLogSourceKind
{
    Local,
    Player,
    Remote,
}

public enum EngineLogSourceState
{
    Disconnected,
    Connecting,
    Connected,
    Faulted,
}

/// <summary>
/// One pollable console stream. Local/direct engine records and remote player
/// records both satisfy this contract, so the shell's cursor and drop
/// accounting stay identical across transports.
/// </summary>
public interface IEngineLogSource : IDisposable
{
    string Id { get; }
    string DisplayName { get; }
    EngineLogSourceKind Kind { get; }
    EngineLogSourceState State { get; }
    string? LastError { get; }

    event EventHandler? StateChanged;

    bool TryPoll(
        ulong afterSequence,
        out IReadOnlyList<EngineLogRecordView> records,
        out EngineLogPollInfo info,
        out string? error);

    /// <summary>
    /// Retires records up to the cursor after the caller has committed them to
    /// the console. Remote queues stay intact when a poll result is discarded
    /// by a source switch or a concurrent clear.
    /// </summary>
    void Commit(ulong sequence);
}

/// <summary>
/// Adapter over the current native viewport host. The host can be replaced when
/// a project reopens; resolving it on every poll keeps the local option valid
/// without holding a disposed frame source.
/// </summary>
public sealed class LocalEngineLogSource : IEngineLogSource
{
    private readonly Func<NativeViewportFrameSource?> _resolve;

    public LocalEngineLogSource(Func<NativeViewportFrameSource?> resolve)
        => _resolve = resolve ?? throw new ArgumentNullException(nameof(resolve));

    public string Id => "local";

    public string DisplayName => "Local engine";

    public EngineLogSourceKind Kind => EngineLogSourceKind.Local;

    public EngineLogSourceState State
        => Current?.IsAvailable == true
            ? EngineLogSourceState.Connected
            : EngineLogSourceState.Disconnected;

    public string? LastError => null;

    public NativeViewportFrameSource? Current => _resolve();

    public bool IsAvailable => Current?.IsAvailable == true;

    public event EventHandler? StateChanged
    {
        add { }
        remove { }
    }

    public bool TryPoll(
        ulong afterSequence,
        out IReadOnlyList<EngineLogRecordView> records,
        out EngineLogPollInfo info,
        out string? error)
    {
        var source = Current;
        if (source is null)
        {
            records = [];
            info = default;
            error = null;
            return false;
        }

        return source.TryPollEngineLogs(afterSequence, out records, out info, out error);
    }

    public void Commit(ulong sequence)
    {
        // The native ring owns its own cursor; no transport-local retirement.
    }

    public void Dispose()
    {
        // The frame source is owned by EditorWorkspace, never by this adapter.
    }
}
