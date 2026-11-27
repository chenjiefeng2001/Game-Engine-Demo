namespace Nova.UI.Core.Viewport;

/// <summary>
/// Framework-neutral camera snapshot. Mirrors the ABI fields that actually
/// exist. Focus is persisted rather than the derived position because the
/// native camera recomputes position from focus/orbit on apply.
/// </summary>
public readonly record struct ViewportCameraState(
    int Projection,
    float FieldOfView,
    float OrthographicSize,
    float Yaw,
    float Pitch,
    float Distance)
{
    public const int ProjectionPerspective = 0;
    public const int ProjectionOrthographic = 1;

    public bool IsOrthographic => Projection == ProjectionOrthographic;

    public ViewportCameraState WithProjection(int projection) => this with { Projection = projection };

    public ViewportCameraState WithFieldOfView(float fov)
        => this with { FieldOfView = Math.Clamp(fov, 20f, 120f) };

    public ViewportCameraState WithOrthographicSize(float size)
        => this with { OrthographicSize = Math.Clamp(size, 0.1f, 500f) };
}

/// <summary>Full editor-camera state needed for a lossless restart.</summary>
public readonly record struct ViewportCameraSnapshot(
    int Projection,
    float FocusX,
    float FocusY,
    float FocusZ,
    float Yaw,
    float Pitch,
    float Distance,
    float FieldOfView,
    float OrthographicSize,
    float NearPlane,
    float FarPlane);
