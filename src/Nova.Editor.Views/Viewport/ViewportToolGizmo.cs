using System.Numerics;
using System.Text.Json;
using Avalonia.Input;
using Nova.Editor.Views.ViewModels;

namespace Nova.Editor.Views.Viewport;

/// <summary>
/// v1.65 (op 128): one segment of a custom native gizmo. Endpoints are
/// normalized handle-space offsets relative to the pivot (1 unit equals the
/// native handle pixel size on the camera-facing plane; z runs along forward).
/// </summary>
public readonly record struct ViewportToolGizmoSegment(
    Vector3 From,
    Vector3 To,
    Vector4 Color,
    int Id = 0);

/// <summary>
/// v1.65 (op 128): shape supplied by an extension tool and drawn by the native
/// depth-aware two-pass gizmo path. A null pivot uses the selection/cursor
/// pivot; ActiveSegmentId selects the highlighted segment (-1 = none).
/// </summary>
public sealed record ViewportToolGizmoShape(
    IReadOnlyList<ViewportToolGizmoSegment> Segments,
    Vector3? Pivot = null,
    int ActiveSegmentId = -1);

public enum ViewportToolPointerPhase
{
    Press,
    Move,
    Release,
    Cancel,
}

/// <summary>
/// Pointer event routed to an active extension tool's Pointer handler. The
/// position is in physical pane pixels (top-left origin) and ViewProjection is
/// the active pane's 16-float column-major matrix, matching the built-in gizmo
/// hit test space so custom drag semantics stay aligned with the native view.
/// </summary>
public readonly record struct ViewportToolPointerEvent(
    ViewportToolPointerPhase Phase,
    Vector2 Position,
    float ViewportWidth,
    float ViewportHeight,
    float[] ViewProjection,
    KeyModifiers Modifiers);

internal static class ViewportToolGizmoSerializer
{
    public const int MaxSegments = 128;

    public static string? Serialize(ViewportToolGizmoShape? shape)
    {
        if (shape is null || shape.Segments is null ||
            shape.Segments.Count == 0 || shape.Segments.Count > MaxSegments)
        {
            return null;
        }
        if (shape.Pivot is { } pivot && !IsFinite(pivot))
            return null;
        var segments = new List<Dictionary<string, object?>>(shape.Segments.Count);
        foreach (var segment in shape.Segments)
        {
            if (!IsFinite(segment.From) || !IsFinite(segment.To) ||
                !IsFinite(segment.Color) ||
                segment.Color.X < 0f || segment.Color.X > 1f ||
                segment.Color.Y < 0f || segment.Color.Y > 1f ||
                segment.Color.Z < 0f || segment.Color.Z > 1f ||
                segment.Color.W < 0f || segment.Color.W > 1f)
            {
                return null;
            }
            segments.Add(new Dictionary<string, object?>
            {
                ["from"] = new[] { segment.From.X, segment.From.Y, segment.From.Z },
                ["to"] = new[] { segment.To.X, segment.To.Y, segment.To.Z },
                ["color"] = new[]
                {
                    segment.Color.X, segment.Color.Y,
                    segment.Color.Z, segment.Color.W,
                },
                ["id"] = segment.Id,
            });
        }
        var payload = new Dictionary<string, object?>
        {
            ["segments"] = segments,
            ["activeId"] = shape.ActiveSegmentId,
        };
        if (shape.Pivot is { } p)
            payload["pivot"] = new[] { p.X, p.Y, p.Z };
        return JsonSerializer.Serialize(payload);
    }

    private static bool IsFinite(Vector3 v)
        => float.IsFinite(v.X) && float.IsFinite(v.Y) && float.IsFinite(v.Z);

    private static bool IsFinite(Vector4 v)
        => float.IsFinite(v.X) && float.IsFinite(v.Y) &&
           float.IsFinite(v.Z) && float.IsFinite(v.W);
}
