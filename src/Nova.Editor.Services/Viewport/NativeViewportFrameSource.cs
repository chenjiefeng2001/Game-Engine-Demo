using Nova.Editor.Native;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Engine-host frame source. Creation is fail-soft: a missing DLL, an ABI
/// mismatch or a native init failure returns null and the shell keeps the
/// offline placeholder (capability-driven, no crash).
/// </summary>
public sealed class NativeViewportFrameSource : IViewportFrameSource, IDisposable
{
    private readonly NativeViewportSession _session;
    private bool _disposed;

    private NativeViewportFrameSource(NativeViewportSession session, string backendName)
    {
        _session = session;
        BackendName = backendName;
        var capabilities = SceneViewportCapabilities.FromAbi(
            session.AbiVersion, session.OpCount);
        // v1.55: a probed op mask downgrades any surface whose ops this
        // build does not actually implement.
        Capabilities = session.OpCapabilityWords is { } words
            ? capabilities.WithOpMask(words)
            : capabilities;
    }

    public bool IsAvailable => !_disposed && _session.HostReady;

    public ISceneViewportCapabilities Capabilities { get; }

    public string BackendName { get; }

    public double LastFrameSeconds => _session.LastFrameSeconds;

    public bool TryGetPresentationSharedTexture(
        out PresentationSharedTextureSnapshot snapshot)
    {
        snapshot = default;
        return !_disposed && _session.TryGetPresentationSharedTexture(out snapshot);
    }

    public bool TryGetRuntimeGameCamera(out RuntimeGameCameraSnapshot camera)
    {
        camera = default;
        return !_disposed && _session.TryGetRuntimeGameCamera(out camera);
    }

    public bool TryGetTransportState(out NativeTransportSnapshot state)
    {
        state = default;
        return !_disposed && _session.TryGetTransportState(out state);
    }

    public ulong LastFrameId => _session.LastFrameId;

    public int FrameFetchBufferAllocations => _session.FrameFetchBufferAllocations;

    /// <summary>
    /// Tries to attach the engine host. <paramref name="projectRoot"/> is the
    /// repository root; manifest/scene are project-relative (M1-A contract).
    /// </summary>
    public static NativeViewportFrameSource? TryCreate(
        string projectRoot,
        string manifestRelativePath,
        string sceneRelativePath,
        out string? error)
    {
        var session = NativeViewportSession.TryCreate(
            projectRoot, manifestRelativePath, sceneRelativePath, out error);
        if (session is null)
            return null;

        return new NativeViewportFrameSource(session, "engine-host");
    }

    public bool TryPump(double deltaSeconds)
        => !_disposed && _session.Pump((float)Math.Clamp(deltaSeconds, 0d, 0.1d));

    public bool TryFetchFrame(out ViewportFrame? frame)
    {
        if (_disposed)
        {
            frame = null;
            return false;
        }

        return _session.TryFetchFrame(out frame);
    }

    public ViewportFrameLease? TryFetchFrameLease()
        => !_disposed && _session.TryFetchFrameLease(out var lease)
            ? lease
            : null;

    public bool TryFetchFrameAsync(out ViewportFrame? frame, out bool pending)
    {
        if (_disposed)
        {
            frame = null;
            pending = false;
            return false;
        }
        return _session.TryFetchFrameAsync(out frame, out pending);
    }

    public bool SetGameView(bool enabled, int width, int height)
        => !_disposed && _session.SetGameView(enabled, width, height);

    public bool TryFetchGameViewFrame(out ViewportFrame? frame)
    {
        if (_disposed)
        {
            frame = null;
            return false;
        }
        return _session.TryFetchGameViewFrame(out frame);
    }

    public bool TryFetchGameViewFrameAsync(out ViewportFrame? frame, out bool pending)
    {
        if (_disposed)
        {
            frame = null;
            pending = false;
            return false;
        }
        return _session.TryFetchGameViewFrameAsync(out frame, out pending);
    }

    public bool TryResize(int width, int height)
        => !_disposed && _session.TryResize(width, height);

    public bool SetGrid(bool visible, float cellSize, float opacity)
        => SetGrid(visible, cellSize, opacity, plane: 0);

