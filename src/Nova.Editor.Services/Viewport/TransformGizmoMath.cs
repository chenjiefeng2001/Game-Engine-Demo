using System.Numerics;
using Nova.Editor.Services.Model;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Framework-neutral gizmo maths shared by the viewport. It mirrors the VP4
/// math but operates on the authoritative managed Transform properties.
/// </summary>
public readonly record struct GizmoWorldTransform(
    Vector3 Position, Quaternion Rotation, Vector3 Scale)
{
    public static GizmoWorldTransform Identity { get; } =
        new(Vector3.Zero, Quaternion.Identity, Vector3.One);
}

public readonly record struct GizmoAxes(
    Vector2 Origin, Vector2 X, Vector2 Y, Vector2 Z,
    Vector3 WorldX, Vector3 WorldY, Vector3 WorldZ,
    bool XVisible, bool YVisible, bool ZVisible)
{
    public Vector2 End(int axis) => axis switch
    {
        0 => X,
        1 => Y,
        2 => Z,
        _ => Origin,
    };

    public Vector3 WorldAxis(int axis) => axis switch
    {
        0 => WorldX,
        1 => WorldY,
        2 => WorldZ,
        _ => Vector3.Zero,
    };

    public bool Visible(int axis) => axis switch
    {
        0 => XVisible,
        1 => YVisible,
        2 => ZVisible,
        _ => false,
    };
}

public readonly record struct GizmoHit(
    int Axis, Vector2 ScreenDirection, bool IsCenter = false, int Plane = -1,
    bool IsRing = false);

/// <summary>
/// Double-precision transform snapshot with an existence mask. Missing native
/// Transform properties stay missing during preview/cancel instead of being
/// silently created or quantized through float.
/// </summary>
public sealed record TransformSnapshot(IReadOnlyList<double> Values, IReadOnlyList<bool> Exists)
{
    public static TransformSnapshot FromValues(double[] values)
        => new(values.ToArray(), Enumerable.Repeat(true, values.Length).ToArray());

    public TransformSnapshot WithValues(double[] values)
        => new(values.ToArray(), Exists.ToArray());

    public double this[int index] => Values[index];
    public bool HasProperty(int index) => Exists[index];
}

public static class TransformGizmoMath
{
    public const float HandleLengthPixels = 84f;
    public const float HitThresholdPixels = 12f;
    public const float MinHandlePixels = 38f;
    public const float MaxHandlePixels = 70f;
    public const float HandleSizeFactor = 0.09f;
    public const float CenterHitRadiusPixels = 9f;
    public const float MinimumAxisPixels = 6f;
    public const float TranslatePixelsPerUnit = 90f;
    public const float RotateDegreesPerPixel = 0.5f;
    public const float ScalePixelsPerFactor = 90f;
    public const float MinimumScaleFactor = 0.01f;

    private static readonly string[] TransformKeys =
    [
        "position.x", "position.y", "position.z",
        "rotation.x", "rotation.y", "rotation.z",
        "scale.x", "scale.y", "scale.z",
    ];

    public static float ClampHandleLength(float minViewportDimension)
        => Math.Clamp(minViewportDimension * HandleSizeFactor,
                      MinHandlePixels, MaxHandlePixels);

    public static GizmoWorldTransform WorldTransform(SceneNode node)
    {
        var world = node.Parent is null
            ? GizmoWorldTransform.Identity
            : WorldTransform(node.Parent);
        var local = ReadTransform(node);
        var localPosition = new Vector3((float)local[0], (float)local[1], (float)local[2]);
        var localRotation = QuaternionFromEuler((float)local[3], (float)local[4], (float)local[5]);
        var localScale = new Vector3((float)local[6], (float)local[7], (float)local[8]);
        var position = world.Position + Vector3.Transform(localPosition * world.Scale,
            world.Rotation);
        return new GizmoWorldTransform(
            position,
            Quaternion.Normalize(world.Rotation * localRotation),
            world.Scale * localScale);
    }

    public static Vector3 Pivot(IEnumerable<SceneNode> nodes)
    {
        var sum = Vector3.Zero;
        var count = 0;
        foreach (var node in nodes)
        {
            sum += WorldTransform(node).Position;
            count++;
        }
        return count == 0 ? Vector3.Zero : sum / count;
    }

    public static TransformSnapshot TranslateWorld(SceneNode node, Vector3 worldDelta)
    {
        var parent = node.Parent is null
            ? GizmoWorldTransform.Identity : WorldTransform(node.Parent);
        var local = ReadTransform(node);
        var values = local.Values.ToArray();
        var delta = ParentInverseDirection(parent, worldDelta);
        values[0] += delta.X;
        values[1] += delta.Y;
        values[2] += delta.Z;
        return local.WithValues(values);
    }

    /// <summary>
    /// Snaps the resulting position to world-grid multiples (absolute snap):
    /// the object lands on the same grid regardless of where it started.
    /// </summary>
    public static Vector3 SnapWorldDelta(Vector3 pivot, Vector3 worldDelta,
        float step)
    {
        if (!float.IsFinite(step) || step <= 0f) return worldDelta;
        var target = pivot + worldDelta;
        return new Vector3(
            MathF.Round(target.X / step) * step - pivot.X,
            MathF.Round(target.Y / step) * step - pivot.Y,
            MathF.Round(target.Z / step) * step - pivot.Z);
    }

    /// <summary>
    /// Snaps the drag delta itself (incremental snap): every step moves a fixed
    /// distance, without pulling the object onto the world grid.
    /// </summary>
    public static Vector3 SnapWorldDeltaIncremental(Vector3 worldDelta,
        float step)
    {
        if (!float.IsFinite(step) || step <= 0f) return worldDelta;
        return new Vector3(
            MathF.Round(worldDelta.X / step) * step,
            MathF.Round(worldDelta.Y / step) * step,
            MathF.Round(worldDelta.Z / step) * step);
    }

    /// <summary>
    /// Snaps a single constrained axis. Absolute mode puts the pivot's world
    /// coordinate on the grid; incremental mode rounds the amount moved.
    /// </summary>
    public static float SnapAxisUnits(Vector3 pivot, Vector3 worldAxis,
        float units, float step, bool absolute)
    {
        if (!float.IsFinite(step) || step <= 0f) return units;
        var axis = worldAxis.LengthSquared() > 1e-8f
            ? Vector3.Normalize(worldAxis)
            : Vector3.UnitX;
        if (!absolute)
            return MathF.Round(units / step) * step;
        var snapped = SnapWorldDelta(pivot, axis * units, step);
        return Vector3.Dot(snapped, axis);
    }

