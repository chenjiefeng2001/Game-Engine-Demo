using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;

namespace AvaloniaEditor.Viewport;

public enum GizmoAxis
{
    None = -1,
    X = 0,
    Y = 1,
    Z = 2
}

public readonly record struct GizmoAxes(
    Vector2 Origin,
    Vector2 X,
    Vector2 Y,
    Vector2 Z,
    Vector3 WorldX,
    Vector3 WorldY,
    Vector3 WorldZ,
    bool XVisible,
    bool YVisible,
    bool ZVisible)
{
    public Vector2 GetScreenEnd(GizmoAxis axis) => axis switch
    {
        GizmoAxis.X => X,
        GizmoAxis.Y => Y,
        GizmoAxis.Z => Z,
        _ => Origin
    };

    public Vector3 GetWorldAxis(GizmoAxis axis) => axis switch
    {
        GizmoAxis.X => WorldX,
        GizmoAxis.Y => WorldY,
        GizmoAxis.Z => WorldZ,
        _ => Vector3.Zero
    };

    public bool IsVisible(GizmoAxis axis) => axis switch
    {
        GizmoAxis.X => XVisible,
        GizmoAxis.Y => YVisible,
        GizmoAxis.Z => ZVisible,
        _ => false
    };
}

public readonly record struct GizmoHit(GizmoAxis Axis, Vector2 ScreenDirection,
                                      Vector2 ScreenEnd);

public static class ViewportGizmoMath
{
    public const double HandleLengthPixels = 84.0;
    public const double HitThresholdPixels = 12.0;
    public const double TranslatePixelsPerUnit = 90.0;
    public const double RotateDegreesPerPixel = 0.5;
    public const double ScalePixelsPerFactor = 90.0;
    public const double MinimumScaleFactor = 0.01;
    private const double MinimumAxisPixels = 6.0;

    public static bool TryProjectToScreen(float[] viewProjection,
                                          Vector3 world,
                                          double width, double height,
                                          out Vector2 screen)
    {
        screen = default;
        if (viewProjection is null || viewProjection.Length < 16 ||
            width < 1 || height < 1)
            return false;
        double cx = viewProjection[0] * world.X + viewProjection[4] * world.Y +
                    viewProjection[8] * world.Z + viewProjection[12];
        double cy = viewProjection[1] * world.X + viewProjection[5] * world.Y +
                    viewProjection[9] * world.Z + viewProjection[13];
        double cw = viewProjection[3] * world.X + viewProjection[7] * world.Y +
                    viewProjection[11] * world.Z + viewProjection[15];
        if (!double.IsFinite(cw) || cw <= 0.0001) return false;
        double ndcX = cx / cw;
        double ndcY = cy / cw;
        if (!double.IsFinite(ndcX) || !double.IsFinite(ndcY)) return false;
        screen = new Vector2(
            (float)((ndcX * 0.5 + 0.5) * width),
            (float)((1.0 - (ndcY * 0.5 + 0.5)) * height));
        return float.IsFinite(screen.X) && float.IsFinite(screen.Y);
    }

    public static bool TryBuildAxes(float[] viewProjection,
                                     Vector3 worldOrigin,
                                     Quaternion worldRotation,
                                     ViewportCoordinateSpace coordinateSpace,
                                     ViewportTool tool,
                                     double width, double height,
                                     out GizmoAxes axes)
    {
        axes = default;
        if (!TryProjectToScreen(viewProjection, worldOrigin, width, height,
                                out var origin))
            return false;

        bool useLocal = tool == ViewportTool.Scale ||
                        coordinateSpace == ViewportCoordinateSpace.Local;
        Vector3 worldX = Vector3.UnitX;
        Vector3 worldY = Vector3.UnitY;
        Vector3 worldZ = Vector3.UnitZ;
        if (useLocal)
        {
            var rotation = Quaternion.Normalize(worldRotation);
            worldX = Vector3.Transform(Vector3.UnitX, rotation);
            worldY = Vector3.Transform(Vector3.UnitY, rotation);
            worldZ = Vector3.Transform(Vector3.UnitZ, rotation);
        }

        bool visibleX = TryBuildAxis(viewProjection, worldOrigin, worldX,
                                     origin, width, height, out var ex);
        bool visibleY = TryBuildAxis(viewProjection, worldOrigin, worldY,
                                     origin, width, height, out var ey);
        bool visibleZ = TryBuildAxis(viewProjection, worldOrigin, worldZ,
                                     origin, width, height, out var ez);
        if (!visibleX && !visibleY && !visibleZ) return false;

        axes = new GizmoAxes(origin, ex, ey, ez,
                             worldX, worldY, worldZ,
                             visibleX, visibleY, visibleZ);
        return true;
    }