    public bool SetGrid(bool visible, float cellSize, float opacity, int plane)
        => !_disposed && _session.SetGrid(visible, cellSize, opacity, plane);

    public bool SetOverlays(int mask)
        => !_disposed && _session.SetOverlays(mask);

    public bool SetOverlays(int mask, ViewportOverlayStyle style)
        => !_disposed && _session.SetOverlays(mask, style);

    public void SetGizmoState(int tool, bool localAxes)
        => SetGizmoState(tool, localAxes, viewAxes: false);

    public void SetGizmoState(int tool, bool localAxes, bool viewAxes)
        => SetGizmoState(tool, localAxes, viewAxes, primaryPivot: false);

    public void SetGizmoState(int tool, bool localAxes, bool viewAxes,
        bool primaryPivot)
        => SetGizmoState(
            tool, localAxes, viewAxes, primaryPivot, cursorPivot: false);

    public void SetGizmoState(int tool, bool localAxes, bool viewAxes,
        bool primaryPivot, bool cursorPivot)
    {
        if (!_disposed)
            _session.SetGizmoState(
                tool, localAxes, viewAxes, primaryPivot, cursorPivot);
    }

    public void SetGizmoCursor(System.Numerics.Vector3 position)
    {
        if (!_disposed)
            _session.SetGizmoCursor(position);
    }

    public void SetGizmoBasis(GizmoBasis? basis)
    {
        if (!_disposed)
            _session.SetGizmoBasis(basis);
    }

    public void SetCustomGizmo(string? payload)
    {
        if (!_disposed)
            _session.SetCustomGizmo(payload);
    }

    public bool TryGetCamera(out ViewportCameraState camera)
    {
        if (_disposed)
        {
            camera = default;
            return false;
        }

        return _session.TryGetCamera(out camera);
    }

    public bool TrySetCamera(ViewportCameraState camera)
        => !_disposed && _session.TrySetCamera(camera);

    public bool TryGetCameraSnapshot(out ViewportCameraSnapshot camera)
    {
        if (_disposed)
        {
            camera = default;
            return false;
        }
        return _session.TryGetCameraSnapshot(out camera);
    }

    public bool TrySetCameraSnapshot(ViewportCameraSnapshot camera)
        => !_disposed && _session.TrySetCameraSnapshot(camera);

    public bool TryGetViewportCameraSnapshot(
        int slot, out ViewportCameraSnapshot camera)
    {
        camera = default;
        return !_disposed && _session.TryGetViewportCameraSnapshot(slot, out camera);
    }

    public bool TrySetViewportCameraSnapshot(
        int slot, ViewportCameraSnapshot camera)
        => !_disposed && _session.TrySetViewportCameraSnapshot(slot, camera);

    public bool TrySetViewportLayout(bool quad, int activeSlot)
        => !_disposed && _session.TrySetViewportLayout(quad, activeSlot);

    public bool TrySetViewportLayoutMode(int layout, int activeSlot)
        => !_disposed && _session.TrySetViewportLayoutMode(layout, activeSlot);

    public bool TryGetViewportLayout(out bool quad, out int activeSlot)
    {
        quad = false;
        activeSlot = 1;
        return !_disposed && _session.TryGetViewportLayout(out quad, out activeSlot);
    }

    public bool TryGetViewportLayoutMode(out int layout, out int activeSlot)
    {
        layout = 0;
        activeSlot = 1;
        return !_disposed &&
            _session.TryGetViewportLayoutMode(out layout, out activeSlot);
    }

    public bool TrySetViewportSplit(float splitX, float splitY)
        => !_disposed && _session.TrySetViewportSplit(splitX, splitY);

    public bool TryGetViewportSplit(out float splitX, out float splitY)
    {
        splitX = 0.5f;
        splitY = 0.5f;
        return !_disposed &&
               _session.TryGetViewportSplit(out splitX, out splitY);
    }

    public bool TryGetViewportPickDetail(
        float x, float y, out ViewportPickDetail detail)
    {
        if (_disposed)
        {
            detail = default;
            return false;
        }
        return _session.TryGetViewportPickDetail(x, y, out detail);
    }

