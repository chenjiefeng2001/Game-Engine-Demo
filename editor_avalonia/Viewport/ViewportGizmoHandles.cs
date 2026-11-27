using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;

namespace AvaloniaEditor.Viewport;

public enum GizmoHandleKind
{
    None,
    Axis,
    Plane,
    Ring,
    Center
}

public readonly record struct GizmoHandleHit(
    GizmoHandleKind Kind,
    int AxisA,
    int AxisB,
    Vector3 WorldAxisA,
    Vector3 WorldAxisB,
    Vector2 ScreenDirectionA,
    Vector2 ScreenDirectionB,
    Vector2 Point);

/// <summary>
/// Shared screen-space handle geometry for translate/rotate/scale gizmos.
/// Drawing, hit testing and depth-occlusion visibility all consume this one
/// layout so there is exactly one handle/hit rule set.
/// </summary>
public sealed class GizmoHandleLayout
{
    public const double AxisLengthPixels = ViewportGizmoMath.HandleLengthPixels;
    public const double RotationRadiusPixels = 72.0;
    public const double PlaneInnerPixels = 18.0;
    public const double PlaneOuterPixels = 36.0;
    public const double CenterRadiusPixels = 9.0;
    public const int RotationSegments = 32;
    public const int AxisSamples = 5;

    public GizmoAxes Axes { get; }
    public Vector3[] WorldAxes { get; }
    public Vector2[] Labels { get; }
    public Vector2[][] Arrowheads { get; }
    public Vector2[][] Rings { get; }
    public Vector2[][] PlaneQuads { get; }
    public Vector2[][] AxisSamplePoints { get; }
    public Vector2[][] RingSamplePoints { get; }
    public Vector2[][] PlaneSamplePoints { get; }
    public Vector2 Center { get; }
    public bool CenterSampleVisible { get; private set; } = true;

    private readonly bool[][] _axisSampleVisible;
    private readonly bool[][] _ringSampleVisible;
    private readonly bool[][] _planeSampleVisible;

    private GizmoHandleLayout(
        GizmoAxes axes,
        Vector3[] worldAxes,
        Vector2[] labels,
        Vector2[][] arrowheads,
        Vector2[][] rings,
        Vector2[][] planeQuads,
        Vector2[][] axisSamples,
        Vector2[][] ringSamples,
        Vector2[][] planeSamples)
    {
        Axes = axes;
        WorldAxes = worldAxes;
        Labels = labels;
        Arrowheads = arrowheads;
        Rings = rings;
        PlaneQuads = planeQuads;
        AxisSamplePoints = axisSamples;
        RingSamplePoints = ringSamples;
        PlaneSamplePoints = planeSamples;
        Center = axes.Origin;
        _axisSampleVisible = CreateVisibility(AxisSamples);
        _ringSampleVisible = CreateVisibility(RotationSegments);
        _planeSampleVisible = CreateVisibility(5);
    }

    private static bool[][] CreateVisibility(int count)
    {
        var result = new bool[3][];
        for (int i = 0; i < 3; ++i)
        {
            result[i] = new bool[count];
            for (int j = 0; j < count; ++j) result[i][j] = true;
        }
        return result;
    }

    public GizmoHandleLayout Translated(Vector2 offset)
    {
        Vector2[] Shift(Vector2[] source)
        {
            var result = new Vector2[source.Length];
            for (int i = 0; i < source.Length; ++i) result[i] = source[i] + offset;
            return result;
        }
        Vector2[][] ShiftMany(Vector2[][] source)
        {
            var result = new Vector2[source.Length][];
            for (int i = 0; i < source.Length; ++i) result[i] = Shift(source[i]);
            return result;
        }
        var axes = Axes with
        {
            Origin = Axes.Origin + offset,
            X = Axes.X + offset,
            Y = Axes.Y + offset,
            Z = Axes.Z + offset
        };
        var layout = new GizmoHandleLayout(
            axes,
            (Vector3[])WorldAxes.Clone(),
            Shift(Labels),
            ShiftMany(Arrowheads),
            ShiftMany(Rings),
            ShiftMany(PlaneQuads),
            ShiftMany(AxisSamplePoints),
            ShiftMany(RingSamplePoints),
            ShiftMany(PlaneSamplePoints));
        return layout;
    }