    private static bool TryBuildAxis(float[] viewProjection,
                                     Vector3 worldOrigin,
                                     Vector3 worldAxis,
                                     Vector2 origin,
                                     double width, double height,
                                     out Vector2 end)
    {
        end = origin;
        if (!TryProjectToScreen(viewProjection, worldOrigin + worldAxis,
                                width, height, out var projectedEnd))
            return false;
        var direction = projectedEnd - origin;
        double length = direction.Length();
        if (!double.IsFinite(length) || length < MinimumAxisPixels) return false;
        direction /= (float)length;
        end = origin + direction * (float)HandleLengthPixels;
        return true;
    }

    public static bool TryHitAxis(GizmoAxes axes, Vector2 pointer,
                                  double threshold, out GizmoHit hit)
    {
        hit = default;
        GizmoAxis best = GizmoAxis.None;
        double bestDistance = threshold;
        for (int i = 0; i < 3; ++i)
        {
            var axis = (GizmoAxis)i;
            if (!axes.IsVisible(axis)) continue;
            double distance = DistanceToSegment(pointer, axes.Origin,
                                                axes.GetScreenEnd(axis));
            if (distance < bestDistance)
            {
                bestDistance = distance;
                best = axis;
            }
        }
        if (best == GizmoAxis.None) return false;
        var screenEnd = axes.GetScreenEnd(best);
        var direction = screenEnd - axes.Origin;
        double length = direction.Length();
        if (!double.IsFinite(length) || length < 1) return false;
        hit = new GizmoHit(best, direction / (float)length, screenEnd);
        return true;
    }

    public static double TranslateUnits(Vector2 pointerDelta,
                                        Vector2 axisScreenDirection)
        => Vector2.Dot(pointerDelta, axisScreenDirection) /
           TranslatePixelsPerUnit;

    public static double RotateDegrees(Vector2 pointerDelta,
                                       Vector2 axisScreenDirection)
        => Vector2.Dot(pointerDelta, axisScreenDirection) *
           RotateDegreesPerPixel;

    public static double ScaleFactor(Vector2 pointerDelta,
                                     Vector2 axisScreenDirection)
        => Math.Max(MinimumScaleFactor,
                    1.0 + Vector2.Dot(pointerDelta, axisScreenDirection) /
                          ScalePixelsPerFactor);

    public static float[] ApplyTranslate(ViewportWorldTransform parent,
                                         float[] localTransform,
                                         Vector3 worldAxis,
                                         double units)
    {
        if (localTransform is null || localTransform.Length < 9)
            throw new ArgumentException("local transform must contain 9 floats",
                                        nameof(localTransform));
        var result = (float[])localTransform.Clone();
        var delta = ViewportTransformMath.ParentInverseDirection(
            parent, worldAxis * (float)units);
        result[0] += delta.X;
        result[1] += delta.Y;
        result[2] += delta.Z;
        return result;
    }

    public static float[] ApplyTranslateVector(
        ViewportWorldTransform parent,
        float[] localTransform,
        Vector3 worldDelta)
    {
        if (localTransform is null || localTransform.Length < 9)
            throw new ArgumentException("local transform must contain 9 floats",
                                        nameof(localTransform));
        var result = (float[])localTransform.Clone();
        var delta = ViewportTransformMath.ParentInverseDirection(
            parent, worldDelta);
        result[0] += delta.X;
        result[1] += delta.Y;
        result[2] += delta.Z;
        return result;
    }

