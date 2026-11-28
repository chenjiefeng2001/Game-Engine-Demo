using System.Globalization;
using System.Text;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Native;

/// <summary>
/// Minimal EngineHost session for the Nova viewport. It reuses the existing
/// v1.25 exports (create/open/pump/resize/frame/grid/overlays/camera) and never
/// adds or changes an op.
/// </summary>
public sealed class NativeViewportSession : IDisposable
{
    private readonly IntPtr _host;
    private readonly byte[] _frameBuffer = new byte[EditorBridgeApi.MaxPacketBytes];
    private readonly byte[] _gameFrameBuffer = new byte[EditorBridgeApi.MaxPacketBytes];
    private bool _disposed;
    private int _frameFetchAllocations;
    private readonly object _inputGate = new();
    private float _camDx, _camDy, _camWheel;
    private bool _camLeft, _camMiddle, _camRight, _camAlt, _camShift;
    private bool _camW, _camA, _camS, _camD, _camQ, _camE;
    private bool _camUp, _camDown, _camLeftKey, _camRightKey;
    private float _hoverX, _hoverY;
    private bool _hoverInside;
    private ulong[] _selectionSceneIds = Array.Empty<ulong>();
    private TransportState _transportState = TransportState.Stopped;
    private bool _stepPending;
    private float _stepDelta = 1f / 60f;
    private string? _transportError;
    private string? _projectionError;
    private long _projectionEditId;
    private bool _hostUnavailable;

    private const int PickPacketBytes = 32;
    private const int PickOffsetStatus = 4;
    private const int PickOffsetEntityId = 24;
    private const int PickOffsetEntityIndex = 28;
    private const int PickStatusHit = 0;
    private const uint PickIndexNone = uint.MaxValue;

    private NativeViewportSession(IntPtr host, int abiVersion)
    {
        _host = host;
        AbiVersion = abiVersion;
    }

    public int AbiVersion { get; }

    public int OpCount => (int)EditorBridgeApi.OpCount;

    public bool IsOpen { get; private set; }

    public bool HostReady => IsOpen && !_hostUnavailable && !_disposed;

    public ulong LastFrameId { get; private set; }

    public float LastFrameSeconds { get; private set; }

    public int FrameFetchBufferAllocations => _frameFetchAllocations;

    public TransportState TransportState => _transportState;

    public string? TransportError => _transportError;

    /// <summary>Starts the native runtime world through the existing Play export.</summary>
    public bool Play()
    {
        if (!IsOpen || _disposed)
            return false;
        if (_transportState == TransportState.Playing)
            return true;
        if (_transportState == TransportState.Paused)
            return Resume();

        _transportState = TransportState.Starting;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Play(_host, -1, ref result);
        if (code < 0 || result.Status != EditorBridgeApi.StatusSuccess)
        {
            var diagnostic = ReadDiagnostic();
            _transportError = $"play failed (code={code}, status={result.Status}): {diagnostic}";
            if (diagnostic.Contains("not accepting commands", StringComparison.OrdinalIgnoreCase)
                || diagnostic.Contains("runtime session is unavailable", StringComparison.OrdinalIgnoreCase))
            {
                _hostUnavailable = true;
            }
            _transportState = TransportState.Stopped;
            return false;
        }

        _transportError = null;
        _transportState = TransportState.Playing;
        return true;
    }

    /// <summary>Pauses frame pumping; the runtime world stays alive.</summary>
    public bool Pause()
    {
        if (_transportState != TransportState.Playing)
            return _transportState == TransportState.Paused;

        _transportState = TransportState.Pausing;
        _transportState = TransportState.Paused;
        return true;
    }

    public bool Resume()
    {
        if (_transportState == TransportState.Paused)
        {
            _transportState = TransportState.Playing;
            return true;
        }

        return _transportState == TransportState.Playing || Play();
    }

    /// <summary>Advances exactly one fixed frame while paused.</summary>
    public bool Step(float deltaSeconds)
    {
        if (_transportState != TransportState.Paused || !IsOpen || _disposed)
            return false;

        _stepPending = true;
        _stepDelta = Math.Clamp(deltaSeconds, 1f / 240f, 0.1f);
        return Pump(_stepDelta);
    }

