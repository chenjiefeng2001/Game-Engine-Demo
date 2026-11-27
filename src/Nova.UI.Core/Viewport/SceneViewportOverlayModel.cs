namespace Nova.UI.Core.Viewport;

public enum SceneViewportTool
{
    Select,
    Move,
    Rotate,
    Scale,
}

public enum SceneViewportSpace
{
    World,
    Local,
}

/// <summary>Secondary actions that can move into the overflow menu.</summary>
public enum SceneViewportOverlayAction
{
    Space,
    Snap,
    Grid,
    Overlays,
    ViewMode,
    Camera,
    AxisIndicator,
}

/// <summary>
/// Responsive layout of the floating chrome. Width breakpoints are DIP and the
/// result is what the view binds to: at no width can the right capsule overlap
/// the transform capsule, because the overflow list absorbs the extras.
/// </summary>
public readonly record struct SceneViewportOverlayLayout(
    bool Compact,
    bool ShowToolLabels,
    IReadOnlyList<SceneViewportOverlayAction> Overflow,
    bool ShowStats,
    bool ShowDrawCalls,
    bool ShowSnapPreset)
{
    /// <summary>Below this width the right capsule folds into one overflow button.</summary>
    public const double CompactBreakpoint = 560d;

    /// <summary>Below this width the stats capsule drops the (unavailable) draw calls row.</summary>
    public const double TightBreakpoint = 400d;

    public static SceneViewportOverlayLayout Compute(
        double widthDip,
        ISceneViewportCapabilities capabilities)
    {
        ArgumentNullException.ThrowIfNull(capabilities);

        var width = double.IsFinite(widthDip) ? Math.Max(0d, widthDip) : 0d;
        var compact = width < CompactBreakpoint;
        var tight = width < TightBreakpoint;

        var overflow = new List<SceneViewportOverlayAction>(4);
        if (compact)
        {
            overflow.Add(SceneViewportOverlayAction.AxisIndicator);
            overflow.Add(SceneViewportOverlayAction.Camera);
        }

        if (tight)
            overflow.Add(SceneViewportOverlayAction.Snap);

        // Capability-gated actions never appear as clickable affordances.
        if (!capabilities.SupportsGrid)
            overflow.Add(SceneViewportOverlayAction.Grid);
        if (!capabilities.SupportsOverlays)
            overflow.Add(SceneViewportOverlayAction.Overlays);
        if (!capabilities.SupportsRenderModes)
            overflow.Add(SceneViewportOverlayAction.ViewMode);
        if (!capabilities.SupportsGizmoState)
            overflow.Add(SceneViewportOverlayAction.Space);

        return new SceneViewportOverlayLayout(
            Compact: compact,
            ShowToolLabels: !compact,
            Overflow: overflow,
            ShowStats: true,
            // Never pretend a number exists when the ABI does not export it.
            ShowDrawCalls: capabilities.SupportsDrawCallStats && !tight,
            ShowSnapPreset: !tight);
    }

    public bool IsOverflowed(SceneViewportOverlayAction action)
        => Overflow.Contains(action);
}
