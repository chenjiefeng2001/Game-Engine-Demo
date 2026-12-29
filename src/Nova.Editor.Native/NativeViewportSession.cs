using System.Globalization;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Text;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Native;

/// <summary>
/// Decoded engine log row. Fields are already strings, so the shell maps them
/// directly into <c>EditorLogEntry</c> without re-walking the raw ABI struct.
/// </summary>
public readonly record struct EngineLogRecordView(
    ulong Sequence,
    long TimestampUtcUs,
    byte Level,
    byte Flags,
    string Category,
    string Source,
    string Message,
    ulong FrameId = 0,
    ulong ThreadId = 0,
    ulong ContextId = 0,
    string Stack = "")
{
    public bool IsVerbose => Level <= 1;
}

/// <summary>
/// One poll's sequence accounting. <c>OldestSequence</c> is what lets the shell
/// distinguish a real cursor gap from the ring's cumulative overwrite counter.
/// </summary>
public readonly record struct EngineLogPollInfo(
    ulong NextSequence,
    ulong DroppedTotal,
    ulong OldestSequence,
    ulong NewestSequence);

/// <summary>
/// Minimal EngineHost session for the Nova viewport. It reuses the existing
/// v1.25 exports (create/open/pump/resize/frame/grid/overlays/camera) and never
/// adds or changes an op.
/// </summary>
public sealed class NativeViewportSession : IDisposable
{
    private readonly IntPtr _host;
    private byte[]? _frameBuffer;
    private byte[]? _gameFrameBuffer;
    private byte[] _frameRgba = Array.Empty<byte>();
    private byte[] _gameFrameRgba = Array.Empty<byte>();
    private readonly ViewportFrameGeneration _frameGeneration = new();
    private readonly ViewportFrameGeneration _gameFrameGeneration = new();
    private const int InitialFrameWidth = 800;
    private const int InitialFrameHeight = 600;
    private const int InitialGameViewWidth = 480;
    private const int InitialGameViewHeight = 270;
    private const int FrameBufferReclaimMinSavedBytes = 1024 * 1024;
    private int _desiredFrameWidth = InitialFrameWidth;
    private int _desiredFrameHeight = InitialFrameHeight;
    private int _observedFrameWidth = InitialFrameWidth;
    private int _observedFrameHeight = InitialFrameHeight;
    private int _desiredGameViewWidth = InitialGameViewWidth;
    private int _desiredGameViewHeight = InitialGameViewHeight;
    private int _observedGameViewWidth = InitialGameViewWidth;
    private int _observedGameViewHeight = InitialGameViewHeight;
    private readonly byte[] _logPollBuffer = GC.AllocateArray<byte>(
        EditorBridgeApi.EngineLogPollBufferBytes, pinned: true);
    private readonly byte[] _logPollBufferV2 = GC.AllocateArray<byte>(
        EditorBridgeApi.EngineLogPollBufferV2Bytes, pinned: true);
    private readonly object _logPollGate = new();
    private bool _disposed;
    private bool? _supportsLogV2;
    private int _frameFetchAllocations;
    private readonly object _inputGate = new();
    private float _camDx, _camDy, _camWheel;
    private bool _camLeft, _camMiddle, _camRight, _camAlt, _camShift;
    private bool _camW, _camA, _camS, _camD, _camQ, _camE;
    private bool _camUp, _camDown, _camLeftKey, _camRightKey;
    private float _hoverX, _hoverY;
    private bool _hoverInside;
    private int _gizmoTool;
    private bool _gizmoLocalAxes;
    private bool _gizmoViewAxes;
    private bool _gizmoPrimaryPivot;
    private bool _gizmoCursorPivot;
    private Vector3 _gizmoCursor;
    private GizmoBasis? _gizmoBasis;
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

    /// <summary>
    /// v1.36 hosts already write async packets in top-left row order. Older
    /// hosts only know bottom-up values 2/1 for the async modes, so the top-
    /// left mode must stay gated on this version to avoid an upside-down frame.
    /// </summary>
    private bool SupportsTopLeftFrameRows => AbiVersion >= ((1 << 16) | 36);

    /// <summary>v1.37 hosts accept the op-77 floatArg overlay style payload.</summary>
    private bool SupportsOverlayStyle => AbiVersion >= ((1 << 16) | 37);

    /// <summary>v1.39 hosts read the extended floatArg[5] overlay line width.</summary>
    private bool SupportsOverlayLineWidth => AbiVersion >= ((1 << 16) | 39);

    // v1.55 per-op probing: when the host answered op 113, gates consult the
    // implemented-op mask so a same-ABI trimmed build loses exactly the
    // surfaces it lacks. Without a mask (older host) HasOp defers to the
    // version thresholds below, preserving the static-tier behavior.
    private ulong[]? _opCapabilityWords;

    /// <summary>Probed implemented-op mask (v1.55 op 113), null on older hosts.</summary>
    public ulong[]? OpCapabilityWords => _opCapabilityWords;

    private bool HasOp(int op)
        => _opCapabilityWords is not { } words || (op >= 0 &&
            op < words.Length * 64 &&
            (words[op / 64] & (1ul << (op % 64))) != 0);

    /// <summary>v1.42 hosts accept the op-93 Shaded-channel SSAO toggle/strength.</summary>
    public bool SupportsSSAO => AbiVersion >= ((1 << 16) | 42) && HasOp(93);

    /// <summary>v1.43 hosts expose op-94 per-frame triangle/vertex counters.</summary>
    public bool SupportsRenderStats => AbiVersion >= ((1 << 16) | 43) && HasOp(94);

    /// <summary>v1.44 hosts expose op-95/96 environment (IBL) state + toggle.</summary>
    public bool SupportsEnvironment => AbiVersion >= ((1 << 16) | 44) &&
                                       HasOp(95) && HasOp(96);

    /// <summary>v1.45 hosts honor overlay mask bit 11 for the skeleton pose.</summary>
    public bool SupportsSkeletonOverlays => AbiVersion >= ((1 << 16) | 45) &&
                                            HasOp(97);

    /// <summary>v1.46 hosts honor overlay mask bit 12 for vertex weights.</summary>
    public bool SupportsWeightOverlays => AbiVersion >= ((1 << 16) | 46) &&
                                          HasOp(97);

    /// <summary>v1.47 hosts expose op-97 bone names and op-98 bone filtering.</summary>
    public bool SupportsWeightBoneFilter => AbiVersion >= ((1 << 16) | 47) &&
                                            HasOp(98);

    /// <summary>v1.48 hosts accept op-99 IBL source rebakes.</summary>
    public bool SupportsIBLSource => AbiVersion >= ((1 << 16) | 48) && HasOp(99);

    /// <summary>v1.49 hosts render op-100 material previews.</summary>
    public bool SupportsMaterialPreview => AbiVersion >= ((1 << 16) | 49) &&
                                           HasOp(100);

    /// <summary>v1.50 hosts bake/report light probes (ops 101/102).</summary>
    public bool SupportsLightProbes => AbiVersion >= ((1 << 16) | 50) &&
                                       HasOp(101) && HasOp(102);

    /// <summary>v1.51 hosts bake/query the flat navmesh (ops 103..106).</summary>
    public bool SupportsNavMesh => AbiVersion >= ((1 << 16) | 51) &&
                                   HasOp(103) && HasOp(104) && HasOp(105) &&
                                   HasOp(106);

    /// <summary>v1.52 hosts execute Lua editor scripts (ops 107/108).</summary>
    public bool SupportsEditorScripts => AbiVersion >= ((1 << 16) | 52) &&
                                         HasOp(107) && HasOp(108);
    public bool SupportsShadow => AbiVersion >= ((1 << 16) | 53) &&
                                  HasOp(109) && HasOp(110);
    public bool SupportsTransformOverrides => AbiVersion >= ((1 << 16) | 54) &&
                                              HasOp(111) && HasOp(112);
    public bool SupportsAnimationScrub => AbiVersion >= ((1 << 16) | 56) &&
                                          HasOp(114) && HasOp(115);
    public bool SupportsRenderedView => AbiVersion >= ((1 << 16) | 57) &&
                                        HasOp(116);
    public bool SupportsAnimationTransport => AbiVersion >= ((1 << 16) | 58) &&
                                              HasOp(117) && HasOp(118);
    public bool SupportsAnimationClipSelection => AbiVersion >= ((1 << 16) | 59) &&
                                                  HasOp(119) && HasOp(120);
    public bool SupportsMeshEdit => AbiVersion >= ((1 << 16) | 60) &&
                                    HasOp(121) && HasOp(122) && HasOp(123) &&
                                    HasOp(124) && HasOp(127);
    public bool SupportsMeshSave => SupportsMeshEdit && HasOp(125);
    public bool SupportsMeshUndo => SupportsMeshEdit && HasOp(126);
    public bool SupportsCustomGizmo => AbiVersion >= ((1 << 16) | 65) &&
                                       HasOp(128);

    public int OpCount => (int)EditorBridgeApi.OpCount;

    /// <summary>
    /// v1.55 op-113: reads the implemented-op bitmask once at attach. Any
    /// failure leaves the mask null and the static ABI tiers authoritative.
    /// </summary>
    private void ProbeOpCapabilities()
    {
        var buffer = new byte[40];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetOpCapabilities, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return;
        var header = System.Runtime.InteropServices.MemoryMarshal.Read<
            EditorBridgeApi.OpCapabilitiesV1Header>(buffer);
        if (header.StructSize != 40 || header.Version != 1)
            return;
        _opCapabilityWords =
            new[] { header.Words0, header.Words1, header.Words2, header.Words3 };
    }