    /// <summary>Stops the runtime world through the existing Stop export.</summary>
    public bool StopTransport()
    {
        if (!IsOpen || _disposed)
            return false;
        if (_transportState == TransportState.Stopped)
            return true;

        var previousState = _transportState;
        _transportState = TransportState.Stopping;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Stop(_host, ref result);
        if (code < 0)
        {
            _transportError = $"stop failed (code={code}, status={result.Status}): {ReadDiagnostic()}";
            _transportState = previousState;
            return false;
        }

        _stepPending = false;
        _transportError = null;
        _transportState = TransportState.Stopped;
        return true;
    }

    /// <summary>
    /// Opens the sample project through the existing rooted-open export. Returns
    /// null (with a diagnostic) when the DLL, ABI or native host is unavailable —
    /// the caller stays on the offline placeholder.
    /// </summary>
    public static NativeViewportSession? TryCreate(
        string projectRoot,
        string manifestRelativePath,
        string sceneRelativePath,
        out string? error)
    {
        error = null;

        if (!NativeBridgeLocator.TryLoad(out var dllPath))
        {
            error = "EditorBridge.dll not found";
            return null;
        }

        try
        {
            if (EditorBridgeApi.EditorBridge_RegisterMainThread() != 1)
            {
                error = "EditorBridge main-thread registration failed";
                return null;
            }

            var abi = EditorBridgeApi.EngineHost_GetApiVersion();
            if (abi != EditorBridgeApi.ExpectedAbiVersion)
            {
                error = $"ABI mismatch: expected 0x{EditorBridgeApi.ExpectedAbiVersion:X8}, got 0x{abi:X8}";
                return null;
            }

            var result = default(EditorBridgeApi.RuntimeResult);
            var host = EditorBridgeApi.EngineHost_Create(ref result);
            if (host == IntPtr.Zero)
            {
                error = $"EngineHost_Create failed (status={result.Status}) [{dllPath}]";
                return null;
            }

            var session = new NativeViewportSession(host, abi);
            if (!session.OpenProject(projectRoot, manifestRelativePath, sceneRelativePath, out error))
            {
                session.Dispose();
                return null;
            }

            return session;
        }
        catch (Exception ex) when (ex is DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
        {
            error = ex.Message;
            return null;
        }
    }

    private bool OpenProject(string projectRoot, string manifest, string scene, out string? error)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_OpenProjectRooted(
            _host, projectRoot, manifest, scene, ref result);
        if (code < 0 || result.Status != EditorBridgeApi.StatusSuccess)
        {
            error = $"open project failed (code={code}, status={result.Status})";
            return false;
        }

        error = null;
        IsOpen = true;
        return true;
    }

    private string ReadDiagnostic()
    {
        var buffer = new byte[1024];
        var length = EditorBridgeApi.EngineHost_GetLastDiagnostic(_host, buffer, buffer.Length);
        if (length <= 0)
            return "(no diagnostic)";
        return Encoding.UTF8.GetString(buffer, 0, Math.Min(length, buffer.Length)).TrimEnd('\0');
    }

    /// <summary>Pumps one frame; returns true when the frame id advanced.</summary>
    /// <summary>
    /// Reconciles the managed transport state machine against the native
    /// authoritative observation. A native Stopped always wins; a native
    /// Playing also wins so an external teardown can never leave the UI stale.
    /// </summary>
    public bool ReconcileTransport()
    {
        if (!TryGetTransportState(out var native))
            return false;

        LastNativeTransport = native;
        if (native.State == TransportState.Stopped &&
            _transportState != TransportState.Stopped)
        {
            _transportState = TransportState.Stopped;
            _stepPending = false;
            return true;
        }
        if (native.State == TransportState.Playing &&
            _transportState is TransportState.Stopped or TransportState.Paused or
                              TransportState.Stopping or TransportState.Pausing)
        {
            _transportState = TransportState.Playing;
            return true;
        }
        return false;
    }

    public NativeTransportSnapshot LastNativeTransport { get; private set; }

