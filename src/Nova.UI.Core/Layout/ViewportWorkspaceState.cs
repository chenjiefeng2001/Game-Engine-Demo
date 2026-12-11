using System.Numerics;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Layout;

/// <summary>
/// Persisted viewport authoring state (layout schema v7, ruler list schema v8):
/// named camera bookmarks, completed ruler segments, the orbit-style
/// preference, the display preferences (grid, overlays, render mode,
/// navigation hints), the authoring 3D cursor and the quad presentation layout
/// survive a restart. Tool mode, selection and live game-view state stay
/// session-only on purpose. Kept
/// in UI.Core so the layout serializer never depends on the Views assembly.
/// </summary>
public sealed record ViewportWorkspaceState
{
    /// <summary>Null or empty means the bookmark list starts empty.</summary>
    public IReadOnlyList<ViewportCameraBookmark>? Bookmarks { get; init; }

    /// <summary>
    /// Completed ruler segments (schema v8). Null or empty means no annotation
    /// is stored. The list is capped by the layout validator.
    /// </summary>
    public IReadOnlyList<ViewportMeasureSegment>? Measurements { get; init; }

    /// <summary>
    /// Legacy v7 alias for the last completed segment. New layouts write the
    /// full <see cref="Measurements"/> list and mirror the last segment here so
    /// older readers and existing bindings keep working.
    /// </summary>
    public ViewportMeasurePoint? MeasureStart { get; init; }

    /// <summary>Legacy v7 alias for the last completed segment's end point.</summary>
    public ViewportMeasurePoint? MeasureEnd { get; init; }

    /// <summary>
    /// True keeps the classic turntable orbit (yaw around world up). False
    /// selects trackball orbit around the current screen axes. Missing fields
    /// from older layouts default to turntable.
    /// </summary>
    public bool TurntableOrbit { get; init; } = true;

    /// <summary>
    /// Grid visibility. Null keeps the session default (visible) so a layout
    /// that never touched the grid stores no redundant field.
    /// </summary>
    public bool? GridVisible { get; init; }

    /// <summary>
    /// Base world-space grid cell size. Null keeps the default of 1.
    /// </summary>
    public float? GridCellSize { get; init; }

    /// <summary>Grid line opacity in 0..1. Null keeps the default of 0.5.</summary>
    public float? GridOpacity { get; init; }

    /// <summary>Grid plane: 0 = XZ, 1 = XY, 2 = YZ. Null keeps XZ.</summary>
    public int? GridPlane { get; init; }

    /// <summary>
    /// Native debug-overlay bit mask (bits 0..13). Null keeps the default set
    /// of origin axes, camera frustums and light icons.
    /// </summary>
    public int? OverlayMask { get; init; }

    /// <summary>
    /// v1.37 overlay opacity multiplier in 0..1. Null keeps fully opaque.
    /// </summary>
    public float? OverlayOpacity { get; init; }

    /// <summary>
    /// v1.37 overlay tint preset name. Null keeps the neutral (untinted)
    /// default; unknown names are normalized away.
    /// </summary>
    public string? OverlayTint { get; init; }

    /// <summary>
    /// v1.37 screen-constant icon-marker scale in 0.25..4. Null keeps 1.
    /// </summary>
    public float? OverlayMarkerScale { get; init; }

    /// <summary>
    /// v1.39 overlay line width in 1..6 physical pixels. Null keeps 1.
    /// </summary>
    public float? OverlayLineWidth { get; init; }

    /// <summary>
    /// Render mode name from <c>SceneViewportRenderMode.Names</c>. Null keeps
    /// Shaded; unknown names are normalized away instead of being restored.
    /// </summary>
    public string? RenderMode { get; init; }

    /// <summary>
    /// v1.42: Shaded-channel screen-space AO toggle. Null keeps it disabled.
    /// </summary>
    public bool? SsaoEnabled { get; init; }

    /// <summary>
    /// v1.42: SSAO strength in 0..1. Null keeps the full default.
    /// </summary>
    public float? SsaoStrength { get; init; }

    /// <summary>
    /// Numpad hint-strip preference. Null keeps it enabled; false stores an
    /// explicit opt-out.
    /// </summary>
    public bool? ShowNavigationHints { get; init; }

    /// <summary>
    /// 3D cursor X. Null keeps the origin (0). The cursor is authoring state, so
    /// it survives a restart together with the other viewport preferences.
    /// </summary>
    public float? CursorX { get; init; }

