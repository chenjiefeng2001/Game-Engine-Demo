using System.Numerics;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>v1.59: one selectable animation clip (name + duration).</summary>
public readonly record struct AnimationClipInfo(string Name,
    float DurationSeconds);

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

    /// <summary>
    /// Borrowing variant with an explicit frame-buffer generation lease. Sources
    /// that return a reusable shared buffer implement this so consumers can
    /// detect a stale read; the default wraps <see cref="TryFetchFrame"/>.
    /// </summary>
    ViewportFrameLease? TryFetchFrameLease()
        => TryFetchFrame(out var frame) && frame is not null
            ? frame.AcquireLease()
            : null;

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

    /// <summary>Adds the grid plane (0 XZ, 1 XY, 2 YZ) in the existing arg0 slot.</summary>
    bool SetGrid(bool visible, float cellSize, float opacity, int plane)
        => SetGrid(visible, cellSize, opacity);

    bool SetOverlays(int mask);

    /// <summary>
    /// v1.37: carries the mask and overlay style in one op-77 payload. Backends
    /// that cannot read the style floats keep the mask-only behavior; the view
    /// model only enables the style controls when
    /// <see cref="ISceneViewportCapabilities.SupportsOverlayStyle"/> is true.
    /// </summary>
    bool SetOverlays(int mask, ViewportOverlayStyle style)
        => SetOverlays(mask);

    /// <summary>
    /// Presentation hint for the native gizmo: tool 0..3, whether the drawn
    /// axes must follow the primary selection's local orientation, and whether
    /// they must follow the editor camera basis (View). Implemented with the
    /// existing op-31 arg1 slot, so the ABI signature is unchanged. Bit 3
    /// marks that the extension flags are present.
    /// </summary>
    void SetGizmoState(int tool, bool localAxes) { }

    /// <summary>Backends that understand View orientation override this.</summary>
    void SetGizmoState(int tool, bool localAxes, bool viewAxes)
        => SetGizmoState(tool, localAxes);

    /// <summary>
    /// Adds the pivot hint: Active/Individual draw the gizmo at the primary
    /// selection instead of the median of all selected objects.
    /// </summary>
    void SetGizmoState(int tool, bool localAxes, bool viewAxes,
        bool primaryPivot)
        => SetGizmoState(tool, localAxes, viewAxes);

    /// <summary>
    /// Adds the explicit 3D-cursor pivot. The cursor position travels in the
    /// existing op-31 strArg as an optional <c>;c=x,y,z</c> suffix.
    /// </summary>
    void SetGizmoState(int tool, bool localAxes, bool viewAxes,
        bool primaryPivot, bool cursorPivot)
        => SetGizmoState(tool, localAxes, viewAxes, primaryPivot);

    /// <summary>Stores the scene cursor used by the 3D Cursor pivot mode.</summary>
    void SetGizmoCursor(Vector3 position) { }

    /// <summary>
    /// Explicit Gimbal basis. The vectors travel in the existing op-31 strArg
    /// as an optional <c>;g=9 floats</c> suffix; null restores the normal
    /// Local/View/World basis selection.
    /// </summary>
    void SetGizmoBasis(GizmoBasis? basis) { }

    /// <summary>
    /// v1.65 (op 128): configures or clears (null) the custom native gizmo
    /// shape drawn by the depth-aware two-pass path. Offline/fake sources stay
    /// inert.
    /// </summary>
    void SetCustomGizmo(string? payload) { }

    bool TryGetCamera(out ViewportCameraState camera);

    bool TrySetCamera(ViewportCameraState camera);

    bool TryGetCameraSnapshot(out ViewportCameraSnapshot camera)
    {
        camera = default;
        return false;
    }

    bool TrySetCameraSnapshot(ViewportCameraSnapshot camera) => false;

    /// <summary>
    /// v1.34: reads one of the four native camera slots (1 = live editor
    /// camera). Backends without slots keep the default false.
    /// </summary>
    bool TryGetViewportCameraSnapshot(int slot, out ViewportCameraSnapshot camera)
    {
        camera = default;
        return false;
    }

    /// <summary>v1.34: writes one of the four native camera slots.</summary>
    bool TrySetViewportCameraSnapshot(int slot, ViewportCameraSnapshot camera)
        => false;

    /// <summary>v1.34: selects single/quad layout and the active pane.</summary>
    bool TrySetViewportLayout(bool quad, int activeSlot) => false;

    /// <summary>
    /// v1.40: concrete layout id (0 single, 1 quad, 2 columns, 3 rows).
    /// Backends that only know the bool export keep the v1.34 behavior.
    /// </summary>
    bool TrySetViewportLayoutMode(int layout, int activeSlot)
        => layout is 0 or 1 && TrySetViewportLayout(layout == 1, activeSlot);

    /// <summary>v1.34: reads the effective layout and active pane.</summary>
    bool TryGetViewportLayout(out bool quad, out int activeSlot)
    {
        quad = false;
        activeSlot = 1;
        return false;
    }

    /// <summary>v1.40: reads the concrete layout id and active pane.</summary>
    bool TryGetViewportLayoutMode(out int layout, out int activeSlot)
    {
        var ok = TryGetViewportLayout(out var quad, out activeSlot);
        layout = ok && quad ? 1 : 0;
        return ok;
    }

    /// <summary>v1.35: asymmetric quad split as width/height fractions.</summary>
    bool TrySetViewportSplit(float splitX, float splitY) => false;

    /// <summary>v1.35: reads the current quad split fractions.</summary>
    bool TryGetViewportSplit(out float splitX, out float splitY)
    {
        splitX = 0.5f;
        splitY = 0.5f;
        return false;
    }

    /// <summary>
    /// v1.32: CPU ray-cast detail at a framebuffer pixel. Backends that have a
    /// mesh scene override this; offline/fakes may leave it false.
    /// </summary>
    bool TryGetViewportPickDetail(float x, float y, out ViewportPickDetail detail)
    {
        detail = default;
        return false;
    }

    /// <summary>v1.32: nearest vertex/edge snap targets for the hit triangle.</summary>
    bool TryGetViewportSnapDetail(float x, float y, out ViewportSnapDetail detail)
    {
        detail = default;
        return false;
    }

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

    /// <summary>
    /// v1.34: view-projection of a specific camera slot/pane (1 = live editor
    /// camera). Quad backends return the pane-sized matrix so managed gizmo and
    /// marquee hit tests agree with the native per-pane projection.
    /// </summary>
    bool TryGetViewportViewProjection(int slot, float[] destination) => false;

    // EC-05 presentation state (ABI v1.26 ops 78..82). Default implementations
    // keep offline/fake sources inert, so a capability flip can never succeed
    // without a real backend behind it.
    bool SetViewMode(int viewMode) => false;

    /// <summary>
    /// v1.42 (op 93): toggles depth-based SSAO on the Shaded channel and sets
    /// its strength in [0,1]. Offline/fake sources stay inert.
    /// </summary>
    bool SetSSAO(bool enabled, float strength) => false;

    /// <summary>
    /// v1.44 (op 96): toggles the baked IBL the production renderer samples.
    /// Offline/fake sources stay inert; enabling never fabricates a bake.
    /// </summary>
    bool SetEnvironmentEnabled(bool enabled) => false;

    /// <summary>
    /// v1.48 (op 99): rebakes the production IBL from a Radiance .hdr path.
    /// Acceptance of the path is not proof of a bake; the resulting state is
    /// read back through <see cref="TryGetEnvironmentState"/>. Fake sources
    /// stay inert.
    /// </summary>
    bool SetEnvironmentSource(string path) => false;

    /// <summary>
    /// v1.49 (op 100): renders the preview sphere with the committed Material
    /// asset at <paramref name="materialPath"/> and returns bottom-up RGBA
    /// rows. False when the host predates the op or the asset cannot bind;
    /// fake sources stay inert.
    /// </summary>
    bool TryRenderMaterialPreview(string materialPath, out int width,
        out int height, out byte[] rgba, float yawDegrees = 0f)
    {
        width = 0;
        height = 0;
        rgba = System.Array.Empty<byte>();
        return false;
    }

    /// <summary>
    /// v1.50 (op 101): bakes the light probe on the given native scene entity
    /// by id. Fake sources stay inert.
    /// </summary>
    bool BakeLightProbe(ulong sceneEntityId) => false;

    /// <summary>
    /// v1.50 (op 102): reports whether a bake capture exists for the entity
    /// plus its authored enabled/range mirror. False on older hosts.
    /// </summary>
    bool TryGetLightProbeState(ulong sceneEntityId, out bool baked,
        out bool enabled, out float range)
    {
        baked = false;
        enabled = false;
        range = 0f;
        return false;
    }

    /// <summary>v1.51 (op 103): (re)builds the heightfield navmesh from mesh bounds.</summary>
    bool BakeNavMesh(float cellSize = 0.5f, float agentRadius = 0.35f,
        float agentHeight = 1.8f) => false;

    /// <summary>
    /// v1.51 (ops 104/105): stores a BFS path between two world points and
    /// reads back its (collinear-compressed) waypoints. False when no path
    /// exists or the host predates the ops.
    /// </summary>
    bool TryFindNavMeshPath(Vector3 from, Vector3 to, out Vector3[] path)
    {
        path = System.Array.Empty<Vector3>();
        return false;
    }

    /// <summary>v1.51 (op 106): bake summary (built flag + walkable count).</summary>
    bool TryGetNavMeshState(out bool built, out uint walkableCells)
    {
        built = false;
        walkableCells = 0;
        return false;
    }

    /// <summary>
    /// v1.52 (op 107): runs a sandboxed Lua editor script by absolute path;
    /// its editor operations are recorded, not applied, and read back via
    /// <see cref="TryGetEditorScriptResult"/>.
    /// </summary>
    bool ExecuteEditorScript(string absolutePath, string? selectedName = null,
        Vector3? selectedPosition = null, string? snapshotChunk = null)
        => false;

    /// <summary>v1.52 (op 108): JSON result ({ok, ops[], error}) of the last run.</summary>
    bool TryGetEditorScriptResult(out string json)
    {
        json = string.Empty;
        return false;
    }

    /// <summary>
    /// v1.44 (op 95): real baked-IBL flags plus the attempted Radiance .hdr.
    /// Default false keeps fake sources from claiming lighting state.
    /// </summary>
    /// <summary>
    /// v1.53 (op 109): toggles production shadow mapping. Offline/fake
    /// sources stay inert; enabling never fabricates a depth mapper.
    /// </summary>
    bool SetShadowEnabled(bool enabled) => false;

    /// <summary>v1.53 (op 110): shadow summary (toggle + mapper validity).</summary>
    bool TryGetShadowState(out bool enabled, out bool valid, out uint mapSize)
    {
        enabled = false;
        valid = false;
        mapSize = 0;
        return false;
    }

    /// <summary>
    /// v1.54 (op 111): ephemeral local TRS override (position xyz, euler
    /// degrees xyz, scale xyz) for one native entity during a gizmo drag.
    /// Offline/fake sources stay inert.
    /// </summary>
    bool SetTransformOverride(ulong nativeEntityId, float[] localTrs) => false;

    /// <summary>v1.54 (op 112): drops all ephemeral drag overrides.</summary>
    bool ClearTransformOverrides() => false;

    /// <summary>
    /// v1.56 (op 114): locks/unlocks edit-mode animation scrubbing at a
    /// local timeline time. Offline/fake sources stay inert.
    /// </summary>
    bool SetAnimationScrub(bool enabled, float timeSeconds) => false;

    /// <summary>v1.56 (op 115): scrub summary (toggle, time, longest clip).</summary>
    bool TryGetAnimationScrubState(out bool enabled, out float timeSeconds,
        out float durationSeconds)
    {
        enabled = false;
        timeSeconds = 0f;
        durationSeconds = 0f;
        return false;
    }

    /// <summary>
    /// v1.57 (op 116): filmic exposure for the Rendered view mode.
    /// Offline/fake sources stay inert.
    /// </summary>
    bool SetRenderExposure(float exposure) => false;

    /// <summary>
    /// v1.58 (op 117): edit-mode animation transport (play/loop/speed
    /// over the scrub channel). Offline/fake sources stay inert.
    /// </summary>
    bool SetAnimationTransport(bool playing, bool loop, float speed)
        => false;

    /// <summary>v1.58 (op 118): transport state summary.</summary>
    bool TryGetAnimationTransportState(out bool playing, out bool loop,
        out float speed, out float timeSeconds, out float durationSeconds)
    {
        playing = false;
        loop = false;
        speed = 1f;
        timeSeconds = 0f;
        durationSeconds = 0f;
        return false;
    }

    /// <summary>
    /// v1.59 (op 119): clips attached to one entity's skinning mesh,
    /// plus the active index (-1 when none). Offline/fake stay empty.
    /// </summary>
    bool TryGetAnimationClips(ulong entityId,
        out IReadOnlyList<AnimationClipInfo> clips, out int activeIndex)
    {
        clips = Array.Empty<AnimationClipInfo>();
        activeIndex = -1;
        return false;
    }

    /// <summary>v1.59 (op 120): activate one clip on an entity.</summary>
    bool SetAnimationClip(ulong entityId, int clipIndex) => false;

    /// <summary>
    /// v1.60 (op 121): absolute local vertex positions for one entity
    /// (session-scoped mesh editing). Offline/fake sources stay inert.
    /// </summary>
    bool SetMeshVertexPositions(ulong entityId,
        IReadOnlyList<(int Index, System.Numerics.Vector3 Position)> moves)
        => false;

    /// <summary>v1.61 (ops 122-124): mesh topology edits (session-scoped).</summary>
    bool DeleteMeshFaces(ulong entityId, IReadOnlyList<int> faces) => false;

    bool DeleteMeshVertices(ulong entityId, IReadOnlyList<int> vertices)
        => false;

    bool ExtrudeMeshFaces(ulong entityId, IReadOnlyList<int> faces,
        System.Numerics.Vector3 offset) => false;

    /// <summary>v1.62 (op 125): write session mesh edits back to the asset.</summary>
    bool SaveMeshAsset(ulong entityId) => false;

    /// <summary>v1.63 (op 126): whole-geometry replace for undo/redo.</summary>
    bool ReplaceMeshGeometry(ulong entityId,
        IReadOnlyList<System.Numerics.Vector3> positions,
        IReadOnlyList<System.Numerics.Vector3> normals,
        IReadOnlyList<System.Numerics.Vector2> uvs,
        IReadOnlyList<int> indices) => false;

    /// <summary>v1.64 (op 127): split mesh edges at midpoints.</summary>
    bool SplitMeshEdges(ulong entityId,
        IReadOnlyList<(int A, int B)> edges) => false;

    bool TryGetEnvironmentState(out ViewportEnvironmentState state)
    {
        state = default;
        return false;
    }

    /// <summary>
    /// v1.47 (op 98): filters the weight overlay to one bone by name. Null or
    /// empty restores the max-influence view. Fake sources stay inert.
    /// </summary>
    bool SetWeightBone(string? boneName) => false;

    /// <summary>
    /// v1.47 (op 97): the visible skeletons' sorted, unique bone names. False
    /// means the host predates the op; an empty array is a valid "no skinning".
    /// </summary>
    bool TryGetSkinningBones(out string[] bones)
    {
        bones = System.Array.Empty<string>();
        return false;
    }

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

    /// <summary>
    /// v1.33 shape-aware region pick over the same PICK op. <paramref name="maskKind"/>
    /// is 1 (box), 2 (circle) or 3 (polygon). For a circle the values are
    /// cx/cy/radius in slot 0..2; for a polygon they are the bounding rect and
    /// <paramref name="polygonWire"/> carries "x,y;x,y;...". Default stays inert.
    /// </summary>
    bool RequestRegionPick(int maskKind, float a0, float a1, float a2,
        float a3, string? polygonWire) => false;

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

    /// <summary>
    /// v1.41: probes the native D3D11 shared presentation texture. A successful
    /// read with <c>Available == false</c> or <c>Status != 0</c> means the
    /// presenter must keep consuming RGBA readback frames.
    /// </summary>
    bool TryGetPresentationSharedTexture(
        out PresentationSharedTextureSnapshot snapshot)
    {
        snapshot = default;
        return false;
    }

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