    public bool IsAxisSampleVisible(int axis, int sample)
        => Axes.IsVisible((GizmoAxis)axis) && _axisSampleVisible[axis][sample];

    public bool IsRingSampleVisible(int axis, int sample)
        => _ringSampleVisible[axis][sample];

    public bool IsPlaneSampleVisible(int plane, int sample)
        => _planeSampleVisible[plane][sample];

    public bool IsCenterVisible => CenterSampleVisible;

    public bool IsAxisEndVisible(int axis)
        => AxisSamplePoints[axis].Length > 0 &&
           IsAxisSampleVisible(axis, AxisSamplePoints[axis].Length - 1);

    public bool IsPlaneHandleVisible(int plane)
    {
        if (!IsPlaneVisible(plane)) return false;
        for (int i = 0; i < PlaneSamplePoints[plane].Length; ++i)
            if (IsPlaneSampleVisible(plane, i)) return true;
        return false;
    }

    public static bool TryBuild(float[] viewProjection,
                                Vector3 pivot,
                                Quaternion worldRotation,
                                ViewportCoordinateSpace coordinateSpace,
                                ViewportTool tool,
                                double width, double height,
                                out GizmoHandleLayout layout)
    {
        layout = null!;
        if (!ViewportGizmoMath.TryBuildAxes(
                viewProjection, pivot, worldRotation, coordinateSpace, tool,
                width, height, out var axes))
            return false;

        var worldAxes = new[] { axes.WorldX, axes.WorldY, axes.WorldZ };
        var labels = new Vector2[3];
        var arrows = new Vector2[3][];
        var axisSamples = new Vector2[3][];
        for (int i = 0; i < 3; ++i)
        {
            var axis = (GizmoAxis)i;
            var end = axes.GetScreenEnd(axis);
            var direction = (end - axes.Origin);
            double length = direction.Length();
            if (!double.IsFinite(length) || length < 1)
            {
                labels[i] = axes.Origin;
                arrows[i] = Array.Empty<Vector2>();
                axisSamples[i] = Array.Empty<Vector2>();
                continue;
            }
            direction /= (float)length;
            labels[i] = end + direction * 13f;
            var perp = new Vector2(-direction.Y, direction.X) * 4.5f;
            var baseCenter = end - direction * 10f;
            arrows[i] = new[] { end, baseCenter + perp, baseCenter - perp };
            axisSamples[i] = new Vector2[AxisSamples];
            for (int s = 0; s < AxisSamples; ++s)
            {
                double t = 0.18 + 0.80 * s / (AxisSamples - 1);
                axisSamples[i][s] = axes.Origin +
                                    direction * (float)(AxisLengthPixels * t);
            }
        }

        var rings = new Vector2[3][];
        var ringSamples = new Vector2[3][];
        for (int i = 0; i < 3; ++i)
        {
            int b = (i + 1) % 3;
            int c = (i + 2) % 3;
            rings[i] = BuildRing(viewProjection, pivot, worldAxes[b], worldAxes[c],
                                 axes.Origin, width, height);
            ringSamples[i] = rings[i];
        }

        var planes = new Vector2[3][];
        var planeSamples = new Vector2[3][];
        int[] planeA = { 0, 0, 1 };
        int[] planeB = { 1, 2, 2 };
        for (int i = 0; i < 3; ++i)
        {
            planes[i] = BuildPlane(axes, planeA[i], planeB[i]);
            planeSamples[i] = BuildPlaneSamples(planes[i]);
        }

        layout = new GizmoHandleLayout(
            axes, worldAxes, labels, arrows, rings, planes,
            axisSamples, ringSamples, planeSamples);
        return true;
    }

