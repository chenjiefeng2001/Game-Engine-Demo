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
    View,
    Gimbal,
    Normal,
}

/// <summary>Explicit gizmo basis (Gimbal orientation).</summary>
public readonly record struct GizmoBasis(
    System.Numerics.Vector3 X, System.Numerics.Vector3 Y,
    System.Numerics.Vector3 Z)
{
    public static GizmoBasis Identity { get; } = new(
        System.Numerics.Vector3.UnitX,
        System.Numerics.Vector3.UnitY,
        System.Numerics.Vector3.UnitZ);
}

/// <summary>Gizmo pivot origin (Blender-style Median / Active / Individual / Bounds / Cursor).</summary>
public enum SceneViewportPivotMode
{
    Median,
    Active,
    Individual,
    Bounds,
    Cursor,
}

/// <summary>Ruler gesture: distance between two picks or an angle on three picks.</summary>
public enum SceneViewportMeasureMode
{
    Distance,
    Angle,
}

/// <summary>Marquee gesture used by box/lasso/circle selection.</summary>
public enum SceneViewportSelectionShape
{
    /// <summary>Axis-aligned rectangle (native region pick).</summary>
    Box,

    /// <summary>Freehand polygon; candidates are filtered by projected position.</summary>
    Lasso,

    /// <summary>Circle around the press point; candidates are filtered by projection.</summary>
    Circle,
}

/// <summary>Infinite grid plane orientation.</summary>
public enum SceneViewportGridPlane
{
    XZ,
    XY,
    YZ,
}

/// <summary>
/// Which normal drives the Normal transform orientation: the hit triangle
/// (face) normal or the nearest mesh vertex normal from the snap detail.
/// </summary>
public enum SceneViewportNormalSource
{
    /// <summary>Use the hit triangle's face normal (legacy behavior).</summary>
    Face,

    /// <summary>Use the nearest vertex normal from the snap detail.</summary>
    Vertex,
}

/// <summary>How a snapped translation resolves against the world grid.</summary>
public enum SceneViewportSnapMode
{
    /// <summary>Snap the resulting position to world-grid multiples.</summary>
    Absolute,

    /// <summary>Snap the drag delta to step multiples.</summary>
    Incremental,

    /// <summary>Project the moved pivot onto the picked surface plane.</summary>
    Surface,

    /// <summary>Snap the moved pivot to the nearest picked mesh vertex.</summary>
    Vertex,

    /// <summary>Snap the moved pivot to the nearest picked mesh edge.</summary>
    Edge,

    /// <summary>Snap the moved pivot to the hit triangle's face center.</summary>
    Face,
}

/// <summary>
/// Falloff curve used by proportional editing: the weight a neighbor keeps is
/// a function of its distance from the transform pivot.
/// </summary>
public enum SceneViewportFalloff
{
    /// <summary>Every neighbor keeps full weight until the radius boundary.</summary>
    Constant,

    /// <summary>Weight falls off linearly.</summary>
    Linear,

    /// <summary>Smooth step (3t^2 - 2t^3) falloff; Blender's default curve.</summary>
    Smooth,

    /// <summary>Quadratic falloff, tighter than linear near the pivot.</summary>
    Sharp,

    /// <summary>Spherical cross-section: sqrt(1 - t^2).</summary>
    Sphere,

    /// <summary>Square-root falloff: sqrt(1 - t).</summary>
    Root,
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
    bool ShowRenderStats,
    bool ShowSceneCounts,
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
            ShowRenderStats: capabilities.SupportsRenderStats && !tight,
            // Object/selection counts come from the managed document and the
            // presented frame metadata, so they remain meaningful offline and
            // only drop out when the capsule is too narrow for the full row.
            ShowSceneCounts: !tight,
            ShowSnapPreset: !tight);
    }

    public bool IsOverflowed(SceneViewportOverlayAction action)
        => Overflow.Contains(action);
}
