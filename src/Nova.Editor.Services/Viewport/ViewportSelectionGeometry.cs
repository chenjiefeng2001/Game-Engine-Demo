using System.Numerics;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Screen-space region used by box, lasso and circle marquee selection.
/// Box regions are resolved by the native depth-tested region pick; lasso and
/// circle reuse that candidate set and then filter it with these predicates.
/// </summary>
public readonly record struct ViewportSelectionRegion(
    SceneViewportSelectionShape Shape,
    Vector2 Start,
    Vector2 End,
    IReadOnlyList<Vector2>? Points)
{
    public static ViewportSelectionRegion Box(Vector2 start, Vector2 end)
        => new(SceneViewportSelectionShape.Box, start, end, null);

    public static ViewportSelectionRegion Lasso(
        Vector2 start, Vector2 end, IReadOnlyList<Vector2> points)
        => new(SceneViewportSelectionShape.Lasso, start, end, points);

    public static ViewportSelectionRegion Circle(Vector2 center, float radius)
        => new(SceneViewportSelectionShape.Circle, center,
            center + new Vector2(radius, 0f), SampleCircle(center, radius));

    public Vector2 Min => Shape switch
    {
        SceneViewportSelectionShape.Box => new(
            Math.Min(Start.X, End.X), Math.Min(Start.Y, End.Y)),
        _ => BoundsMin(),
    };

    public Vector2 Max => Shape switch
    {
        SceneViewportSelectionShape.Box => new(
            Math.Max(Start.X, End.X), Math.Max(Start.Y, End.Y)),
        _ => BoundsMax(),
    };

    public float CircleRadius => Start == End ? 0f : (End - Start).Length();

    public bool Contains(Vector2 point) => Shape switch
    {
        SceneViewportSelectionShape.Box => ViewportSelectionGeometry.ContainsBox(
            point, Min, Max),
        SceneViewportSelectionShape.Circle => ViewportSelectionGeometry.ContainsCircle(
            point, Start, CircleRadius),
        SceneViewportSelectionShape.Lasso => ViewportSelectionGeometry.ContainsPolygon(
            point, Points ?? Array.Empty<Vector2>()),
        _ => false,
    };

    /// <summary>
    /// Enclose rule: the projected screen AABB must sit fully inside the
    /// gesture. Box regions are exact; circle is convex so checking the four
    /// corners is sufficient; concave lasso outlines use the same corners plus
    /// the center as a conservative approximation.
    /// </summary>
    public bool ContainsBounds(Vector2 min, Vector2 max)
    {
        var corners = new[]
        {
            new Vector2(min.X, min.Y),
            new Vector2(max.X, min.Y),
            new Vector2(min.X, max.Y),
            new Vector2(max.X, max.Y),
        };
        foreach (var corner in corners)
        {
            if (!Contains(corner))
                return false;
        }
        if (Shape == SceneViewportSelectionShape.Lasso)
            return Contains((min + max) * 0.5f);
        return true;
    }

    private Vector2 BoundsMin()
    {
        var points = Points;
        if (points is null || points.Count == 0)
            return new Vector2(Math.Min(Start.X, End.X), Math.Min(Start.Y, End.Y));
        var min = points[0];
        foreach (var p in points)
        {
            min = new Vector2(Math.Min(min.X, p.X), Math.Min(min.Y, p.Y));
        }
        return min;
    }

    private Vector2 BoundsMax()
    {
        var points = Points;
        if (points is null || points.Count == 0)
            return new Vector2(Math.Max(Start.X, End.X), Math.Max(Start.Y, End.Y));
        var max = points[0];
        foreach (var p in points)
        {
            max = new Vector2(Math.Max(max.X, p.X), Math.Max(max.Y, p.Y));
        }
        return max;
    }

    private static IReadOnlyList<Vector2> SampleCircle(Vector2 center, float radius)
    {
        const int segments = 48;
        var points = new Vector2[segments];
        for (var i = 0; i < segments; i++)
        {
            var angle = MathF.Tau * i / segments;
            points[i] = center + new Vector2(
                MathF.Cos(angle) * radius, MathF.Sin(angle) * radius);
        }
        return points;
    }
}

/// <summary>Pure screen-space containment predicates for marquee selection.</summary>
public static class ViewportSelectionGeometry
{
    public static bool ContainsBox(Vector2 point, Vector2 min, Vector2 max)
        => point.X >= min.X && point.X <= max.X &&
           point.Y >= min.Y && point.Y <= max.Y;

    public static bool ContainsCircle(Vector2 point, Vector2 center, float radius)
    {
        if (radius <= 0f)
            return false;
        var offset = point - center;
        return offset.LengthSquared() <= radius * radius;
    }

    /// <summary>Even-odd polygon test; works for concave lasso outlines.</summary>
    public static bool ContainsPolygon(Vector2 point, IReadOnlyList<Vector2> points)
    {
        if (points.Count < 3)
            return false;
        var inside = false;
        for (var i = 0; i < points.Count; i++)
        {
            var a = points[i];
            var b = points[(i + 1) % points.Count];
            if ((a.Y > point.Y) != (b.Y > point.Y) &&
                point.X < (b.X - a.X) * (point.Y - a.Y) /
                    (b.Y - a.Y) + a.X)
            {
                inside = !inside;
            }
        }
        return inside;
    }
}

/// <summary>
/// v1.33 native region-pick masks. Values match the frozen PICK arg0 modes so
/// the managed caller does not have to reference the native assembly.
/// </summary>
public static class ViewportRegionPickMask
{
    public const int Box = 1;
    public const int Circle = 2;
    public const int Polygon = 3;
    public const int MaxPolygonPoints = 256;

    /// <summary>
    /// Formats a lasso outline as the v1.33 wire string "x,y;x,y;...", scaling
    /// device-independent points into framebuffer pixels. Outlines longer than
    /// the native budget are evenly decimated (first and last preserved) so a
    /// long drag degrades smoothly instead of being rejected outright.
    /// </summary>
    public static string FormatPolygonWire(
        IReadOnlyList<Vector2> points, float scale = 1f)
    {
        if (points.Count < 3)
            return string.Empty;

        var count = points.Count;
        var builder = new System.Text.StringBuilder(
            Math.Min(count, MaxPolygonPoints) * 12);
        if (count <= MaxPolygonPoints)
        {
            for (var i = 0; i < count; i++)
                AppendPoint(builder, points[i], scale);
            return builder.ToString();
        }

        // Evenly resample to exactly the native budget, always keeping the
        // first and last outline point so the lasso stays visually closed.
        for (var i = 0; i < MaxPolygonPoints; i++)
        {
            var index = (int)Math.Round(
                i * (count - 1) / (double)(MaxPolygonPoints - 1));
            AppendPoint(builder, points[index], scale);
        }
        return builder.ToString();
    }

    private static void AppendPoint(
        System.Text.StringBuilder builder, Vector2 point, float scale)
    {
        if (builder.Length > 0)
            builder.Append(';');
        builder.Append((point.X * scale).ToString(
            System.Globalization.CultureInfo.InvariantCulture));
        builder.Append(',');
        builder.Append((point.Y * scale).ToString(
            System.Globalization.CultureInfo.InvariantCulture));
    }
}