    /// <summary>
    /// Projects the moved pivot onto the picked surface plane. This is the
    /// planar Surface snap: the object slides on the last picked triangle's
    /// plane instead of the world grid.
    /// </summary>
    public static Vector3 SnapWorldDeltaToPlane(
        Vector3 pivot, Vector3 worldDelta, Vector3 planePoint,
        Vector3 planeNormal)
    {
        var normal = NormalizeOr(planeNormal, Vector3.UnitY);
        var target = pivot + worldDelta;
        var offset = Vector3.Dot(target - planePoint, normal);
        return worldDelta - normal * offset;
    }

    /// <summary>Snap the moved pivot exactly to a picked mesh vertex.</summary>
    public static Vector3 SnapWorldDeltaToPoint(Vector3 pivot, Vector3 point)
        => point - pivot;

    /// <summary>Snap the moved pivot to the closest point on a picked edge.</summary>
    public static Vector3 SnapWorldDeltaToEdge(
        Vector3 pivot, Vector3 target, Vector3 edgeA, Vector3 edgeB)
    {
        var edge = edgeB - edgeA;
        var lengthSq = edge.LengthSquared();
        if (lengthSq < 1e-8f)
            return edgeA - pivot;
        var t = Math.Clamp(
            Vector3.Dot(target - edgeA, edge) / lengthSq, 0f, 1f);
        return edgeA + edge * t - pivot;
    }

    /// <summary>
    /// Resolves a picked surface point through the active snap mode. Surface
    /// snap keeps the hit (it is already on the triangle); vertex/edge/face
    /// snap moves the annotation to the native-reported vertex, closest edge
    /// point or face center; absolute snap rounds the world coordinates to the
    /// grid step. Incremental snap is delta-based, so a single placed point
    /// stays where it was picked.
    /// </summary>
    public static Vector3 SnapPickPoint(
        Vector3 point, Vector3 vertex, Vector3 face, Vector3 edgeA,
        Vector3 edgeB, SceneViewportSnapMode mode, float step)
    {
        switch (mode)
        {
            case SceneViewportSnapMode.Vertex:
                return vertex;
            case SceneViewportSnapMode.Face:
                return face;
            case SceneViewportSnapMode.Edge:
                return ClosestPointOnSegment(point, edgeA, edgeB);
            case SceneViewportSnapMode.Absolute:
                if (!float.IsFinite(step) || step <= 0f)
                    return point;
                return new Vector3(
                    MathF.Round(point.X / step) * step,
                    MathF.Round(point.Y / step) * step,
                    MathF.Round(point.Z / step) * step);
            default:
                return point;
        }
    }

    private static Vector3 ClosestPointOnSegment(
        Vector3 point, Vector3 edgeA, Vector3 edgeB)
    {
        var edge = edgeB - edgeA;
        var lengthSq = edge.LengthSquared();
        if (lengthSq < 1e-8f)
            return edgeA;
        var t = Math.Clamp(
            Vector3.Dot(point - edgeA, edge) / lengthSq, 0f, 1f);
        return edgeA + edge * t;
    }

    public static TransformSnapshot RotateAroundPivot(SceneNode node, Vector3 pivot,
        Vector3 worldAxis, float degrees)
    {
        var parent = node.Parent is null
            ? GizmoWorldTransform.Identity : WorldTransform(node.Parent);
        var world = WorldTransform(node);
        var local = ReadTransform(node);
        var delta = Quaternion.CreateFromAxisAngle(Vector3.Normalize(worldAxis),
            degrees * MathF.PI / 180f);
        var position = pivot + Vector3.Transform(world.Position - pivot, delta);
        var newWorld = new GizmoWorldTransform(
            position,
            Quaternion.Normalize(delta * world.Rotation),
            world.Scale);
        return InverseCompose(parent, newWorld, local);
    }

    public static TransformSnapshot ScaleAroundPivot(SceneNode node, Vector3 pivot,
        int localAxis, Vector3 worldAxis, float factor, bool uniform)
    {
        var parent = node.Parent is null
            ? GizmoWorldTransform.Identity : WorldTransform(node.Parent);
        var world = WorldTransform(node);
        var local = ReadTransform(node);
        var values = local.Values.ToArray();
        factor = Math.Max(MinimumScaleFactor, factor);
        if (uniform)
        {
            for (var index = 6; index < 9; index++)
                values[index] = Math.Max(MinimumScaleFactor, values[index] * factor);
            var position = pivot + (world.Position - pivot) * factor;
            var localPosition = ParentInversePoint(parent, position);
            values[0] = localPosition.X;
            values[1] = localPosition.Y;
            values[2] = localPosition.Z;
            return local.WithValues(values);
        }

        values[6 + localAxis] = Math.Max(MinimumScaleFactor,
            values[6 + localAxis] * factor);
        var axis = Vector3.Normalize(worldAxis);
        var offset = world.Position - pivot;
        var along = Vector3.Dot(offset, axis);
        var newPosition = pivot + offset + axis * (along * (factor - 1f));
        var newLocalPosition = ParentInversePoint(parent, newPosition);
        values[0] = newLocalPosition.X;
        values[1] = newLocalPosition.Y;
        values[2] = newLocalPosition.Z;
        return local.WithValues(values);
    }

    /// <summary>
    /// Scales the two local axes perpendicular to
    /// <paramref name="excludedAxis"/> (Shift+axis scale lock) while leaving
    /// the excluded axis untouched. The pivot offset is scaled along the two
    /// world-space axes so a scaled group still expands around the shared
    /// pivot.
    /// </summary>
    public static TransformSnapshot ScalePlaneAroundPivot(SceneNode node,
        Vector3 pivot, int excludedAxis, Vector3 worldAxisA, Vector3 worldAxisB,
        float factor)
    {
        var parent = node.Parent is null
            ? GizmoWorldTransform.Identity : WorldTransform(node.Parent);
        var world = WorldTransform(node);
        var local = ReadTransform(node);
        var values = local.Values.ToArray();
        factor = Math.Max(MinimumScaleFactor, factor);
        for (var axis = 0; axis < 3; axis++)
        {
            if (axis == excludedAxis) continue;
            values[6 + axis] = Math.Max(MinimumScaleFactor,
                values[6 + axis] * factor);
        }

        var first = NormalizeOr(worldAxisA, Vector3.UnitX);
        var second = NormalizeOr(worldAxisB, Vector3.UnitY);
        var offset = world.Position - pivot;
        var newPosition = pivot + offset +
            first * (Vector3.Dot(offset, first) * (factor - 1f)) +
            second * (Vector3.Dot(offset, second) * (factor - 1f));
        var newLocalPosition = ParentInversePoint(parent, newPosition);
        values[0] = newLocalPosition.X;
        values[1] = newLocalPosition.Y;
        values[2] = newLocalPosition.Z;
        return local.WithValues(values);
    }