    /// <summary>3D cursor Y. Null keeps the origin (0).</summary>
    public float? CursorY { get; init; }

    /// <summary>3D cursor Z. Null keeps the origin (0).</summary>
    public float? CursorZ { get; init; }

    /// <summary>Snap toggle. Null keeps the default (disabled).</summary>
    public bool? SnapEnabled { get; init; }

    /// <summary>
    /// Snap mode ordinal (Absolute first, then Incremental, Surface, Vertex,
    /// Edge, Face). Null keeps Absolute; unknown ordinals are normalized away.
    /// </summary>
    public int? SnapMode { get; init; }

    /// <summary>Translation snap step. Null keeps the 0.25 default.</summary>
    public float? SnapStep { get; init; }

    /// <summary>Rotation snap step in degrees. Null keeps the 15 default.</summary>
    public float? RotationSnapDegrees { get; init; }

    /// <summary>Scale snap step. Null keeps the 0.1 default.</summary>
    public float? ScaleSnapStep { get; init; }

    /// <summary>
    /// v1.40: concrete presentation layout id (0 single, 1 quad, 2 columns,
    /// 3 rows). Null falls back to <see cref="QuadView"/> for layouts written
    /// before v1.40.
    /// </summary>
    public int? LayoutMode { get; init; }

    /// <summary>
    /// Quad-view presentation. Null keeps the single full-frame layout. A host
    /// without quad-layout capability ignores the stored value at restore time.
    /// v1.40 keeps this for backward compatibility; <see cref="LayoutMode"/>
    /// wins when both are present.
    /// </summary>
    public bool? QuadView { get; init; }

    /// <summary>
    /// Active pane (1..4 for quad, 1..2 for two-pane layouts). Null keeps the
    /// first pane.
    /// </summary>
    public int? ActiveViewportSlot { get; init; }

    /// <summary>
    /// Vertical splitter fraction in 0.1..0.9. Null keeps 0.5. It drives the
    /// quad column split and the columns layout.
    /// </summary>
    public float? QuadSplitX { get; init; }

    /// <summary>
    /// Horizontal splitter fraction in 0.1..0.9. Null keeps 0.5. It drives the
    /// quad row split and the rows layout.
    /// </summary>
    public float? QuadSplitY { get; init; }

    /// <summary>
    /// Camera snapshots for quad panes 2..4, sorted by slot. Null keeps the
    /// one-time Top/Front/Right seed. Slot 1 is the live camera and is never
    /// stored here.
    /// </summary>
    public IReadOnlyList<ViewportSlotCamera>? SlotCameras { get; init; }
}

/// <summary>
/// Serializable world-space ruler point. A dedicated value type is used
/// instead of <see cref="Vector3"/> because System.Text.Json does not
/// serialize its public fields by default.
/// </summary>
public readonly record struct ViewportMeasurePoint(float X, float Y, float Z)
{
    public static ViewportMeasurePoint FromVector(Vector3 value)
        => new(value.X, value.Y, value.Z);

    public Vector3 ToVector() => new(X, Y, Z);
}

/// <summary>
/// A completed ruler annotation. A distance segment uses
/// <see cref="Start"/>..<see cref="End"/>. An angle segment additionally stores
/// the <see cref="Vertex"/> shared by both rays.
/// </summary>
public sealed record ViewportMeasureSegment(
    ViewportMeasurePoint Start,
    ViewportMeasurePoint End,
    ViewportMeasurePoint? Vertex = null)
{
    public double Length => Vector3.Distance(Start.ToVector(),
        End.ToVector());

    public bool IsAngle => Vertex is not null;

    /// <summary>
    /// Angle at the vertex between the two rays, in degrees. Returns zero for
    /// degenerate rays instead of inventing a direction.
    /// </summary>
    public double AngleDegrees
    {
        get
        {
            if (Vertex is not { } vertex)
                return 0d;
            var toStart = Start.ToVector() - vertex.ToVector();
            var toEnd = End.ToVector() - vertex.ToVector();
            var lengths = toStart.Length() * toEnd.Length();
            if (!float.IsFinite(lengths) || lengths <= 0f)
                return 0d;
            var cosine = Vector3.Dot(toStart, toEnd) / lengths;
            cosine = Math.Clamp(cosine, -1f, 1f);
            return Math.Acos(cosine) * (180d / Math.PI);
        }
    }
}
