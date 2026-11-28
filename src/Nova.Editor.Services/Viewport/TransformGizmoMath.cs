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
    int Axis, Vector2 ScreenDirection, bool IsCenter = false);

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

    public static float ClampHandleLength(float minViewportDimension)
        => Math.Clamp(minViewportDimension * HandleSizeFactor,
                      MinHandlePixels, MaxHandlePixels);

    public static GizmoWorldTransform WorldTransform(SceneNode node)
    {
        var world = node.Parent is null
            ? GizmoWorldTransform.Identity
            : WorldTransform(node.Parent);
        var local = ReadTransform(node);
        var localPosition = new Vector3(local[0], local[1], local[2]);
        var localRotation = QuaternionFromEuler(local[3], local[4], local[5]);
        var localScale = new Vector3(local[6], local[7], local[8]);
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

    public static float[] TranslateWorld(SceneNode node, Vector3 worldDelta)
    {
        var parent = node.Parent is null
            ? GizmoWorldTransform.Identity : WorldTransform(node.Parent);
        var local = ReadTransform(node);
        var delta = ParentInverseDirection(parent, worldDelta);
        local[0] += delta.X;
        local[1] += delta.Y;
        local[2] += delta.Z;
        return local;
    }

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

    public static float[] RotateAroundPivot(SceneNode node, Vector3 pivot,
        Vector3 worldAxis, float degrees)
    {
        var parent = node.Parent is null
            ? GizmoWorldTransform.Identity : WorldTransform(node.Parent);
        var world = WorldTransform(node);
        var delta = Quaternion.CreateFromAxisAngle(Vector3.Normalize(worldAxis),
            degrees * MathF.PI / 180f);
        var position = pivot + Vector3.Transform(world.Position - pivot, delta);
        var newWorld = new GizmoWorldTransform(
            position,
            Quaternion.Normalize(delta * world.Rotation),
            world.Scale);
        return InverseCompose(parent, newWorld);
    }

    public static float[] ScaleAroundPivot(SceneNode node, Vector3 pivot,
        int localAxis, Vector3 worldAxis, float factor, bool uniform)
    {
        var parent = node.Parent is null
            ? GizmoWorldTransform.Identity : WorldTransform(node.Parent);
        var world = WorldTransform(node);
        var local = ReadTransform(node);
        factor = Math.Max(MinimumScaleFactor, factor);
        if (uniform)
        {
            for (var index = 6; index < 9; index++)
                local[index] = Math.Max(MinimumScaleFactor, local[index] * factor);
            var position = pivot + (world.Position - pivot) * factor;
            var localPosition = ParentInversePoint(parent, position);
            local[0] = localPosition.X;
            local[1] = localPosition.Y;
            local[2] = localPosition.Z;
            return local;
        }

        local[6 + localAxis] = Math.Max(MinimumScaleFactor,
            local[6 + localAxis] * factor);
        var axis = Vector3.Normalize(worldAxis);
        var offset = world.Position - pivot;
        var along = Vector3.Dot(offset, axis);
        var newPosition = pivot + offset + axis * (along * (factor - 1f));
        var newLocalPosition = ParentInversePoint(parent, newPosition);
        local[0] = newLocalPosition.X;
        local[1] = newLocalPosition.Y;
        local[2] = newLocalPosition.Z;
        return local;
    }

    private static float[] InverseCompose(GizmoWorldTransform parent,
        GizmoWorldTransform world)
    {
        var position = ParentInversePoint(parent, world.Position);
        var rotation = Quaternion.Normalize(
            Quaternion.Inverse(parent.Rotation) * world.Rotation);
        var euler = EulerFromQuaternion(rotation);
        return new[]
        {
            position.X, position.Y, position.Z,
            euler.X, euler.Y, euler.Z,
            world.Scale.X / Safe(parent.Scale.X),
            world.Scale.Y / Safe(parent.Scale.Y),
            world.Scale.Z / Safe(parent.Scale.Z),
        };
    }

    private static Vector3 ParentInversePoint(GizmoWorldTransform parent,
        Vector3 worldPoint)
        => ParentInverseDirection(parent, worldPoint - parent.Position);

    public static float[] ReadTransform(SceneNode node)
        => new[]
        {
            (float)Number(node, "position.x", 0d),
            (float)Number(node, "position.y", 0d),
            (float)Number(node, "position.z", 0d),
            (float)Number(node, "rotation.x", 0d),
            (float)Number(node, "rotation.y", 0d),
            (float)Number(node, "rotation.z", 0d),
            (float)Number(node, "scale.x", 1d),
            (float)Number(node, "scale.y", 1d),
            (float)Number(node, "scale.z", 1d),
        };

    public static void WritePreview(SceneNode node, float[] transform)
    {
        node.SetProperty("position.x", (double)transform[0]);
        node.SetProperty("position.y", (double)transform[1]);
        node.SetProperty("position.z", (double)transform[2]);
        node.SetProperty("rotation.x", (double)transform[3]);
        node.SetProperty("rotation.y", (double)transform[4]);
        node.SetProperty("rotation.z", (double)transform[5]);
        node.SetProperty("scale.x", (double)Math.Max(MinimumScaleFactor, transform[6]));
        node.SetProperty("scale.y", (double)Math.Max(MinimumScaleFactor, transform[7]));
        node.SetProperty("scale.z", (double)Math.Max(MinimumScaleFactor, transform[8]));
    }

    public static bool TryBuildAxes(float[] viewProjection,
        Vector3 worldOrigin, Quaternion rotation, bool localSpace,
        float width, float height, out GizmoAxes axes)
    {
        axes = default;
        if (!TryProject(viewProjection, worldOrigin, width, height, out var origin))
            return false;
        var handleLength = ClampHandleLength(Math.Min(width, height));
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

    public static bool TryHit(GizmoAxes axes, Vector2 pointer, float scaling,
        out GizmoHit hit)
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
        if (bestAxis < 0) return false;
        var direction = axes.End(bestAxis) - axes.Origin;
        var length = direction.Length();
        if (!float.IsFinite(length) || length < 1f) return false;
        hit = new GizmoHit(bestAxis, direction / length);
        return true;
    }

    public static float[] Translate(SceneNode node, float units,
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
        var localDelta = ParentInverseDirection(parent, delta);
        local[0] += localDelta.X;
        local[1] += localDelta.Y;
        local[2] += localDelta.Z;
        return local;
    }

    public static float[] Rotate(SceneNode node, float degrees,
        bool snap, float snapStep, Vector3 worldAxis)
    {
        if (snap && snapStep > 0f)
            degrees = MathF.Round(degrees / snapStep) * snapStep;
        var parent = node.Parent is null
            ? GizmoWorldTransform.Identity : WorldTransform(node.Parent);
        var world = WorldTransform(node);
        var local = ReadTransform(node);
        var delta = Quaternion.CreateFromAxisAngle(Vector3.Normalize(worldAxis),
            degrees * MathF.PI / 180f);
        var newWorld = Quaternion.Normalize(delta * world.Rotation);
        var newLocal = Quaternion.Normalize(
            Quaternion.Inverse(parent.Rotation) * newWorld);
        var euler = EulerFromQuaternion(newLocal);
        local[3] = euler.X;
        local[4] = euler.Y;
        local[5] = euler.Z;
        return local;
    }

    public static float[] Scale(SceneNode node, int axis, float factor,
        bool snap, float snapStep)
    {
        if (snap && snapStep > 0f)
            factor = Math.Max(MinimumScaleFactor,
                MathF.Round(factor / snapStep) * snapStep);
        factor = Math.Max(MinimumScaleFactor, factor);
        var local = ReadTransform(node);
        local[6 + axis] = Math.Max(MinimumScaleFactor, local[6 + axis] * factor);
        return local;
    }

    public static float TranslateUnits(Vector2 delta, Vector2 direction)
        => Vector2.Dot(delta, direction) / TranslatePixelsPerUnit;

    public static float RotateDegrees(Vector2 delta, Vector2 direction)
        => Vector2.Dot(delta, direction) * RotateDegreesPerPixel;

    public static float ScaleFactor(Vector2 delta, Vector2 direction)
        => Math.Max(MinimumScaleFactor,
            1f + Vector2.Dot(delta, direction) / ScalePixelsPerFactor);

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