    private static TransformSnapshot InverseCompose(GizmoWorldTransform parent,
        GizmoWorldTransform world, TransformSnapshot source)
    {
        var position = ParentInversePoint(parent, world.Position);
        var rotation = Quaternion.Normalize(
            Quaternion.Inverse(parent.Rotation) * world.Rotation);
        var euler = EulerFromQuaternion(rotation);
        return source.WithValues(
        [
            position.X, position.Y, position.Z,
            euler.X, euler.Y, euler.Z,
            world.Scale.X / Safe(parent.Scale.X),
            world.Scale.Y / Safe(parent.Scale.Y),
            world.Scale.Z / Safe(parent.Scale.Z),
        ]);
    }

    private static Vector3 ParentInversePoint(GizmoWorldTransform parent,
        Vector3 worldPoint)
        => ParentInverseDirection(parent, worldPoint - parent.Position);

    public static TransformSnapshot ReadTransform(SceneNode node)
    {
        var values = new double[TransformKeys.Length];
        var exists = new bool[TransformKeys.Length];
        for (var index = 0; index < TransformKeys.Length; index++)
        {
            exists[index] = node.HasProperty(TransformKeys[index]);
            values[index] = Number(node, TransformKeys[index], index >= 6 ? 1d : 0d);
        }
        return new TransformSnapshot(values, exists);
    }

    /// <summary>
    /// Builds a transform snapshot whose local Euler rotation produces the
    /// requested world rotation under the node's current parent. Position and
    /// scale are preserved, and the existence mask is kept so nodes without
    /// rotation properties are not silently given new ones.
    /// </summary>
    public static TransformSnapshot AlignWorldRotation(
        SceneNode node, Quaternion worldRotation)
    {
        var parent = node.Parent;
        var parentRotation = parent is null
            ? Quaternion.Identity
            : WorldTransform(parent).Rotation;
        var local = Quaternion.Normalize(
            Quaternion.Inverse(parentRotation) *
            Quaternion.Normalize(worldRotation));
        var euler = EulerFromQuaternion(local);
        var source = ReadTransform(node);
        var values = new double[TransformKeys.Length];
        for (var index = 0; index < values.Length; index++)
            values[index] = source[index];
        values[3] = euler.X;
        values[4] = euler.Y;
        values[5] = euler.Z;
        return source.WithValues(values);
    }

    public static bool WritePreview(SceneNode node, TransformSnapshot transform)
    {
        var changed = false;
        for (var index = 0; index < TransformKeys.Length; index++)
        {
            var key = TransformKeys[index];
            if (!transform.HasProperty(index))
            {
                if (node.RemoveProperty(key))
                    changed = true;
                continue;
            }

            var value = index >= 6
                ? Math.Max(MinimumScaleFactor, transform[index])
                : transform[index];
            if (node.HasProperty(key) && Equals(node.GetProperty(key), value))
                continue;
            node.SetProperty(key, value);
            changed = true;
        }
        return changed;
    }

    public static bool TryBuildAxes(float[] viewProjection,
        Vector3 worldOrigin, Quaternion rotation, bool localSpace,
        float width, float height, out GizmoAxes axes)
        => TryBuildAxes(viewProjection, worldOrigin, rotation, localSpace,
            viewSpace: false, width, height, out axes);

    /// <summary>
    /// Builds the hit-test axes. Local uses the primary's basis; View uses the
    /// camera right/up/forward basis so the X/Y handles track the screen.
    /// Scale never reaches the View branch (the policy keeps it local).
    /// </summary>
    public static bool TryBuildAxes(float[] viewProjection,
        Vector3 worldOrigin, Quaternion rotation, bool localSpace,
        bool viewSpace, float width, float height, out GizmoAxes axes)
    {
        axes = default;
        if (!TryProject(viewProjection, worldOrigin, width, height, out _))
            return false;
        var worldX = Vector3.UnitX;
        var worldY = Vector3.UnitY;
        var worldZ = Vector3.UnitZ;
        if (localSpace)
        {
            rotation = Quaternion.Normalize(rotation);
            worldX = Vector3.Transform(Vector3.UnitX, rotation);
            worldY = Vector3.Transform(Vector3.UnitY, rotation);
            worldZ = Vector3.Transform(Vector3.UnitZ, rotation);
        }
        else if (viewSpace &&
                 TryGetCameraPlane(viewProjection, worldOrigin, width, height,
                     out var cameraRight, out var cameraUp, out _, out _))
        {
            worldX = cameraRight;
            worldY = cameraUp;
            // Match the native ScreenGizmoViewBasis: Z points along the view
            // direction, so it foreshortens to a point and is not draggable.
            worldZ = Vector3.Normalize(Vector3.Cross(worldY, worldX));
        }
        return TryBuildAxesWithBasis(
            viewProjection, worldOrigin, worldX, worldY, worldZ,
            width, height, out axes);
    }

    /// <summary>
    /// Builds hit-test axes from an explicit basis. Gimbal orientation uses
    /// this so the managed hit test and the native-drawn basis are the same
    /// three vectors.
    /// </summary>
    public static bool TryBuildAxesWithBasis(float[] viewProjection,
        Vector3 worldOrigin, Vector3 worldX, Vector3 worldY, Vector3 worldZ,
        float width, float height, out GizmoAxes axes)
    {
        axes = default;
        if (!TryProject(viewProjection, worldOrigin, width, height, out var origin))
            return false;
        worldX = NormalizeOr(worldX, Vector3.UnitX);
        worldY = NormalizeOr(worldY, Vector3.UnitY);
        worldZ = NormalizeOr(worldZ, Vector3.UnitZ);
        var handleLength = ClampHandleLength(Math.Min(width, height));
        var visibleX = TryAxis(viewProjection, worldOrigin, worldX, origin,
            width, height, handleLength, out var endX);
        var visibleY = TryAxis(viewProjection, worldOrigin, worldY, origin,
            width, height, handleLength, out var endY);
        var visibleZ = TryAxis(viewProjection, worldOrigin, worldZ, origin,
            width, height, handleLength, out var endZ);
        if (!visibleX && !visibleY && !visibleZ) return false;
        axes = new GizmoAxes(origin, endX, endY, endZ, worldX, worldY, worldZ,
            visibleX, visibleY, visibleZ);
        return true;
    }