    private static Vector2[] BuildRing(float[] viewProjection,
                                       Vector3 pivot,
                                       Vector3 worldA, Vector3 worldB,
                                       Vector2 origin,
                                       double width, double height)
    {
        var result = new Vector2[RotationSegments];
        if (!ViewportGizmoMath.TryProjectToScreen(
                viewProjection, pivot + worldA, width, height, out var projectedA) ||
            !ViewportGizmoMath.TryProjectToScreen(
                viewProjection, pivot + worldB, width, height, out var projectedB))
        {
            for (int i = 0; i < result.Length; ++i) result[i] = origin;
            return result;
        }
        var offsetA = projectedA - origin;
        var offsetB = projectedB - origin;
        double maxLength = Math.Max(offsetA.Length(), offsetB.Length());
        double scale = maxLength > 0.001
            ? RotationRadiusPixels / maxLength
            : 0.0;
        if (scale <= 0.0)
        {
            for (int i = 0; i < result.Length; ++i) result[i] = origin;
            return result;
        }
        for (int i = 0; i < result.Length; ++i)
        {
            double angle = i * Math.PI * 2.0 / result.Length;
            result[i] = origin +
                offsetA * (float)(Math.Cos(angle) * scale) +
                offsetB * (float)(Math.Sin(angle) * scale);
        }
        return result;
    }

    private static Vector2[] BuildPlane(GizmoAxes axes, int axisA, int axisB)
    {
        var origin = axes.Origin;
        var endA = axes.GetScreenEnd((GizmoAxis)axisA);
        var endB = axes.GetScreenEnd((GizmoAxis)axisB);
        var dirA = Normalize(endA - origin);
        var dirB = Normalize(endB - origin);
        if (dirA.LengthSquared() < 0.5f || dirB.LengthSquared() < 0.5f)
            return new[] { origin, origin, origin, origin };
        return new[]
        {
            origin + dirA * (float)PlaneInnerPixels + dirB * (float)PlaneInnerPixels,
            origin + dirA * (float)PlaneOuterPixels + dirB * (float)PlaneInnerPixels,
            origin + dirA * (float)PlaneOuterPixels + dirB * (float)PlaneOuterPixels,
            origin + dirA * (float)PlaneInnerPixels + dirB * (float)PlaneOuterPixels
        };
    }

    private static Vector2[] BuildPlaneSamples(Vector2[] quad)
    {
        var center = (quad[0] + quad[1] + quad[2] + quad[3]) / 4f;
        return new[] { center, quad[0], quad[1], quad[2], quad[3] };
    }

    private static Vector2 Normalize(Vector2 value)
    {
        double length = value.Length();
        return length > 0.001 && double.IsFinite(length)
            ? value / (float)length
            : Vector2.Zero;
    }

    public void ApplyDepthOcclusion(Func<Vector2, float?> depthAt,
                                    double pivotDepth, double bias)
    {
        if (depthAt is null) return;
        for (int axis = 0; axis < 3; ++axis)
        {
            for (int i = 0; i < AxisSamplePoints[axis].Length; ++i)
                _axisSampleVisible[axis][i] = !IsOccluded(
                    AxisSamplePoints[axis][i], depthAt, pivotDepth, bias);
        }
        for (int axis = 0; axis < 3; ++axis)
        {
            for (int i = 0; i < RingSamplePoints[axis].Length; ++i)
                _ringSampleVisible[axis][i] = !IsOccluded(
                    RingSamplePoints[axis][i], depthAt, pivotDepth, bias);
        }
        for (int plane = 0; plane < 3; ++plane)
        {
            for (int i = 0; i < PlaneSamplePoints[plane].Length; ++i)
                _planeSampleVisible[plane][i] = !IsOccluded(
                    PlaneSamplePoints[plane][i], depthAt, pivotDepth, bias);
        }
        // Screen-space center stays readable and hittable by policy.
        CenterSampleVisible = true;
    }