    public bool IsOpen { get; private set; }

    public bool HostReady => IsOpen && !_hostUnavailable && !_disposed;

    public ulong LastFrameId { get; private set; }

    public float LastFrameSeconds { get; private set; }

    public int FrameFetchBufferAllocations => _frameFetchAllocations;

    public int FrameBufferCapacity => _frameBuffer?.Length ?? 0;

    public int GameFrameBufferCapacity => _gameFrameBuffer?.Length ?? 0;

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
            error = NativeBridgeLocator.LastError ?? "EditorBridge.dll not found";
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
                error =
                    $"ABI mismatch: expected 0x{EditorBridgeApi.ExpectedAbiVersion:X8}, " +
                    $"got 0x{abi:X8} from {dllPath}";
                return null;
            }

            var result = default(EditorBridgeApi.RuntimeResult);
            var host = EditorBridgeApi.EngineHost_Create(ref result);
            if (host == IntPtr.Zero)
            {
                error =
                    $"EngineHost_Create failed (status={result.Status}, " +
                    $"stage={result.Stage}, error={result.ErrorCode}) [{dllPath}]";
                return null;
            }

            var session = new NativeViewportSession(host, abi);
            if (!session.OpenProject(projectRoot, manifestRelativePath, sceneRelativePath, out error))
            {
                session.Dispose();
                return null;
            }

            session.ProbeOpCapabilities();
            return session;
        }
        catch (Exception ex) when (ex is DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
        {
            error = $"{ex.Message} [{dllPath}]";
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
            error =
                $"open project failed (code={code}, status={result.Status}, " +
                $"stage={result.Stage}, error={result.ErrorCode}) " +
                $"[manifest={manifest}, scene={scene}, diagnostic={ReadDiagnostic()}]";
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

    /// <summary>
    /// Reconciles the managed transport state machine against the native
    /// authoritative observation. Native Stopped always wins. Native Paused
    /// maps to the managed Paused state, but a native Playing observation does
    /// <b>not</b> override a locally paused/stepping session: the editor's pause
    /// is a managed frame-pump gate and the native runtime intentionally keeps
    /// reporting Playing while it is frozen.
    /// </summary>
    public bool ReconcileTransport()
    {
        if (!TryGetTransportState(out var native))
            return false;

        LastNativeTransport = native;
        var next = ResolveReconciledState(_transportState, native.State);
        if (next == _transportState)
            return false;

        _transportState = next;
        if (next is TransportState.Stopped or TransportState.Paused)
            _stepPending = false;
        return true;
    }

    /// <summary>
    /// Pure reconciliation rule shared with tests. Native Stopped wins; native
    /// Paused promotes an active session; native Playing never downgrades a
    /// locally paused/stepping session because the editor pause is a managed
    /// frame-pump gate.
    /// </summary>
    internal static TransportState ResolveReconciledState(
        TransportState current, TransportState native)
    {
        if (native == TransportState.Stopped && current != TransportState.Stopped)
            return TransportState.Stopped;
        if (native == TransportState.Paused &&
            current is TransportState.Playing or TransportState.Starting or
                              TransportState.Stopping)
            return TransportState.Paused;
        if (native == TransportState.Playing &&
            current is TransportState.Stopped or TransportState.Stopping)
            return TransportState.Playing;
        return current;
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
    /// Exact ids travel in strArg, so the capacity is a sanity bound rather
    /// than the legacy 16 float slots. The native outline itself is unbounded
    /// because the fragment shader binary-searches a sorted SSBO.
    /// </summary>
    public void SetSelection(IReadOnlyList<ulong> sceneEntityIds)
    {
        lock (_inputGate)
        {
            _selectionSceneIds = TrimSelection(sceneEntityIds);
        }
    }

    /// <summary>
    /// Truncates the selection to the bridge's accepted payload bound while
    /// preserving order, so the primary (first) id survives and extra ids are
    /// dropped instead of corrupting the payload.
    /// </summary>
    internal static ulong[] TrimSelection(IReadOnlyList<ulong> sceneEntityIds)
    {
        var count = Math.Min(sceneEntityIds.Count, SelectionCapacity);
        var copy = new ulong[count];
        for (var i = 0; i < count; ++i)
            copy[i] = sceneEntityIds[i];
        return copy;
    }

    /// <summary>Must match kMaxSelectionSceneIds in the native bridge host.</summary>
    public const int SelectionCapacity = 65536;

    /// <summary>
    /// Gizmo presentation state rides in the existing op-31 arg1 slot: bit 0
    /// local axes, bits 1..2 tool (0 select, 1 move, 2 rotate, 3 scale),
    /// bit 3 extension-present marker, bit 4 view orientation.
    /// </summary>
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
        lock (_inputGate)
        {
            _gizmoTool = Math.Clamp(tool, 0, 3);
            _gizmoLocalAxes = localAxes;
            _gizmoViewAxes = viewAxes;
            _gizmoPrimaryPivot = primaryPivot;
            _gizmoCursorPivot = cursorPivot;
        }
    }

    public void SetGizmoCursor(Vector3 position)
    {
        lock (_inputGate)
        {
            _gizmoCursor = new Vector3(
                FiniteOrZero(position.X), FiniteOrZero(position.Y),
                FiniteOrZero(position.Z));
        }
    }

    public void SetGizmoBasis(GizmoBasis? basis)
    {
        lock (_inputGate)
        {
            _gizmoBasis = basis;
        }
    }

    /// <summary>
    /// v1.65 op-128: publishes or clears (null) a custom native gizmo shape
    /// JSON for extension tools. Never sent to older ABI hosts.
    /// </summary>
    public bool SetCustomGizmo(string? payload)
    {
        if (!IsOpen || _disposed || !SupportsCustomGizmo)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetCustomGizmo,
            payload is null ? 0 : 1, 0, payload, null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    private static float FiniteOrZero(float value)
        => float.IsFinite(value) ? value : 0f;

    /// <summary>
    /// Encodes the gizmo presentation state into the existing op-31 arg1.
    /// Bit 3 is the extension-present marker, bit 0 local, bits 1..2 tool,
    /// bit 4 view orientation, bit 5 primary pivot, bit 6 cursor pivot.
    /// </summary>
    internal static int EncodeGizmoFlags(
        int tool, bool localAxes, bool viewAxes, bool primaryPivot = false,
        bool cursorPivot = false)
        => 0x8 |
           (localAxes ? 1 : 0) |
           (Math.Clamp(tool, 0, 3) << 1) |
           (viewAxes ? 0x10 : 0) |
           (primaryPivot ? 0x20 : 0) |
           (cursorPivot ? 0x40 : 0);

    /// <summary>
    /// Selection ids travel in op-31 strArg. When the cursor pivot is active,
    /// the existing grammar gains an optional <c>;c=x,y,z</c> suffix; Gimbal
    /// orientation adds <c>;g=x,y,z,x,y,z,x,y,z</c>. Legacy hosts/callers that
    /// never send them keep the id-only list.
    /// </summary>
    internal static string EncodeSelectionText(
        IReadOnlyList<ulong> sceneEntityIds, Vector3? cursor,
        GizmoBasis? basis = null)
    {
        var text = string.Join(',', sceneEntityIds.Select(
            id => id.ToString(CultureInfo.InvariantCulture)));
        if (cursor is { } position)
        {
            text += FormattableString.Invariant(
                $";c={position.X:0.######},{position.Y:0.######},{position.Z:0.######}");
        }
        if (basis is { } vectors)
        {
            text += FormattableString.Invariant(
                $";g={vectors.X.X:0.######},{vectors.X.Y:0.######},{vectors.X.Z:0.######},{vectors.Y.X:0.######},{vectors.Y.Y:0.######},{vectors.Y.Z:0.######},{vectors.Z.X:0.######},{vectors.Z.Y:0.######},{vectors.Z.Z:0.######}");
        }
        return text;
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
        return RequestRegionPick(EditorBridgeApi.PickArgRegion, x0, y0, x1, y1, null);
    }

    /// <summary>
    /// v1.33: submits a box (slot values are the rectangle), circle
    /// (<paramref name="a0"/>=cx, <paramref name="a1"/>=cy,
    /// <paramref name="a2"/>=radius) or polygon (slot values are the bounding
    /// rect, <paramref name="polygonWire"/> carries "x,y;x,y;...") request.
    /// All coordinates are canonical top-left framebuffer pixels.
    /// </summary>
    public bool RequestRegionPick(int maskKind, float a0, float a1, float a2,
        float a3, string? polygonWire)
    {
        if (!IsOpen || _disposed ||
            !float.IsFinite(a0) || !float.IsFinite(a1) ||
            !float.IsFinite(a2) || !float.IsFinite(a3))
            return false;
        if (maskKind == EditorBridgeApi.PickArgPolygon &&
            string.IsNullOrWhiteSpace(polygonWire))
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpPick, maskKind, 0,
            polygonWire, null, null, new[] { a0, a1, a2, a3 }, ref result);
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
    /// v1.33 fetch: GPU shared-texture capability. A successful fetch with
    /// <c>Available == false</c> is the honest "keep the RGBA path" answer.
    /// </summary>
    public bool TryGetPresentationSharedTexture(
        out PresentationSharedTextureSnapshot snapshot)
    {
        snapshot = default;
        if (!IsOpen || _disposed)
            return false;

        var buffer = new byte[64];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetPresentationSharedTexture, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code != buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var state = System.Runtime.InteropServices.MemoryMarshal.Read<EditorBridgeApi.PresentationSharedTextureV1>(buffer);
        if (state.StructSize != 64 || state.Version != 1)
            return false;

        snapshot = new PresentationSharedTextureSnapshot(
            state.Backend,
            state.Available != 0,
            state.Handle,
            state.Width,
            state.Height,
            state.Format,
            state.Generation,
            state.FrameId,
            state.Status);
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

        // ABI 0/1/2 must not be cast directly to the managed enum: the managed
        // sequence includes Starting=1/Playing=2/Pausing=3/Paused=4. This
        // explicitness is what keeps native Playing from being read as Starting
        // and native Paused from being read as Playing.
        snapshot = new NativeTransportSnapshot(
            MapNativeTransportState(state.State),
            state.PlayCount, state.StopCount, state.PauseCount, state.StepCount,
            state.Generation);
        return true;
    }

    /// <summary>
    /// Native ABI transport codes (0 Stopped / 1 Playing / 2 Paused) mapped
    /// explicitly to the managed enum. A direct cast would read 1 as Starting
    /// and 2 as Playing.
    /// </summary>
    internal static TransportState MapNativeTransportState(uint rawState)
        => rawState switch
        {
            1 => TransportState.Playing,
            2 => TransportState.Paused,
            _ => TransportState.Stopped,
        };

    /// <summary>
    /// Drains up to 32 engine log records from the native LogRing. The buffer must
    /// be pinned for the P/Invoke and while the records are marshalled because the
    /// native ABI uses natural 8-byte alignment and fixed-size UTF-8 arrays.
    /// </summary>
    public bool TryPollEngineLogs(
        ulong afterSequence,
        out IReadOnlyList<EngineLogRecordView> records,
        out EngineLogPollInfo info,
        out string? error)
    {
        records = [];
        info = default;
        error = null;
        if (_disposed || _host == IntPtr.Zero)
        {
            error = "the native host is unavailable";
            return false;
        }

        // The poll buffer is session-scoped and permanently pinned; the 50 ms
        // poll on a busy engine must not allocate 76.5 KB per tick. Poll and
        // decode share one lock so a second poller cannot overwrite the buffer
        // between the P/Invoke and the field reads.
        lock (_logPollGate)
        {
            if (_disposed)
            {
                error = "the native host is unavailable";
                return false;
            }

            EditorBridgeApi.EngineLogPollStatsV1 stats = default;
            EditorBridgeApi.RuntimeResult result = default;
            var useV2 = SupportsLogV2();
            var buffer = useV2 ? _logPollBufferV2 : _logPollBuffer;
            var code = useV2
                ? EditorBridgeApi.EngineHost_PollEngineLogsV2(
                    _host, afterSequence, buffer, buffer.Length, ref stats, ref result)
                : EditorBridgeApi.EngineHost_PollEngineLogs(
                    _host, afterSequence, buffer, buffer.Length, ref stats, ref result);
            if (code < 0 || result.Status != EditorBridgeApi.StatusSuccess)
            {
                error = $"engine log poll rejected (status={result.Status}, code={code})";
                return false;
            }

            var recordCount = (int)stats.RecordCount;
            if (stats.StructSize != 40
                || stats.RecordCount > EditorBridgeApi.EngineLogPollBatch
                || recordCount < 0)
            {
                error = "engine log poll stats are invalid";
                return false;
            }

            info = new EngineLogPollInfo(
                stats.NextSequence,
                stats.DroppedTotal,
                stats.OldestSequence,
                stats.NewestSequence);
            records = recordCount == 0
                ? []
                : useV2
                    ? ParseEngineLogRecordsV2(recordCount)
                    : ParseEngineLogRecords(recordCount);
            return true;
        }
    }

    private bool SupportsLogV2()
    {
        if (_supportsLogV2 is { } cached)
            return cached;

        try
        {
            cached = EditorBridgeApi.EngineHost_GetApiVersion()
                >= ((1 << 16) | 31);
        }
        catch (EntryPointNotFoundException)
        {
            cached = false;
        }
        catch (DllNotFoundException)
        {
            cached = false;
        }

        _supportsLogV2 = cached;
        return cached;
    }

    /// <summary>
    /// Decodes the pinned buffer at the frozen offsets instead of
    /// <c>Marshal.PtrToStructure</c>: no per-record struct marshalling and no
    /// per-field byte[] copies beyond the three strings the UI actually shows.
    /// The caller holds <c>_logPollGate</c> for the whole poll + decode.
    /// </summary>
    private List<EngineLogRecordView> ParseEngineLogRecords(int recordCount)
    {
        var parsed = new List<EngineLogRecordView>(recordCount);
        for (var index = 0; index < recordCount; index++)
        {
            var offset = index * EditorBridgeApi.EngineLogRecordBytes;
            var span = _logPollBuffer.AsSpan(offset, EditorBridgeApi.EngineLogRecordBytes);
            parsed.Add(new EngineLogRecordView(
                MemoryMarshal.Read<ulong>(span[..8]),
                MemoryMarshal.Read<long>(span.Slice(8, 8)),
                span[16],
                span[17],
                DecodeField(span, 24, MemoryMarshal.Read<ushort>(span.Slice(18, 2)), EditorBridgeApi.EngineLogCategoryBytes),
                DecodeField(span, 88, MemoryMarshal.Read<ushort>(span.Slice(20, 2)), EditorBridgeApi.EngineLogSourceBytes),
                DecodeField(span, 344, MemoryMarshal.Read<ushort>(span.Slice(22, 2)), EditorBridgeApi.EngineLogMessageBytes)));
        }

        return parsed;
    }

    /// <summary>
    /// v1.31 decoder. The first 2392 bytes are the frozen V1 layout; the new
    /// metadata starts at 2392 and the stack at 2424.
    /// </summary>
    private List<EngineLogRecordView> ParseEngineLogRecordsV2(int recordCount)
    {
        var parsed = new List<EngineLogRecordView>(recordCount);
        for (var index = 0; index < recordCount; index++)
        {
            var offset = index * EditorBridgeApi.EngineLogRecordV2Bytes;
            var span = _logPollBufferV2.AsSpan(offset, EditorBridgeApi.EngineLogRecordV2Bytes);
            var stackLength = MemoryMarshal.Read<uint>(span.Slice(2416, 4));
            var cappedStack = (int)Math.Min(stackLength, EditorBridgeApi.EngineLogStackBytes);
            parsed.Add(new EngineLogRecordView(
                MemoryMarshal.Read<ulong>(span[..8]),
                MemoryMarshal.Read<long>(span.Slice(8, 8)),
                span[16],
                span[17],
                DecodeField(span, 24, MemoryMarshal.Read<ushort>(span.Slice(18, 2)), EditorBridgeApi.EngineLogCategoryBytes),
                DecodeField(span, 88, MemoryMarshal.Read<ushort>(span.Slice(20, 2)), EditorBridgeApi.EngineLogSourceBytes),
                DecodeField(span, 344, MemoryMarshal.Read<ushort>(span.Slice(22, 2)), EditorBridgeApi.EngineLogMessageBytes),
                MemoryMarshal.Read<ulong>(span.Slice(2392, 8)),
                MemoryMarshal.Read<ulong>(span.Slice(2400, 8)),
                MemoryMarshal.Read<ulong>(span.Slice(2408, 8)),
                cappedStack == 0
                    ? string.Empty
                    : Encoding.UTF8.GetString(span.Slice(2424, cappedStack))));
        }

        return parsed;
    }

    private static string DecodeField(ReadOnlySpan<byte> record, int offset, ushort length, int maxLength)
    {
        if (length == 0)
            return string.Empty;
        var capped = Math.Min(Math.Min(length, maxLength), record.Length - offset);
        return capped <= 0
            ? string.Empty
            : Encoding.UTF8.GetString(record.Slice(offset, capped));
    }

    private void DispatchCameraInput(float dt)
    {
        float[] input;
        string selectionText;
        int callbackArg;
        lock (_inputGate)
        {
            // Bit 3 marks the extension as present. Old callers pass 0 through
            // arg1 and keep the legacy move-gizmo behavior. Bit 4 selects the
            // camera basis (View orientation) instead of the selection basis.
            callbackArg = EncodeGizmoFlags(
                _gizmoTool, _gizmoLocalAxes, _gizmoViewAxes,
                _gizmoPrimaryPivot, _gizmoCursorPivot);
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
            selectionText = EncodeSelectionText(
                _selectionSceneIds,
                _gizmoCursorPivot ? _gizmoCursor : null,
                _gizmoBasis);

            _camDx = 0f;
            _camDy = 0f;
            _camWheel = 0f;
        }

        var result = default(EditorBridgeApi.RuntimeResult);
        EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetCameraInput, 2, callbackArg,
            selectionText, null, null, input, ref result);
    }

    private static int PacketBytesFor(int width, int height)
    {
        if (width <= 0 || height <= 0 ||
            width > ViewportFrameCodec.MaxWidth ||
            height > ViewportFrameCodec.MaxHeight)
            return 0;
        return checked(ViewportFrameCodec.HeaderBytes + width * height * 4);
    }

    private void EnsurePacketBuffer(
        ref byte[]? buffer, int width, int height,
        int fallbackWidth, int fallbackHeight)
    {
        var required = PacketBytesFor(width, height);
        if (required == 0)
            required = PacketBytesFor(fallbackWidth, fallbackHeight);
        var needsAllocation = buffer is null || buffer.Length < required;
        var needsReclaim = buffer is not null && buffer.Length > required &&
            (long)buffer.Length > (long)required * 2 &&
            buffer.Length - required >= FrameBufferReclaimMinSavedBytes;
        if (!needsAllocation && !needsReclaim)
            return;
        buffer = new byte[required];
        _frameFetchAllocations++;
    }

    private byte[] GetFrameBuffer()
    {
        var width = Math.Max(_desiredFrameWidth, _observedFrameWidth);
        var height = Math.Max(_desiredFrameHeight, _observedFrameHeight);
        EnsurePacketBuffer(ref _frameBuffer, width, height,
            InitialFrameWidth, InitialFrameHeight);
        return _frameBuffer!;
    }

    private byte[] GetGameFrameBuffer()
    {
        var width = Math.Max(_desiredGameViewWidth, _observedGameViewWidth);
        var height = Math.Max(_desiredGameViewHeight, _observedGameViewHeight);
        EnsurePacketBuffer(ref _gameFrameBuffer, width, height,
            InitialGameViewWidth, InitialGameViewHeight);
        return _gameFrameBuffer!;
    }

    public bool TryFetchFrameLease(out ViewportFrameLease? lease)
    {
        lease = null;
        if (!TryFetchFrame(out var frame) || frame is null)
            return false;
        lease = frame.AcquireLease();
        return true;
    }

    public bool TryFetchGameViewFrameLease(out ViewportFrameLease? lease)
    {
        lease = null;
        if (!TryFetchGameViewFrame(out var frame) || frame is null)
            return false;
        lease = frame.AcquireLease();
        return true;
    }

    public bool TryFetchFrame(out ViewportFrame? frame)
    {
        frame = null;
        if (!IsOpen || _disposed)
            return false;

        var frameBuffer = GetFrameBuffer();
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetPresentationFrame, 0,
            null, null, null, frameBuffer, frameBuffer.Length, ref result);

        if (code < 0 || result.Status == EditorBridgeApi.StatusNoNewFrame || code == 0)
            return false;

        var generation = _frameGeneration.Advance();
        if (!ViewportFrameCodec.TryDecode(
                frameBuffer, code, out frame, out _, _frameRgba,
                generation, _frameGeneration))
            return false;
        if (frame is null) return false;
        _frameRgba = frame.Rgba;
        _observedFrameWidth = frame.Width;
        _observedFrameHeight = frame.Height;

        if (TryGetFrameMetadata(out var metadata) && metadata.FrameId == frame.FrameId)
            frame = frame.WithMetadata(metadata);

        LastFrameId = frame.FrameId;
        return true;
    }

    public bool TryFetchFrameAsync(out ViewportFrame? frame, out bool pending)
    {
        frame = null;
        pending = false;
        if (!IsOpen || _disposed)
            return false;

        var frameBuffer = GetFrameBuffer();
        var result = default(EditorBridgeApi.RuntimeResult);
        // v1.36: arg0=3 uses the same bounded PBO ring but writes the packet in
        // top-left row order, so the managed side can present it without a
        // second full-frame reorder copy. Older hosts only understand arg0=2.
        var topLeft = SupportsTopLeftFrameRows;
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetPresentationFrame, topLeft ? 3 : 2,
            null, null, null, frameBuffer, frameBuffer.Length, ref result);
        if (code == 0 && result.Status == EditorBridgeApi.StatusNoNewFrame)
        {
            pending = true;
            return false;
        }
        if (code < 0)
            return false;

        var generation = _frameGeneration.Advance();
        if (topLeft)
        {
            if (!ViewportFrameCodec.TryDecodeTopLeft(
                    frameBuffer, code, out frame, out _,
                    generation, _frameGeneration))
                return false;
        }
        else
        {
            if (!ViewportFrameCodec.TryDecode(
                    frameBuffer, code, out frame, out _, _frameRgba,
                    generation, _frameGeneration))
                return false;
            if (frame is null) return false;
            _frameRgba = frame.Rgba;
        }
        if (frame is null) return false;
        _observedFrameWidth = frame.Width;
        _observedFrameHeight = frame.Height;

        if (TryGetFrameMetadata(out var metadata) && metadata.FrameId == frame.FrameId)
            frame = frame.WithMetadata(metadata);
        LastFrameId = frame.FrameId;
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
        var ok = code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
        if (ok && enabled && width > 0 && height > 0 &&
            width <= ViewportFrameCodec.MaxWidth &&
            height <= ViewportFrameCodec.MaxHeight)
        {
            _desiredGameViewWidth = width;
            _desiredGameViewHeight = height;
        }
        return ok;
    }

    public bool TryFetchGameViewFrame(out ViewportFrame? frame)
    {
        frame = null;
        if (!IsOpen || _disposed)
            return false;
        var gameFrameBuffer = GetGameFrameBuffer();
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetGameViewFrame, 0,
            null, null, null, gameFrameBuffer, gameFrameBuffer.Length, ref result);
        if (code <= 0 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;
        var generation = _gameFrameGeneration.Advance();
        if (!ViewportFrameCodec.TryDecode(
                gameFrameBuffer, code, out frame, out _, _gameFrameRgba,
                generation, _gameFrameGeneration))
            return false;
        if (frame is null) return false;
        _gameFrameRgba = frame.Rgba;
        _observedGameViewWidth = frame.Width;
        _observedGameViewHeight = frame.Height;
        return true;
    }

    public bool TryFetchGameViewFrameAsync(out ViewportFrame? frame, out bool pending)
    {
        frame = null;
        pending = false;
        if (!IsOpen || _disposed)
            return false;
        var gameFrameBuffer = GetGameFrameBuffer();
        var result = default(EditorBridgeApi.RuntimeResult);
        // v1.36: arg0=2 is the async top-left mode for the PiP surface. Older
        // hosts only understand arg0=1 and keep the bottom-up rows.
        var topLeft = SupportsTopLeftFrameRows;
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetGameViewFrame, topLeft ? 2 : 1,
            null, null, null, gameFrameBuffer, gameFrameBuffer.Length, ref result);
        if (code == 0 && result.Status == EditorBridgeApi.StatusNoNewFrame)
        {
            pending = true;
            return false;
        }
        if (code <= 0 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;
        var generation = _gameFrameGeneration.Advance();
        if (topLeft)
        {
            if (!ViewportFrameCodec.TryDecodeTopLeft(
                    gameFrameBuffer, code, out frame, out _,
                    generation, _gameFrameGeneration))
                return false;
        }
        else
        {
            if (!ViewportFrameCodec.TryDecode(
                    gameFrameBuffer, code, out frame, out _, _gameFrameRgba,
                    generation, _gameFrameGeneration))
                return false;
            if (frame is null) return false;
            _gameFrameRgba = frame.Rgba;
        }
        if (frame is null) return false;
        _observedGameViewWidth = frame.Width;
        _observedGameViewHeight = frame.Height;
        return true;
    }

    public bool TryResize(int width, int height)
    {
        if (!IsOpen || _disposed || width <= 0 || height <= 0)
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetViewportSize, 0, 0,
            null, null, null, new[] { (float)width, (float)height }, ref result);
        var ok = code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
        if (ok && width <= ViewportFrameCodec.MaxWidth &&
            height <= ViewportFrameCodec.MaxHeight)
        {
            _desiredFrameWidth = width;
            _desiredFrameHeight = height;
        }
        return ok;
    }

    public bool SetGrid(bool visible, float cellSize, float opacity, int plane = 0)
    {
        if (!IsOpen || _disposed)
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetViewportGrid, plane, 0,
            null, null, null,
            new[] { visible ? 1f : 0f, cellSize, opacity }, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    public bool SetOverlays(int mask) => SetOverlays(mask, ViewportOverlayStyle.Default);

    /// <summary>
    /// v1.37: one op-77 dispatch carries the mask plus the optional style
    /// payload. v1.39 extends that same payload with the line width and marks
    /// it through arg1, so a v1.37/v1.38 host keeps receiving exactly the five
    /// floats it knows. Older hosts also get the legacy mask-only call, so the
    /// UI never pretends styling works where the host cannot read it.
    /// </summary>
    public bool SetOverlays(int mask, ViewportOverlayStyle style)
    {
        if (!IsOpen || _disposed)
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        float[]? styleArg = null;
        var styleArg1 = 0;
        if (SupportsOverlayStyle)
        {
            var normalized = ViewportOverlayStyle.Create(
                style.Opacity, ResolveTintName(style), style.MarkerScale,
                style.LineWidth);
            if (SupportsOverlayLineWidth)
            {
                styleArg =
                [
                    normalized.Opacity,
                    normalized.TintR,
                    normalized.TintG,
                    normalized.TintB,
                    normalized.MarkerScale,
                    normalized.LineWidth,
                ];
                styleArg1 = EditorBridgeApi.OverlayArgStyleExtended;
            }
            else
            {
                // A v1.37/v1.38 host must never be handed a sixth float: it
                // reads the same five-element payload it was compiled for.
                styleArg =
                [
                    normalized.Opacity,
                    normalized.TintR,
                    normalized.TintG,
                    normalized.TintB,
                    normalized.MarkerScale,
                ];
            }
        }

        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetViewportOverlays, mask, styleArg1,
            null, null, null, styleArg, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    private static string ResolveTintName(ViewportOverlayStyle style)
    {
        foreach (var tint in ViewportOverlayStyle.Tints)
        {
            if (System.Math.Abs(style.TintR - tint.R) < 1e-4f &&
                System.Math.Abs(style.TintG - tint.G) < 1e-4f &&
                System.Math.Abs(style.TintB - tint.B) < 1e-4f)
            {
                return tint.Name;
            }
        }

        return ViewportOverlayStyle.DefaultTintName;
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

    /// <summary>
    /// v1.42 op 93. Toggles depth-based screen-space AO on the Shaded channel
    /// and sets its strength. The native host applies it on the next rendered
    /// frame; older hosts reject the op, so the call is gated on the ABI.
    /// </summary>
    public bool SetSSAO(bool enabled, float strength)
    {
        if (!IsOpen || _disposed || !SupportsSSAO)
            return false;

        var normalized = float.IsFinite(strength)
            ? System.Math.Clamp(strength, 0f, 1f)
            : 1f;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetViewportSsao, enabled ? 1 : 0, 0,
            null, null, null, new[] { normalized }, ref result);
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
        ViewportRenderStats? renderStats =
            TryGetRenderStats(out var stats) ? stats : null;
        metadata = new ViewportFrameMetadata(
            native.FrameId, unchecked((long)native.DocumentRevision),
            native.ProjectionGeneration, native.SceneGeneration,
            native.SurfaceGeneration, native.ViewportId, native.DrawCalls,
            native.EntityCount, renderStats);
        return true;
    }

    /// <summary>
    /// v1.43 op-94: this frame's draw-call/triangle/vertex counters. Returns
    /// false when the host predates op 94 or has not published a frame yet.
    /// </summary>
    public bool TryGetRenderStats(out ViewportRenderStats stats)
    {
        stats = default;
        if (!IsOpen || _disposed || !SupportsRenderStats) return false;
        var buffer = new byte[System.Runtime.InteropServices.Marshal.SizeOf<
            EditorBridgeApi.RenderStatsV1>()];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetRenderStats, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;
        var native = System.Runtime.InteropServices.MemoryMarshal.Read<
            EditorBridgeApi.RenderStatsV1>(buffer);
        stats = new ViewportRenderStats(
            native.DrawCalls, native.Triangles, native.Vertices,
            native.EntityCount);
        return true;
    }

    /// <summary>
    /// v1.44 op-96: toggles the baked IBL on the production renderer. Enabling
    /// never manufactures a bake, so a host without a valid environment keeps
    /// its ambient fallback and reports Active=false from op 95.
    /// </summary>
    public bool SetEnvironmentEnabled(bool enabled)
    {
        if (!IsOpen || _disposed || !SupportsEnvironment)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetEnvironmentEnabled, enabled ? 1 : 0, 0,
            null, null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>
    /// v1.53 op-109: toggles production shadow mapping. Enabling never
    /// manufactures a mapper; a host without a valid GL depth mapper keeps
    /// unshadowed lighting and reports Valid=false from op 110.
    /// </summary>
    public bool SetShadowEnabled(bool enabled)
    {
        if (!IsOpen || _disposed || !SupportsShadow)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetShadowEnabled, enabled ? 1 : 0, 0,
            null, null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>v1.53 op-110: shadow summary for the production renderer.</summary>
    public bool TryGetShadowState(out bool enabled, out bool valid,
        out uint mapSize)
    {
        enabled = false;
        valid = false;
        mapSize = 0;
        if (!IsOpen || _disposed || !SupportsShadow)
            return false;

        var buffer = new byte[24];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetShadowState, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var header = System.Runtime.InteropServices.MemoryMarshal.Read<
            EditorBridgeApi.ShadowStateV1Header>(buffer);
        if (header.StructSize != 24 || header.Version != 1)
            return false;
        enabled = header.Enabled != 0;
        valid = header.Valid != 0;
        mapSize = header.MapSize;
        return true;
    }

    /// <summary>
    /// v1.54 op-111: pushes one entity's local TRS (position xyz, euler
    /// degrees xyz, scale xyz) as an ephemeral drag override. The host
    /// re-applies it before every presented frame until op 112 clears;
    /// the authoritative document state is untouched.
    /// </summary>
    public bool SetTransformOverride(ulong nativeEntityId, float[] localTrs)
    {
        if (!IsOpen || _disposed || !SupportsTransformOverrides ||
            localTrs is null || localTrs.Length != 9)
            return false;
        foreach (var value in localTrs)
            if (!float.IsFinite(value))
                return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetTransformOverride, 0, 0,
            nativeEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture),
            null, null, localTrs, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>v1.54 op-112: drops all ephemeral drag overrides.</summary>
    public bool ClearTransformOverrides()
    {
        if (!IsOpen || _disposed || !SupportsTransformOverrides)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpClearTransformOverrides, 0, 0,
            null, null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>
    /// v1.48 op-99: rebakes the production IBL from a Radiance .hdr path.
    /// Dispatch success only proves the host accepted and attempted the path;
    /// whether a bake now exists is read back through op 95, so a missing
    /// file lands on the honest ambient fallback instead of a fake success.
    /// </summary>
    public bool SetEnvironmentSource(string path)
    {
        if (!IsOpen || _disposed || !SupportsIBLSource ||
            string.IsNullOrWhiteSpace(path))
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetEnvironmentSource, 0, 0,
            path, null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>
    /// v1.49 op-100: renders the preview sphere with the committed Material
    /// asset's binding and returns its bottom-up RGBA rows inside the usual
    /// frame packet. False on hosts predating op 100 or when the asset
    /// cannot bind — never a fabricated image.
    /// </summary>
    public bool TryRenderMaterialPreview(string materialPath, out int width,
        out int height, out byte[] rgba, float yawDegrees = 0f)
    {
        width = 0;
        height = 0;
        rgba = Array.Empty<byte>();
        if (!IsOpen || _disposed || !SupportsMaterialPreview ||
            string.IsNullOrWhiteSpace(materialPath) ||
            !float.IsFinite(yawDegrees))
            return false;

        var buffer = new byte[EditorBridgeApi.MaterialPreviewPacketBytes];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetMaterialPreview,
            (int)MathF.Round(yawDegrees * 10f),
            materialPath, null, null, buffer, buffer.Length, ref result);
        var headerBytes = EditorBridgeApi.FrameHeaderBytes;
        if (code < headerBytes || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        width = BitConverter.ToInt32(buffer, 0);
        height = BitConverter.ToInt32(buffer, 4);
        if (width <= 0 || height <= 0 ||
            headerBytes + (long)width * height * 4 > code)
            return false;

        var pixels = new byte[width * height * 4];
        Array.Copy(buffer, headerBytes, pixels, 0, pixels.Length);
        rgba = pixels;
        return true;
    }

    /// <summary>
    /// v1.50 op-101: bakes the light probe on a native scene entity. The
    /// capture itself stays on the GPU; success only proves a bake ran.
    /// </summary>
    public bool BakeLightProbe(ulong sceneEntityId)
    {
        if (!IsOpen || _disposed || !SupportsLightProbes || sceneEntityId == 0)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpBakeLightProbe, 0, 0,
            sceneEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture),
            null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>
    /// v1.50 op-102: baked/enabled/range for one native scene entity. An
    /// entity without a probe reports all-zero state (still a successful
    /// read); false means the host predates the op.
    /// </summary>
    public bool TryGetLightProbeState(ulong sceneEntityId, out bool baked,
        out bool enabled, out float range)
    {
        baked = false;
        enabled = false;
        range = 0f;
        if (!IsOpen || _disposed || !SupportsLightProbes || sceneEntityId == 0)
            return false;

        var buffer = new byte[24];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetLightProbeState, 0,
            sceneEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture),
            null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var header = System.Runtime.InteropServices.MemoryMarshal.Read<
            EditorBridgeApi.LightProbeStateV1Header>(buffer);
        if (header.StructSize != 24 || header.Version != 1)
            return false;
        baked = header.Baked != 0;
        enabled = header.Enabled != 0;
        range = header.Range;
        return true;
    }

    /// <summary>v1.51 op-103: (re)builds the heightfield navmesh from mesh bounds.</summary>
    public bool BakeNavMesh(float cellSize = 0.5f, float agentRadius = 0.35f,
        float agentHeight = 1.8f)
    {
        if (!IsOpen || _disposed || !SupportsNavMesh ||
            !float.IsFinite(cellSize) || !float.IsFinite(agentRadius) ||
            !float.IsFinite(agentHeight))
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpBakeNavMesh, 0, 0,
            null, null, null, new[] { cellSize, agentRadius, agentHeight },
            ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>
    /// v1.51 ops 104/105: stores a BFS path between two world points and
    /// reads back its waypoints. False when no path exists (unreachable or
    /// outside the baked grid) or the host predates the ops.
    /// </summary>
    public bool TryFindNavMeshPath(System.Numerics.Vector3 from,
        System.Numerics.Vector3 to, out System.Numerics.Vector3[] path)
    {
        path = Array.Empty<System.Numerics.Vector3>();
        if (!IsOpen || _disposed || !SupportsNavMesh)
            return false;
        if (!float.IsFinite(from.X) || !float.IsFinite(from.Y) ||
            !float.IsFinite(from.Z) || !float.IsFinite(to.X) ||
            !float.IsFinite(to.Y) || !float.IsFinite(to.Z))
            return false;

        var result = default(EditorBridgeApi.RuntimeResult);
        var coords = new[] { from.X, from.Y, from.Z, to.X, to.Y, to.Z };
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpFindNavMeshPath, 0, 0,
            null, null, null, coords, ref result);
        if (code != 0 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var buffer = new byte[EditorBridgeApi.NavMeshPathPacketBytes];
        code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetNavMeshPath, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < 8 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var count = BitConverter.ToUInt32(buffer, 0);
        if (count == 0 || 8 + (long)count * 12 > code)
            return false;
        var points = new System.Numerics.Vector3[count];
        for (uint i = 0; i < count; i++)
        {
            var offset = 8 + (int)i * 12;
            points[i] = new System.Numerics.Vector3(
                BitConverter.ToSingle(buffer, offset),
                BitConverter.ToSingle(buffer, offset + 4),
                BitConverter.ToSingle(buffer, offset + 8));
        }
        path = points;
        return true;
    }

    /// <summary>v1.51 op-106: bake summary for the flat navmesh.</summary>
    public bool TryGetNavMeshState(out bool built, out uint walkableCells)
    {
        built = false;
        walkableCells = 0;
        if (!IsOpen || _disposed || !SupportsNavMesh)
            return false;

        var buffer = new byte[24];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetNavMeshState, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var header = System.Runtime.InteropServices.MemoryMarshal.Read<
            EditorBridgeApi.NavMeshStateV1Header>(buffer);
        if (header.StructSize != 24 || header.Version != 1)
            return false;
        built = header.Built != 0;
        walkableCells = header.WalkableCells;
        return true;
    }

    /// <summary>
    /// v1.56 op-114: locks/unlocks edit-mode animation scrubbing at a
    /// local timeline time (seconds, finite, &gt;= 0). While locked the host
    /// re-seeks every edit-scene skinning pose each presented frame.
    /// </summary>
    /// <summary>
    /// v1.57 op-116: sets the filmic exposure used by the Rendered view
    /// mode. Finite values in [0.05, 16] only; other modes ignore it.
    /// </summary>
    public bool SetRenderExposure(float exposure)
    {
        if (!IsOpen || _disposed || !SupportsRenderedView ||
            !float.IsFinite(exposure) || exposure < 0.05f || exposure > 16f)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetRenderExposure, 0, 0,
            null, null, null, new[] { exposure }, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    public bool SetAnimationScrub(bool enabled, float timeSeconds)
    {
        if (!IsOpen || _disposed || !SupportsAnimationScrub ||
            !float.IsFinite(timeSeconds) || timeSeconds < 0f)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetAnimationScrub, enabled ? 1 : 0, 0,
            null, null, null, new[] { timeSeconds }, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>v1.56 op-115: scrub summary (toggle, time, longest clip).</summary>
    public bool TryGetAnimationScrubState(out bool enabled,
        out float timeSeconds, out float durationSeconds)
    {
        enabled = false;
        timeSeconds = 0f;
        durationSeconds = 0f;
        if (!IsOpen || _disposed || !SupportsAnimationScrub)
            return false;

        var buffer = new byte[24];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetAnimationScrubState, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var header = System.Runtime.InteropServices.MemoryMarshal.Read<
            EditorBridgeApi.AnimationScrubStateV1Header>(buffer);
        if (header.StructSize != 24 || header.Version != 1)
            return false;
        enabled = header.Enabled != 0;
        timeSeconds = header.TimeSeconds;
        durationSeconds = header.DurationSeconds;
        return true;
    }

    /// <summary>v1.58 op-117: edit-mode animation transport drive.</summary>
    public bool SetAnimationTransport(bool playing, bool loop, float speed)
    {
        if (!IsOpen || _disposed || !SupportsAnimationTransport ||
            !float.IsFinite(speed) || speed <= 0f || speed > 10f)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetAnimationTransport,
            playing ? 1 : 0, loop ? 1 : 0,
            null, null, null, new[] { speed }, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>v1.58 op-118: transport state (play/loop/speed/time/duration).</summary>
    public bool TryGetAnimationTransportState(out bool playing,
        out bool loop, out float speed, out float timeSeconds,
        out float durationSeconds)
    {
        playing = false;
        loop = false;
        speed = 1f;
        timeSeconds = 0f;
        durationSeconds = 0f;
        if (!IsOpen || _disposed || !SupportsAnimationTransport)
            return false;

        var buffer = new byte[32];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetAnimationTransportState, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var header = System.Runtime.InteropServices.MemoryMarshal.Read<
            EditorBridgeApi.AnimationTransportStateV1Header>(buffer);
        if (header.StructSize != 32 || header.Version != 1)
            return false;
        playing = header.Playing != 0;
        loop = header.Loop != 0;
        speed = header.Speed;
        timeSeconds = header.TimeSeconds;
        durationSeconds = header.DurationSeconds;
        return true;
    }

    /// <summary>v1.59 op-119: clips attached to one entity's skinning mesh.</summary>
    public bool TryGetAnimationClips(ulong entityId,
        out (string Name, float DurationSeconds)[] clips,
        out int activeIndex)
    {
        clips = Array.Empty<(string, float)>();
        activeIndex = -1;
        if (!IsOpen || _disposed || !SupportsAnimationClipSelection ||
            entityId == 0)
            return false;

        var buffer = new byte[EditorBridgeApi.AnimationClipsPacketBytes];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetAnimationClips, 0,
            entityId.ToString(System.Globalization.CultureInfo.InvariantCulture),
            null, null, buffer, buffer.Length, ref result);
        if (code < 16 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var header = System.Runtime.InteropServices.MemoryMarshal.Read<
            EditorBridgeApi.AnimationClipsHeaderV1Header>(buffer);
        if (header.StructSize != 16 || header.Version != 1 ||
            header.Count > 64)
            return false;
        var entrySize =
            System.Runtime.InteropServices.Marshal.SizeOf<
                EditorBridgeApi.AnimationClipEntryV1Header>();
        if (code < 16 + (int)header.Count * entrySize)
            return false;
        var parsed = new (string, float)[header.Count];
        for (var i = 0; i < header.Count; i++)
        {
            var entry = System.Runtime.InteropServices.MemoryMarshal.Read<
                EditorBridgeApi.AnimationClipEntryV1Header>(
                buffer.AsSpan(16 + i * entrySize, entrySize));
            var nameBytes = entry.Name ?? Array.Empty<byte>();
            var nul = Array.IndexOf(nameBytes, (byte)0);
            var length = nul >= 0 ? nul : nameBytes.Length;
            parsed[i] = (System.Text.Encoding.UTF8.GetString(
                nameBytes, 0, length), entry.DurationSeconds);
        }
        clips = parsed;
        activeIndex = header.ActiveIndex == 0xFFFFFFFFu
            ? -1
            : (int)header.ActiveIndex;
        return true;
    }

    /// <summary>v1.60 op-121: absolute local vertex positions for one entity.</summary>
    public bool SetMeshVertexPositions(ulong entityId,
        IReadOnlyList<(int Index, System.Numerics.Vector3 Position)> moves)
    {
        if (!IsOpen || _disposed || !SupportsMeshEdit || entityId == 0 ||
            moves.Count == 0 || moves.Count > 4096)
            return false;
        var invariant = System.Globalization.CultureInfo.InvariantCulture;
        var payload = new System.Text.StringBuilder();
        payload.Append("{\"entity\":");
        payload.Append(entityId.ToString(invariant));
        payload.Append(",\"moves\":[");
        for (var i = 0; i < moves.Count; i++)
        {
            if (i > 0)
                payload.Append(',');
            var move = moves[i];
            payload.Append('[');
            payload.Append(move.Index.ToString(invariant));
            payload.Append(',');
            payload.Append(move.Position.X.ToString("R", invariant));
            payload.Append(',');
            payload.Append(move.Position.Y.ToString("R", invariant));
            payload.Append(',');
            payload.Append(move.Position.Z.ToString("R", invariant));
            payload.Append(']');
        }
        payload.Append("]}");
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetMeshVertexPositions, 0, 0,
            payload.ToString(), null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    private bool DispatchMeshEditJson(int op, string payload)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, op, 0, 0, payload, null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    private static string MeshEditListPayload(ulong entityId, string field,
        IReadOnlyList<int> values)
    {
        var invariant = System.Globalization.CultureInfo.InvariantCulture;
        var payload = new System.Text.StringBuilder();
        payload.Append("{\"entity\":");
        payload.Append(entityId.ToString(invariant));
        payload.Append(",\"");
        payload.Append(field);
        payload.Append("\":[");
        for (var i = 0; i < values.Count; i++)
        {
            if (i > 0)
                payload.Append(',');
            payload.Append(values[i].ToString(invariant));
        }
        payload.Append("]}");
        return payload.ToString();
    }

    /// <summary>v1.61 op-122: delete faces by triangle index.</summary>
    public bool DeleteMeshFaces(ulong entityId, IReadOnlyList<int> faces)
    {
        if (!IsOpen || _disposed || !SupportsMeshEdit || entityId == 0 ||
            faces.Count == 0 || faces.Count > 65536)
            return false;
        return DispatchMeshEditJson(EditorBridgeApi.OpDeleteMeshFaces,
            MeshEditListPayload(entityId, "faces", faces));
    }

    /// <summary>v1.61 op-123: delete vertices (faces remapped).</summary>
    public bool DeleteMeshVertices(ulong entityId,
        IReadOnlyList<int> vertices)
    {
        if (!IsOpen || _disposed || !SupportsMeshEdit || entityId == 0 ||
            vertices.Count == 0 || vertices.Count > 65536)
            return false;
        return DispatchMeshEditJson(EditorBridgeApi.OpDeleteMeshVertices,
            MeshEditListPayload(entityId, "vertices", vertices));
    }

    /// <summary>v1.61 op-124: extrude faces by a local offset vector.</summary>
    public bool ExtrudeMeshFaces(ulong entityId, IReadOnlyList<int> faces,
        System.Numerics.Vector3 offset)
    {
        if (!IsOpen || _disposed || !SupportsMeshEdit || entityId == 0 ||
            faces.Count == 0 || faces.Count > 65536 ||
            !float.IsFinite(offset.X) || !float.IsFinite(offset.Y) ||
            !float.IsFinite(offset.Z))
            return false;
        var invariant = System.Globalization.CultureInfo.InvariantCulture;
        var payload = new System.Text.StringBuilder();
        payload.Append("{\"entity\":");
        payload.Append(entityId.ToString(invariant));
        payload.Append(",\"faces\":[");
        for (var i = 0; i < faces.Count; i++)
        {
            if (i > 0)
                payload.Append(',');
            payload.Append(faces[i].ToString(invariant));
        }
        payload.Append("],\"offset\":[");
        payload.Append(offset.X.ToString("R", invariant));
        payload.Append(',');
        payload.Append(offset.Y.ToString("R", invariant));
        payload.Append(',');
        payload.Append(offset.Z.ToString("R", invariant));
        payload.Append("]}");
        return DispatchMeshEditJson(EditorBridgeApi.OpExtrudeMeshFaces,
            payload.ToString());
    }

    /// <summary>v1.62 op-125: write session mesh edits back to the asset.</summary>
    public bool SaveMeshAsset(ulong entityId)
    {
        if (!IsOpen || _disposed || !SupportsMeshSave || entityId == 0)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSaveMeshAsset, 0, 0,
            entityId.ToString(System.Globalization.CultureInfo.InvariantCulture),
            null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>v1.63 op-126: whole-geometry replace (undo/redo restore).</summary>
    public bool ReplaceMeshGeometry(ulong entityId,
        IReadOnlyList<System.Numerics.Vector3> positions,
        IReadOnlyList<System.Numerics.Vector3> normals,
        IReadOnlyList<System.Numerics.Vector2> uvs,
        IReadOnlyList<int> indices)
    {
        if (!IsOpen || _disposed || !SupportsMeshUndo || entityId == 0 ||
            positions.Count == 0 || positions.Count > (1 << 20) ||
            normals.Count != positions.Count || uvs.Count != positions.Count ||
            indices.Count % 3 != 0 || indices.Count > (3 << 20))
            return false;
        var invariant = System.Globalization.CultureInfo.InvariantCulture;
        var payload = new System.Text.StringBuilder();
        payload.Append("{\"entity\":");
        payload.Append(entityId.ToString(invariant));
        AppendVector3Array(payload, ",\"positions\":[", positions, invariant);
        AppendVector3Array(payload, ",\"normals\":[", normals, invariant);
        payload.Append(",\"uvs\":[");
        for (var i = 0; i < uvs.Count; i++)
        {
            if (i > 0)
                payload.Append(',');
            payload.Append('[');
            payload.Append(uvs[i].X.ToString("R", invariant));
            payload.Append(',');
            payload.Append(uvs[i].Y.ToString("R", invariant));
            payload.Append(']');
        }
        payload.Append("],\"indices\":[");
        for (var i = 0; i < indices.Count; i++)
        {
            if (i > 0)
                payload.Append(',');
            payload.Append(indices[i].ToString(invariant));
        }
        payload.Append("]}");
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpReplaceMeshGeometry, 0, 0,
            payload.ToString(), null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    private static void AppendVector3Array(System.Text.StringBuilder payload,
        string field, IReadOnlyList<System.Numerics.Vector3> values,
        System.Globalization.CultureInfo invariant)
    {
        payload.Append(field);
        for (var i = 0; i < values.Count; i++)
        {
            if (i > 0)
                payload.Append(',');
            payload.Append('[');
            payload.Append(values[i].X.ToString("R", invariant));
            payload.Append(',');
            payload.Append(values[i].Y.ToString("R", invariant));
            payload.Append(',');
            payload.Append(values[i].Z.ToString("R", invariant));
            payload.Append(']');
        }
        payload.Append(']');
    }

    /// <summary>v1.64 op-127: split edges at midpoints.</summary>
    public bool SplitMeshEdges(ulong entityId,
        IReadOnlyList<(int A, int B)> edges)
    {
        if (!IsOpen || _disposed || !SupportsMeshEdit || entityId == 0 ||
            edges.Count == 0 || edges.Count > 65536)
            return false;
        var invariant = System.Globalization.CultureInfo.InvariantCulture;
        var payload = new System.Text.StringBuilder();
        payload.Append("{\"entity\":");
        payload.Append(entityId.ToString(invariant));
        payload.Append(",\"edges\":[");
        for (var i = 0; i < edges.Count; i++)
        {
            if (i > 0)
                payload.Append(',');
            payload.Append('[');
            payload.Append(edges[i].A.ToString(invariant));
            payload.Append(',');
            payload.Append(edges[i].B.ToString(invariant));
            payload.Append(']');
        }
        payload.Append("]}");
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSplitMeshEdges, 0, 0,
            payload.ToString(), null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>v1.59 op-120: activate one clip on an entity's skinning mesh.</summary>
    public bool SetAnimationClip(ulong entityId, int clipIndex)
    {
        if (!IsOpen || _disposed || !SupportsAnimationClipSelection ||
            entityId == 0 || clipIndex < 0)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetAnimationClip, clipIndex, 0,
            entityId.ToString(System.Globalization.CultureInfo.InvariantCulture),
            null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>
    /// v1.52 op-107: runs a sandboxed Lua editor script by absolute path.
    /// The script only records operations; nothing is applied until the
    /// managed editor reads the result back and applies it as a transaction.
    /// </summary>
    public bool ExecuteEditorScript(string absolutePath,
        string? selectedName = null,
        System.Numerics.Vector3? selectedPosition = null,
        string? snapshotChunk = null)
    {
        if (!IsOpen || _disposed || !SupportsEditorScripts ||
            string.IsNullOrWhiteSpace(absolutePath))
            return false;
        var seed = !string.IsNullOrEmpty(selectedName) &&
            selectedPosition is { } position &&
            float.IsFinite(position.X) && float.IsFinite(position.Y) &&
            float.IsFinite(position.Z);
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpExecuteEditorScript, 0, 0,
            absolutePath,
            seed ? selectedName : null,
            string.IsNullOrEmpty(snapshotChunk) ? null : snapshotChunk,
            seed
                ? new[] { selectedPosition!.Value.X, selectedPosition.Value.Y, selectedPosition.Value.Z }
                : null,
            ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>v1.52 op-108: JSON result ({ok, ops[], error}) of the last run.</summary>
    public bool TryGetEditorScriptResult(out string json)
    {
        json = string.Empty;
        if (!IsOpen || _disposed || !SupportsEditorScripts)
            return false;

        const int maxResultBytes = 4 * 1024 * 1024;
        var buffer = new byte[EditorBridgeApi.EditorScriptResultBytes];
        using var collected = new System.IO.MemoryStream();
        var offset = 0;
        while (true)
        {
            var result = default(EditorBridgeApi.RuntimeResult);
            var code = EditorBridgeApi.EngineHost_Fetch(
                _host, EditorBridgeApi.OpGetEditorScriptResult, offset,
                "chunk", null, null, buffer, buffer.Length, ref result);
            if (code < 0 || result.Status != EditorBridgeApi.StatusSuccess ||
                code > maxResultBytes)
                return false;

            var total = code;
            if (offset >= total)
                break;
            var take = Math.Min(buffer.Length, total - offset);
            if (take <= 0)
                return false;
            collected.Write(buffer, 0, take);
            offset += take;
            if (offset >= total)
                break;
        }

        json = System.Text.Encoding.UTF8.GetString(collected.ToArray());
        return true;
    }

    /// <summary>
    /// v1.44 op-95: the real production IBL flags plus the Radiance .hdr the
    /// native baker attempted. Returns false when the host predates op 95.
    /// </summary>
    public bool TryGetEnvironmentState(out ViewportEnvironmentState state)
    {
        state = default;
        if (!IsOpen || _disposed || !SupportsEnvironment)
            return false;

        const int structSize = 160;
        const int pathOffset = 24;
        const int pathCapacity = 128;
        var buffer = new byte[structSize];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetEnvironmentState, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < buffer.Length || result.Status != EditorBridgeApi.StatusSuccess)
            return false;

        var header = MemoryMarshal.Read<EditorBridgeApi.EnvironmentStateV1Header>(
            buffer);
        if (header.StructSize != structSize || header.Version != 1)
            return false;

        var length = 0;
        while (length < pathCapacity && buffer[pathOffset + length] != 0)
            length++;
        var path = length > 0
            ? Encoding.UTF8.GetString(buffer, pathOffset, length)
            : string.Empty;
        state = new ViewportEnvironmentState(
            header.Active != 0, header.Enabled != 0, header.Baked != 0, path);
        return true;
    }

    /// <summary>
    /// v1.47 op-98: filters the weight overlay to one bone by name. Null or
    /// empty restores the v1.46 max-influence view. The renderer decides
    /// whether the visible skeletons own the name, so this never fails on an
    /// unknown bone; it just draws nothing for meshes that lack it.
    /// </summary>
    public bool SetWeightBone(string? boneName)
    {
        if (!IsOpen || _disposed || !SupportsWeightBoneFilter)
            return false;
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Dispatch(
            _host, EditorBridgeApi.OpSetWeightBone, 0, 0,
            string.IsNullOrEmpty(boneName) ? string.Empty : boneName,
            null, null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.StatusSuccess;
    }

    /// <summary>
    /// v1.47 op-97: the sorted, unique bone names of every visible
    /// SkinningComponent. Returns false when the host predates op 97; an empty
    /// array is a valid "scene has no skinning" answer.
    /// </summary>
    public bool TryGetSkinningBones(out string[] bones)
    {
        bones = Array.Empty<string>();
        if (!IsOpen || _disposed || !SupportsWeightBoneFilter)
            return false;

        var buffer = new byte[EditorBridgeApi.SkinningBonesBufferBytes];
        var result = default(EditorBridgeApi.RuntimeResult);
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetSkinningBones, 0,
            null, null, null, buffer, buffer.Length, ref result);
        if (code < 0 || result.Status != EditorBridgeApi.StatusSuccess)
            return false;
        if (code == 0)
            return true;

        var joined = Encoding.UTF8.GetString(buffer, 0, Math.Min(code, buffer.Length));
        bones = joined.Split('\n', StringSplitOptions.RemoveEmptyEntries);
        return true;
    }

    public bool TryGetEditorViewProjection(float[] destination, int slot = 1)
    {
        if (!IsOpen || _disposed || destination is null || destination.Length < 16)
            return false;
        var buffer = new byte[sizeof(float) * 16];
        var result = default(EditorBridgeApi.RuntimeResult);
        // v1.34: arg0 = camera slot (1..4). Slot 1 keeps the historical live
        // editor matrix; slots 2..4 are only meaningful in quad layout.
        var code = EditorBridgeApi.EngineHost_Fetch(
            _host, EditorBridgeApi.OpGetEditorViewProjection, slot,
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
            state.Yaw, state.Pitch, state.Distance, state.Roll);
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
        state.Roll = camera.Roll;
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
            state.OrthographicSize, state.NearPlane, state.FarPlane,
            state.Roll);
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
            !float.IsFinite(camera.Roll) ||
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
            Roll = camera.Roll,
        };
        return EditorBridgeApi.EngineHost_SetEditorCameraState(_host, ref state) == 0;
    }

    /// <summary>
    /// v1.33: reads one of the four native camera slots (1 = live editor
    /// camera). Untouched slots report the live camera so a new viewport pane
    /// starts from the current framing.
    /// </summary>
    public bool TryGetViewportCameraSnapshot(
        int slot, out ViewportCameraSnapshot camera)
    {
        camera = default;
        if (!IsOpen || _disposed ||
            slot < 1 || slot > EditorBridgeApi.ViewportSlotCount)
            return false;

        var state = new EditorBridgeApi.EditorCameraState
        {
            StructSize = (uint)System.Runtime.InteropServices.Marshal.SizeOf<EditorBridgeApi.EditorCameraState>(),
        };
        if (EditorBridgeApi.EngineHost_GetViewportCameraState(
                _host, (uint)slot, ref state) != 0)
            return false;

        camera = new ViewportCameraSnapshot(
            state.Projection, state.FocusX, state.FocusY, state.FocusZ,
            state.Yaw, state.Pitch, state.Distance, state.FieldOfView,
            state.OrthographicSize, state.NearPlane, state.FarPlane,
            state.Roll);
        return true;
    }

    /// <summary>v1.33: stores one of the four native camera slots.</summary>
    public bool TrySetViewportCameraSnapshot(
        int slot, ViewportCameraSnapshot camera)
    {
        if (!IsOpen || _disposed ||
            slot < 1 || slot > EditorBridgeApi.ViewportSlotCount ||
            !float.IsFinite(camera.FocusX) || !float.IsFinite(camera.FocusY) ||
            !float.IsFinite(camera.FocusZ) || !float.IsFinite(camera.Yaw) ||
            !float.IsFinite(camera.Pitch) || !float.IsFinite(camera.Distance) ||
            !float.IsFinite(camera.FieldOfView) || !float.IsFinite(camera.OrthographicSize) ||
            !float.IsFinite(camera.NearPlane) || !float.IsFinite(camera.FarPlane) ||
            !float.IsFinite(camera.Roll) ||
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
            Roll = camera.Roll,
        };
        return EditorBridgeApi.EngineHost_SetViewportCameraState(
            _host, (uint)slot, ref state) == 0;
    }

    /// <summary>
    /// v1.34: selects single or quad presentation layout and the active pane.
    /// Presentation state only; it never edits the scene document.
    /// </summary>
    public bool TrySetViewportLayout(bool quad, int activeSlot)
        => TrySetViewportLayoutMode(
            quad ? EditorBridgeApi.ViewportLayoutQuad
                 : EditorBridgeApi.ViewportLayoutSingle, activeSlot);

    /// <summary>
    /// v1.40: selects the concrete layout id (0 single, 1 quad, 2 columns,
    /// 3 rows). Two-pane layouts only accept camera slots 1..2. Presentation
    /// state only; it never edits the scene document.
    /// </summary>
    public bool TrySetViewportLayoutMode(int layout, int activeSlot)
    {
        if (!IsOpen || _disposed ||
            layout < EditorBridgeApi.ViewportLayoutSingle ||
            layout > EditorBridgeApi.ViewportLayoutRows)
            return false;
        var slotLimit = layout is EditorBridgeApi.ViewportLayoutColumns
            or EditorBridgeApi.ViewportLayoutRows
            ? 2 : EditorBridgeApi.ViewportSlotCount;
        if (activeSlot < 1 || activeSlot > slotLimit)
            return false;
        return EditorBridgeApi.EngineHost_SetViewportLayout(
            _host, layout, activeSlot) == 0;
    }

    /// <summary>v1.34: reads the effective layout and active pane.</summary>
    public bool TryGetViewportLayout(out bool quad, out int activeSlot)
    {
        var ok = TryGetViewportLayoutMode(out var layout, out activeSlot);
        quad = ok && layout == EditorBridgeApi.ViewportLayoutQuad;
        return ok;
    }

    /// <summary>v1.40: reads the effective layout id and active pane.</summary>
    public bool TryGetViewportLayoutMode(out int layout, out int activeSlot)
    {
        layout = EditorBridgeApi.ViewportLayoutSingle;
        activeSlot = 1;
        if (!IsOpen || _disposed)
            return false;
        return EditorBridgeApi.EngineHost_GetViewportLayout(
            _host, out layout, out activeSlot) == 0;
    }

    /// <summary>
    /// v1.35: asymmetric quad split. Both fractions must stay inside 0.1..0.9;
    /// the native host rejects anything outside.
    /// </summary>
    public bool TrySetViewportSplit(float splitX, float splitY)
    {
        if (!IsOpen || _disposed)
            return false;
        return EditorBridgeApi.EngineHost_SetViewportSplit(
            _host, splitX, splitY) == 0;
    }

    /// <summary>v1.35: reads the current quad split fractions.</summary>
    public bool TryGetViewportSplit(out float splitX, out float splitY)
    {
        splitX = 0.5f;
        splitY = 0.5f;
        if (!IsOpen || _disposed)
            return false;
        return EditorBridgeApi.EngineHost_GetViewportSplit(
            _host, out splitX, out splitY) == 0;
    }

    public bool TryGetViewportPickDetail(
        float x, float y, out ViewportPickDetail detail)
    {
        detail = default;
        if (!IsOpen || _disposed)
            return false;

        var native = new EditorBridgeApi.ViewportPickDetailV1
        {
            StructSize = (uint)Marshal.SizeOf<EditorBridgeApi.ViewportPickDetailV1>(),
        };
        if (EditorBridgeApi.EngineHost_GetViewportPickDetail(
                _host, x, y, ref native) != 0)
        {
            return false;
        }

        detail = new ViewportPickDetail(
            native.FrameId, native.EntityId,
            native.HitX, native.HitY, native.HitZ,
            native.NormalX, native.NormalY, native.NormalZ,
            native.Distance, native.Valid != 0);
        return true;
    }

    public bool TryGetViewportSnapDetail(
        float x, float y, out ViewportSnapDetail detail)
    {
        detail = default;
        if (!IsOpen || _disposed)
            return false;

        var native = new EditorBridgeApi.ViewportSnapDetailV1
        {
            StructSize = (uint)Marshal.SizeOf<EditorBridgeApi.ViewportSnapDetailV1>(),
        };
        if (EditorBridgeApi.EngineHost_GetViewportSnapDetail(
                _host, x, y, ref native) != 0)
        {
            return false;
        }

        detail = new ViewportSnapDetail(
            native.FrameId, native.EntityId,
            native.HitX, native.HitY, native.HitZ,
            native.NormalX, native.NormalY, native.NormalZ,
            native.VertexX, native.VertexY, native.VertexZ,
            native.EdgeAX, native.EdgeAY, native.EdgeAZ,
            native.EdgeBX, native.EdgeBY, native.EdgeBZ,
            native.FaceX, native.FaceY, native.FaceZ,
            native.Distance, (int)native.SnapKind, native.Valid != 0,
            native.VertexNormalX, native.VertexNormalY,
            native.VertexNormalZ);
        return true;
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
        lock (_logPollGate)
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
}
