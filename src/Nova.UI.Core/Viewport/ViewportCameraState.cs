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
    float Distance,
    float Roll = 0f)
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
    float FarPlane,
    float Roll = 0f);

/// <summary>
/// Named camera view stored in <c>ViewportWorkspaceState</c> so it survives a
/// restart alongside the other viewport preferences.
/// </summary>
public sealed record ViewportCameraBookmark(
    string Name, ViewportCameraSnapshot Snapshot);

/// <summary>
/// One quad pane camera (slots 2..4). Slot 1 aliases the live editor camera,
/// so it is intentionally never stored here.
/// </summary>
public sealed record ViewportSlotCamera(
    int Slot, ViewportCameraSnapshot Snapshot);

/// <summary>CPU ray hit point and surface normal for a framebuffer pixel.</summary>
public readonly record struct ViewportPickDetail(
    ulong FrameId,
    ulong NativeEntityId,
    float HitX,
    float HitY,
    float HitZ,
    float NormalX,
    float NormalY,
    float NormalZ,
    float Distance,
    bool Valid);

/// <summary>Snap targets for the hit triangle: nearest vertex/edge/face.</summary>
public readonly record struct ViewportSnapDetail(
    ulong FrameId,
    ulong NativeEntityId,
    float HitX,
    float HitY,
    float HitZ,
    float NormalX,
    float NormalY,
    float NormalZ,
    float VertexX,
    float VertexY,
    float VertexZ,
    float EdgeAX,
    float EdgeAY,
    float EdgeAZ,
    float EdgeBX,
    float EdgeBY,
    float EdgeBZ,
    float FaceX,
    float FaceY,
    float FaceZ,
    float Distance,
    int SnapKind,
    bool Valid,
    float VertexNormalX = 0f,
    float VertexNormalY = 1f,
    float VertexNormalZ = 0f);