    public bool Pump(float deltaSeconds)
    {
        if (!IsOpen || _disposed)
            return false;

        if (_transportState == TransportState.Paused)
        {
            if (!_stepPending)
                return false;
            deltaSeconds = _stepDelta;
            _stepPending = false;
        }

        DispatchCameraInput(deltaSeconds);

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_PumpOneFrame(_host, deltaSeconds, ref result);
        if (code < 0)
        {
            _transportError = $"frame pump failed (code={code}, status={result.Status}): {ReadDiagnostic()}";
            _hostUnavailable = true;
            return false;
        }

        if (result.EffectiveDtSeconds > 0f && float.IsFinite(result.EffectiveDtSeconds))
            LastFrameSeconds = result.EffectiveDtSeconds;

        var advanced = result.FrameId != LastFrameId;
        LastFrameId = result.FrameId;
        if (advanced) ReconcileTransport();
        return advanced;
    }

    // ── Camera input (existing op 31, 39-float protocol) ─────────────

    public void CameraPointerDelta(float dx, float dy)
    {
        lock (_inputGate) { _camDx += dx; _camDy += dy; }
    }

    public void CameraWheel(float delta)
    {
        lock (_inputGate) { _camWheel += delta; }
    }

    public void CameraButton(int button, bool pressed)
    {
        lock (_inputGate)
        {
            switch (button)
            {
                case 0: _camLeft = pressed; break;
                case 1: _camRight = pressed; break;
                case 2: _camMiddle = pressed; break;
            }
        }
    }

    public void CameraModifiers(bool alt, bool shift)
    {
        lock (_inputGate) { _camAlt = alt; _camShift = shift; }
    }

    public void CameraHover(float x, float y, bool inside)
    {
        lock (_inputGate) { _hoverX = x; _hoverY = y; _hoverInside = inside; }
    }

    public void CameraKey(char key, bool down)
    {
        lock (_inputGate)
        {
            switch (char.ToUpperInvariant(key))
            {
                case 'W': _camW = down; break;
                case 'A': _camA = down; break;
                case 'S': _camS = down; break;
                case 'D': _camD = down; break;
                case 'Q': _camQ = down; break;
                case 'E': _camE = down; break;
            }
        }
    }

    public void CameraArrow(int direction, bool down)
    {
        lock (_inputGate)
        {
            switch (direction)
            {
                case 0: _camUp = down; break;
                case 1: _camDown = down; break;
                case 2: _camLeftKey = down; break;
                case 3: _camRightKey = down; break;
            }
        }
    }

    public void ReleaseCameraInput()
    {
        lock (_inputGate)
        {
            _camDx = _camDy = _camWheel = 0f;
            _camLeft = _camMiddle = _camRight = false;
            _camAlt = _camShift = false;
            _camW = _camA = _camS = _camD = _camQ = _camE = false;
            _camUp = _camDown = _camLeftKey = _camRightKey = false;
            _hoverInside = false;
        }
    }

    /// <summary>
    /// Selection for the native outline pass. The ids are native scene entity
    /// ids, sent through the existing op-31 payload version 2; no new op.
    /// </summary>
    public void SetSelection(IReadOnlyList<ulong> sceneEntityIds)
    {
        lock (_inputGate)
        {
            var count = Math.Min(sceneEntityIds.Count, 16);
            var copy = new ulong[count];
            for (var i = 0; i < count; ++i)
                copy[i] = sceneEntityIds[i];
            _selectionSceneIds = copy;
        }
    }