    public static float[] ApplyRotation(ViewportWorldTransform parent,
                                        float[] localTransform,
                                        Vector3 worldAxis,
                                        double degrees)
    {
        if (localTransform is null || localTransform.Length < 9)
            throw new ArgumentException("local transform must contain 9 floats",
                                        nameof(localTransform));
        var result = (float[])localTransform.Clone();
        if (!float.IsFinite((float)degrees) || worldAxis.LengthSquared() < 1e-12f)
            return result;
        var localPosition = new Vector3(localTransform[0], localTransform[1],
                                        localTransform[2]);
        var localRotation = ViewportTransformMath.QuaternionFromEulerDegrees(
            localTransform[3], localTransform[4], localTransform[5]);
        var worldRotation = Quaternion.Normalize(
            parent.Rotation * localRotation);
        var delta = Quaternion.CreateFromAxisAngle(
            Vector3.Normalize(worldAxis),
            (float)(degrees * Math.PI / 180.0));
        var newWorldRotation = Quaternion.Normalize(delta * worldRotation);
        var newLocalRotation = Quaternion.Normalize(
            Quaternion.Inverse(parent.Rotation) * newWorldRotation);
        var euler = ViewportTransformMath.EulerDegreesFromQuaternion(
            newLocalRotation);
        result[0] = localPosition.X;
        result[1] = localPosition.Y;
        result[2] = localPosition.Z;
        result[3] = euler.X;
        result[4] = euler.Y;
        result[5] = euler.Z;
        return result;
    }

    public static float[] ApplyLocalScale(float[] localTransform,
                                           GizmoAxis axis, double factor)
    {
        if (localTransform is null || localTransform.Length < 9)
            throw new ArgumentException("local transform must contain 9 floats",
                                        nameof(localTransform));
        var result = (float[])localTransform.Clone();
        if (axis is GizmoAxis.None) return result;
        int component = 6 + (int)axis;
        float clamped = (float)Math.Max(MinimumScaleFactor, factor);
        if (!float.IsFinite(clamped)) return result;
        result[component] = Math.Max((float)MinimumScaleFactor,
                                     result[component] * clamped);
        return result;
    }

    public static bool TryGetNormalizedDepth(float[] viewProjection,
                                             Vector3 world,
                                             out double depth)
    {
        depth = 0;
        if (viewProjection is null || viewProjection.Length < 16) return false;
        double clipZ = viewProjection[2] * world.X + viewProjection[6] * world.Y +
                       viewProjection[10] * world.Z + viewProjection[14];
        double clipW = viewProjection[3] * world.X + viewProjection[7] * world.Y +
                       viewProjection[11] * world.Z + viewProjection[15];
        if (!double.IsFinite(clipW) || clipW <= 0.00001) return false;
        double ndcZ = clipZ / clipW;
        depth = 0.5 + 0.5 * ndcZ;
        return double.IsFinite(depth) && depth >= 0.0 && depth <= 1.0;
    }

    public static bool TrySolvePlaneDrag(Vector2 pointerDelta,
                                         Vector2 screenDirectionA,
                                         Vector2 screenDirectionB,
                                         out double unitsA,
                                         out double unitsB)
    {
        unitsA = 0;
        unitsB = 0;
        double determinant = screenDirectionA.X * screenDirectionB.Y -
                             screenDirectionA.Y * screenDirectionB.X;
        if (Math.Abs(determinant) < 0.05) return false;
        double alongA = (pointerDelta.X * screenDirectionB.Y -
                         pointerDelta.Y * screenDirectionB.X) / determinant;
        double alongB = (screenDirectionA.X * pointerDelta.Y -
                         screenDirectionA.Y * pointerDelta.X) / determinant;
        unitsA = alongA / TranslatePixelsPerUnit;
        unitsB = alongB / TranslatePixelsPerUnit;
        return double.IsFinite(unitsA) && double.IsFinite(unitsB);
    }