    /// <summary>
    /// Gimbal basis for the node's local Euler XYZ rotation:
    /// X is affected by Y and Z, Y by Z, and Z is the outer axis. The parent
    /// world rotation is applied last.
    /// </summary>
    public static GizmoBasis GimbalBasis(SceneNode node)
    {
        var local = ReadTransform(node);
        const float degreesToRadians = MathF.PI / 180f;
        var rx = Quaternion.CreateFromAxisAngle(
            Vector3.UnitX, (float)local[3] * degreesToRadians);
        var ry = Quaternion.CreateFromAxisAngle(
            Vector3.UnitY, (float)local[4] * degreesToRadians);
        var rz = Quaternion.CreateFromAxisAngle(
            Vector3.UnitZ, (float)local[5] * degreesToRadians);
        var parent = node.Parent is null
            ? Quaternion.Identity
            : WorldTransform(node.Parent).Rotation;
        return new GizmoBasis(
            NormalizeOr(Vector3.Transform(Vector3.UnitX, parent * rz * ry),
                Vector3.UnitX),
            NormalizeOr(Vector3.Transform(Vector3.UnitY, parent * rz),
                Vector3.UnitY),
            NormalizeOr(Vector3.Transform(Vector3.UnitZ, parent),
                Vector3.UnitZ));
    }

    private static Vector3 NormalizeOr(Vector3 value, Vector3 fallback)
    {
        if (!float.IsFinite(value.X) || !float.IsFinite(value.Y) ||
            !float.IsFinite(value.Z) || value.LengthSquared() < 1e-8f)
        {
            return fallback;
        }
        return Vector3.Normalize(value);
    }

    /// <summary>
    /// Normal orientation: the picked surface normal becomes Z; X is the
    /// world-axis projection perpendicular to it, and Y closes the basis.
    /// </summary>
    public static GizmoBasis NormalBasis(Vector3 normal)
    {
        var z = NormalizeOr(normal, Vector3.UnitZ);
        var reference = MathF.Abs(z.Y) > 0.95f ? Vector3.UnitX : Vector3.UnitY;
        var x = NormalizeOr(Vector3.Cross(reference, z), Vector3.UnitX);
        var y = NormalizeOr(Vector3.Cross(z, x), Vector3.UnitY);
        return new GizmoBasis(x, y, z);
    }

    /// <summary>
    /// Camera right/up in world space, derived from the view-projection rows so
    /// the centre handle moves in the view plane instead of the world XY plane.
    /// </summary>
    public static bool TryGetCameraPlane(
        float[] viewProjection,
        Vector3 pivot,
        float width,
        float height,
        out Vector3 worldRight,
        out Vector3 worldUp,
        out Vector2 screenRight,
        out Vector2 screenUp)
    {
        worldRight = Vector3.UnitX;
        worldUp = Vector3.UnitY;
        screenRight = Vector2.UnitX;
        screenUp = new Vector2(0f, -1f);
        if (viewProjection is null || viewProjection.Length < 16)
            return false;

        var right = new Vector3(
            viewProjection[0], viewProjection[4], viewProjection[8]);
        var up = new Vector3(
            viewProjection[1], viewProjection[5], viewProjection[9]);
        if (right.LengthSquared() < 1e-8f || up.LengthSquared() < 1e-8f)
            return false;
        worldRight = Vector3.Normalize(right);
        worldUp = Vector3.Normalize(up);
        if (!TryProject(viewProjection, pivot, width, height, out var origin) ||
            !TryProject(viewProjection, pivot + worldRight, width, height,
                out var rightPoint) ||
            !TryProject(viewProjection, pivot + worldUp, width, height,
                out var upPoint))
        {
            return false;
        }

        var rightDelta = rightPoint - origin;
        var upDelta = upPoint - origin;
        if (rightDelta.LengthSquared() < 1e-4f ||
            upDelta.LengthSquared() < 1e-4f)
            return false;
        screenRight = Vector2.Normalize(rightDelta);
        screenUp = Vector2.Normalize(upDelta);
        return true;
    }

    /// <summary>
    /// Converts a scene camera transform into the editor camera's focus/yaw/
    /// pitch representation. The engine's scene camera looks along local +Z;
    /// the editor camera forward is (cos p cos y, sin p, cos p sin y).
    /// </summary>
    public static bool TryCameraView(
        Vector3 position, Quaternion rotation, float distance, float fieldOfView,
        out Vector3 focus, out float yaw, out float pitch, out float clampedFov)
    {
        focus = position;
        yaw = 0f;
        pitch = 0f;
        clampedFov = Math.Clamp(fieldOfView, 20f, 120f);
        if (!float.IsFinite(position.X) || !float.IsFinite(position.Y) ||
            !float.IsFinite(position.Z))
        {
            return false;
        }

        var forward = Vector3.Transform(
            Vector3.UnitZ, Quaternion.Normalize(rotation));
        if (!float.IsFinite(forward.X) || !float.IsFinite(forward.Y) ||
            !float.IsFinite(forward.Z) || forward.LengthSquared() < 1e-8f)
        {
            return false;
        }

        forward = Vector3.Normalize(forward);
        var safeDistance = float.IsFinite(distance) && distance > 0.1f
            ? distance
            : 10f;
        focus = position + forward * safeDistance;
        pitch = MathF.Asin(Math.Clamp(forward.Y, -1f, 1f)) * 180f / MathF.PI;
        yaw = MathF.Atan2(forward.Z, forward.X) * 180f / MathF.PI;
        return true;
    }

