namespace Nova.UI.Core.Viewport;

/// <summary>
/// Auto-perspective policy: with the preference enabled, orbiting away from a
/// standard axis view returns to perspective, and a keyboard orbit step that
/// lands exactly on an axis view returns to orthographic. Pure math so the
/// rule is testable without a camera or a window.
/// </summary>
public static class ViewportAutoPerspective
{
    /// <summary>How close an orientation must be to count as an axis view.</summary>
    public const float AxisToleranceDegrees = 1.5f;

    /// <summary>How much yaw/pitch must move before an orbit counts as intent.</summary>
    public const float OrbitEpsilonDegrees = 0.1f;

    /// <summary>
    /// True for the six standard views this editor exposes: top/bottom
    /// (pitch near +/-90, yaw free) and front/back/left/right (pitch near 0,
    /// yaw near a multiple of 90).
    /// </summary>
    public static bool IsAxisView(float yawDegrees, float pitchDegrees)
    {
        if (!float.IsFinite(yawDegrees) || !float.IsFinite(pitchDegrees))
            return false;

        if (MathF.Abs(MathF.Abs(pitchDegrees) - 90f) <= AxisToleranceDegrees)
            return true;

        if (MathF.Abs(pitchDegrees) > AxisToleranceDegrees)
            return false;

        var yaw = NormalizeDegrees(yawDegrees);
        return MathF.Abs(yaw) <= AxisToleranceDegrees ||
               MathF.Abs(MathF.Abs(yaw) - 90f) <= AxisToleranceDegrees ||
               MathF.Abs(MathF.Abs(yaw) - 180f) <= AxisToleranceDegrees;
    }

    /// <summary>
    /// An orthographic camera orbiting away from an axis view should become
    /// perspective, but an explicit projection toggle or an axis jump must not
    /// be overridden.
    /// </summary>
    public static bool ShouldSwitchToPerspective(
        bool enabled, bool orthographic, float yawDegrees, float pitchDegrees)
        => enabled && orthographic &&
           !IsAxisView(yawDegrees, pitchDegrees);

    /// <summary>
    /// A keyboard orbit step that lands on an axis view returns to
    /// orthographic even when the camera started in perspective.
    /// </summary>
    public static bool ShouldSwitchToOrthographic(
        bool enabled, float yawDegrees, float pitchDegrees)
        => enabled && IsAxisView(yawDegrees, pitchDegrees);

    /// <summary>
    /// True when the two orientations differ by more than the orbit epsilon on
    /// either axis. The yaw delta is wrapped so 179 -> -179 is not a 358 step.
    /// </summary>
    public static bool DidOrbit(
        float previousYaw, float previousPitch, float yaw, float pitch)
    {
        if (!float.IsFinite(previousYaw) || !float.IsFinite(previousPitch) ||
            !float.IsFinite(yaw) || !float.IsFinite(pitch))
        {
            return false;
        }

        return MathF.Abs(NormalizeDegrees(yaw - previousYaw)) > OrbitEpsilonDegrees ||
               MathF.Abs(pitch - previousPitch) > OrbitEpsilonDegrees;
    }

    private static float NormalizeDegrees(float degrees)
    {
        var wrapped = degrees % 360f;
        if (wrapped > 180f) wrapped -= 360f;
        if (wrapped < -180f) wrapped += 360f;
        return wrapped;
    }
}