    public static Vector3 SnapAxisDelta(Vector3 pivot, Vector3 worldDelta,
                                        Vector3 worldAxis, float step)
    {
        if (!float.IsFinite(step) || step <= 0 ||
            worldAxis.LengthSquared() < 1e-12f)
            return worldDelta;
        var axis = Vector3.Normalize(worldAxis);
        float current = Vector3.Dot(pivot, axis);
        float along = Vector3.Dot(worldDelta, axis);
        float target = MathF.Round((current + along) / step) * step;
        return worldDelta + axis * (target - current - along);
    }

    public static Vector3 SnapPlaneDelta(Vector3 pivot, Vector3 worldDelta,
                                         Vector3 axisA, Vector3 axisB,
                                         float step)
    {
        var snapped = SnapAxisDelta(pivot, worldDelta, axisA, step);
        return SnapAxisDelta(pivot, snapped, axisB, step);
    }

    public static Vector3 SnapWorldDelta(Vector3 pivot, Vector3 worldDelta,
                                         float step)
    {
        if (!float.IsFinite(step) || step <= 0) return worldDelta;
        float Snap(float value) => MathF.Round(value / step) * step;
        var target = pivot + worldDelta;
        return new Vector3(Snap(target.X) - pivot.X,
                           Snap(target.Y) - pivot.Y,
                           Snap(target.Z) - pivot.Z);
    }

    public static double SnapDegrees(double degrees, float step)
    {
        if (!double.IsFinite(step) || step <= 0) return degrees;
        return Math.Round(degrees / step) * step;
    }

    public static double SnapScaleFactor(double factor, float step)
    {
        if (!double.IsFinite(step) || step <= 0) return factor;
        return Math.Max(MinimumScaleFactor,
                        Math.Round(factor / step) * step);
    }

    public static double DistanceToSegment(Vector2 point, Vector2 a, Vector2 b)
    {
        var ab = b - a;
        double lengthSquared = Vector2.Dot(ab, ab);
        if (lengthSquared <= 1e-9) return (point - a).Length();
        double t = Vector2.Dot(point - a, ab) / lengthSquared;
        t = Math.Clamp(t, 0.0, 1.0);
        var projected = a + ab * (float)t;
        return (point - projected).Length();
    }

    public static IReadOnlyList<ulong> TopLevelSelection(
        IEnumerable<ulong> selectedEntityIds, Func<ulong, ulong> parentOf)
    {
        var selected = new HashSet<ulong>();
        foreach (ulong id in selectedEntityIds)
            if (id != 0) selected.Add(id);
        var result = new List<ulong>();
        foreach (ulong id in selected.OrderBy(id => id))
        {
            bool coveredByAncestor = false;
            ulong ancestor = parentOf(id);
            int depth = 0;
            while (ancestor != 0 && depth++ < 64)
            {
                if (ancestor == id) break;
                if (selected.Contains(ancestor))
                {
                    coveredByAncestor = true;
                    break;
                }
                ancestor = parentOf(ancestor);
            }
            if (!coveredByAncestor) result.Add(id);
        }
        return result;
    }

    public static Vector3 AggregatePivot(
        ViewportPivotMode mode,
        ViewportWorldTransform primary,
        IReadOnlyList<ViewportWorldTransform> worlds)
    {
        if (mode == ViewportPivotMode.Pivot || worlds.Count == 0)
            return primary.Position;
        var center = Vector3.Zero;
        foreach (var world in worlds) center += world.Position;
        return center / worlds.Count;
    }

    public static float[] ApplyWorldRotationAroundPivot(
        ViewportWorldTransform parent,
        float[] localTransform,
        ViewportWorldTransform world,
        Vector3 pivot,
        Vector3 worldAxis,
        double degrees)
    {
        if (localTransform is null || localTransform.Length < 9)
            throw new ArgumentException("local transform must contain 9 floats",
                                        nameof(localTransform));
        if (!float.IsFinite((float)degrees) ||
            worldAxis.LengthSquared() < 1e-12f)
            return (float[])localTransform.Clone();
        var delta = Quaternion.CreateFromAxisAngle(
            Vector3.Normalize(worldAxis),
            (float)(degrees * Math.PI / 180.0));
        var offset = world.Position - pivot;
        var newPosition = pivot + Vector3.Transform(offset, delta);
        var newWorld = new ViewportWorldTransform(
            newPosition,
            Quaternion.Normalize(delta * world.Rotation),
            world.Scale);
        return ViewportTransformMath.InverseCompose(parent, newWorld);
    }