    private static bool IsOccluded(Vector2 point, Func<Vector2, float?> depthAt,
                                   double pivotDepth, double bias)
    {
        float? sample = depthAt(point);
        if (sample is null) return false;
        if (sample.Value >= 0.999999f) return false;
        return sample.Value + bias < pivotDepth;
    }

    public GizmoHandleHit? HitTest(Vector2 pointer, ViewportTool tool,
                                   double threshold)
    {
        if (tool == ViewportTool.Rotate)
        {
            if (TryHitRing(pointer, threshold, out var ringHit))
                return ringHit;
            if (CenterSampleVisible &&
                (pointer - Center).Length() <= CenterRadiusPixels + threshold)
            {
                return new GizmoHandleHit(GizmoHandleKind.Center, 0, 0,
                    Vector3.Zero, Vector3.Zero, Vector2.Zero, Vector2.Zero,
                    pointer);
            }
            return null;
        }

        if (TryHitAxis(pointer, threshold, out var axisHit))
            return axisHit;

        for (int plane = 0; plane < 3; ++plane)
        {
            if (!IsPlaneVisible(plane)) continue;
            if (!PointInQuad(pointer, PlaneQuads[plane])) continue;
            int a = plane == 2 ? 1 : 0;
            int b = plane == 0 ? 1 : 2;
            return PlaneHit(pointer, a, b);
        }

        if (CenterSampleVisible &&
            (pointer - Center).Length() <= CenterRadiusPixels + threshold)
        {
            return new GizmoHandleHit(GizmoHandleKind.Center, 0, 0,
                Vector3.Zero, Vector3.Zero, Vector2.Zero, Vector2.Zero,
                pointer);
        }
        return null;
    }

    private GizmoHandleHit PlaneHit(Vector2 pointer, int axisA, int axisB)
    {
        var dirA = ScreenDirection(axisA);
        var dirB = ScreenDirection(axisB);
        return new GizmoHandleHit(GizmoHandleKind.Plane, axisA, axisB,
            WorldAxes[axisA], WorldAxes[axisB], dirA, dirB, pointer);
    }

    private bool TryHitAxis(Vector2 pointer, double threshold,
                            out GizmoHandleHit hit)
    {
        hit = default;
        int bestAxis = -1;
        double bestDistance = threshold;
        for (int axis = 0; axis < 3; ++axis)
        {
            if (!Axes.IsVisible((GizmoAxis)axis)) continue;
            var points = AxisSamplePoints[axis];
            if (points.Length == 0) continue;
            double distance = DistanceToVisiblePolyline(
                pointer, points, axis, ring: false);
            if (IsAxisSampleVisible(axis, points.Length - 1))
                distance = Math.Min(distance,
                    (pointer - Labels[axis]).Length());
            if (distance < bestDistance)
            {
                bestDistance = distance;
                bestAxis = axis;
            }
        }
        if (bestAxis < 0) return false;
        hit = AxisHit(bestAxis, pointer);
        return true;
    }

    private GizmoHandleHit AxisHit(int axis, Vector2 pointer)
    {
        return new GizmoHandleHit(GizmoHandleKind.Axis, axis, -1,
            WorldAxes[axis], Vector3.Zero, ScreenDirection(axis),
            Vector2.Zero, pointer);
    }

    private bool TryHitRing(Vector2 pointer, double threshold,
                            out GizmoHandleHit hit)
    {
        hit = default;
        int bestAxis = -1;
        double bestDistance = threshold;
        for (int axis = 0; axis < 3; ++axis)
        {
            var points = RingSamplePoints[axis];
            double distance = DistanceToVisiblePolyline(
                pointer, points, axis, ring: true);
            if (distance < bestDistance)
            {
                bestDistance = distance;
                bestAxis = axis;
            }
        }
        if (bestAxis < 0) return false;
        hit = new GizmoHandleHit(GizmoHandleKind.Ring, bestAxis, -1,
            WorldAxes[bestAxis], Vector3.Zero, ScreenDirection(bestAxis),
            Vector2.Zero, pointer);
        return true;
    }

