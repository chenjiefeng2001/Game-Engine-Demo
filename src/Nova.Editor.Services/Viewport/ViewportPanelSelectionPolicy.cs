using System.Numerics;
using Nova.Editor.Services.Model;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Pure screen-space selection geometry shared by the scene panel and tests:
/// marquee region construction, origin/AABB projection tests and circle
/// sampling. Uses no Avalonia types.
/// </summary>
public static class ViewportPanelSelectionPolicy
{
    public static ViewportSelectionRegion BuildRegion(
        SceneViewportSelectionShape shape,
        Vector2 start,
        Vector2 end,
        IReadOnlyList<Vector2>? lassoPoints = null)
    {
        return shape switch
        {
            SceneViewportSelectionShape.Lasso => ViewportSelectionRegion.Lasso(
                start, end, lassoPoints?.ToList() ?? []),
            SceneViewportSelectionShape.Circle => ViewportSelectionRegion.Circle(
                start, (end - start).Length()),
            _ => ViewportSelectionRegion.Box(start, end),
        };
    }

    public static bool IsNodeOriginInsideRegion(
        ViewportSelectionRegion region,
        SceneNode node,
        float[] viewProjection,
        double paneX,
        double paneY,
        double paneWidth,
        double paneHeight)
    {
        ArgumentNullException.ThrowIfNull(node);
        var world = TransformGizmoMath.WorldTransform(node).Position;
        return IsWorldPointInsideRegion(region, world, viewProjection,
            paneX, paneY, paneWidth, paneHeight);
    }

    public static bool IsWorldPointInsideRegion(
        ViewportSelectionRegion region,
        Vector3 world,
        float[] viewProjection,
        double paneX,
        double paneY,
        double paneWidth,
        double paneHeight)
    {
        return TransformGizmoMath.TryProjectWorld(
                   viewProjection, world, (float)paneWidth,
                   (float)paneHeight, out var local) &&
               region.Contains(new Vector2(
                   local.X + (float)paneX, local.Y + (float)paneY));
    }

    public static bool AreBoundsInsideRegion(
        ViewportSelectionRegion region,
        Vector3 min,
        Vector3 max,
        float[] viewProjection,
        double paneX,
        double paneY,
        double paneWidth,
        double paneHeight)
    {
        var screenMin = new Vector2(float.MaxValue, float.MaxValue);
        var screenMax = new Vector2(float.MinValue, float.MinValue);
        foreach (var corner in SelectionBounds.Corners(min, max))
        {
            if (!TransformGizmoMath.TryProjectWorld(
                    viewProjection, corner, (float)paneWidth,
                    (float)paneHeight, out var local))
                return false;
            var screen = local + new Vector2((float)paneX, (float)paneY);
            screenMin = Vector2.Min(screenMin, screen);
            screenMax = Vector2.Max(screenMax, screen);
        }
        return region.ContainsBounds(screenMin, screenMax);
    }

    public static IReadOnlyList<Vector2> SampleCircle(
        Vector2 center, Vector2 edge, int segments = 48)
    {
        if (segments < 3)
            segments = 3;
        var radius = (edge - center).Length();
        var points = new List<Vector2>(segments);
        for (var i = 0; i < segments; i++)
        {
            var angle = Math.PI * 2d * i / segments;
            points.Add(new Vector2(
                center.X + (float)(Math.Cos(angle) * radius),
                center.Y + (float)(Math.Sin(angle) * radius)));
        }
        return points;
    }
}