    public bool TryGetViewportSnapDetail(
        float x, float y, out ViewportSnapDetail detail)
    {
        if (_disposed)
        {
            detail = default;
            return false;
        }
        return _session.TryGetViewportSnapDetail(x, y, out detail);
    }

    public bool TrySaveProject(out string? error)
    {
        if (_disposed)
        {
            error = "viewport source is disposed";
            return false;
        }
        return _session.TrySaveProject(out error);
    }

    public bool ApplySceneProjection(string projectionJson)
        => !_disposed && _session.ApplySceneProjection(projectionJson);

    /// <summary>Drains native engine logs for the managed console.</summary>
    public bool TryPollEngineLogs(
        ulong afterSequence,
        out IReadOnlyList<EngineLogRecordView> records,
        out EngineLogPollInfo info,
        out string? error)
    {
        if (_disposed)
        {
            records = [];
            info = default;
            error = "viewport source is disposed";
            return false;
        }
        return _session.TryPollEngineLogs(afterSequence, out records, out info, out error);
    }

    public bool TryGetSceneProjectionState(out SceneProjectionState state)
    {
        if (_disposed)
        {
            state = default;
            return false;
        }
        return _session.TryGetSceneProjectionState(out state);
    }

    public bool TryGetFrameMetadata(out ViewportFrameMetadata metadata)
    {
        if (_disposed)
        {
            metadata = default;
            return false;
        }
        return _session.TryGetFrameMetadata(out metadata);
    }

    public bool TryGetEditorViewProjection(float[] destination)
        => !_disposed && _session.TryGetEditorViewProjection(destination);

    public bool TryGetViewportViewProjection(int slot, float[] destination)
        => !_disposed && _session.TryGetEditorViewProjection(destination, slot);

    public bool SetViewMode(int viewMode)
        => !_disposed && _session.SetViewMode(viewMode);

    public bool SetSSAO(bool enabled, float strength)
        => !_disposed && _session.SetSSAO(enabled, strength);

    public bool SetEnvironmentEnabled(bool enabled)
        => !_disposed && _session.SetEnvironmentEnabled(enabled);

    public bool SetShadowEnabled(bool enabled)
        => !_disposed && _session.SetShadowEnabled(enabled);

    public bool SetTransformOverride(ulong nativeEntityId, float[] localTrs)
        => !_disposed && _session.SetTransformOverride(nativeEntityId, localTrs);

    public bool ClearTransformOverrides()
        => !_disposed && _session.ClearTransformOverrides();

    public bool SetRenderExposure(float exposure)
        => !_disposed && _session.SetRenderExposure(exposure);

    public bool SetAnimationScrub(bool enabled, float timeSeconds)
        => !_disposed && _session.SetAnimationScrub(enabled, timeSeconds);

    public bool TryGetAnimationScrubState(out bool enabled,
        out float timeSeconds, out float durationSeconds)
    {
        enabled = false;
        timeSeconds = 0f;
        durationSeconds = 0f;
        return !_disposed && _session.TryGetAnimationScrubState(
            out enabled, out timeSeconds, out durationSeconds);
    }

    public bool SetAnimationTransport(bool playing, bool loop, float speed)
        => !_disposed && _session.SetAnimationTransport(playing, loop, speed);

    public bool TryGetAnimationTransportState(out bool playing,
        out bool loop, out float speed, out float timeSeconds,
        out float durationSeconds)
    {
        playing = false;
        loop = false;
        speed = 1f;
        timeSeconds = 0f;
        durationSeconds = 0f;
        return !_disposed && _session.TryGetAnimationTransportState(
            out playing, out loop, out speed, out timeSeconds,
            out durationSeconds);
    }

    public bool TryGetAnimationClips(ulong entityId,
        out IReadOnlyList<AnimationClipInfo> clips, out int activeIndex)
    {
        clips = Array.Empty<AnimationClipInfo>();
        activeIndex = -1;
        if (_disposed ||
            !_session.TryGetAnimationClips(entityId, out var raw, out activeIndex))
            return false;
        var converted = new AnimationClipInfo[raw.Length];
        for (var i = 0; i < raw.Length; i++)
            converted[i] = new AnimationClipInfo(raw[i].Name,
                raw[i].DurationSeconds);
        clips = converted;
        return true;
    }