    public static bool TryHit(GizmoAxes axes, Vector2 pointer, float scaling,
        out GizmoHit hit, int tool = 1)
    {
        hit = default;
        if ((pointer - axes.Origin).Length() <= CenterHitRadiusPixels * scaling)
        {
            hit = new GizmoHit(-1, Vector2.Zero, IsCenter: true);
            return true;
        }

        var bestAxis = -1;
        var bestDistance = HitThresholdPixels * scaling;
        for (var axis = 0; axis < 3; axis++)
        {
            if (!axes.Visible(axis)) continue;
            var distance = DistanceToSegment(pointer, axes.Origin, axes.End(axis));
            if (distance >= bestDistance) continue;
            bestDistance = distance;
            bestAxis = axis;
        }
        if (bestAxis >= 0)
        {
            var direction = axes.End(bestAxis) - axes.Origin;
            var length = direction.Length();
            if (!float.IsFinite(length) || length < 1f) return false;
            if (tool == 2)
            {
                // Rings rotate around the axis; the drag tangent at the
                // pointer radius is the useful scalar even on the radius line.
                var radial = pointer - axes.Origin;
                var radialLength = radial.Length();
                var tangent = radialLength >= 1f
                    ? new Vector2(-radial.Y, radial.X) / radialLength
                    : direction / length;
                hit = new GizmoHit(bestAxis, tangent, IsRing: true);
            }
            else
            {
                hit = new GizmoHit(bestAxis, direction / length);
            }
            return true;
        }

        // Rotate: the per-axis rings are the primary affordance. A ring point
        // lies (by construction) along the direction perpendicular to its
        // axis, so the axes are ranked by |radial dot axis|. The drag
        // direction is the tangent at that radius.
        if (tool == 2)
        {
            var handle = (axes.X - axes.Origin).Length();
            var radial = pointer - axes.Origin;
            var radialLength = radial.Length();
            if (handle >= 1f && radialLength >= 1f)
            {
                var ringRadius = handle * 0.72f;
                if (MathF.Abs(radialLength - ringRadius) <=
                    HitThresholdPixels * scaling)
                {
                    var radialUnit = radial / radialLength;
                    var bestRing = -1;
                    var bestAlignment = float.MaxValue;
                    for (var axis = 0; axis < 3; axis++)
                    {
                        if (!axes.Visible(axis)) continue;
                        var direction = axes.End(axis) - axes.Origin;
                        var length = direction.Length();
                        if (!float.IsFinite(length) || length < 1f) continue;
                        var alignment = MathF.Abs(Vector2.Dot(
                            radialUnit, direction / length));
                        if (alignment >= bestAlignment) continue;
                        bestAlignment = alignment;
                        bestRing = axis;
                    }
                    if (bestRing >= 0)
                    {
                        hit = new GizmoHit(bestRing,
                            new Vector2(-radial.Y, radial.X) / radialLength,
                            IsRing: true);
                        return true;
                    }
                }
            }
        }

        // Translate plane handles mirror the native 34% quad geometry. Axes
        // win inside the 12 px tolerance; the plane is the fallback interior.
        // They are a move-only affordance.
        if (tool != 1)
            return false;
        var planeHandle = (axes.X - axes.Origin).Length();
        if (planeHandle >= 1f &&
            axes.XVisible && axes.YVisible &&
            PointInTriangle(pointer, axes.Origin, PlanePoint(axes, 0, 1),
                PlaneCorner(axes, 0, 1, planeHandle)))
        {
            hit = new GizmoHit(-1, Vector2.Zero, Plane: 0);
            return true;
        }
        if (planeHandle >= 1f &&
            axes.XVisible && axes.ZVisible &&
            PointInTriangle(pointer, axes.Origin, PlanePoint(axes, 0, 2),
                PlaneCorner(axes, 0, 2, planeHandle)))
        {
            hit = new GizmoHit(-1, Vector2.Zero, Plane: 1);
            return true;
        }
        if (planeHandle >= 1f &&
            axes.YVisible && axes.ZVisible &&
            PointInTriangle(pointer, axes.Origin, PlanePoint(axes, 1, 2),
                PlaneCorner(axes, 1, 2, planeHandle)))
        {
            hit = new GizmoHit(-1, Vector2.Zero, Plane: 2);
            return true;
        }
        return false;
    }

    public static TransformSnapshot Translate(SceneNode node, float units,
        bool snap, float snapStep, Vector3 worldAxis)
    {
        var parent = node.Parent is null
            ? GizmoWorldTransform.Identity : WorldTransform(node.Parent);
        var world = WorldTransform(node);
        Vector3 delta = Vector3.Normalize(worldAxis) * units;
        if (snap && snapStep > 0f)
        {
            var target = world.Position + delta;
            delta = new Vector3(
                MathF.Round(target.X / snapStep) * snapStep - world.Position.X,
                MathF.Round(target.Y / snapStep) * snapStep - world.Position.Y,
                MathF.Round(target.Z / snapStep) * snapStep - world.Position.Z);
        }
        var local = ReadTransform(node);
        var values = local.Values.ToArray();
        var localDelta = ParentInverseDirection(parent, delta);
        values[0] += localDelta.X;
        values[1] += localDelta.Y;
        values[2] += localDelta.Z;
        return local.WithValues(values);
    }

    public static TransformSnapshot Rotate(SceneNode node, float degrees,
        bool snap, float snapStep, Vector3 worldAxis)
    {
        if (snap && snapStep > 0f)
            degrees = MathF.Round(degrees / snapStep) * snapStep;
        var parent = node.Parent is null
            ? GizmoWorldTransform.Identity : WorldTransform(node.Parent);
        var world = WorldTransform(node);
        var local = ReadTransform(node);
        var values = local.Values.ToArray();
        var delta = Quaternion.CreateFromAxisAngle(Vector3.Normalize(worldAxis),
            degrees * MathF.PI / 180f);
        var newWorld = Quaternion.Normalize(delta * world.Rotation);
        var newLocal = Quaternion.Normalize(
            Quaternion.Inverse(parent.Rotation) * newWorld);
        var euler = EulerFromQuaternion(newLocal);
        values[3] = euler.X;
        values[4] = euler.Y;
        values[5] = euler.Z;
        return local.WithValues(values);
    }

    public static TransformSnapshot Scale(SceneNode node, int axis, float factor,
        bool snap, float snapStep)
    {
        if (snap && snapStep > 0f)
            factor = Math.Max(MinimumScaleFactor,
                MathF.Round(factor / snapStep) * snapStep);
        factor = Math.Max(MinimumScaleFactor, factor);
        var local = ReadTransform(node);
        var values = local.Values.ToArray();
        values[6 + axis] = Math.Max(MinimumScaleFactor, values[6 + axis] * factor);
        return local.WithValues(values);
    }

    public static float TranslateUnits(Vector2 delta, Vector2 direction)
        => Vector2.Dot(delta, direction) / TranslatePixelsPerUnit;

    public static float RotateDegrees(Vector2 delta, Vector2 direction)
        => Vector2.Dot(delta, direction) * RotateDegreesPerPixel;

    public static float ScaleFactor(Vector2 delta, Vector2 direction)
        => Math.Max(MinimumScaleFactor,
            1f + Vector2.Dot(delta, direction) / ScalePixelsPerFactor);

    /// <summary>
    /// Public screen projection used by selection filters and tests. Same
    /// column-major math and top-left canonical pixels as the gizmo.
    /// </summary>
    public static bool TryProjectWorld(float[]? viewProjection, Vector3 world,
        float width, float height, out Vector2 screen)
        => TryProject(viewProjection, world, width, height, out screen);

