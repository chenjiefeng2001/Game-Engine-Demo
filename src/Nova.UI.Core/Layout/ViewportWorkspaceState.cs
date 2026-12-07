using System.Numerics;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Layout;

/// <summary>
/// Persisted viewport authoring state (layout schema v7): named camera
/// bookmarks, the last completed ruler segment, the orbit-style preference and
/// the display preferences (grid, overlays, render mode, navigation hints)
/// survive a restart. Tool mode, selection and live game-view state stay
/// session-only on purpose. Kept in UI.Core so the layout serializer never
/// depends on the Views assembly.
/// </summary>
public sealed record ViewportWorkspaceState
{
    /// <summary>Null or empty means the bookmark list starts empty.</summary>
    public IReadOnlyList<ViewportCameraBookmark>? Bookmarks { get; init; }

    /// <summary>Start of the completed ruler segment; null when none is stored.</summary>
    public ViewportMeasurePoint? MeasureStart { get; init; }

    /// <summary>End of the completed ruler segment; null when none is stored.</summary>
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
    /// Native debug-overlay bit mask (bits 0..8). Null keeps the default set
    /// of origin axes, camera frustums and light icons.
    /// </summary>
    public int? OverlayMask { get; init; }

    /// <summary>
    /// Render mode name from <c>SceneViewportRenderMode.Names</c>. Null keeps
    /// Shaded; unknown names are normalized away instead of being restored.
    /// </summary>
    public string? RenderMode { get; init; }

    /// <summary>
    /// Numpad hint-strip preference. Null keeps it enabled; false stores an
    /// explicit opt-out.
    /// </summary>
    public bool? ShowNavigationHints { get; init; }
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