    public bool SetAnimationClip(ulong entityId, int clipIndex)
        => !_disposed && _session.SetAnimationClip(entityId, clipIndex);

    public bool SetMeshVertexPositions(ulong entityId,
        IReadOnlyList<(int Index, System.Numerics.Vector3 Position)> moves)
        => !_disposed && _session.SetMeshVertexPositions(entityId, moves);

    public bool DeleteMeshFaces(ulong entityId, IReadOnlyList<int> faces)
        => !_disposed && _session.DeleteMeshFaces(entityId, faces);

    public bool DeleteMeshVertices(ulong entityId,
        IReadOnlyList<int> vertices)
        => !_disposed && _session.DeleteMeshVertices(entityId, vertices);

    public bool ExtrudeMeshFaces(ulong entityId, IReadOnlyList<int> faces,
        System.Numerics.Vector3 offset)
        => !_disposed && _session.ExtrudeMeshFaces(entityId, faces, offset);

    public bool SaveMeshAsset(ulong entityId)
        => !_disposed && _session.SaveMeshAsset(entityId);

    public bool ReplaceMeshGeometry(ulong entityId,
        IReadOnlyList<System.Numerics.Vector3> positions,
        IReadOnlyList<System.Numerics.Vector3> normals,
        IReadOnlyList<System.Numerics.Vector2> uvs,
        IReadOnlyList<int> indices)
        => !_disposed && _session.ReplaceMeshGeometry(entityId, positions,
            normals, uvs, indices);

    public bool SplitMeshEdges(ulong entityId,
        IReadOnlyList<(int A, int B)> edges)
        => !_disposed && _session.SplitMeshEdges(entityId, edges);

    public bool TryGetShadowState(out bool enabled, out bool valid,
        out uint mapSize)
    {
        enabled = false;
        valid = false;
        mapSize = 0;
        return !_disposed &&
               _session.TryGetShadowState(out enabled, out valid, out mapSize);
    }

    public bool SetEnvironmentSource(string path)
        => !_disposed && _session.SetEnvironmentSource(path);

    public bool TryRenderMaterialPreview(string materialPath, out int width,
        out int height, out byte[] rgba, float yawDegrees = 0f)
    {
        if (_disposed)
        {
            width = 0;
            height = 0;
            rgba = Array.Empty<byte>();
            return false;
        }
        return _session.TryRenderMaterialPreview(materialPath, out width,
            out height, out rgba, yawDegrees);
    }

    public bool BakeLightProbe(ulong sceneEntityId)
        => !_disposed && _session.BakeLightProbe(sceneEntityId);

    public bool TryGetLightProbeState(ulong sceneEntityId, out bool baked,
        out bool enabled, out float range)
    {
        if (_disposed)
        {
            baked = false;
            enabled = false;
            range = 0f;
            return false;
        }
        return _session.TryGetLightProbeState(sceneEntityId, out baked,
            out enabled, out range);
    }

    public bool BakeNavMesh(float cellSize = 0.5f, float agentRadius = 0.35f,
        float agentHeight = 1.8f)
        => !_disposed && _session.BakeNavMesh(cellSize, agentRadius, agentHeight);

    public bool TryFindNavMeshPath(System.Numerics.Vector3 from,
        System.Numerics.Vector3 to, out System.Numerics.Vector3[] path)
    {
        if (_disposed)
        {
            path = Array.Empty<System.Numerics.Vector3>();
            return false;
        }
        return _session.TryFindNavMeshPath(from, to, out path);
    }

    public bool TryGetNavMeshState(out bool built, out uint walkableCells)
    {
        if (_disposed)
        {
            built = false;
            walkableCells = 0;
            return false;
        }
        return _session.TryGetNavMeshState(out built, out walkableCells);
    }

    public bool ExecuteEditorScript(string absolutePath,
        string? selectedName = null,
        System.Numerics.Vector3? selectedPosition = null,
        string? snapshotChunk = null)
        => !_disposed &&
           _session.ExecuteEditorScript(absolutePath, selectedName,
               selectedPosition, snapshotChunk);

    public bool TryGetEditorScriptResult(out string json)
    {
        if (_disposed)
        {
            json = string.Empty;
            return false;
        }
        return _session.TryGetEditorScriptResult(out json);
    }

