namespace Nova.UI.Core.Viewport;

/// <summary>
/// Pointer-to-camera orbit conversion shared by the axis tripod drag gesture.
/// It deliberately mirrors the native Alt+LMB orbit (0.3 degrees per pixel):
/// horizontal drag increases yaw and vertical drag decreases pitch, so both
/// input paths move the editor camera in the same direction at the same speed.
/// This is turntable orbit (rotation around the world up axis), not trackball.
/// </summary>
public static class ViewportOrbitDrag
{
    public const double DegreesPerPixel = 0.3d;

    /// <summary>
    /// Roll is slightly slower than yaw/pitch because it is a secondary
    /// gesture; horizontal drag only, matching the tripod's Shift+drag hint.
    /// </summary>
    public const double RollDegreesPerPixel = 0.3d;

    /// <summary>
    /// Converts a pointer delta in DIPs to camera yaw/pitch deltas in degrees.
    /// Non-finite input is ignored instead of poisoning the camera.
    /// </summary>
    public static (float YawDelta, float PitchDelta) Resolve(
        double deltaX,
        double deltaY)
    {
        if (!double.IsFinite(deltaX) || !double.IsFinite(deltaY))
            return (0f, 0f);

        return (
            (float)(deltaX * DegreesPerPixel),
            (float)(-deltaY * DegreesPerPixel));
    }

    /// <summary>
    /// Converts a horizontal pointer delta to a camera roll delta in degrees.
    /// Non-finite input is ignored instead of poisoning the camera.
    /// </summary>
    public static float ResolveRoll(double deltaX)
        => double.IsFinite(deltaX)
            ? (float)(deltaX * RollDegreesPerPixel)
            : 0f;
}