    /// <summary>
    /// Nearest projected point to a screen position within a pixel radius
    /// (read-only vertex inspection). Points behind the camera are skipped.
    /// </summary>
    public static bool TryFindNearestVertex(
        IReadOnlyList<Vector3> worldPositions, float[]? viewProjection,
        float width, float height, Vector2 screenPoint, float radiusPixels,
        out int index)
    {
        index = -1;
        if (worldPositions.Count == 0 || viewProjection is null ||
            radiusPixels < 0f)
            return false;
        var best = radiusPixels * radiusPixels;
        var found = false;
        for (var i = 0; i < worldPositions.Count; i++)
        {
            if (!TryProject(viewProjection, worldPositions[i], width, height,
                    out var screen))
                continue;
            var dx = screen.X - screenPoint.X;
            var dy = screen.Y - screenPoint.Y;
            var distanceSquared = dx * dx + dy * dy;
            if (distanceSquared <= best)
            {
                best = distanceSquared;
                index = i;
                found = true;
            }
        }
        return found;
    }

    /// <summary>
    /// Nearest projected triangle edge to a screen point within a pixel
    /// radius (mesh edit-mode picking). Edges are the unique triangle
    /// sides; ties keep the first.
    /// </summary>
    public static bool TryFindNearestEdge(
        IReadOnlyList<Vector3> worldPositions, IReadOnlyList<int> indices,
        float[]? viewProjection, float width, float height,
        Vector2 screenPoint, float radiusPixels,
        out (int A, int B) edge)
    {
        edge = default;
        if (viewProjection is null || radiusPixels < 0f ||
            indices.Count < 3)
            return false;
        var screens = new Vector2[worldPositions.Count];
        var valid = new bool[worldPositions.Count];
        for (var i = 0; i < worldPositions.Count; i++)
            valid[i] = TryProject(viewProjection, worldPositions[i], width,
                height, out screens[i]);
        var seen = new HashSet<long>();
        var best = radiusPixels * radiusPixels;
        var found = false;
        for (var t = 0; t + 2 < indices.Count; t += 3)
        {
            for (var e = 0; e < 3; e++)
            {
                var a = indices[t + e];
                var b = indices[t + (e + 1) % 3];
                if (a < 0 || b < 0 || a >= screens.Length ||
                    b >= screens.Length || a == b || !valid[a] || !valid[b])
                    continue;
                var key = ((long)Math.Min(a, b) << 32) | (uint)Math.Max(a, b);
                if (!seen.Add(key))
                    continue;
                var d = DistancePointToSegmentSquared(
                    screenPoint, screens[a], screens[b]);
                if (d <= best)
                {
                    best = d;
                    edge = (Math.Min(a, b), Math.Max(a, b));
                    found = true;
                }
            }
        }
        return found;
    }

    /// <summary>
    /// Triangle containing the screen point (projected barycentric);
    /// falls back to the nearest centroid within the pixel radius.
    /// </summary>
    public static bool TryFindNearestFace(
        IReadOnlyList<Vector3> worldPositions, IReadOnlyList<int> indices,
        float[]? viewProjection, float width, float height,
        Vector2 screenPoint, float radiusPixels, out int faceIndex)
    {
        faceIndex = -1;
        if (viewProjection is null || radiusPixels < 0f ||
            indices.Count < 3)
            return false;
        var screens = new Vector2[worldPositions.Count];
        var valid = new bool[worldPositions.Count];
        for (var i = 0; i < worldPositions.Count; i++)
            valid[i] = TryProject(viewProjection, worldPositions[i], width,
                height, out screens[i]);
        var best = radiusPixels * radiusPixels;
        var found = false;
        var faceCount = indices.Count / 3;
        for (var f = 0; f < faceCount; f++)
        {
            var a = indices[f * 3];
            var b = indices[f * 3 + 1];
            var c = indices[f * 3 + 2];
            if (a < 0 || b < 0 || c < 0 || a >= screens.Length ||
                b >= screens.Length || c >= screens.Length ||
                !valid[a] || !valid[b] || !valid[c])
                continue;
            if (PointInTriangle(screenPoint, screens[a], screens[b],
                    screens[c]))
            {
                faceIndex = f;
                return true;
            }
            var centroid = (screens[a] + screens[b] + screens[c]) / 3f;
            var d = (centroid - screenPoint).LengthSquared();
            if (d <= best)
            {
                best = d;
                faceIndex = f;
                found = true;
            }
        }
        return found;
    }

    private static float DistancePointToSegmentSquared(
        Vector2 point, Vector2 a, Vector2 b)
    {
        var ab = b - a;
        var lengthSquared = ab.LengthSquared();
        var t = lengthSquared > 0f
            ? Math.Clamp(Vector2.Dot(point - a, ab) / lengthSquared, 0f, 1f)
            : 0f;
        var closest = a + ab * t;
        return (point - closest).LengthSquared();
    }

    private static bool PointInTriangle(Vector2 p, Vector2 a, Vector2 b,
        Vector2 c)
    {
        float Cross(Vector2 u, Vector2 v) => u.X * v.Y - u.Y * v.X;
        var d1 = Cross(b - a, p - a);
        var d2 = Cross(c - b, p - b);
        var d3 = Cross(a - c, p - c);
        var hasNegative = d1 < 0f || d2 < 0f || d3 < 0f;
        var hasPositive = d1 > 0f || d2 > 0f || d3 > 0f;
        return !(hasNegative && hasPositive);
    }

    /// <summary>
    /// World ray through a screen point (canonical top-left pixels,
    /// matching TryProjectWorld). The view-projection is inverted as a
    /// row-vector matrix (its storage is column-major for column
    /// vectors), unprojecting near/far NDC depths.
    /// </summary>
    public static bool TryScreenRay(float[]? viewProjection, Vector2 screen,
        float width, float height, out Vector3 origin, out Vector3 direction)
    {
        origin = default;
        direction = default;
        if (viewProjection is null || viewProjection.Length < 16 ||
            width < 1f || height < 1f)
            return false;
        var m = new Matrix4x4(
            viewProjection[0], viewProjection[1], viewProjection[2], viewProjection[3],
            viewProjection[4], viewProjection[5], viewProjection[6], viewProjection[7],
            viewProjection[8], viewProjection[9], viewProjection[10], viewProjection[11],
            viewProjection[12], viewProjection[13], viewProjection[14], viewProjection[15]);
        if (!Matrix4x4.Invert(m, out var inv))
            return false;
        var ndcX = (screen.X / width) * 2f - 1f;
        var ndcY = 1f - (screen.Y / height) * 2f;
        var near = Vector4.Transform(new Vector4(ndcX, ndcY, 0f, 1f), inv);
        var far = Vector4.Transform(new Vector4(ndcX, ndcY, 1f, 1f), inv);
        if (!float.IsFinite(near.W) || !float.IsFinite(far.W) ||
            Math.Abs(near.W) < 1e-9f || Math.Abs(far.W) < 1e-9f)
            return false;
        origin = new Vector3(near.X / near.W, near.Y / near.W, near.Z / near.W);
        var farPoint = new Vector3(far.X / far.W, far.Y / far.W, far.Z / far.W);
        direction = farPoint - origin;
        var length = direction.Length();
        if (!float.IsFinite(length) || length < 1e-9f)
            return false;
        direction /= length;
        return true;
    }

