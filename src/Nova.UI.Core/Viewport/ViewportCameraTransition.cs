namespace Nova.UI.Core.Viewport;

/// <summary>
/// Short camera transition used by Frame/Focus/Camera View. Pure math: the
/// view drives it from the animation frame and applies the sampled snapshot,
/// so the interpolation is regression-tested without a window.
/// </summary>
public sealed class ViewportCameraTransition
{
    private ViewportCameraSnapshot _from;
    private ViewportCameraSnapshot _to;
    private double _duration;
    private double _elapsed;

    public bool IsActive { get; private set; }

    public void Start(
        ViewportCameraSnapshot from, ViewportCameraSnapshot to,
        double durationSeconds)
    {
        _from = from;
        _to = to;
        _duration = double.IsFinite(durationSeconds) && durationSeconds > 0d
            ? durationSeconds
            : 0.18d;
        _elapsed = 0d;
        IsActive = true;
    }

    public void Cancel() => IsActive = false;

    /// <summary>
    /// Advances by the frame delta and returns the snapshot to apply. Returns
    /// false when no transition is running.
    /// </summary>
    public bool TrySample(
        double deltaSeconds, out ViewportCameraSnapshot snapshot)
    {
        snapshot = _to;
        if (!IsActive)
            return false;

        _elapsed += double.IsFinite(deltaSeconds) && deltaSeconds > 0d
            ? deltaSeconds
            : 0d;
        var t = Math.Clamp(_elapsed / _duration, 0d, 1d);
        snapshot = Lerp(_from, _to, (float)t);
        if (t >= 1d)
            IsActive = false;
        return true;
    }

    public static ViewportCameraSnapshot Lerp(
        ViewportCameraSnapshot from, ViewportCameraSnapshot to, float t)
    {
        if (t <= 0f) return from;
        if (t >= 1f) return to;

        var yaw = from.Yaw + NormalizeAngle(to.Yaw - from.Yaw) * t;
        return new ViewportCameraSnapshot(
            t < 0.5f ? from.Projection : to.Projection,
            Lerp(from.FocusX, to.FocusX, t),
            Lerp(from.FocusY, to.FocusY, t),
            Lerp(from.FocusZ, to.FocusZ, t),
            yaw,
            Lerp(from.Pitch, to.Pitch, t),
            Lerp(from.Distance, to.Distance, t),
            Lerp(from.FieldOfView, to.FieldOfView, t),
            Lerp(from.OrthographicSize, to.OrthographicSize, t),
            Lerp(from.NearPlane, to.NearPlane, t),
            Lerp(from.FarPlane, to.FarPlane, t),
            Lerp(from.Roll, to.Roll, t));
    }

    private static float Lerp(float from, float to, float t)
        => from + (to - from) * t;

    private static float NormalizeAngle(float degrees)
    {
        if (!float.IsFinite(degrees))
            return 0f;
        degrees %= 360f;
        if (degrees > 180f) degrees -= 360f;
        if (degrees < -180f) degrees += 360f;
        return degrees;
    }
}
