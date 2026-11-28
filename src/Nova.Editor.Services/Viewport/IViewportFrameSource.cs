using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Framework-neutral contract between the editor and whatever renders the scene.
/// The Avalonia layer consumes frames; the native layer produces them. Keeping
/// the seam here means the presenter can be tested with a fake source and the
/// shell can fall back to <see cref="SceneViewportCapabilities.Offline"/> when
/// no engine is attached.
/// </summary>
public interface IViewportFrameSource
{
    bool IsAvailable { get; }

    ISceneViewportCapabilities Capabilities { get; }

    string BackendName { get; }

    /// <summary>Pumps one frame; true when the frame id advanced.</summary>
    bool TryPump(double deltaSeconds);

    /// <summary>Last pumped frame id (0 before the first frame).</summary>
    ulong LastFrameId { get; }

    bool TryFetchFrame(out ViewportFrame? frame);

    bool TryFetchFrameAsync(out ViewportFrame? frame, out bool pending)
    {
        pending = false;
        return TryFetchFrame(out frame);
    }

    bool SetGameView(bool enabled, int width, int height) => false;

    bool TryFetchGameViewFrame(out ViewportFrame? frame)
    {
        frame = null;
        return false;
    }

    /// <summary>
    /// Async Game View poll. Same pool contract as the main viewport: a
    /// complete copy is returned, otherwise <paramref name="pending"/> is true
    /// and the caller keeps the last complete image.
    /// </summary>
    bool TryFetchGameViewFrameAsync(out ViewportFrame? frame, out bool pending)
    {
        pending = false;
        return TryFetchGameViewFrame(out frame);
    }

    bool TryResize(int width, int height);

    bool SetGrid(bool visible, float cellSize, float opacity);

    bool SetOverlays(int mask);

    bool TryGetCamera(out ViewportCameraState camera);

    bool TrySetCamera(ViewportCameraState camera);

    bool TryGetCameraSnapshot(out ViewportCameraSnapshot camera)
    {
        camera = default;
        return false;
    }

    bool TrySetCameraSnapshot(ViewportCameraSnapshot camera) => false;

    /// <summary>Persists the current native projection through native scene v2.</summary>
    bool TrySaveProject(out string? error)
    {
        error = "scene save is unavailable";
        return false;
    }

    // EC-ALIGN scene projection (ABI v1.27). Default implementations keep
    // offline/fake sources inert; the native adapter owns the real backend.
    bool ApplySceneProjection(string projectionJson) => false;

    bool TryGetSceneProjectionState(out SceneProjectionState state)
    {
        state = default;
        return false;
    }

    bool TryGetFrameMetadata(out ViewportFrameMetadata metadata)
    {
        metadata = default;
        return false;
    }

    bool TryGetEditorViewProjection(float[] destination) => false;

    // EC-05 presentation state (ABI v1.26 ops 78..82). Default implementations
    // keep offline/fake sources inert, so a capability flip can never succeed
    // without a real backend behind it.
    bool SetViewMode(int viewMode) => false;

    bool TryGetViewMode(out int viewMode)
    {
        viewMode = 0;
        return false;
    }

    bool TryGetDrawCalls(out int drawCalls)
    {
        drawCalls = 0;
        return false;
    }

    bool SetFlySpeed(float unitsPerSecond) => false;

    bool TryGetFlySpeed(out float unitsPerSecond)
    {
        unitsPerSecond = 0f;
        return false;
    }

    // Camera input (existing SET_CAMERA_INPUT op, 39-float protocol).
    void CameraPointerDelta(float dx, float dy);

    void CameraWheel(float delta);

    void CameraHover(float x, float y, bool inside);

    void CameraKey(char key, bool down);

    void CameraArrow(int direction, bool down);

    void CameraButton(int button, bool pressed) { }

    void CameraModifiers(bool alt, bool shift) { }

    void ReleaseCameraInput();

    /// <summary>
    /// Requests a hit-test at physical viewport pixels. The native host executes
    /// it on the next frame; poll <see cref="TryFetchPick"/> afterwards. Default
    /// implementations keep offline/fake sources inert.
    /// </summary>
    bool RequestPick(float x, float y) => false;

    /// <summary>Polls a previously requested pick; pending sources return Pending.</summary>
    ViewportPickOutcome TryFetchPick(out ulong sceneEntityId)
    {
        sceneEntityId = 0;
        return ViewportPickOutcome.Pending;
    }

    /// <summary>
    /// Requests a marquee pick in framebuffer top-left canonical pixels. Uses
    /// the frozen PICK op with arg0 = 1 and the existing region fetch op; no
    /// new bridge op is introduced. Default implementations stay inert.
    /// </summary>
    bool RequestRegionPick(float x0, float y0, float x1, float y1) => false;

    ViewportRegionPickResult TryFetchRegionPick()
        => new(ViewportRegionPickOutcome.Pending, 0, Array.Empty<ulong>());

    /// <summary>
    /// Pushes the native scene entity ids that should receive the selection
    /// outline. This uses the existing op-31 payload version 2; it is not a new
    /// bridge op.
    /// </summary>
    void SetSelection(IReadOnlyList<ulong> sceneEntityIds) { }

    /// <summary>Last pump's frame time in seconds (0 when unknown).</summary>
    double LastFrameSeconds { get; }

    bool TryGetRuntimeGameCamera(out RuntimeGameCameraSnapshot camera)
    {
        camera = default;
        return false;
    }

    bool TryGetTransportState(out NativeTransportSnapshot state)
    {
        state = default;
        return false;
    }

    // EC-04 transport. Default implementations keep offline/fake sources inert;
    // the native EngineHost adapter overrides them with Play/Stop/PumpOneFrame.
    TransportState TransportState => TransportState.Stopped;

    string? TransportError => null;

    bool Play() => false;

    bool Pause() => false;

    bool Resume() => false;

    bool Step(float deltaSeconds) => false;

    bool StopTransport() => false;
}
