using System;
using System.Numerics;

namespace AvaloniaEditor.Viewport;

public readonly record struct ViewportWorldTransform(
    Vector3 Position, Quaternion Rotation, Vector3 Scale)
{
    public static ViewportWorldTransform Identity { get; } =
        new(Vector3.Zero, Quaternion.Identity, Vector3.One);
}

public static class ViewportTransformMath
{
    public static ViewportWorldTransform Compose(
        ViewportWorldTransform parent, float[] local9)
    {
        if (local9 is null || local9.Length < 9)
            return parent;
        var localPosition = new Vector3(local9[0], local9[1], local9[2]);
        var localRotation = QuaternionFromEulerDegrees(local9[3], local9[4], local9[5]);
        var localScale = new Vector3(local9[6], local9[7], local9[8]);
        var scaled = localPosition * parent.Scale;
        var position = parent.Position + Vector3.Transform(scaled, parent.Rotation);
        var rotation = Quaternion.Normalize(parent.Rotation * localRotation);
        var scale = parent.Scale * localScale;
        return new ViewportWorldTransform(position, rotation, scale);
    }

    public static Quaternion QuaternionFromEulerDegrees(float x, float y, float z)
    {
        const float halfToRadians = MathF.PI / 360.0f;
        float cx = MathF.Cos(x * halfToRadians);
        float cy = MathF.Cos(y * halfToRadians);
        float cz = MathF.Cos(z * halfToRadians);
        float sx = MathF.Sin(x * halfToRadians);
        float sy = MathF.Sin(y * halfToRadians);
        float sz = MathF.Sin(z * halfToRadians);
        return Quaternion.Normalize(new Quaternion(
            sx * cy * cz - cx * sy * sz,
            cx * sy * cz + sx * cy * sz,
            cx * cy * sz - sx * sy * cz,
            cx * cy * cz + sx * sy * sz));
    }

    /// <summary>GLM <c>glm::eulerAngles</c> (pitch/yaw/roll) in degrees.</summary>
    public static Vector3 EulerDegreesFromQuaternion(Quaternion q)
    {
        q = Quaternion.Normalize(q);
        float pitch = MathF.Atan2(
            2.0f * (q.Y * q.Z + q.W * q.X),
            q.W * q.W - q.X * q.X - q.Y * q.Y + q.Z * q.Z);
        float yaw = MathF.Asin(Math.Clamp(
            -2.0f * (q.X * q.Z - q.W * q.Y), -1.0f, 1.0f));
        float roll = MathF.Atan2(
            2.0f * (q.X * q.Y + q.W * q.Z),
            q.W * q.W + q.X * q.X - q.Y * q.Y - q.Z * q.Z);
        const float radiansToDegrees = 180.0f / MathF.PI;
        return new Vector3(pitch, yaw, roll) * radiansToDegrees;
    }

    public static Vector3 ParentInverseDirection(
        ViewportWorldTransform parent, Vector3 worldDirection)
    {
        var rotated = Vector3.Transform(
            worldDirection, Quaternion.Inverse(parent.Rotation));
        return new Vector3(
            rotated.X / SafeScale(parent.Scale.X),
            rotated.Y / SafeScale(parent.Scale.Y),
            rotated.Z / SafeScale(parent.Scale.Z));
    }

    private static float SafeScale(float value) =>
        MathF.Abs(value) < 1e-6f ? (value < 0 ? -1e-6f : 1e-6f) : value;

    public static Vector3 ParentInversePoint(
        ViewportWorldTransform parent, Vector3 worldPoint)
        => ParentInverseDirection(parent, worldPoint - parent.Position);

    public static float[] InverseCompose(ViewportWorldTransform parent,
                                         ViewportWorldTransform world)
    {
        var localPosition = ParentInversePoint(parent, world.Position);
        var localRotation = Quaternion.Normalize(
            Quaternion.Inverse(parent.Rotation) * world.Rotation);
        var euler = EulerDegreesFromQuaternion(localRotation);
        var localScaleVector = new Vector3(
            world.Scale.X / SafeScale(parent.Scale.X),
            world.Scale.Y / SafeScale(parent.Scale.Y),
            world.Scale.Z / SafeScale(parent.Scale.Z));
        return new[]
        {
            localPosition.X, localPosition.Y, localPosition.Z,
            euler.X, euler.Y, euler.Z,
            localScaleVector.X, localScaleVector.Y, localScaleVector.Z
        };
    }
}