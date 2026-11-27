namespace Nova.UI.Core.Viewport;

public enum SceneViewportTick
{
    /// <summary>Not running, disposed, or the panel is not visible.</summary>
    Idle,

    /// <summary>Running but the last frame is already displayed: repaint only.</summary>
    PresentOnly,

    /// <summary>New frame (or a new HudDirty revision): pump and present.</summary>
    PumpAndPresent,
}

/// <summary>
/// Frame-scheduling policy for the Scene viewport. It replaces the fixed 33 ms
/// poll with three rules:
/// <list type="number">
///   <item>invisible or disposed ⇒ stop immediately (no timer keeps running);</item>
///   <item>a new frame id (or HudDirty revision) ⇒ pump and present;</item>
///   <item>otherwise ⇒ present-only / idle, never rebuild the bitmap.</item>
/// </list>
/// Tests drive it with synthetic frame ids, so the lifecycle is verifiable
/// without a window.
/// </summary>
public sealed class SceneViewportSchedule
{
    private bool _running;
    private bool _firstTick = true;
    private ulong _lastFrameId;
    private int _hudRevision = -1;
    private int _lastHudRevision = -1;

    public bool IsRunning => _running;

    public int Pumps { get; private set; }

    public int PresentOnlyTicks { get; private set; }

    public int Stops { get; private set; }

    public void Start()
    {
        _running = true;
        _firstTick = true;
    }

    public void Stop()
    {
        if (!_running)
            return;

        _running = false;
        Stops++;
    }

    /// <summary>Feeds the legacy HUD-dirty revision when the transport exposes it.</summary>
    public void ObserveHud(bool available, int revision)
        => _hudRevision = available ? revision : -1;

    public SceneViewportTick Evaluate(bool visible, bool disposed, ulong frameId)
    {
        if (disposed || !visible)
        {
            // "Immediately stop refreshing" — a hidden panel must not poll.
            Stop();
            return SceneViewportTick.Idle;
        }

        if (!_running)
            return SceneViewportTick.Idle;

        var hudChanged = _hudRevision >= 0 && _hudRevision != _lastHudRevision;
        var newFrame = _firstTick || frameId != _lastFrameId || hudChanged;
        _firstTick = false;

        if (newFrame)
        {
            _lastFrameId = frameId;
            _lastHudRevision = _hudRevision;
            Pumps++;
            return SceneViewportTick.PumpAndPresent;
        }

        PresentOnlyTicks++;
        return SceneViewportTick.PresentOnly;
    }
}
