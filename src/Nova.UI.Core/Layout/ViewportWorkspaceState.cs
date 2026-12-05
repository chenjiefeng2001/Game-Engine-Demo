using System.Numerics;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Layout;

/// <summary>
/// Persisted viewport authoring state (layout schema v6): named camera
/// bookmarks, the last completed ruler segment, and the orbit-style
/// preference survive a restart. Tool mode, selection and live game-view state
/// stay session-only on purpose. Kept in UI.Core so the layout serializer never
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
