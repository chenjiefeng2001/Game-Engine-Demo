using System.Numerics;

namespace Nova.UI.Core.Viewport;

/// <summary>Camera orientation in the editor's yaw/pitch/roll degrees.</summary>
public readonly record struct ViewportOrbitOrientation(
    float Yaw,
    float Pitch,
    float Roll);

/// <summary>
/// Trackball orbit maths for the navigation gizmo. Turntable orbit (the
/// default) rotates around the world up axis, which is cheap because the
/// native camera stores yaw/pitch directly. Trackball rotates around the
/// camera's current screen axes instead, so a horizontal drag while looking
/// down tilts the view rather than spinning it in place. The resulting basis
/// is decomposed back into the same yaw/pitch/roll the native camera accepts,
/// using the native right/up convention (right = cross(forward, worldUp)) so
/// a decomposed roll matches what the renderer applies.
/// </summary>
public static class ViewportTrackball
{
    public const float MaxPitch = 89.9f;

    /// <summary>
    /// Rotates the camera orientation by the yaw/pitch degree deltas around
    /// the current screen axes. Non-finite input is ignored.
    /// </summary>
    public static ViewportOrbitOrientation Orbit(
        float yawDegrees,
        float pitchDegrees,
        float rollDegrees,
        float yawDelta,
        float pitchDelta)
    {
        if (!float.IsFinite(yawDegrees) || !float.IsFinite(pitchDegrees)
            || !float.IsFinite(rollDegrees) || !float.IsFinite(yawDelta)
            || !float.IsFinite(pitchDelta))
        {
            return new ViewportOrbitOrientation(
                yawDegrees, pitchDegrees, rollDegrees);
        }

        Basis(yawDegrees, pitchDegrees, rollDegrees,
            out var forward, out var right, out var up);

        // Rotating around the camera's own up/right axes is what separates
        // trackball from turntable. The signs match the native basis where
        // right = cross(forward, worldUp): horizontal drag maps to -yaw
        // around up, vertical drag to +pitch around right.
        var horizontal = Quaternion.CreateFromAxisAngle(
            up, -yawDelta * MathF.PI / 180f);
        var vertical = Quaternion.CreateFromAxisAngle(
            right, pitchDelta * MathF.PI / 180f);
        var rotation = Quaternion.Normalize(vertical * horizontal);

        var rotatedForward = Vector3.Normalize(Vector3.Transform(forward, rotation));
        var rotatedRight = Vector3.Normalize(Vector3.Transform(right, rotation));

        return Decompose(rotatedForward, rotatedRight);
    }

    /// <summary>
    /// Decomposes a forward/right basis into yaw/pitch/roll. Pitch is clamped
    /// to the native angle limit; roll is measured against the unrolled basis
    /// so the native renderer reproduces the same up vector.
    /// </summary>
    public static ViewportOrbitOrientation Decompose(
        Vector3 forward,
        Vector3 right)
    {
        var yaw = MathF.Atan2(forward.Z, forward.X) * 180f / MathF.PI;
        var pitch = MathF.Asin(Math.Clamp(forward.Y, -1f, 1f))
            * 180f / MathF.PI;
        pitch = Math.Clamp(pitch, -MaxPitch, MaxPitch);

        Basis(yaw, pitch, 0f, out _, out var referenceRight, out var referenceUp);
        var roll = MathF.Atan2(
            Vector3.Dot(right, referenceUp),
            Vector3.Dot(right, referenceRight)) * 180f / MathF.PI;

        return new ViewportOrbitOrientation(
            NormalizeDegrees(yaw), pitch, NormalizeDegrees(roll));
    }

    /// <summary>
    /// Camera basis in the native convention. <paramref name="roll"/> rotates
    /// right toward up exactly like <c>EditorCamera::GetRightVector</c>.
    /// </summary>
    public static void Basis(
        float yawDegrees,
        float pitchDegrees,
        float rollDegrees,
        out Vector3 forward,
        out Vector3 right,
        out Vector3 up)
    {
        forward = ViewCubeMath.Forward(yawDegrees, pitchDegrees);
        var unrolledRight = Vector3.Cross(forward, Vector3.UnitY);
        unrolledRight = unrolledRight.LengthSquared() > 1e-8f
            ? Vector3.Normalize(unrolledRight)
            : Vector3.UnitZ;
        var unrolledUp = Vector3.Cross(unrolledRight, forward);
        unrolledUp = unrolledUp.LengthSquared() > 1e-8f
            ? Vector3.Normalize(unrolledUp)
            : Vector3.UnitY;

        var radians = rollDegrees * MathF.PI / 180f;
        var cos = MathF.Cos(radians);
        var sin = MathF.Sin(radians);
        right = unrolledRight * cos + unrolledUp * sin;
        up = unrolledUp * cos - unrolledRight * sin;
    }

    private static float NormalizeDegrees(float degrees)
    {
        var wrapped = degrees % 360f;
        if (wrapped > 180f) wrapped -= 360f;
        if (wrapped < -180f) wrapped += 360f;
        return wrapped;
    }
}