    public static float[] ApplyWorldScaleAroundPivot(
        ViewportWorldTransform parent,
        float[] localTransform,
        ViewportWorldTransform world,
        Vector3 pivot,
        Vector3 worldAxis,
        GizmoAxis localAxis,
        double factor)
    {
        if (localTransform is null || localTransform.Length < 9)
            throw new ArgumentException("local transform must contain 9 floats",
                                        nameof(localTransform));
        var result = ApplyLocalScale(localTransform, localAxis, factor);
        if (worldAxis.LengthSquared() < 1e-12f) return result;
        double clamped = Math.Max(MinimumScaleFactor, factor);
        if (!double.IsFinite(clamped)) return result;
        var axis = Vector3.Normalize(worldAxis);
        var offset = world.Position - pivot;
        var along = Vector3.Dot(offset, axis);
        var newPosition = pivot + offset + axis * (float)(along * (clamped - 1.0));
        var localPosition = ViewportTransformMath.ParentInversePoint(
            parent, newPosition);
        result[0] = localPosition.X;
        result[1] = localPosition.Y;
        result[2] = localPosition.Z;
        return result;
    }

    public static float[] ApplyWorldPlaneScaleAroundPivot(
        ViewportWorldTransform parent,
        float[] localTransform,
        ViewportWorldTransform world,
        Vector3 pivot,
        Vector3 worldAxisA,
        Vector3 worldAxisB,
        GizmoAxis localAxisA,
        GizmoAxis localAxisB,
        double factor)
    {
        if (localTransform is null || localTransform.Length < 9)
            throw new ArgumentException("local transform must contain 9 floats",
                                        nameof(localTransform));
        var result = ApplyLocalScale(localTransform, localAxisA, factor);
        result = ApplyLocalScale(result, localAxisB, factor);
        double clamped = Math.Max(MinimumScaleFactor, factor);
        if (!double.IsFinite(clamped)) return result;
        var axisA = worldAxisA.LengthSquared() < 1e-12f
            ? Vector3.Zero : Vector3.Normalize(worldAxisA);
        var axisB = worldAxisB.LengthSquared() < 1e-12f
            ? Vector3.Zero : Vector3.Normalize(worldAxisB);
        var offset = world.Position - pivot;
        var alongA = Vector3.Dot(offset, axisA);
        var alongB = Vector3.Dot(offset, axisB);
        var newPosition = pivot + offset +
            axisA * (float)(alongA * (clamped - 1.0)) +
            axisB * (float)(alongB * (clamped - 1.0));
        var localPosition = ViewportTransformMath.ParentInversePoint(
            parent, newPosition);
        result[0] = localPosition.X;
        result[1] = localPosition.Y;
        result[2] = localPosition.Z;
        return result;
    }

    public static float[] ApplyWorldUniformScaleAroundPivot(
        ViewportWorldTransform parent,
        float[] localTransform,
        ViewportWorldTransform world,
        Vector3 pivot,
        double factor)
    {
        if (localTransform is null || localTransform.Length < 9)
            throw new ArgumentException("local transform must contain 9 floats",
                                        nameof(localTransform));
        var result = (float[])localTransform.Clone();
        double clamped = Math.Max(MinimumScaleFactor, factor);
        if (!double.IsFinite(clamped)) return result;
        for (int i = 6; i < 9; ++i)
            result[i] = Math.Max((float)MinimumScaleFactor,
                                 result[i] * (float)clamped);
        var newPosition = pivot +
            (world.Position - pivot) * (float)clamped;
        var localPosition = ViewportTransformMath.ParentInversePoint(
            parent, newPosition);
        result[0] = localPosition.X;
        result[1] = localPosition.Y;
        result[2] = localPosition.Z;
        return result;
    }
}