    public bool RequestPick(float x, float y)
    {
        if (!IsOpen || _disposed || !float.IsFinite(x) || !float.IsFinite(y))
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpPick, 0, 0,
            null, null, null, new[] { x, y }, ref result);
        return code > 0 && result.Status == EditorBridgeApi.StatusEditAccepted;
    }

    /// <summary>
    /// Polls the typed pick packet. The packet exposes the object id and the
    /// resolved scene index; the second fetch translates the index to the
    /// stable scene entity id expected by the selection payload.
    /// </summary>
    public ViewportPickOutcome TryFetchPick(out ulong sceneEntityId)
    {
        sceneEntityId = 0;
        if (!IsOpen || _disposed)
            return ViewportPickOutcome.Fault;
        var buffer = new byte[PickPacketBytes];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpPick, 0,
            null, null, null, buffer, buffer.Length, ref result);
        // Fetch(PICK) reports success with code == 0 (the packet is copied into
        // outBuffer); only negative codes are failures.
        if (code < 0 || result.Status == EditorBridgeApi.StatusNoNewFrame)
            return ViewportPickOutcome.Pending;

        var status = BitConverter.ToInt32(buffer, PickOffsetStatus);
        if (status == 1) return ViewportPickOutcome.Miss;
        if (status == 2) return ViewportPickOutcome.OutsideViewport;
        if (status == 3) return ViewportPickOutcome.InvalidCoordinate;
        if (status == 4) return ViewportPickOutcome.NotReady;
        if (status != PickStatusHit) return ViewportPickOutcome.Fault;

        var entityIndex = BitConverter.ToUInt32(buffer, PickOffsetEntityIndex);
        if (entityIndex == PickIndexNone)
            return ViewportPickOutcome.NotReady;

        var objectId = BitConverter.ToUInt32(buffer, PickOffsetEntityId);
        if (objectId == 0)
            return ViewportPickOutcome.NotReady;

        var sceneBuffer = new byte[sizeof(ulong)];
        var sceneResult = default(EditorBridgeApi.RuntimeResult);
        var sceneCode = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetEntitySceneId,
            -1, objectId.ToString(CultureInfo.InvariantCulture), null, null,
            sceneBuffer, sceneBuffer.Length, ref sceneResult);
        if (sceneCode < sizeof(ulong))
            return ViewportPickOutcome.NotReady;

        sceneEntityId = BitConverter.ToUInt64(sceneBuffer, 0);
        return sceneEntityId != 0 ? ViewportPickOutcome.Hit : ViewportPickOutcome.NotReady;
    }

    public bool RequestRegionPick(float x0, float y0, float x1, float y1)
    {
        if (!IsOpen || _disposed ||
            !float.IsFinite(x0) || !float.IsFinite(y0) ||
            !float.IsFinite(x1) || !float.IsFinite(y1))
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpPick, EditorBridgeApi.PickArgRegion, 0,
            null, null, null, new[] { x0, y0, x1, y1 }, ref result);
        return code > 0 && result.Status == EditorBridgeApi.StatusEditAccepted;
    }

    public ViewportRegionPickResult TryFetchRegionPick()
    {
        var empty = new ViewportRegionPickResult(
            ViewportRegionPickOutcome.Pending, 0, Array.Empty<ulong>());
        if (!IsOpen || _disposed)
            return empty with { Outcome = ViewportRegionPickOutcome.Fault };

        // One fetch with full capacity: the native host reports total_count and
        // only consumes the result when the buffer can hold every entity.
        var buffer = new byte[EditorBridgeApi.RegionPickHeaderBytes +
                              EditorBridgeApi.RegionPickMaxEntities *
                              EditorBridgeApi.RegionPickEntityBytes];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpFetchViewportRegionPickResult, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < 0 || result.Status == EditorBridgeApi.StatusNoNewFrame)
            return empty;

        if (result.Status != EditorBridgeApi.StatusSuccess ||
            !RegionPickResultDecoder.TryDecode(buffer, code, out var decoded, out _))
            return empty with { Outcome = ViewportRegionPickOutcome.Fault };
        return decoded;
    }

    /// <summary>
    /// v1.29 fetch: native-authoritative runtime Game Camera binding.
    /// </summary>
    public bool TryGetRuntimeGameCamera(out RuntimeGameCameraSnapshot snapshot)
    {
        snapshot = default;
        if (!IsOpen || _disposed)
            return false;

        var buffer = new byte[48];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetRuntimeGameCamera, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code != buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var state = System.Runtime.InteropServices.MemoryMarshal.Read<EditorBridgeApi.RuntimeGameCameraStateV1>(buffer);
        if (state.StructSize != 48 || state.Version != 1)
            return false;

        snapshot = new RuntimeGameCameraSnapshot(
            state.HasRuntimeCamera != 0,
            state.IsFallback != 0,
            state.ActiveCameraId,
            state.SceneGeneration);
        return true;
    }

    /// <summary>
    /// v1.29 fetch: native-authoritative transport state and counters.
    /// </summary>
    public bool TryGetTransportState(out NativeTransportSnapshot snapshot)
    {
        snapshot = default;
        if (!IsOpen || _disposed)
            return false;

        var buffer = new byte[32];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetTransportState, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code != buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var state = System.Runtime.InteropServices.MemoryMarshal.Read<EditorBridgeApi.TransportStateV1>(buffer);
        if (state.StructSize != 32 || state.Version != 1 || state.State > 2)
            return false;

        snapshot = new NativeTransportSnapshot(
            (TransportState)(int)state.State,
            state.PlayCount, state.StopCount, state.PauseCount, state.StepCount,
            state.Generation);
        return true;
    }

    private void DispatchCameraInput(float dt)
    {
        float[] input;
        string selectionText;
        lock (_inputGate)
        {
            input = new float[39];
            input[0] = _camDx;
            input[1] = _camDy;
            input[2] = _camWheel;
            input[3] = _camRight ? 1f : 0f;
            input[4] = _camMiddle ? 1f : 0f;
            input[5] = _camLeft ? 1f : 0f;
            input[6] = _camAlt ? 1f : 0f;
            input[7] = _camShift ? 1f : 0f;
            input[8] = _camW ? 1f : 0f;
            input[9] = _camS ? 1f : 0f;
            input[10] = _camA ? 1f : 0f;
            input[11] = _camD ? 1f : 0f;
            input[12] = _camE ? 1f : 0f;
            input[13] = _camQ ? 1f : 0f;
            input[14] = _camUp ? 1f : 0f;
            input[15] = _camDown ? 1f : 0f;
            input[16] = _camLeftKey ? 1f : 0f;
            input[17] = _camRightKey ? 1f : 0f;
            input[18] = Math.Clamp(dt, 0f, 0.1f);
            input[19] = _hoverX;
            input[20] = _hoverY;
            input[21] = _hoverInside ? 1f : 0f;
            input[22] = _selectionSceneIds.Length;
            for (var i = 0; i < _selectionSceneIds.Length && 23 + i < input.Length; ++i)
                input[23 + i] = _selectionSceneIds[i];
            selectionText = string.Join(',', _selectionSceneIds.Select(
                id => id.ToString(CultureInfo.InvariantCulture)));

            _camDx = 0f;
            _camDy = 0f;
            _camWheel = 0f;
        }

        var result = default(EditorBridgeApi.RuntimeResult);
        EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetCameraInput, 2, 0,
            selectionText, null, null, input, ref result);
    }

    public bool TryFetchFrame(out ViewportFrame? frame)
    {
        frame = null;
        if (!IsOpen || _disposed)
            return false;

        if (_frameFetchAllocations == 0)
            _frameFetchAllocations = 1;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetPresentationFrame, 0,
            null, null, null, _frameBuffer, _frameBuffer.Length, ref result);

        if (code < 0 || result.Status == EditorBridgeApi.StatusNoNewFrame || code == 0)
            return false;

        if (!ViewportFrameCodec.TryDecode(_frameBuffer, code, out frame, out _))
            return false;

        if (TryGetFrameMetadata(out var metadata) && metadata.FrameId == frame!.FrameId)
            frame = new ViewportFrame(frame.FrameId, frame.Width, frame.Height, frame.Rgba)
            {
                Metadata = metadata,
            };

        LastFrameId = frame!.FrameId;
        return true;
    }

    public bool TryFetchFrameAsync(out ViewportFrame? frame, out bool pending)
    {
        frame = null;
        pending = false;
        if (!IsOpen || _disposed)
            return false;

        if (_frameFetchAllocations == 0)
            _frameFetchAllocations = 1;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetPresentationFrame, 2,
            null, null, null, _frameBuffer, _frameBuffer.Length, ref result);
        if (code == 0 && result.Status == EditorBridgeApi.StatusNoNewFrame)
        {
            pending = true;
            return false;
        }
        if (code < 0)
            return false;

        if (!ViewportFrameCodec.TryDecode(_frameBuffer, code, out frame, out _))
            return false;

        if (TryGetFrameMetadata(out var metadata) && metadata.FrameId == frame!.FrameId)
            frame = new ViewportFrame(frame.FrameId, frame.Width, frame.Height, frame.Rgba)
            {
                Metadata = metadata,
            };
        LastFrameId = frame!.FrameId;
        return true;
    }

    public bool SetGameView(bool enabled, int width, int height)
    {
        if (!IsOpen || _disposed)
            return false;
        float[]? size = enabled ? new[] { (float)width, (float)height } : null;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetGameView, enabled ? 1 : 0, 0,
            null, null, null, size, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    public bool TryFetchGameViewFrame(out ViewportFrame? frame)
    {
        frame = null;
        if (!IsOpen || _disposed)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetGameViewFrame, 0,
            null, null, null, _gameFrameBuffer, _gameFrameBuffer.Length, ref result);
        if (code <= 0 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;
        return ViewportFrameCodec.TryDecode(
            _gameFrameBuffer, code, out frame, out _);
    }

    public bool TryFetchGameViewFrameAsync(out ViewportFrame? frame, out bool pending)
    {
        frame = null;
        pending = false;
        if (!IsOpen || _disposed)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetGameViewFrame, 1,
            null, null, null, _gameFrameBuffer, _gameFrameBuffer.Length, ref result);
        if (code == 0 && result.Status == EditorBridgeApi.StatusNoNewFrame)
        {
            pending = true;
            return false;
        }
        if (code <= 0 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;
        return ViewportFrameCodec.TryDecode(
            _gameFrameBuffer, code, out frame, out _);
    }

    public bool TryResize(int width, int height)
    {
        if (!IsOpen || _disposed || width <= 0 || height <= 0)
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetViewportSize, 0, 0,
            null, null, null, new[] { (float)width, (float)height }, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    public bool SetGrid(bool visible, float cellSize, float opacity)
    {
        if (!IsOpen || _disposed)
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetViewportGrid, 0, 0,
            null, null, null,
            new[] { visible ? 1f : 0f, cellSize, opacity }, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    public bool SetOverlays(int mask)
    {
        if (!IsOpen || _disposed)
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetViewportOverlays, mask, 0,
            null, null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>
    /// v1.26 op 78. Presentation-only: the next rendered frame uses this mode.
    /// Rejects modes the production renderer cannot produce; the return value is
    /// the native decision, not an optimistic managed echo.
    /// </summary>
    public bool SetViewMode(int viewMode)
    {
        if (!IsOpen || _disposed)
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetViewMode, viewMode, 0,
            null, null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>v1.26 op 79. Reads the effective view mode from the host.</summary>
    public bool TryGetViewMode(out int viewMode)
    {
        viewMode = -1;
        if (!IsOpen || _disposed)
            return false;

        var buffer = new byte[4];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetViewMode, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < 0 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        viewMode = BitConverter.ToInt32(buffer, 0);
        return true;
    }

    /// <summary>
    /// v1.26 op 80. Draw calls submitted by the last frame. This is a
    /// non-destructive read; the in-engine HUD keeps the destructive reset.
    /// </summary>
    public bool TryGetDrawCalls(out int drawCalls)
    {
        drawCalls = 0;
        if (!IsOpen || _disposed)
            return false;

        var buffer = new byte[4];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetDrawCalls, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < 0 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        drawCalls = BitConverter.ToInt32(buffer, 0);
        return true;
    }

    /// <summary>v1.26 op 81. Camera fly speed in world units per second.</summary>
    public bool SetFlySpeed(float unitsPerSecond)
    {
        if (!IsOpen || _disposed || !float.IsFinite(unitsPerSecond) ||
            unitsPerSecond < 0.05f || unitsPerSecond > 100f)
        {
            return false;
        }

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetFlySpeed, 0, 0,
            null, null, null, new[] { unitsPerSecond }, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    public bool ApplySceneProjection(string projectionJson)
    {
        if (!IsOpen || _disposed || string.IsNullOrWhiteSpace(projectionJson))
            return false;
        if (_projectionEditId != 0)
        {
            _projectionError = "scene projection is still awaiting execution";
            return false;
        }

        _projectionError = null;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpApplySceneProjection, 0, 0,
            projectionJson, null, null, null, ref result);
        if (code < 0 || result.Status != EditorBridgeApi.StatusEditAccepted)
        {
            _projectionError = ReadDiagnostic();
            return false;
        }
        _projectionEditId = code;
        return true;
    }

    public bool TryGetSceneProjectionState(out SceneProjectionState state)
    {
        state = default;
        if (!IsOpen || _disposed) return false;
        if (_projectionEditId != 0)
        {
            var editResult = default(EditorBridgeApi.RuntimeResult);
            var editCode = EditorBridgeApi.EngineHost_PollPendingEdit(
                _host, _projectionEditId, ref editResult);
            if (editCode == 1)
                return false;
            if (editCode == 0)
            {
                if (editResult.Status != EditorBridgeApi.StatusSuccess)
                    _projectionError = ReadDiagnostic();
                _projectionEditId = 0;
            }
        }

        var buffer = new byte[System.Runtime.InteropServices.Marshal.SizeOf<
            EditorBridgeApi.SceneProjectionStateV1>()];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetSceneProjectionState, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;
        var native = System.Runtime.InteropServices.MemoryMarshal.Read<
            EditorBridgeApi.SceneProjectionStateV1>(buffer);
        state = new SceneProjectionState(
            unchecked((long)native.AppliedRevision),
            native.ProjectionGeneration, native.SceneGeneration, native.EntityCount,
            _projectionError);
        return true;
    }

    public bool TryGetFrameMetadata(out ViewportFrameMetadata metadata)
    {
        metadata = default;
        if (!IsOpen || _disposed) return false;
        var buffer = new byte[System.Runtime.InteropServices.Marshal.SizeOf<
            EditorBridgeApi.RenderFrameMetadataV1>()];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetRenderFrameMetadata, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;
        var native = System.Runtime.InteropServices.MemoryMarshal.Read<
            EditorBridgeApi.RenderFrameMetadataV1>(buffer);
        metadata = new ViewportFrameMetadata(
            native.FrameId, unchecked((long)native.DocumentRevision),
            native.ProjectionGeneration, native.SceneGeneration,
            native.SurfaceGeneration, native.ViewportId, native.DrawCalls,
            native.EntityCount);
        return true;
    }

    public bool TryGetEditorViewProjection(float[] destination)
    {
        if (!IsOpen || _disposed || destination is null || destination.Length < 16)
            return false;
        var buffer = new byte[sizeof(float) * 16];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetEditorViewProjection, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;
        Buffer.BlockCopy(buffer, 0, destination, 0, buffer.Length);
        return true;
    }

    /// <summary>v1.26 op 82. Reads the effective fly speed from the host.</summary>
    public bool TryGetFlySpeed(out float unitsPerSecond)
    {
        unitsPerSecond = 0f;
        if (!IsOpen || _disposed)
            return false;

        var buffer = new byte[4];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetFlySpeed, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < 0 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        unitsPerSecond = BitConverter.ToSingle(buffer, 0);
        return true;
    }

    public bool TryGetCamera(out ViewportCameraState camera)
    {
        camera = default;
        if (!IsOpen || _disposed)
            return false;

        var state = new EditorBridgeApi.EditorCameraState
        {
            StructSize = (uint)System.Runtime.InteropServices.Marshal.SizeOf<EditorBridgeApi.EditorCameraState>(),
        };
        if (EditorBridgeApi.EngineHost_GetEditorCameraState(_host, ref state) != 0)
            return false;

        camera = new ViewportCameraState(
            state.Projection, state.FieldOfView, state.OrthographicSize,
            state.Yaw, state.Pitch, state.Distance);
        return true;
    }

    public bool TrySetCamera(ViewportCameraState camera)
    {
        if (!IsOpen || _disposed)
            return false;

        // EditorCameraState is a full snapshot: projection/FOV alone are
        // rejected (distance and clip planes must be positive). Merge the
        // partial UI state into the current native snapshot so an FOV or
        // ortho edit never resets the camera pose.
        var state = new EditorBridgeApi.EditorCameraState
        {
            StructSize = (uint)System.Runtime.InteropServices.Marshal.SizeOf<EditorBridgeApi.EditorCameraState>(),
        };
        if (EditorBridgeApi.EngineHost_GetEditorCameraState(_host, ref state) != 0)
            return false;

        state.Projection = camera.Projection;
        state.FieldOfView = camera.FieldOfView;
        state.OrthographicSize = camera.OrthographicSize > 0f
            ? camera.OrthographicSize
            : state.OrthographicSize;
        state.Yaw = camera.Yaw;
        state.Pitch = camera.Pitch;
        state.Distance = camera.Distance > 0f ? camera.Distance : state.Distance;
        return EditorBridgeApi.EngineHost_SetEditorCameraState(_host, ref state) == 0;
    }

    public bool TryGetCameraSnapshot(out ViewportCameraSnapshot camera)
    {
        camera = default;
        if (!IsOpen || _disposed)
            return false;

        var state = new EditorBridgeApi.EditorCameraState
        {
            StructSize = (uint)System.Runtime.InteropServices.Marshal.SizeOf<EditorBridgeApi.EditorCameraState>(),
        };
        if (EditorBridgeApi.EngineHost_GetEditorCameraState(_host, ref state) != 0)
            return false;

        camera = new ViewportCameraSnapshot(
            state.Projection, state.FocusX, state.FocusY, state.FocusZ,
            state.Yaw, state.Pitch, state.Distance, state.FieldOfView,
            state.OrthographicSize, state.NearPlane, state.FarPlane);
        return true;
    }

    public bool TrySetCameraSnapshot(ViewportCameraSnapshot camera)
    {
        if (!IsOpen || _disposed ||
            !float.IsFinite(camera.FocusX) || !float.IsFinite(camera.FocusY) ||
            !float.IsFinite(camera.FocusZ) || !float.IsFinite(camera.Yaw) ||
            !float.IsFinite(camera.Pitch) || !float.IsFinite(camera.Distance) ||
            !float.IsFinite(camera.FieldOfView) || !float.IsFinite(camera.OrthographicSize) ||
            !float.IsFinite(camera.NearPlane) || !float.IsFinite(camera.FarPlane) ||
            camera.Distance <= 0f || camera.FieldOfView <= 0f ||
            camera.OrthographicSize <= 0f || camera.NearPlane <= 0f ||
            camera.FarPlane <= camera.NearPlane ||
            (camera.Projection != ViewportCameraState.ProjectionPerspective &&
             camera.Projection != ViewportCameraState.ProjectionOrthographic))
        {
            return false;
        }

        var state = new EditorBridgeApi.EditorCameraState
        {
            StructSize = (uint)System.Runtime.InteropServices.Marshal.SizeOf<EditorBridgeApi.EditorCameraState>(),
            Projection = camera.Projection,
            FocusX = camera.FocusX,
            FocusY = camera.FocusY,
            FocusZ = camera.FocusZ,
            Yaw = camera.Yaw,
            Pitch = camera.Pitch,
            Distance = camera.Distance,
            FieldOfView = camera.FieldOfView,
            OrthographicSize = camera.OrthographicSize,
            NearPlane = camera.NearPlane,
            FarPlane = camera.FarPlane,
        };
        return EditorBridgeApi.EngineHost_SetEditorCameraState(_host, ref state) == 0;
    }

    public bool TrySaveProject(out string? error)
    {
        error = null;
        if (!IsOpen || _disposed)
        {
            error = "native host is not open";
            return false;
        }

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSaveProject, 0, 0,
            null, null, null, null, ref result);
        if (code < 0 || result.Status != EditorBridgeApi.StatusSuccess)
        {
            error = ReadDiagnostic();
            return false;
        }
        return true;
    }

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        try
        {
            var result = default(EditorBridgeApi.RuntimeResult);
            if (IsOpen)
                EditorBridgeApi.EngineHost_CloseProject(_host, ref result);
            EditorBridgeApi.EngineHost_Shutdown(_host, ref result);
        }
        catch
        {
            // Teardown diagnostics must not block the shell from closing.
        }
        finally
        {
            try { EditorBridgeApi.EngineHost_Destroy(_host); }
            catch { /* ignore */ }
        }
    }
}