    private double DistanceToVisiblePolyline(Vector2 pointer,
                                            Vector2[] points,
                                            int axis, bool ring)
    {
        double best = double.MaxValue;
        int count = points.Length;
        if (count < 2) return best;
        int segments = ring ? count : count - 1;
        for (int i = 0; i < segments; ++i)
        {
            int next = (i + 1) % count;
            bool visible = ring
                ? IsRingSampleVisible(axis, i) || IsRingSampleVisible(axis, next)
                : IsAxisSampleVisible(axis, i) || IsAxisSampleVisible(axis, next);
            if (!visible) continue;
            double distance = ViewportGizmoMath.DistanceToSegment(
                pointer, points[i], points[next]);
            if (distance < best) best = distance;
        }
        return best;
    }

    private bool IsPlaneVisible(int plane)
    {
        if (plane == 0)
            return Axes.XVisible && Axes.YVisible;
        if (plane == 1)
            return Axes.XVisible && Axes.ZVisible;
        return Axes.YVisible && Axes.ZVisible;
    }

    private Vector2 ScreenDirection(int axis)
    {
        var end = Axes.GetScreenEnd((GizmoAxis)axis);
        return Normalize(end - Axes.Origin);
    }

    public static bool PointInQuad(Vector2 point, Vector2[] quad)
    {
        if (quad.Length < 4) return false;
        bool inside = false;
        for (int i = 0, j = 3; i < 4; j = i++)
        {
            var a = quad[i];
            var b = quad[j];
            bool intersects = (a.Y > point.Y) != (b.Y > point.Y) &&
                point.X < (b.X - a.X) * (point.Y - a.Y) /
                (b.Y - a.Y) + a.X;
            if (intersects) inside = !inside;
        }
        return inside;
    }

    public bool AnyHandleVisible(ViewportTool tool)
    {
        if (tool == ViewportTool.Rotate)
        {
            for (int axis = 0; axis < 3; ++axis)
                for (int i = 0; i < RingSamplePoints[axis].Length; ++i)
                    if (IsRingSampleVisible(axis, i)) return true;
            return CenterSampleVisible;
        }
        for (int axis = 0; axis < 3; ++axis)
        {
            if (!Axes.IsVisible((GizmoAxis)axis)) continue;
            for (int i = 0; i < AxisSamplePoints[axis].Length; ++i)
                if (IsAxisSampleVisible(axis, i)) return true;
        }
        for (int plane = 0; plane < 3; ++plane)
            if (IsPlaneVisible(plane))
                for (int i = 0; i < PlaneSamplePoints[plane].Length; ++i)
                    if (IsPlaneSampleVisible(plane, i)) return true;
        return CenterSampleVisible;
    }

    public bool TryGetScreenBounds(out Vector2 min, out Vector2 max)
    {
        var lo = new Vector2(float.MaxValue, float.MaxValue);
        var hi = new Vector2(float.MinValue, float.MinValue);
        bool any = false;
        void Add(Vector2 p)
        {
            lo = Vector2.Min(lo, p);
            hi = Vector2.Max(hi, p);
            any = true;
        }
        for (int axis = 0; axis < 3; ++axis)
        {
            if (!Axes.IsVisible((GizmoAxis)axis)) continue;
            Add(Axes.GetScreenEnd((GizmoAxis)axis));
            Add(Labels[axis]);
            foreach (var p in AxisSamplePoints[axis]) Add(p);
            foreach (var p in RingSamplePoints[axis]) Add(p);
        }
        for (int plane = 0; plane < 3; ++plane)
        {
            if (!IsPlaneVisible(plane)) continue;
            foreach (var p in PlaneQuads[plane]) Add(p);
        }
        Add(Center);
        min = lo;
        max = hi;
        return any;
    }
}