    public bool TryGetEnvironmentState(out ViewportEnvironmentState state)
    {
        if (_disposed)
        {
            state = default;
            return false;
        }
        return _session.TryGetEnvironmentState(out state);
    }

    public bool SetWeightBone(string? boneName)
        => !_disposed && _session.SetWeightBone(boneName);

    public bool TryGetSkinningBones(out string[] bones)
    {
        if (_disposed)
        {
            bones = System.Array.Empty<string>();
            return false;
        }
        return _session.TryGetSkinningBones(out bones);
    }

    public bool TryGetViewMode(out int viewMode)
    {
        if (_disposed)
        {
            viewMode = 0;
            return false;
        }

        return _session.TryGetViewMode(out viewMode);
    }

    public bool TryGetDrawCalls(out int drawCalls)
    {
        if (_disposed)
        {
            drawCalls = 0;
            return false;
        }

        return _session.TryGetDrawCalls(out drawCalls);
    }

    public bool SetFlySpeed(float unitsPerSecond)
        => !_disposed && _session.SetFlySpeed(unitsPerSecond);

    public bool TryGetFlySpeed(out float unitsPerSecond)
    {
        if (_disposed)
        {
            unitsPerSecond = 0f;
            return false;
        }

        return _session.TryGetFlySpeed(out unitsPerSecond);
    }

    public void CameraPointerDelta(float dx, float dy)
    {
        if (!_disposed) _session.CameraPointerDelta(dx, dy);
    }

    public void CameraWheel(float delta)
    {
        if (!_disposed) _session.CameraWheel(delta);
    }

    public void CameraHover(float x, float y, bool inside)
    {
        if (!_disposed) _session.CameraHover(x, y, inside);
    }

    public void CameraKey(char key, bool down)
    {
        if (!_disposed) _session.CameraKey(key, down);
    }

    public void CameraArrow(int direction, bool down)
    {
        if (!_disposed) _session.CameraArrow(direction, down);
    }

    public void CameraButton(int button, bool pressed)
    {
        if (!_disposed) _session.CameraButton(button, pressed);
    }

    public void CameraModifiers(bool alt, bool shift)
    {
        if (!_disposed) _session.CameraModifiers(alt, shift);
    }

    public void ReleaseCameraInput()
    {
        if (!_disposed) _session.ReleaseCameraInput();
    }

    public bool RequestPick(float x, float y)
        => !_disposed && _session.RequestPick(x, y);

    public ViewportPickOutcome TryFetchPick(out ulong sceneEntityId)
        => _disposed
            ? Miss(out sceneEntityId)
            : _session.TryFetchPick(out sceneEntityId);

    public bool RequestRegionPick(float x0, float y0, float x1, float y1)
        => !_disposed && _session.RequestRegionPick(x0, y0, x1, y1);

    public bool RequestRegionPick(int maskKind, float a0, float a1, float a2,
        float a3, string? polygonWire)
        => !_disposed &&
           _session.RequestRegionPick(maskKind, a0, a1, a2, a3, polygonWire);

    public ViewportRegionPickResult TryFetchRegionPick()
        => _disposed
            ? new(ViewportRegionPickOutcome.Fault, 0, Array.Empty<ulong>())
            : _session.TryFetchRegionPick();

    public void SetSelection(IReadOnlyList<ulong> sceneEntityIds)
    {
        if (!_disposed) _session.SetSelection(sceneEntityIds);
    }

    public TransportState TransportState => _disposed
        ? TransportState.Stopped
        : _session.TransportState;

    public string? TransportError => _disposed ? "viewport is disposed" : _session.TransportError;

    public bool Play() => !_disposed && _session.Play();

    public bool Pause() => !_disposed && _session.Pause();

    public bool Resume() => !_disposed && _session.Resume();

    public bool Step(float deltaSeconds) => !_disposed && _session.Step(deltaSeconds);

    public bool StopTransport() => !_disposed && _session.StopTransport();

    private static ViewportPickOutcome Miss(out ulong sceneEntityId)
    {
        sceneEntityId = 0;
        return ViewportPickOutcome.Miss;
    }

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        _session.Dispose();
    }
}