    public static bool TryIntersectRayPlane(Vector3 origin, Vector3 direction,
        Vector3 planePoint, Vector3 planeNormal, out Vector3 hit)
    {
        hit = default;
        var denom = Vector3.Dot(direction, planeNormal);
        if (Math.Abs(denom) < 1e-9f)
            return false;
        var t = Vector3.Dot(planePoint - origin, planeNormal) / denom;
        hit = origin + direction * t;
        return float.IsFinite(hit.X) && float.IsFinite(hit.Y) &&
               float.IsFinite(hit.Z);
    }

    /// <summary>
    /// Parameter along a 3D line of the point closest to a ray (both
    /// treated as infinite lines). False when the ray is (near-)parallel
    /// to the line, where the closest point is ill-defined.
    /// </summary>
    public static bool TryRayLineParameter(Vector3 origin, Vector3 direction,
        Vector3 linePoint, Vector3 lineDirection, out float parameter)
    {
        parameter = 0f;
        var uLen = direction.Length();
        var vLen = lineDirection.Length();
        if (!float.IsFinite(uLen) || !float.IsFinite(vLen) ||
            uLen < 1e-9f || vLen < 1e-9f)
            return false;
        var u = direction / uLen;
        var v = lineDirection / vLen;
        var w0 = origin - linePoint;
        var a = Vector3.Dot(u, u);
        var b = Vector3.Dot(u, v);
        var c = Vector3.Dot(v, v);
        var d = Vector3.Dot(u, w0);
        var e = Vector3.Dot(v, w0);
        var denom = a * c - b * b;
        if (Math.Abs(denom) < 1e-9f)
            return false;
        // Closest point on the line: linePoint + v * s where the
        // parameter is measured in world units along the (normalized)
        // line direction.
        var s = (a * e - b * d) / denom;
        parameter = s;
        return float.IsFinite(parameter);
    }

    /// <summary>
    /// Finds the world axis (X/Y/Z through <paramref name="originWorld"/>)
    /// whose projected segment (origin ± axis*axisLength) passes closest
    /// to a screen point, within <paramref name="pixelTolerance"/>.
    /// Outputs the signed axis direction and the along-axis parameter
    /// (world units from the origin) of the closest screen point.
    /// </summary>
    public static bool TryFindNearestAxis(float[]? viewProjection,
        Vector2 screen, float width, float height, Vector3 originWorld,
        float axisLength, float pixelTolerance,
        out Vector3 axisDirection, out float along)
    {
        axisDirection = default;
        along = 0f;
        if (viewProjection is null || viewProjection.Length < 16 ||
            width < 1f || height < 1f || !(axisLength > 0f) ||
            !(pixelTolerance >= 0f) ||
            !TryProjectWorld(viewProjection, originWorld, width, height,
                out _))
            return false;
        var best = pixelTolerance;
        var found = false;
        Span<Vector3> axes =
        [
            new Vector3(1f, 0f, 0f),
            new Vector3(0f, 1f, 0f),
            new Vector3(0f, 0f, 1f),
        ];
        foreach (var axis in axes)
        {
            if (!TryProjectWorld(viewProjection,
                    originWorld - axis * axisLength, width, height,
                    out var start) ||
                !TryProjectWorld(viewProjection,
                    originWorld + axis * axisLength, width, height,
                    out var end))
                continue;
            var distance = DistancePointToSegment(screen, start, end);
            if (distance > best)
                continue;
            var ab = end - start;
            var len2 = ab.LengthSquared();
            var frac = len2 > 1e-12f
                ? Math.Clamp(Vector2.Dot(screen - start, ab) / len2, 0f, 1f)
                : 0.5f;
            best = distance;
            axisDirection = axis;
            along = (frac * 2f - 1f) * axisLength;
            found = true;
        }
        return found;
    }

    private static float DistancePointToSegment(Vector2 point, Vector2 a,
        Vector2 b)
    {
        var ab = b - a;
        var len2 = ab.LengthSquared();
        var t = len2 > 1e-12f
            ? Math.Clamp(Vector2.Dot(point - a, ab) / len2, 0f, 1f)
            : 0f;
        return (point - (a + ab * t)).Length();
    }

    /// <summary>
    /// Indices of world points whose projection falls inside the
    /// inclusive screen rectangle (min/max may be given in any order).
    /// Points behind the camera fail projection and are skipped.
    /// </summary>
    public static bool TryFindPointsInRect(float[]? viewProjection,
        IReadOnlyList<Vector3> worldPoints, float width, float height,
        Vector2 min, Vector2 max, List<int> hits)
    {
        hits.Clear();
        if (viewProjection is null || viewProjection.Length < 16 ||
            width < 1f || height < 1f)
            return false;
        var loX = Math.Min(min.X, max.X);
        var hiX = Math.Max(min.X, max.X);
        var loY = Math.Min(min.Y, max.Y);
        var hiY = Math.Max(min.Y, max.Y);
        for (var i = 0; i < worldPoints.Count; i++)
        {
            if (!TryProjectWorld(viewProjection, worldPoints[i], width,
                    height, out var screen))
                continue;
            if (screen.X >= loX && screen.X <= hiX &&
                screen.Y >= loY && screen.Y <= hiY)
                hits.Add(i);
        }
        return hits.Count > 0;
    }

    /// <summary>
    /// Indices of world points whose projection falls within
    /// <paramref name="radius"/> pixels of <paramref name="center"/>
    /// (inclusive). Behind-camera points are skipped.
    /// </summary>
    public static bool TryFindPointsInCircle(float[]? viewProjection,
        IReadOnlyList<Vector3> worldPoints, float width, float height,
        Vector2 center, float radius, List<int> hits)
    {
        hits.Clear();
        if (viewProjection is null || viewProjection.Length < 16 ||
            width < 1f || height < 1f || !(radius >= 0f) ||
            !float.IsFinite(radius))
            return false;
        var radiusSq = radius * radius;
        for (var i = 0; i < worldPoints.Count; i++)
        {
            if (!TryProjectWorld(viewProjection, worldPoints[i], width,
                    height, out var screen))
                continue;
            if ((screen - center).LengthSquared() <= radiusSq)
                hits.Add(i);
        }
        return hits.Count > 0;
    }

    private static bool TryProject(float[]? viewProjection, Vector3 world,
        float width, float height, out Vector2 screen)
    {
        screen = default;
        if (viewProjection is null || viewProjection.Length < 16 ||
            width < 1f || height < 1f)
            return false;
        var x = viewProjection[0] * world.X + viewProjection[4] * world.Y +
                viewProjection[8] * world.Z + viewProjection[12];
        var y = viewProjection[1] * world.X + viewProjection[5] * world.Y +
                viewProjection[9] * world.Z + viewProjection[13];
        var w = viewProjection[3] * world.X + viewProjection[7] * world.Y +
                viewProjection[11] * world.Z + viewProjection[15];
        if (!float.IsFinite(w) || w <= 0.0001f) return false;
        var ndcX = x / w;
        var ndcY = y / w;
        if (!float.IsFinite(ndcX) || !float.IsFinite(ndcY)) return false;
        screen = new Vector2((ndcX * 0.5f + 0.5f) * width,
            (1f - (ndcY * 0.5f + 0.5f)) * height);
        return float.IsFinite(screen.X) && float.IsFinite(screen.Y);
    }

    private static bool TryAxis(float[] viewProjection, Vector3 originWorld,
        Vector3 axis, Vector2 origin, float width, float height, float handleLength,
        out Vector2 end)
    {
        end = origin;
        if (!TryProject(viewProjection, originWorld + axis, width, height,
                out var projected))
            return false;
        var direction = projected - origin;
        var length = direction.Length();
        if (!float.IsFinite(length) || length < MinimumAxisPixels)
            return false;
        end = origin + direction / length * handleLength;
        return true;
    }

    private static Vector2 PlanePoint(GizmoAxes axes, int axisA, int axisB)
    {
        var handle = (axes.X - axes.Origin).Length();
        var direction = axes.End(axisA) - axes.Origin;
        if (direction.Length() < 1e-4f)
            return axes.Origin;
        return axes.Origin + Vector2.Normalize(direction) * (handle * 0.34f);
    }

    private static Vector2 PlaneCorner(
        GizmoAxes axes, int axisA, int axisB, float handle)
    {
        var second = axes.End(axisB) - axes.Origin;
        if (second.Length() < 1e-4f)
            return PlanePoint(axes, axisA, axisB);
        return PlanePoint(axes, axisA, axisB) +
               Vector2.Normalize(second) * (handle * 0.34f);
    }

    private static float DistanceToSegment(Vector2 point, Vector2 a, Vector2 b)
    {
        var ab = b - a;
        var lengthSquared = Vector2.Dot(ab, ab);
        if (lengthSquared <= 1e-9f) return (point - a).Length();
        var t = Math.Clamp(Vector2.Dot(point - a, ab) / lengthSquared, 0f, 1f);
        return (point - (a + ab * t)).Length();
    }

    private static Vector3 ParentInverseDirection(GizmoWorldTransform parent,
        Vector3 worldDirection)
    {
        var rotated = Vector3.Transform(worldDirection,
            Quaternion.Inverse(parent.Rotation));
        return new Vector3(rotated.X / Safe(parent.Scale.X),
            rotated.Y / Safe(parent.Scale.Y), rotated.Z / Safe(parent.Scale.Z));
    }

    private static float Safe(float value)
        => MathF.Abs(value) < 1e-6f ? 1e-6f : value;

    /// <summary>
    /// Euler XYZ degrees that rotate the local +Y axis onto <paramref name="up"/>.
    /// Used when an entity is placed on a surface so its up axis follows the
    /// hit normal; a degenerate/zero normal returns identity.
    /// </summary>
    public static Vector3 AlignmentEuler(Vector3 up)
    {
        if (up.LengthSquared() < 1e-12f)
            return Vector3.Zero;
        var normal = Vector3.Normalize(up);
        var dot = Math.Clamp(normal.Y, -1f, 1f);
        var axis = Vector3.Cross(Vector3.UnitY, normal);
        var sin = axis.Length();
        Quaternion rotation;
        if (sin < 1e-6f)
        {
            rotation = dot >= 0f
                ? Quaternion.Identity
                : Quaternion.CreateFromAxisAngle(Vector3.UnitX, MathF.PI);
        }
        else
        {
            rotation = Quaternion.CreateFromAxisAngle(
                axis / sin, MathF.Atan2(sin, dot));
        }
        return EulerFromQuaternion(rotation);
    }

    private static Quaternion QuaternionFromEuler(float x, float y, float z)
    {
        const float halfToRadians = MathF.PI / 360f;
        var cx = MathF.Cos(x * halfToRadians);
        var cy = MathF.Cos(y * halfToRadians);
        var cz = MathF.Cos(z * halfToRadians);
        var sx = MathF.Sin(x * halfToRadians);
        var sy = MathF.Sin(y * halfToRadians);
        var sz = MathF.Sin(z * halfToRadians);
        return Quaternion.Normalize(new Quaternion(
            sx * cy * cz - cx * sy * sz,
            cx * sy * cz + sx * cy * sz,
            cx * cy * sz - sx * sy * cz,
            cx * cy * cz + sx * sy * sz));
    }

    private static Vector3 EulerFromQuaternion(Quaternion q)
    {
        q = Quaternion.Normalize(q);
        var pitch = MathF.Atan2(2f * (q.Y * q.Z + q.W * q.X),
            q.W * q.W - q.X * q.X - q.Y * q.Y + q.Z * q.Z);
        var yaw = MathF.Asin(Math.Clamp(-2f * (q.X * q.Z - q.W * q.Y),
            -1f, 1f));
        var roll = MathF.Atan2(2f * (q.X * q.Y + q.W * q.Z),
            q.W * q.W + q.X * q.X - q.Y * q.Y - q.Z * q.Z);
        return new Vector3(pitch, yaw, roll) * (180f / MathF.PI);
    }

    private static double Number(SceneNode node, string key, double fallback)
        => node.GetProperty(key) is double value && double.IsFinite(value)
            ? value : fallback;
}
