using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using Avalonia.Threading;
using AvaloniaEditor.Native;

namespace AvaloniaEditor.Services;

/// <summary>Host backend 模式。进程启动时选定一次，运行期不可切换、无回退。</summary>
public enum HostBackend
{
    /// <summary>A7 production 路径：唯一 native owner 为 EngineHost。</summary>
    EngineHost,
    /// <summary>仅供 HRC-1 gate 注入链：legacy EditorSession。</summary>
    LegacySession,
}

/// <summary>A7-C03 runtime 三态（A2/F2-05 增加 Faulted：runtime 已不可用但尚未终态释放）。</summary>
public enum HostRuntimeState
{
    /// <summary>Host 存活但无可用 runtime（未 bootstrap / project 未打开）。</summary>
    Starting,
    /// <summary>runtime 可用。</summary>
    Ready,
    /// <summary>
    /// A2/F2-05：runtime 已 fault（pump / play 命令失败并触发 emergency teardown）。
    /// pump 已停止、runtime 不可用，但句柄仍归本 Host 所有，必须走 <c>Dispose</c> 收尾。
    /// </summary>
    Faulted,
    /// <summary>Dispose 进行中或已释放。</summary>
    Stopping,
}

/// <summary>Starting 态下请求 runtime 依赖操作。</summary>
public sealed class HostRuntimeNotReadyException : InvalidOperationException
{
    public HostRuntimeNotReadyException(string message) : base(message) { }
}

/// <summary>
/// VP8-D：presentation target 的**真实身份与就绪度**（只读诊断快照）。
///
/// 全部字段来自既有 native 导出 <c>EngineHost_GetRuntimeProofState</c>：
/// <c>FboId</c> 是当前 presentation FBO 的 GL name —— surface 被重建
/// （resize / recreate）时这个名字就会换一个，因此它能把"帧在推进"与
/// "surface 真的换过且仍然可用"分开；<c>Frames</c>/<c>Ticks</c> 是 native
/// 累计计数（不是 managed 估算）。
/// </summary>
public readonly record struct RuntimeProof(
    ulong Frames,
    ulong Ticks,
    uint FboId,
    uint FboWidth,
    uint FboHeight,
    bool FboReady,
    bool ReadbackVerified);


/// <summary>Stopping/Disposed 态下请求 runtime 依赖操作。</summary>
public sealed class HostRuntimeUnavailableException : ObjectDisposedException
{
    public HostRuntimeUnavailableException(string message) : base(nameof(EditorHostService), message) { }
}

/// <summary>
/// A2/F2-05：native typed failure（<c>RuntimeResult.status/stage</c>）的结构化搬运。
/// 这是唯一允许从 Host 生命周期操作抛出的"host 侧失败"类型：ViewModel 负责把它转成
/// 可观测 UI 状态（Console / 状态栏 / ScriptError），View 边界再兜一层，
/// 因此 native 诊断不会再以反射派发异常的形式逃出 XAML handler。
/// </summary>
public sealed class HostOperationException : InvalidOperationException
{
    /// <summary>失败的操作名（bootstrap / open project / play / reload / stop / pump frame）。</summary>
    public string Operation { get; }

    /// <summary>native <c>RuntimeResult.status</c>（原样保留，不做重映射）。</summary>
    public int Status { get; }

    /// <summary>native <c>RuntimeResult.stage</c>（原样保留）。</summary>
    public int Stage { get; }

    /// <summary>native diagnostic 文本；bootstrap 失败时句柄已被销毁，只能给出结构化原因（见构造函数说明）。</summary>
    public string Diagnostic { get; }

    public HostOperationException(string operation, int status, int stage, string diagnostic)
        : base($"{operation} failed: {StatusText(status)} / {StageText(stage)}"
               + (string.IsNullOrEmpty(diagnostic) ? string.Empty : $" — {diagnostic}"))
    {
        Operation = operation;
        Status = status;
        Stage = stage;
        Diagnostic = diagnostic ?? string.Empty;
    }

    public static string StatusText(int status) => status switch
    {
        EditorBridgeApi.EngineHostStatusSuccess => "Success",
        EditorBridgeApi.EngineHostStatusSkippedNotPlaying => "SkippedNotPlaying",
        EditorBridgeApi.EngineHostStatusInvalidState => "InvalidState",
        EditorBridgeApi.EngineHostStatusWrongThread => "WrongThread",
        EditorBridgeApi.EngineHostStatusInitFailed => "InitFailed",
        EditorBridgeApi.EngineHostStatusGlFailed => "GLFailed",
        EditorBridgeApi.EngineHostStatusSessionFailed => "SessionFailed",
        EditorBridgeApi.EngineHostStatusTickFault => "TickFault",
        EditorBridgeApi.EngineHostStatusShutdownComplete => "ShutdownComplete",
        EditorBridgeApi.EngineHostStatusShutdownFailed => "ShutdownFailed",
        EditorBridgeApi.EngineHostStatusEditAccepted => "EditAccepted",
        _ => $"Status({status})",
    };

    public static string StageText(int stage) => stage switch
    {
        EditorBridgeApi.EngineHostStageBootstrap => "Bootstrap",
        EditorBridgeApi.EngineHostStagePlatform => "Platform",
        EditorBridgeApi.EngineHostStageGlContext => "GLContext",
        EditorBridgeApi.EngineHostStageGlad => "Glad",
        EditorBridgeApi.EngineHostStageEngineSubsystem => "EngineSubsystem",
        EditorBridgeApi.EngineHostStageFbo => "FBO",
        EditorBridgeApi.EngineHostStageSession => "Session",
        EditorBridgeApi.EngineHostStageOpenProject => "OpenProject",
        EditorBridgeApi.EngineHostStagePlay => "Play",
        EditorBridgeApi.EngineHostStageTick => "Tick",
        EditorBridgeApi.EngineHostStageShutdown => "Shutdown",
        EditorBridgeApi.EngineHostStageEdit => "Edit",
        _ => $"Stage({stage})",
    };
}

/// <summary>当前 backend 不提供该能力（如 EngineHost 模式下的 Viewport/Gizmo）。</summary>
public sealed class HostCapabilityNotAvailableException : NotSupportedException
{
    public HostCapabilityNotAvailableException(string message) : base(message) { }
}

/// <summary>
/// A7-2 editor 操作面。生产路径只由 <see cref="EngineHostChannel"/> 实现，
/// legacy Session ABI 只在 <see cref="LegacySessionChannel"/> 中出现，
/// 因此 production 不存在 legacy fallback。
/// </summary>
internal interface IEditorOps
{
    bool OpenProject(string manifestPath, string scenePath);
    /// <summary>M1-A：显式 ProjectRoot 的打开入口（不依赖进程 CWD）。</summary>
    bool OpenProjectRooted(string projectRoot, string manifestPath, string scenePath);
    bool SaveProject();
    (int entities, int assets) GetCounts();
    int CreateEntity(string? name);
    string? GetEntityName(int index);
    (float x, float y, float z) GetEntityPosition(int index);
    float[] GetEntityTransform(int index);
    float[] GetEditorViewProjection();
    bool SetEntityTransform(int index, float[] transform9);
    ulong GetEntitySceneId(int rootIndex);
    int GetTotalEntityCount();
    ulong GetEntityParentId(ulong entityId);
    int GetEntityChildCount(ulong entityId);
    ulong GetEntityChildId(ulong entityId, int childIndex);
    string GetEntityNameById(ulong entityId);
    float[] GetEntityTransformById(ulong entityId);
    bool SetEntityTransformById(ulong entityId, float[] transform9);
    bool SetEntityParent(ulong childId, ulong parentId, int mode);
    bool DeleteEntityById(ulong entityId);
    bool RenameEntityById(ulong entityId, string newName);
    ulong DuplicateEntity(ulong entityId, bool includeSubtree);
    int CreatePrefabFromEntity(ulong entityId, string? assetName);
    ulong InstantiatePrefab(int assetIndex, ulong parentEntityId);
    string GetPrefabInstanceJson(ulong entityId);
    bool RevertPrefabOverride(ulong rootEntityId, ulong localId, string component, string field);
    bool RevertPrefabInstance(ulong rootEntityId);
    bool ApplyPrefabOverrides(ulong rootEntityId);
    string GetPrefabReconciliationStatus(ulong rootEntityId);
    string PreviewPrefabReconciliation(ulong rootEntityId);
    bool ApplyPrefabReconciliation(ulong rootEntityId);
    bool ResolvePrefabReconciliationConflict(ulong rootEntityId,
                                             string conflictId, string action,
                                             string? valueJson);
    bool BeginSceneEdit(string label);
    bool CommitSceneEdit();
    bool CancelSceneEdit();
    bool UndoSceneEdit();
    bool RedoSceneEdit();
    bool CanUndoSceneEdit();
    bool CanRedoSceneEdit();
    bool SetEntityPosition(int index, float x, float y, float z);
    string? GetAssetPath(int index);
    int GetAssetType(int index);
    int GetAssetStatus(int index);
    string GetMaterialJson(int assetIndex);
    bool UpdateMaterial(int assetIndex, string fieldsJson);
    string GetAssetDependencies(int assetIndex);
    int ReimportAsset(int assetIndex, bool discardLocalEdits);
    string GetAssetGuid(int index);
    int ImportAsset(string path, int type);
    bool RenameAsset(int assetIndex, string newName);
    bool DeleteEntity(int index);
    bool RenameEntity(int index, string newName);
    string GetEntitySprite(int index);
    bool AssignSprite(int assetIndex, int entityIndex);
    string GetEntityScript(int index);

    bool AssignScript(int assetIndex, int entityIndex);
    string ScriptRead(int assetIndex);
    bool ScriptSave(int assetIndex, string text);
    bool Play(int assetIndex);
    bool Reload();
    void Stop();
    void RuntimeTick(float dt);
    string GetRuntimeError();
    bool IsDirty();
    string GetLastError();
    string GetWarnings();
    bool AddComponent(int entityIndex, string typeName);
    bool RemoveComponent(int entityIndex, string typeName);
    int GetComponentCountById(ulong entityId);
    string GetComponentTypeAtById(ulong entityId, int compIndex);
    string? GetComponentPropertyById(ulong entityId, string typeName, string propName);
    bool SetComponentPropertyById(ulong entityId, string typeName, string propName, string value);
    bool MoveEntitySibling(ulong entityId, int siblingIndex);
    bool HasComponent(int entityIndex, string typeName);
    string? GetComponentProperty(int entityIndex, string typeName, string propName);
    bool SetComponentProperty(int entityIndex, string typeName, string propName, string value);
}

/// <summary>
/// A7 唯一 managed Host（Program.Main 构造一次，App/MainWindow/MainViewModel 共享同一引用）。
/// </summary>
/// <summary>
/// 纯诊断：native runtime thread 最近发布的一帧结果（Stage A/A1 生产路径 evidence）。
/// 读取无副作用；Host 未 bootstrap 时返回 <c>null</c>，不抛异常。
/// </summary>
public readonly record struct HostFrameProof(
    ulong OperationId, ulong FrameId, int Status, int Stage,
    float RawDtSeconds, float EffectiveDtSeconds);

/// <summary>
/// T-6-A/D-5：一次 OpenProject 尝试的最终归属。NativeCommitted 以
/// <c>EV_PROJECT_LOADED</c> 为准，而不是以调用返回码为准。
/// </summary>
public sealed record OpenProjectOutcome(
    long AttemptId,
    long CandidateGeneration,
    long ActiveGeneration,
    bool NativeCommitted,
    bool CallSucceeded,
    bool ProtocolViolated,
    int Status,
    int Stage,
    string Diagnostic)
{
    public bool PartialFailure => NativeCommitted && !CallSucceeded;
}

/// <summary>
/// T-6-A/D-5：打开意图代次的纯状态机。所有状态转换都在同一把锁内完成，
/// 事件在 native 回调到达时取得归属，而不是在 Dispatcher 执行时再读取当前代次。
/// </summary>
internal sealed class OpenAttemptTracker
{
    private readonly object _gate = new();
    private readonly List<PendingEvent> _pending = new();
    private long _activeGeneration;
    private long _nextAttemptId;
    private Attempt? _active;
    private int _unexpectedProjectLoaded;
    private int _duplicateProjectLoaded;
    private int _abortedPendingEvents;

    public OpenAttemptTracker(long initialGeneration) => _activeGeneration = initialGeneration;

    public long ActiveGeneration
    {
        get { lock (_gate) return _activeGeneration; }
    }

    public int UnexpectedProjectLoadedCount
    {
        get { lock (_gate) return _unexpectedProjectLoaded; }
    }

    public int DuplicateProjectLoadedCount
    {
        get { lock (_gate) return _duplicateProjectLoaded; }
    }

    public int AbortedPendingEventCount
    {
        get { lock (_gate) return _abortedPendingEvents; }
    }

    public bool IsActive(Attempt attempt)
    {
        lock (_gate) return ReferenceEquals(_active, attempt);
    }

    public Attempt Begin()
    {
        lock (_gate)
        {
            if (_active is not null)
                throw new InvalidOperationException("an open attempt is already active");
            var attempt = new Attempt(++_nextAttemptId, _activeGeneration + 1);
            _active = attempt;
            return attempt;
        }
    }

    public Admission Admit(int eventType, string payload)
    {
        lock (_gate)
        {
            var attempt = _active;
            if (attempt is null)
            {
                if (eventType == AvaloniaEditor.Native.EditorBridgeApi.EvProjectLoaded)
                    _unexpectedProjectLoaded++;
                return Admission.Deliver(_activeGeneration);
            }

            if (eventType == AvaloniaEditor.Native.EditorBridgeApi.EvProjectLoaded)
            {
                if (attempt.NativeCommitted) _duplicateProjectLoaded++;
                attempt.MarkCommitted();
                var pending = new PendingEvent(attempt.Id, attempt.CandidateGeneration, eventType, payload);
                _pending.Add(pending);
                return Admission.Queue(pending);
            }

            if (attempt.NativeCommitted)
            {
                var pending = new PendingEvent(attempt.Id, attempt.CandidateGeneration, eventType, payload);
                _pending.Add(pending);
                return Admission.Queue(pending);
            }

            return Admission.Deliver(_activeGeneration);
        }
    }

    public Resolution Resolve(Attempt attempt, bool callSucceeded)
    {
        lock (_gate)
        {
            if (!ReferenceEquals(_active, attempt))
                throw new InvalidOperationException("open attempt is not active");

            _active = null;
            bool committed = attempt.NativeCommitted;
            bool protocolViolated = callSucceeded && !committed;
            var pending = _pending.ToArray();
            _pending.Clear();

            if (committed)
                _activeGeneration = attempt.CandidateGeneration;

            int dropped = 0;
            if (!committed)
            {
                dropped = pending.Length;
                _abortedPendingEvents += dropped;
            }

            return new Resolution(
                attempt,
                committed,
                protocolViolated,
                committed ? pending : Array.Empty<PendingEvent>(),
                _activeGeneration,
                dropped);
        }
    }

    public TeardownResult BeginTeardown()
    {
        lock (_gate)
        {
            int dropped = _pending.Count;
            _pending.Clear();
            _abortedPendingEvents += dropped;
            _active = null;
            _activeGeneration++;
            return new TeardownResult(_activeGeneration, dropped);
        }
    }

    internal sealed class Attempt
    {
        private int _nativeCommitted;

        public Attempt(long id, long candidateGeneration)
        {
            Id = id;
            CandidateGeneration = candidateGeneration;
        }

        public long Id { get; }
        public long CandidateGeneration { get; }
        public bool NativeCommitted => Volatile.Read(ref _nativeCommitted) != 0;

        internal void MarkCommitted() => Interlocked.Exchange(ref _nativeCommitted, 1);
    }

    internal readonly record struct PendingEvent(
        long AttemptId, long Generation, int EventType, string Payload);

    internal readonly record struct Admission(bool IsQueued, long Generation, PendingEvent Event)
    {
        public static Admission Deliver(long generation) => new(false, generation, default);
        public static Admission Queue(PendingEvent pending) => new(true, pending.Generation, pending);
    }

    internal readonly record struct Resolution(
        Attempt Attempt,
        bool Committed,
        bool ProtocolViolated,
        IReadOnlyList<PendingEvent> PendingEvents,
        long ActiveGeneration,
        int DroppedPending);

    internal readonly record struct TeardownResult(long ActiveGeneration, int DroppedPending);
}

public sealed class EditorHostService : IDisposable
{
    internal static void VerifyEngineHostAbiVersion(int reportedVersion)
        => EngineHostChannel.VerifyEngineHostAbiVersion(reportedVersion);
    /// <summary>
    /// pump 时间步长上限。UI 线程被阻塞（调试器、模态框、断点）后，恢复的第一帧
    /// 不得把整段停顿灌进模拟；超出部分一律丢弃。
    /// </summary>
    public const double MaxPumpDeltaSeconds = 0.1;

    /// <summary>把原始帧间隔收敛到 [0, <see cref="MaxPumpDeltaSeconds"/>]，并拒绝 NaN/Inf。</summary>
    internal static double ClampPumpDeltaSeconds(double raw)
    {
        if (!double.IsFinite(raw) || raw < 0.0) return 0.0;
        return raw > MaxPumpDeltaSeconds ? MaxPumpDeltaSeconds : raw;
    }

    private readonly EngineHostChannel? _engineHost;
    private readonly LegacySessionChannel? _legacy;
    private bool _disposed;

    public EditorHostService(HostBackend backend = HostBackend.EngineHost)
    {
        Backend = backend;
        if (backend == HostBackend.EngineHost)
        {
            _engineHost = new EngineHostChannel
            {
                NativeEventHook = RaiseNativeEvent,
                PendingEditCompletedHook = RaisePendingEditCompleted,
                RuntimeFaultedHook = RaiseRuntimeFault,
                FrameAdvancedHook = RaiseFrameAdvanced,
            };
        }
        else
        {
            _legacy = new LegacySessionChannel
            {
                NativeEventHook = RaiseNativeEvent,
            };
        }
    }

    public HostBackend Backend { get; }
    public bool IsEngineHost => _engineHost is not null;
    public bool IsDisposed => _disposed;
    public bool HasSession => IsEngineHost ? _engineHost!.IsCreated : _legacy!.IsCreated;
    public bool IsOpen { get; private set; }
    public HostRuntimeState State { get; private set; } = HostRuntimeState.Starting;

    /// <summary>Viewport/Gizmo/Picking 属 A7 范围外，EngineHost 模式不提供。</summary>
    public bool SupportsViewport => !IsEngineHost;

    /// <summary>被 generation guard 丢弃的过期事件数（G2-06 evidence）。</summary>
    public int DroppedLateEventCount => _engineHost?.DroppedLateEventCount ?? 0;
    internal int FrameBufferAllocations => _engineHost?.FrameBufferAllocations ?? 0;
    internal byte[]? FrameFetchBuffer => _engineHost?.FrameFetchBuffer;

    /// <summary>通过 generation guard 并投递给 UI 的事件数（G2-06 evidence）。</summary>
    public int AcceptedEventCount => _engineHost?.AcceptedEventCount ?? 0;

    /// <summary>pending edit 统计（G2-07 evidence）。</summary>
    public (int accepted, int executed, int failed) PendingEditCounts
        => _engineHost?.PendingEditCounts ?? (0, 0, 0);

    /// <summary>最近一次 pending edit 是否在 context current 的帧内执行（G2-07 evidence）。</summary>
    public bool LastPendingEditExecutedWithContextCurrent
        => _engineHost?.LastPendingEditExecutedWithContextCurrent ?? false;

    /// <summary>engine host / legacy session 的当前 managed generation（G2-06 evidence）。</summary>
    public long Generation => _engineHost?.Generation ?? _legacy!.Generation;

    /// <summary>
    /// Stage A/A1：最近一帧的 typed result。只读诊断，不受三态 gate 约束
    /// （evidence probe 不得成为 runtime 依赖操作）；未 bootstrap 时为 <c>null</c>。
    /// </summary>
    public HostFrameProof? LastFrameProof => _engineHost?.ReadLastFrameProof();

    /// <summary>
    /// 累计 pump 调用次数（service 定时泵 + 显式 <see cref="RuntimeTick"/>）。
    /// 包含失败调用：成功帧数 = PumpInvocations - PumpFailures。
    /// </summary>
    public long PumpInvocations => _engineHost?.PumpInvocations ?? 0;

    // T-6-B B4：引擎日志 poll
    public event Action<IReadOnlyList<EditorBridgeApi.EngineLogRecordV1>, EditorBridgeApi.EngineLogPollStatsV1>? EngineLogsPolled
    {
        add { if (_engineHost is not null) _engineHost.EngineLogsPolled += value; }
        remove { if (_engineHost is not null) _engineHost.EngineLogsPolled -= value; }
    }

    public void StartEngineLogPoll() => _engineHost?.StartLogPoll();
    public void StopEngineLogPoll() => _engineHost?.StopLogPoll();
    public void SetProductionUseRenderGraph(bool enabled) => _engineHost?.SetProductionUseRenderGraph(enabled);
    public bool ProductionUseRenderGraph => _engineHost?.ProductionUseRenderGraph ?? false;

    /// <summary>累计失败的 pump 调用次数（native 未推进帧）。</summary>
    public long PumpFailures => _engineHost?.PumpFailures ?? 0;

    /// <summary>最近一次 pump 使用的（已 clamp 的）时间步长，只读诊断。</summary>
    public double LastPumpDeltaSeconds => _engineHost?.LastPumpDeltaSeconds ?? 0.0;

    /// <summary>Stage A/A1：native runtime 的累计帧数 / RuntimeTick 次数（未 bootstrap 时为 0）。</summary>
    public (ulong frames, ulong ticks) RuntimeCounts
    {
        get
        {
            if (_engineHost is null) return (0, 0);
            return _engineHost.ReadRuntimeCounts();
        }
    }

    /// <summary>VP8-D：presentation target 身份 + 帧计数（未打开时为 <c>null</c>）。</summary>
    public RuntimeProof? RuntimeProofState => _engineHost?.ReadRuntimeProof();

    /// <summary>VP8-D：跨 open/close 周期的 managed 代次（每次 Open/Close 递增）。</summary>
    public int OpenCycleCount => _engineHost?.OpenCycleCount ?? 0;

    /// <summary>VP8-D：失败/异常路径上的 teardown 观测计数。</summary>
    public (bool emergencyRequested, bool emergencyCompleted,
            bool graphicsTeardownAttempted, bool graphicsTeardownSucceeded,
            bool lifecycleTimedOut) TeardownState
    {
        get
        {
            if (_engineHost is null) return (false, false, false, false, false);
            if (EditorBridgeApi.EngineHost_GetTeardownState(_engineHost.Handle,
                    out int requested, out int completed, out int attempted,
                    out int succeeded, out int timedOut) != 0)
                return (false, false, false, false, false);
            return (requested == 1, completed == 1, attempted == 1,
                    succeeded == 1, timedOut == 1);
        }
    }

    /// <summary>
    /// HRC-3 P2：原子取整帧的 managed 入口（转发到 EngineHost 通道，**不缓存**、不生成 frame id）。
    /// 这一层只是镜像/解码 native packet；UI 呈现（WriteableBitmap/ViewportImage）属于 P2 UI proof 层。
    /// </summary>
    public FrameFetchResult TryFetchPresentationFrame()
    {
        ThrowIfDisposed();
        if (!IsEngineHost)
            throw new HostCapabilityNotAvailableException(
                "presentation frame fetch is an EngineHost capability; the legacy backend has no presentation target");
        return _engineHost!.TryFetchPresentationFrame();
    }

    public bool TryFetchViewportDepthRegion(int x, int y, int width, int height,
                                            float[] destination)
    {
        ThrowIfDisposed();
        if (!IsEngineHost) return false;
        return _engineHost!.TryFetchViewportDepthRegion(
            x, y, width, height, destination);
    }

    /// <summary>
    /// HRC-3 D3：提交 pick 请求（Dispatch(PICK)）。结果需在**既有** pump 之后
    /// 由 <see cref="TryFetchPickResult"/> 取回 —— request 与 result 天然跨帧。
    /// 本层不新建 pump、不调 GL。
    /// </summary>
    public PickRequestResult RequestPick(float x, float y)
    {
        ThrowIfDisposed();
        if (!IsEngineHost)
            throw new HostCapabilityNotAvailableException(
                "pick request is an EngineHost capability; the legacy backend has no pick pass");
        return _engineHost!.RequestPick(x, y);
    }

    public PickRequestResult RequestRegionPick(float x0, float y0, float x1, float y1)
    {
        ThrowIfDisposed();
        if (!IsEngineHost)
            throw new HostCapabilityNotAvailableException(
                "region pick is an EngineHost capability; the legacy backend has no pick pass");
        return _engineHost!.RequestRegionPick(x0, y0, x1, y1);
    }

    public RegionPickFetchResult TryFetchRegionPickResult()
    {
        ThrowIfDisposed();
        if (!IsEngineHost)
            throw new HostCapabilityNotAvailableException(
                "region pick fetch is an EngineHost capability; the legacy backend has no pick pass");
        return _engineHost!.TryFetchRegionPickResult();
    }
    /// <summary>
    /// HRC-3 D3：取回 pick 结果（Fetch(PICK_RESULT)）。不缓存 latest result；
    /// 被 teardown 作废时不产生 packet。
    /// </summary>
    public PickFetchResult TryFetchPickResult()
    {
        ThrowIfDisposed();
        if (!IsEngineHost)
            throw new HostCapabilityNotAvailableException(
                "pick result fetch is an EngineHost capability; the legacy backend has no pick pass");
        return _engineHost!.TryFetchPickResult();
    }

    /// <summary>
    /// A2/F2-07 evidence：native GLFW 生命周期计数（users / init / terminate）。
    /// 只读全局诊断，不需要句柄；"init 次数不随 CloseProject 增长"就是"CloseProject 不重建 GL"的直接证据。
    /// </summary>
    public (int users, int initCount, int terminateCount) GlfwLifetime
    {
        get
        {
            if (!IsEngineHost) return (0, 0, 0);
            return EditorBridgeApi.EngineHost_GetGlfwLifetimeState(out int users, out int init, out int terminate) == 0
                ? (users, init, terminate)
                : (0, 0, 0);
        }
    }

    /// <summary>G2-06 gate hook：以指定 generation 走一遍真实 marshal 路径。</summary>
    internal void PostEventWithGeneration(long capturedGeneration, int eventType, string payload)
        => _engineHost?.MarshalEvent(capturedGeneration, eventType, payload);

    public event Action<int, string>? NativeEvent;
    /// <summary>pending edit 在帧内完成后于 UI 线程触发（accepted ≠ executed 的可观测出口）。</summary>
    public event Action<bool, string>? PendingEditCompleted;

    /// <summary>
    /// 唯一 runtime pump 完成一帧后于 UI 线程触发。UI 只消费该帧做呈现，
    /// **不得**在 handler 里再调用 <see cref="RuntimeTick"/>（否则重新引入第二个驱动）。
    /// 没有新帧时 handler 内的 fetch 会返回 no-new-frame，presenter 不触碰控件。
    /// </summary>
    public event Action? FrameAdvanced;

    /// <summary>
    /// A2/F2-05：pump 检测到 native typed failure 时在 UI 线程触发一次。
    /// 语义 = "runtime 已不可用"：pump 已停止、State 已转 Faulted，UI 必须显式呈现，不得静默继续 tick。
    /// </summary>
    public event Action<HostOperationException>? RuntimeFaulted;

    /// <summary>最近一次 pump 侧 native failure（无故障时为 null），纯诊断、只读。</summary>
    public HostOperationException? LastRuntimeFailure { get; private set; }

    /// <summary>T-6-A/D-5：最近一次 OpenProject 尝试的 native 提交状态。</summary>
    public OpenProjectOutcome? LastOpenOutcome { get; private set; }

    // ── 生命周期 ────────────────────────────────────────────

    /// <summary>
    /// F2-02 / F2-04：bootstrap 的**唯一**命名触发点。
    /// 幂等：已有 runtime 时直接返回。失败抛 <see cref="HostOperationException"/>（带 native status/stage），
    /// 且失败后 host 保持 Starting、无句柄、无 pump（F2-05 / F2-10）。
    /// </summary>
    public void EnsureRuntime()
    {
        ThrowIfDisposed();
        if (State == HostRuntimeState.Stopping)
            throw new HostRuntimeUnavailableException("host runtime is unavailable");
        if (State == HostRuntimeState.Faulted)
            throw new HostRuntimeUnavailableException(
                "host runtime is faulted; terminal Dispose is required before any new runtime");
        if (HasSession) return;
        if (IsEngineHost) _engineHost!.Create();
        else _legacy!.Create();
    }

    /// <summary>Starting → Ready 的唯一入口；Stopping/Faulted 态明确拒绝。</summary>
    public bool OpenProject(string manifestPath, string scenePath)
        => OpenProjectCore(ops => ops.OpenProject(manifestPath, scenePath));

    /// <summary>M1-A 规范入口：工程根显式给出，manifest/scene 为工程相对路径。</summary>
    public bool OpenProjectRooted(string projectRoot, string manifestPath, string scenePath)
        => OpenProjectCore(ops => ops.OpenProjectRooted(projectRoot, manifestPath, scenePath));

    private bool OpenProjectCore(Func<IEditorOps, bool> open)
    {
        ThrowIfDisposed();
        if (State == HostRuntimeState.Stopping)
            throw new HostRuntimeUnavailableException("host runtime is unavailable");
        if (State == HostRuntimeState.Faulted)
            throw new HostRuntimeUnavailableException(
                "host runtime is faulted; terminal Dispose is required before reopening a project");
        LastOpenOutcome = null;
        _engineHost?.ClearLastOpenOutcome();
        try
        {
            // F2-04：OpenProject 保留"隐含 bootstrap"的调用时机，但实现收敛到唯一命名操作。
            EnsureRuntime();
            var opened = open(Ops());
            IsOpen = opened;
            if (opened)
            {
                State = HostRuntimeState.Ready;
                if (IsEngineHost) _engineHost!.BeginRuntime();
            }
            return opened;
        }
        finally
        {
            LastOpenOutcome = _engineHost?.LastOpenOutcome;
        }
    }

    public void CloseProject()
    {
        if (_disposed) return;
        if (IsEngineHost) _engineHost!.CloseProject(faulted: State == HostRuntimeState.Faulted);
        else _legacy!.DestroySession();
        IsOpen = false;
        // F2-07：CloseProject 把可用性退回 Starting，但**不**销毁 EngineHost runtime；
        // 若 runtime 已 fault，则保持 Faulted（不得让 UI 误以为可以重新使用）。
        if (State != HostRuntimeState.Faulted) State = HostRuntimeState.Starting;
    }

    public void Dispose()
    {
        if (_disposed) return;
        State = HostRuntimeState.Stopping;
        try
        {
            if (IsEngineHost) _engineHost!.Dispose();
            else _legacy!.DestroySession();
        }
        finally
        {
            _disposed = true;
            IsOpen = false;
            NativeEvent = null;
            PendingEditCompleted = null;
            FrameAdvanced = null;
            RuntimeFaulted = null;
        }
    }

    // ── 编辑操作（28 SESSION 调用）──────────────────────────

    public bool SaveProject() => Guarded(ops => ops.SaveProject());
    public (int entities, int assets) GetCounts()
    {
        ThrowIfDisposed();
        RequireRuntimeAvailable();
        return Ops().GetCounts();
    }
    public int CreateEntity(string? name)
    {
        ThrowIfDisposed();
        RequireRuntimeAvailable();
        return Ops().CreateEntity(name);
    }
    public string? GetEntityName(int index) => Guarded(ops => ops.GetEntityName(index));
    public (float x, float y, float z) GetEntityPosition(int index) => Guarded(ops => ops.GetEntityPosition(index));
    public float[] GetEntityTransform(int index) => Guarded(ops => ops.GetEntityTransform(index));
    public float[] GetEditorViewProjection() => Guarded(ops => ops.GetEditorViewProjection());
    public bool SetEntityTransform(int index, float[] transform9) => Guarded(ops => ops.SetEntityTransform(index, transform9));
    public ulong GetEntitySceneId(int rootIndex) => Guarded(ops => ops.GetEntitySceneId(rootIndex));
    public int GetTotalEntityCount() => Guarded(ops => ops.GetTotalEntityCount());
    public ulong GetEntityParentId(ulong entityId) => Guarded(ops => ops.GetEntityParentId(entityId));
    public int GetEntityChildCount(ulong entityId) => Guarded(ops => ops.GetEntityChildCount(entityId));
    public ulong GetEntityChildId(ulong entityId, int childIndex) => Guarded(ops => ops.GetEntityChildId(entityId, childIndex));
    public string GetEntityNameById(ulong entityId) => Guarded(ops => ops.GetEntityNameById(entityId));
    public float[] GetEntityTransformById(ulong entityId) => Guarded(ops => ops.GetEntityTransformById(entityId));
    public bool SetEntityTransformById(ulong entityId, float[] transform9) => Guarded(ops => ops.SetEntityTransformById(entityId, transform9));
    public bool SetEntityParent(ulong childId, ulong parentId, int mode) => Guarded(ops => ops.SetEntityParent(childId, parentId, mode));
    public bool DeleteEntityById(ulong entityId) => Guarded(ops => ops.DeleteEntityById(entityId));
    public bool RenameEntityById(ulong entityId, string newName) => Guarded(ops => ops.RenameEntityById(entityId, newName));
    public ulong DuplicateEntity(ulong entityId, bool includeSubtree) => Guarded(ops => ops.DuplicateEntity(entityId, includeSubtree));
    public int CreatePrefabFromEntity(ulong entityId, string? assetName) => Guarded(ops => ops.CreatePrefabFromEntity(entityId, assetName));
    public ulong InstantiatePrefab(int assetIndex, ulong parentEntityId) => Guarded(ops => ops.InstantiatePrefab(assetIndex, parentEntityId));
    public string GetPrefabInstanceJson(ulong entityId) => Guarded(ops => ops.GetPrefabInstanceJson(entityId));
    public bool RevertPrefabOverride(ulong rootEntityId, ulong localId, string component, string field) => Guarded(ops => ops.RevertPrefabOverride(rootEntityId, localId, component, field));
    public bool RevertPrefabInstance(ulong rootEntityId) => Guarded(ops => ops.RevertPrefabInstance(rootEntityId));
    public bool ApplyPrefabOverrides(ulong rootEntityId) => Guarded(ops => ops.ApplyPrefabOverrides(rootEntityId));
    public string GetPrefabReconciliationStatus(ulong rootEntityId) => Guarded(ops => ops.GetPrefabReconciliationStatus(rootEntityId));
    public string PreviewPrefabReconciliation(ulong rootEntityId) => Guarded(ops => ops.PreviewPrefabReconciliation(rootEntityId));
    public bool ApplyPrefabReconciliation(ulong rootEntityId) => Guarded(ops => ops.ApplyPrefabReconciliation(rootEntityId));
    public bool ResolvePrefabReconciliationConflict(ulong rootEntityId, string conflictId, string action, string? valueJson) =>
        Guarded(ops => ops.ResolvePrefabReconciliationConflict(rootEntityId, conflictId, action, valueJson));
    public bool BeginSceneEdit(string label) => Guarded(ops => ops.BeginSceneEdit(label));
    public bool CommitSceneEdit() => Guarded(ops => ops.CommitSceneEdit());
    public bool CancelSceneEdit() => Guarded(ops => ops.CancelSceneEdit());
    public bool UndoSceneEdit() => Guarded(ops => ops.UndoSceneEdit());
    public bool RedoSceneEdit() => Guarded(ops => ops.RedoSceneEdit());
    public bool CanUndoSceneEdit() => Guarded(ops => ops.CanUndoSceneEdit());
    public bool CanRedoSceneEdit() => Guarded(ops => ops.CanRedoSceneEdit());
    public bool SetEntityPosition(int index, float x, float y, float z) => Guarded(ops => ops.SetEntityPosition(index, x, y, z));
    public string? GetAssetPath(int index) => Guarded(ops => ops.GetAssetPath(index));
    public int GetAssetType(int index) => Guarded(ops => ops.GetAssetType(index));
    public int GetAssetStatus(int index) => Guarded(ops => ops.GetAssetStatus(index));
    public string GetMaterialJson(int assetIndex) => Guarded(ops => ops.GetMaterialJson(assetIndex));
    public bool UpdateMaterial(int assetIndex, string fieldsJson) => Guarded(ops => ops.UpdateMaterial(assetIndex, fieldsJson));
    public string GetAssetDependencies(int assetIndex) => Guarded(ops => ops.GetAssetDependencies(assetIndex));
    public int ReimportAsset(int assetIndex, bool discardLocalEdits) => Guarded(ops => ops.ReimportAsset(assetIndex, discardLocalEdits));
    public string GetAssetGuid(int index) => Guarded(ops => ops.GetAssetGuid(index));
    public int ImportAsset(string path, int type) => Guarded(ops => ops.ImportAsset(path, type));
    public bool RenameAsset(int assetIndex, string newName) => Guarded(ops => ops.RenameAsset(assetIndex, newName));
    public bool DeleteEntity(int index) => Guarded(ops => ops.DeleteEntity(index));
    public bool RenameEntity(int index, string newName) => Guarded(ops => ops.RenameEntity(index, newName));
    public string GetEntitySprite(int index) => Guarded(ops => ops.GetEntitySprite(index));
    public string GetEntityScript(int index) => Guarded(ops => ops.GetEntityScript(index));

    public bool AssignScript(int assetIndex, int entityIndex) => Guarded(ops => ops.AssignScript(assetIndex, entityIndex));
    public string ScriptRead(int assetIndex) => Guarded(ops => ops.ScriptRead(assetIndex));
    public bool ScriptSave(int assetIndex, string text) => Guarded(ops => ops.ScriptSave(assetIndex, text));
    public bool Play(int assetIndex) => Guarded(ops => ops.Play(assetIndex));
    public bool Reload() => Guarded(ops => ops.Reload());
    public void Stop() => Guarded(ops => ops.Stop());
    public void RuntimeTick(float dt) => Guarded(ops => ops.RuntimeTick(dt));
    public string GetRuntimeError() => Guarded(ops => ops.GetRuntimeError());
    public bool IsDirty() => Guarded(ops => ops.IsDirty());
    public string GetLastError() => Guarded(ops => ops.GetLastError());
    public string GetWarnings() => Guarded(ops => ops.GetWarnings());
    public bool AddComponent(int entityIndex, string typeName) => Guarded(ops => ops.AddComponent(entityIndex, typeName));
    public bool RemoveComponent(int entityIndex, string typeName) => Guarded(ops => ops.RemoveComponent(entityIndex, typeName));
    public int GetComponentCountById(ulong entityId) => Guarded(ops => ops.GetComponentCountById(entityId));
    public string GetComponentTypeAtById(ulong entityId, int compIndex) => Guarded(ops => ops.GetComponentTypeAtById(entityId, compIndex));
    public string? GetComponentPropertyById(ulong entityId, string typeName, string propName) =>
        Guarded(ops => ops.GetComponentPropertyById(entityId, typeName, propName));
    public bool SetComponentPropertyById(ulong entityId, string typeName, string propName, string value) =>
        Guarded(ops => ops.SetComponentPropertyById(entityId, typeName, propName, value));
    public bool MoveEntitySibling(ulong entityId, int siblingIndex) => Guarded(ops => ops.MoveEntitySibling(entityId, siblingIndex));
    public bool HasComponent(int entityIndex, string typeName) => Guarded(ops => ops.HasComponent(entityIndex, typeName));
    public string? GetComponentProperty(int entityIndex, string typeName, string propName)
        => Guarded(ops => ops.GetComponentProperty(entityIndex, typeName, propName));
    public bool SetComponentProperty(int entityIndex, string typeName, string propName, string value)
        => Guarded(ops => ops.SetComponentProperty(entityIndex, typeName, propName, value));

    /// <summary>
    /// GL 依赖 edit。EngineHost 模式返回 <c>accepted</c>（已进入 pending-edit queue），
    /// 不代表已执行；执行结果经 <see cref="PendingEditCompleted"/> 在下一帧后给出。
    /// </summary>
    public bool AssignSprite(int assetIndex, int entityIndex)
        => Guarded(ops => ops.AssignSprite(assetIndex, entityIndex));

    /// <summary>A7-0 DEFERRED：运行态持久化探针仅为 gate 用途，未迁移到 Host seam。</summary>
    public int GetRuntimePersistInt(string key, int defaultVal)
    {
        ThrowIfDisposed();
        if (_legacy is null)
            throw new HostCapabilityNotAvailableException(
                "RuntimePersistInt is DEFERRED in A7-0 and has no EngineHost equivalent");
        return _legacy.RuntimePersistInt(key, defaultVal);
    }

    // ── Viewport / Gizmo / Picking（A7 范围外，EngineHost 模式明确拒绝）────

    public uint GetViewportTextureHandle() => LegacyOnly(ops => ops.GetViewportTextureHandle());
    public (int width, int height) GetViewportSize() => LegacyOnly(ops => ops.GetViewportSize());
    /// <summary>
    /// Slice E：设置 presentation viewport 尺寸。
    /// EngineHost 走 append-only op `SET_VIEWPORT_SIZE`（只登记，下一帧生效）；
    /// legacy 走既有 `EditorSession_SetViewportSize`。
    /// 返回 <c>false</c> 表示被拒绝（零/负/超限/无 presentation target）——
    /// 拒绝**不会**改变当前 FBO 尺寸。
    /// </summary>
    public bool SetViewportGridConfig(bool visible, float cellSize,
                                      float opacity)
    {
        ThrowIfDisposed();
        if (IsEngineHost)
            return _engineHost!.SetViewportGridConfig(visible, cellSize, opacity);
        SetViewportGridVisible(visible);
        return true;
    }

    public bool SetViewportOverlays(int mask)
    {
        ThrowIfDisposed();
        if (!IsEngineHost) return true;
        return _engineHost!.SetViewportOverlays(mask);
    }

    public bool SetViewportSize(int width, int height)
    {
        ThrowIfDisposed();
        if (IsEngineHost) return _engineHost!.SetViewportSize(width, height);
        return LegacyOnly(ops => { ops.SetViewportSize(width, height); return true; });
    }
    public void CameraPointerMoved(float dx, float dy)
    {
        if (IsEngineHost) _engineHost?.CameraPointerMoved(dx, dy);
    }
    public void CameraHoverPosition(float x, float y, bool inside)
    {
        if (IsEngineHost) _engineHost?.CameraHoverPosition(x, y, inside);
    }
    public void SetViewportSelection(IReadOnlyList<ulong> sceneEntityIds)
    {
        if (IsEngineHost) _engineHost?.SetViewportSelection(sceneEntityIds);
    }
    public void CameraWheel(float delta)
    {
        if (IsEngineHost) _engineHost?.CameraWheel(delta);
    }
    public void CameraButton(int button, bool pressed)
    {
        if (IsEngineHost) _engineHost?.CameraButton(button, pressed);
    }
    public void ReleaseCameraInput()
    {
        if (IsEngineHost) _engineHost?.ReleaseCameraInput();
    }
    public void CameraKey(Avalonia.Input.Key key, bool down)
    {
        if (IsEngineHost) _engineHost?.CameraKey(key, down);
    }
    public bool TryGetEditorCameraState(out EditorBridgeApi.EditorCameraState state)
    {
        state = default;
        return _engineHost is not null && _engineHost.TryGetEditorCameraState(out state);
    }

    public bool SetEditorCameraState(EditorBridgeApi.EditorCameraState state)
        => _engineHost is not null && _engineHost.SetEditorCameraState(state);
    public void SetCameraModifiers(bool alt, bool shift)
    {
        if (IsEngineHost) _engineHost?.SetCameraModifiers(alt, shift);
    }
    public void ViewportTick(float dt) => LegacyOnly(ops => ops.ViewportTick(dt));
    public void SetViewportCameraPosition(float x, float y, float z) => LegacyOnly(ops => ops.SetViewportCameraPosition(x, y, z));
    public (float x, float y, float z) GetViewportCameraPosition() => LegacyOnly(ops => ops.GetViewportCameraPosition());
    public void SetViewportCameraProjection(int type) => LegacyOnly(ops => ops.SetViewportCameraProjection(type));
    public void SetViewportCameraZoom(float zoom) => LegacyOnly(ops => ops.SetViewportCameraZoom(zoom));
    public void ViewportMouseMove(float x, float y) => LegacyOnly(ops => ops.ViewportMouseMove(x, y));
    public void ViewportMouseButton(int button, bool pressed) => LegacyOnly(ops => ops.ViewportMouseButton(button, pressed));
    public void ViewportScroll(float delta) => LegacyOnly(ops => ops.ViewportScroll(delta));
    public void ViewportKeyDown(int key) => LegacyOnly(ops => ops.ViewportKeyDown(key));
    public void ViewportKeyUp(int key) => LegacyOnly(ops => ops.ViewportKeyUp(key));
    public int ViewportPick(float ndcX, float ndcY) => LegacyOnly(ops => ops.ViewportPick(ndcX, ndcY));
    public void SetGizmoMode(int mode) => LegacyOnly(ops => ops.SetGizmoMode(mode));
    public void SetGizmoSpace(int space) => LegacyOnly(ops => ops.SetGizmoSpace(space));
    public void SetGizmoSnap(bool enabled, float value) => LegacyOnly(ops => ops.SetGizmoSnap(enabled, value));
    public int GetGizmoMode() => LegacyOnly(ops => ops.GetGizmoMode());
    public int GetGizmoSpace() => LegacyOnly(ops => ops.GetGizmoSpace());
    public bool GetGizmoSnapEnabled() => LegacyOnly(ops => ops.GetGizmoSnapEnabled());
    public float GetGizmoSnapValue() => LegacyOnly(ops => ops.GetGizmoSnapValue());
    public void SetViewportGridVisible(bool visible) => LegacyOnly(ops => ops.SetViewportGridVisible(visible));
    public bool GetViewportGridVisible() => LegacyOnly(ops => ops.GetViewportGridVisible());
    public (int width, int height, byte[]? pixels) GetViewportPixels() => LegacyOnly(ops => ops.GetViewportPixels());
    public void SetCameraExternalInput(bool enabled) => LegacyOnly(ops => ops.SetCameraExternalInput(enabled));
    public bool GetCameraExternalInput() => LegacyOnly(ops => ops.GetCameraExternalInput());

    // ── 内部 ────────────────────────────────────────────────

    private IEditorOps Ops() => _engineHost ?? (IEditorOps)_legacy!;

    private T Guarded<T>(Func<IEditorOps, T> call)
    {
        ThrowIfDisposed();
        RequireRuntimeAvailable();
        return call(Ops());
    }

    private void Guarded(Action<IEditorOps> call)
    {
        ThrowIfDisposed();
        RequireRuntimeAvailable();
        call(Ops());
    }

    /// <summary>A7-C03 三态 gate：Starting / Faulted / Stopping 明确拒绝，绝不静默继续或回退。</summary>
    private void RequireRuntimeAvailable()
    {
        if (_disposed || State == HostRuntimeState.Stopping)
            throw new HostRuntimeUnavailableException("host runtime is unavailable");
        if (State == HostRuntimeState.Faulted)
            throw new HostRuntimeUnavailableException(
                $"host runtime is faulted ({HostOperationException.StatusText(LastRuntimeFailure?.Status ?? 0)})");
        if (State != HostRuntimeState.Ready)
            throw new HostRuntimeNotReadyException(
                $"host runtime is not ready (state={State}); open a project first");
    }

    private T LegacyOnly<T>(Func<LegacySessionChannel, T> call)
    {
        ThrowIfDisposed();
        if (_legacy is null)
            throw new HostCapabilityNotAvailableException(
                "Viewport/Gizmo/Picking is out of A7 scope and has no EngineHost equivalent");
        return call(_legacy);
    }

    private void LegacyOnly(Action<LegacySessionChannel> call)
    {
        ThrowIfDisposed();
        if (_legacy is null)
            throw new HostCapabilityNotAvailableException(
                "Viewport/Gizmo/Picking is out of A7 scope and has no EngineHost equivalent");
        call(_legacy);
    }

    private void ThrowIfDisposed()
    {
        if (_disposed)
            throw new ObjectDisposedException(nameof(EditorHostService));
    }

    internal void RaiseNativeEvent(int eventType, string payload)
        => NativeEvent?.Invoke(eventType, payload);

    internal void RaiseFrameAdvanced()
        => FrameAdvanced?.Invoke();

    internal void RaisePendingEditCompleted(bool executed, string diagnostic)
        => PendingEditCompleted?.Invoke(executed, diagnostic);

    /// <summary>A2/F2-05：pump 侧 typed failure → 置 Faulted（停泵已由 channel 完成）→ 通知 UI 一次。</summary>
    internal void RaiseRuntimeFault(HostOperationException failure)
    {
        if (State == HostRuntimeState.Faulted) return;
        LastRuntimeFailure = failure;
        State = HostRuntimeState.Faulted;
        // runtime 已死（emergency teardown 已销毁 project session）：project 不再算打开。
        IsOpen = false;
        RuntimeFaulted?.Invoke(failure);
    }
}

/// <summary>
/// A7-2 production channel：唯一 native owner 为 EngineHost。
/// 本类型内不出现任何 legacy <c>EditorSession_*</c> 调用（G2-03 结构保证）。
/// </summary>
internal sealed class EngineHostChannel : IEditorOps, IDisposable
{
    private const int FetchStringCapacity = 4096;
    private static readonly TimeSpan PumpInterval = TimeSpan.FromMilliseconds(33);

    private IntPtr _host = IntPtr.Zero;
    private EditorBridgeApi.EngineHostEventCallback? _pinnedCallback;
    /// <summary>Slice E：presentation fetch 的复用缓冲（按最大容量分配一次）。</summary>
    private byte[]? _frameBuffer;
    internal byte[]? FrameFetchBuffer => _frameBuffer;
    private byte[]? _depthBuffer;
    private int _depthBufferAllocations;
    private DispatcherTimer? _pump;
    private Stopwatch _clock = new();
    private double _lastPumpSeconds;
    private long _pumpInvocations;
    private long _pumpFailures;
    private double _lastPumpDeltaSeconds;

    // P4-B C4: production camera input state
    private readonly object _cameraInputLock = new();
    private float _camDx, _camDy, _camWheel;
    private bool _camRight, _camMiddle, _camLeft, _camAlt, _camShift;
    private bool _camW, _camS, _camA, _camD, _camE, _camQ;
    private bool _camUp, _camDown, _camLeftKey, _camRightKey;
    private float _hoverX, _hoverY;
    private bool _hoverInside;
    private ulong[] _selectionSceneIds = Array.Empty<ulong>();

    // T-6-B B4：50 ms 引擎日志 poll timer（与 runtime pump 完全隔离）
    private DispatcherTimer? _logTimer;
    private ulong _logCursor;
    private bool _logActive;
    private readonly object _logLock = new();
    private bool _pumpActive;
    private readonly OpenAttemptTracker _openAttempts = new(1);
    private int _droppedLateEvents;
    private int _acceptedEvents;
    private int _suppressEvents;
    private long _pendingEditId = -1;
    private (int accepted, int executed, int failed) _pendingCounts;
    private bool _lastEditExecutedWithContextCurrent;
    private bool _disposed;
    private bool _runtimeFaultReported;

    /// <summary>
    /// Slice E：frame fetch 缓冲区的**分配次数**。
    /// 缓冲按最大容量分配**一次**并逐帧复用；这个计数是"复用"的直接证据
    /// （跨不同帧尺寸仍然是 1）。
    /// </summary>
    internal int FrameBufferAllocations => _frameBufferAllocations;
    private int _frameBufferAllocations;

    public bool IsCreated => _host != IntPtr.Zero;

    /// <summary>VP8-D：engine host 句柄（只读诊断），未创建时为 <see cref="IntPtr.Zero"/>。</summary>
    internal IntPtr Handle => _host;

    /// <summary>VP8-D：open/close 周期数（每次 Begin 一个新代次即 +1）。</summary>
    internal int OpenCycleCount => (int)(_openAttempts.ActiveGeneration - 1);

    public void SetProductionUseRenderGraph(bool enabled) {
        if (_host != IntPtr.Zero)
            EditorBridgeApi.EngineHost_SetProductionUseRenderGraph(_host, enabled ? 1 : 0);
    }
    public bool ProductionUseRenderGraph =>
        _host != IntPtr.Zero && EditorBridgeApi.EngineHost_GetProductionUseRenderGraph(_host) != 0;
    public long Generation => _openAttempts.ActiveGeneration;
    public long PumpInvocations => Interlocked.Read(ref _pumpInvocations);

    // T-6-B B4：引擎日志 poll 事件（UI 线程触发）
    public event Action<IReadOnlyList<EditorBridgeApi.EngineLogRecordV1>, EditorBridgeApi.EngineLogPollStatsV1>? EngineLogsPolled;
    public ulong LogCursor => _logCursor;
    public long PumpFailures => Interlocked.Read(ref _pumpFailures);
    public double LastPumpDeltaSeconds => _lastPumpDeltaSeconds;
    public int DroppedLateEventCount => Volatile.Read(ref _droppedLateEvents);
    public int AcceptedEventCount => Volatile.Read(ref _acceptedEvents);
    public OpenProjectOutcome? LastOpenOutcome { get; private set; }
    internal void ClearLastOpenOutcome() => LastOpenOutcome = null;
    internal int AbortedPendingEventCount => _openAttempts.AbortedPendingEventCount;
    internal int UnexpectedProjectLoadedCount => _openAttempts.UnexpectedProjectLoadedCount;
    internal int DuplicateProjectLoadedCount => _openAttempts.DuplicateProjectLoadedCount;
    public (int accepted, int executed, int failed) PendingEditCounts => _pendingCounts;
    public bool LastPendingEditExecutedWithContextCurrent => _lastEditExecutedWithContextCurrent;

    /// <summary>
    /// ABI lockstep 闸（v1.5）：native 报告的版本必须与 managed 期望**完全一致**。
    ///
    /// 抽成独立方法（而不是内联在 <see cref="Create"/> 里）是为了让
    /// "v1.4 native + v1.5 managed" 这条混搭路径**可执行地被断言** ——
    /// gate 直接用 v1.4 的版本号调用它，并要求它抛出。
    /// 它**不是**测试专用的旁路：<see cref="Create"/> 走的是同一个方法。
    /// </summary>
    internal static void VerifyEngineHostAbiVersion(int reportedVersion)
    {
        if (reportedVersion == EditorBridgeApi.EngineHostExpectedVersion) return;
        throw new HostOperationException("bootstrap",
            EditorBridgeApi.EngineHostStatusInitFailed,
            EditorBridgeApi.EngineHostStageBootstrap,
            $"EngineHost ABI version mismatch: got 0x{reportedVersion:X8}, expected 0x{EditorBridgeApi.EngineHostExpectedVersion:X8}");
    }

    public void Create()
    {
        if (_host != IntPtr.Zero) return;
        if (EditorBridgeApi.EditorBridge_RegisterMainThread() != 1)
            throw new HostOperationException("bootstrap",
                EditorBridgeApi.EngineHostStatusWrongThread,
                EditorBridgeApi.EngineHostStagePlatform,
                "EditorBridge main-thread registration failed");
        int version = EditorBridgeApi.EngineHost_GetApiVersion();
        VerifyEngineHostAbiVersion(version);
        var result = default(EditorBridgeApi.RuntimeResult);
        var host = EditorBridgeApi.EngineHost_Create(ref result);
        if (host == IntPtr.Zero)
        {
            // F2-05：句柄已被 native 删除（无半初始化），因此 diagnostic 文本无法回读；
            // 结构化信息（status/stage）必须原样上抛，不能退化成反射派发异常。
            throw new HostOperationException("bootstrap", result.Status, result.Stage,
                "EngineHost_Create returned null (native diagnostic text is unavailable: "
                + "the failed host was destroyed, no half-initialized handle exists)");
        }
        try
        {
            _pinnedCallback = OnNativeEvent;
            if (EditorBridgeApi.EngineHost_SetEventCallback(host, _pinnedCallback, IntPtr.Zero) != 0)
                throw new HostOperationException("bootstrap",
                    EditorBridgeApi.EngineHostStatusInitFailed,
                    EditorBridgeApi.EngineHostStageBootstrap,
                    "EngineHost_SetEventCallback failed");
            _host = host;
            StartLogPoll();
        }
        catch
        {
            _pinnedCallback = null;
            EditorBridgeApi.EngineHost_Destroy(host);
            throw;
        }
    }

    /// <summary>project 打开后启动唯一 pump（A7-C03），并重新允许事件 marshal。</summary>
    public void BeginRuntime()
    {
        Interlocked.Exchange(ref _suppressEvents, 0);
        // 幂等：已有运行中的 pump 时不得重置时钟（否则会把正在运行的泵重新锚定）。
        if (_pump is not null) return;

        // 时钟从 runtime 启动时刻起算：首帧只包含启动后的间隔，不含启动前的墙钟时间。
        _clock.Restart();
        _lastPumpSeconds = 0.0;
        _lastPumpDeltaSeconds = 0.0;
        _pumpActive = true;
        // 每个 timer 只允许驱动自己：Close/Reopen 之后残留的旧 tick 不得泵新 runtime。
        var timer = new DispatcherTimer(DispatcherPriority.Normal) { Interval = PumpInterval };
        timer.Tick += (_, _) =>
        {
            if (ReferenceEquals(_pump, timer)) PumpOnce();
        };
        _pump = timer;
        _pump.Start();
    }

    /// <summary>
    /// **唯一** runtime 驱动：service 持有的定时器每帧调用一次。
    /// UI 不得再持有自己的 pump 定时器（那会造成双倍 tick / 双倍模拟速度）。
    /// </summary>
    private void PumpOnce()
    {
        // StopProject / CloseProject 之后可能还有已排队的 tick：不得在 teardown 后再 pump。
        if (!_pumpActive || _host == IntPtr.Zero) return;

        var elapsed = _clock.Elapsed.TotalSeconds;
        var dt = EditorHostService.ClampPumpDeltaSeconds(elapsed - _lastPumpSeconds);
        _lastPumpSeconds = elapsed;
        _lastPumpDeltaSeconds = dt;
        Interlocked.Increment(ref _pumpInvocations);

        var cameraInput = BuildCameraInput();
        var ciResult = default(EditorBridgeApi.RuntimeResult);
        EditorBridgeApi.EngineHost_Dispatch(_host, EditorBridgeApi.EngineHostOpSetCameraInput,
            2, 0, null, null, null, cameraInput, ref ciResult);

        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_PumpOneFrame(_host, (float)dt, ref result);
        // pending edit 在本帧已排空；此处只做非阻塞取回，不在 UI 线程等待 completion。
        ResolvePendingEdit();
        // A2/F2-05：pump 的 typed failure 过去被完全忽略（继续 tick 一个已 fault 的 host）。
        // 现在必须停泵 + 转 Faulted + 上报一次，禁止静默继续。
        if (code != 0 || !IsFrameOk(result.Status))
        {
            // 失败的调用也计入 PumpInvocations，但不计入 native frames；由 PumpFailures 显式区分。
            Interlocked.Increment(ref _pumpFailures);
            RaiseRuntimeFault(new HostOperationException("pump frame", result.Status, result.Stage,
                ReadDiagnostic()));
            return;   // 失败的帧不得作为新帧发布给 UI
        }

        // 单一 pump 已产生新帧：UI 只负责消费/呈现，绝不在 handler 里再次 pump。
        FrameAdvancedHook?.Invoke();
    }

    private static bool IsFrameOk(int status)
        => status == EditorBridgeApi.EngineHostStatusSuccess
        || status == EditorBridgeApi.EngineHostStatusSkippedNotPlaying;

    /// <summary>幂等的 fault 上报：停泵 → 置 Faulted → 通知 UI（只通知第一次）。</summary>
    private void RaiseRuntimeFault(HostOperationException failure)
    {
        if (_runtimeFaultReported) return;
        _runtimeFaultReported = true;
        StopPump();
        RuntimeFaultedHook?.Invoke(failure);
    }

    internal Action<HostOperationException>? RuntimeFaultedHook;

    private void ResolvePendingEdit()
    {
        if (_pendingEditId < 0) return;
        var result = default(EditorBridgeApi.RuntimeResult);
        int state = EditorBridgeApi.EngineHost_PollPendingEdit(_host, _pendingEditId, ref result);
        if (state == 1) return;                 // 仍在队列中：不阻塞 UI 线程
        _pendingEditId = -1;
        ReadPendingEditProof();
        if (state < 0)
        {
            RaisePendingEditCompletedSafe(false, "pending edit id is unknown to the host");
            return;
        }
        bool executed = result.Status == EditorBridgeApi.EngineHostStatusSuccess;
        RaisePendingEditCompletedSafe(executed, executed ? string.Empty : ReadDiagnostic());
    }

    private void ReadPendingEditProof()
    {
        if (EditorBridgeApi.EngineHost_GetPendingEditProofState(
                _host, out int accepted, out int executed, out int failed,
                out int contextCurrent, out ulong _) != 0) return;
        _pendingCounts = (accepted, executed, failed);
        _lastEditExecutedWithContextCurrent = contextCurrent == 1;
    }

    /// <summary>Stage A/A1 evidence：只读最近一帧的 typed result；未 bootstrap 时为 null。</summary>
    public HostFrameProof? ReadLastFrameProof()
    {
        if (_host == IntPtr.Zero) return null;
        var result = default(EditorBridgeApi.RuntimeResult);
        if (EditorBridgeApi.EngineHost_GetLastFrameResult(_host, ref result) != 0) return null;
        return new HostFrameProof(result.OperationId, result.FrameId, result.Status,
            result.Stage, result.RawDtSeconds, result.EffectiveDtSeconds);
    }

    /// <summary>Stage A/A1 evidence：只读 native 累计帧数 / tick 次数。</summary>
    public (ulong frames, ulong ticks) ReadRuntimeCounts()
    {
        var proof = ReadRuntimeProof();
        return proof.HasValue ? (proof.Value.Frames, proof.Value.Ticks) : (0, 0);
    }

    /// <summary>
    /// VP8-D：presentation target 的**真实身份与就绪度**，全部来自既有的
    /// <c>EngineHost_GetRuntimeProofState</c> 导出（**没有**新增 ABI op）。
    ///
    /// <c>FboId</c> 是当前 presentation FBO 的 GL name：surface 一旦被重建
    /// （resize / recreate），这个名字就换一个。gate 用它把"帧在推进"和
    /// "surface 真的换过且仍然可用"分开 —— 只看 frame id 无法区分两者。
    /// </summary>
    /// <summary>
    /// VP8-D：presentation target 的**真实身份与就绪度**，全部来自既有的
    /// <c>EngineHost_GetRuntimeProofState</c> 导出（**没有**新增 ABI op）。
    ///
    /// <c>FboId</c> 是当前 presentation FBO 的 GL name：surface 一旦被重建
    /// （resize / recreate），这个名字就换一个。gate 用它把"帧在推进"和
    /// "surface 真的换过且仍然可用"分开 —— 只看 frame id 无法区分两者。
    /// </summary>
    public RuntimeProof? ReadRuntimeProof()
    {
        if (_host == IntPtr.Zero) return null;
        int code = EditorBridgeApi.EngineHost_GetRuntimeProofState(_host,
            out _, out int fboReady, out _, out int readback,
            out uint fboId, out uint fboWidth, out uint fboHeight,
            out ulong frames, out ulong ticks);
        if (code != 0) return null;
        return new RuntimeProof(frames, ticks, fboId, fboWidth, fboHeight,
                                fboReady == 1, readback == 1);
    }

    private void RaisePendingEditCompletedSafe(bool executed, string diagnostic)
        => PendingEditCompletedHook?.Invoke(executed, diagnostic);

    internal Action<bool, string>? PendingEditCompletedHook;
    internal Action? FrameAdvancedHook;

    // ── native event → UI thread marshal + managed generation guard ──

    private void OnNativeEvent(int eventType, ulong nativeGeneration, string payload, IntPtr userData)
    {
        string text = payload ?? string.Empty;
        // T-6-A/D-5：归属在回调到达时判定；候选代次事件先暂存，
        // 由 OpenProject 的 Commit/Abort 定案后再放行或丢弃。
        var admission = _openAttempts.Admit(eventType, text);
        if (admission.IsQueued) return;
        MarshalEvent(admission.Generation, eventType, text);
    }

    /// <summary>
    /// A7-C04：native runtime thread → UI thread marshal，并在 UI 侧校验 managed generation。
    /// generation 捕获/携带/校验全部限定在 managed seam，不依赖 native <c>m_Generation</c>。
    /// </summary>
    internal void MarshalEvent(long capturedGeneration, int eventType, string text)
    {
        // teardown 期间 native 仍会 emit；这些事件对编辑器 UI 没有意义，
        // 且到达时 runtime 已不可用，必须在 marshal 之前拦掉。
        if (Volatile.Read(ref _suppressEvents) != 0) return;
        Dispatcher.UIThread.Post(() =>
        {
            if (capturedGeneration != _openAttempts.ActiveGeneration)
            {
                Interlocked.Increment(ref _droppedLateEvents);
                return;
            }
            if (_disposed) return;
            Interlocked.Increment(ref _acceptedEvents);
            RaiseEvent(eventType, text);
        });
    }

    private void BeginTeardown()
    {
        Interlocked.Exchange(ref _suppressEvents, 1);
        var teardown = _openAttempts.BeginTeardown();
        if (teardown.DroppedPending > 0)
            Interlocked.Add(ref _droppedLateEvents, teardown.DroppedPending);
    }

    private void RaiseEvent(int eventType, string payload)
        => NativeEventHook?.Invoke(eventType, payload);

    internal Action<int, string>? NativeEventHook;

    public void CloseProject(bool faulted = false)
    {
        BeginTeardown();
        StopPump();
        _pendingEditId = -1;
        if (_host == IntPtr.Zero) return;
        // A2/F2-05：runtime 已因 emergency teardown 自毁时，不再向 native 提交 CloseProject
        // （它只会拿到 InvalidState，却仍是一次对已拆解 host 的调用）。
        if (faulted) return;
        var result = default(EditorBridgeApi.RuntimeResult);
        EditorBridgeApi.EngineHost_CloseProject(_host, ref result);
        ReadPendingEditProof();
    }

    private void StopPump()
    {
        _pumpActive = false;
        if (_pump is null) return;
        _pump.Stop();
        _pump = null;
        _clock = new Stopwatch();
        _lastPumpSeconds = 0.0;
    }

    // T-6-B B4：50 ms 引擎日志 poll（与 runtime pump 完全隔离）
    public void StartLogPoll()
    {
        lock (_logLock)
        {
            if (_logTimer is not null) return;
            _logCursor = 0;
            _logActive = true;
            var timer = new DispatcherTimer(DispatcherPriority.Normal)
            {
                Interval = TimeSpan.FromMilliseconds(50),
            };
            timer.Tick += (_, _) => PollEngineLogsOnce();
            _logTimer = timer;
            timer.Start();
        }
    }

    public void StopLogPoll()
    {
        lock (_logLock)
        {
            _logActive = false;
            if (_logTimer is null) return;
            _logTimer.Stop();
            _logTimer = null;
        }
    }

    private void PollEngineLogsOnce()
    {
        if (!_logActive || _host == IntPtr.Zero) return;
        try
        {
            var stats = default(EditorBridgeApi.EngineLogPollStatsV1);
            var result = default(EditorBridgeApi.RuntimeResult);
            var buffer = new byte[EditorBridgeApi.EngineLogPollBufferBytes];
            int count = EditorBridgeApi.EngineHost_PollEngineLogs(
                _host, _logCursor, buffer, buffer.Length, ref stats, ref result);
            if (count < 0) return;
            if (count == 0)
            {
                _logCursor = stats.NextSequence == 0 ? _logCursor : stats.NextSequence;
                return;
            }

            var records = new EditorBridgeApi.EngineLogRecordV1[count];
            int recSize = EditorBridgeApi.EngineLogRecordBytes;
            for (int i = 0; i < count; i++)
            {
                int off = i * recSize;
                // 手动反序列化（Pack=8，自然对齐，与 Marshal.PtrToStructure 一致）
                records[i] = MarshalPtrToRecord(buffer, off);
            }
            _logCursor = stats.NextSequence;
            EngineLogsPolled?.Invoke(records, stats);
        }
        catch
        {
            // poll 失败不破坏 UI；下次 tick 重试
        }
    }

    private static EditorBridgeApi.EngineLogRecordV1 MarshalPtrToRecord(byte[] buffer, int offset)
    {
        // 使用 Marshal 从非托管内存块反序列化，保证与 P/Invoke 布局一致
        var handle = GCHandle.Alloc(buffer, GCHandleType.Pinned);
        try
        {
            IntPtr ptr = handle.AddrOfPinnedObject() + offset;
            return Marshal.PtrToStructure<EditorBridgeApi.EngineLogRecordV1>(ptr);
        }
        finally
        {
            handle.Free();
        }
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        BeginTeardown();
        StopPump();
        StopLogPoll();
        if (_host == IntPtr.Zero) return;
        var host = _host;
        EditorBridgeApi.EngineHost_SetEventCallback(host, null, IntPtr.Zero);
        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_Shutdown(host, ref result);
        bool shutdownComplete = code == 0
            && result.Status == EditorBridgeApi.EngineHostStatusShutdownComplete;
        // 委托必须在 Shutdown 完成之后才释放，避免 late callback 打到已回收委托。
        _pinnedCallback = null;
        NativeEventHook = null;
        PendingEditCompletedHook = null;
        _host = IntPtr.Zero;
        // A6/F2-05：Shutdown 未完成（faulted 主机恒返回 ShutdownFailed，或 join 超时）时
        // **不**调用 Destroy —— 在 runtime 线程可能仍存活时 delete host 就是 late-free，
        // 实测会在进程退出阶段表现为偶发堆损坏（0xC0000374）或退出挂死。
        // 保留句柄并上报，由进程退出回收；宁可泄漏也不在不确定状态下释放。
        if (shutdownComplete)
        {
            EditorBridgeApi.EngineHost_Destroy(host);
        }
        else
        {
            RuntimeFaultedHook?.Invoke(new HostOperationException("shutdown",
                result.Status, result.Stage,
                "shutdown did not complete; the native host is intentionally not destroyed"));
        }
    }

    // ── IEditorOps：A7-1 op-dispatch seam ───────────────────

    private int Dispatch(int op, int arg0 = 0, int arg1 = 0,
                         string? strArg = null, string? strArg2 = null, string? strArg3 = null,
                         float[]? floatArg = null)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        return EditorBridgeApi.EngineHost_Dispatch(_host, op, arg0, arg1,
                                                   strArg, strArg2, strArg3, floatArg, ref result);
    }

    private string Fetch(int op, int arg0 = 0, string? strArg = null, string? strArg2 = null)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var buffer = new byte[FetchStringCapacity];
        int code = EditorBridgeApi.EngineHost_Fetch(_host, op, arg0, strArg, strArg2, null,
                                                    buffer, buffer.Length, ref result);
        if (code < 0) return string.Empty;
        int length = Array.IndexOf(buffer, (byte)0);
        if (length < 0) length = buffer.Length;
        return Encoding.UTF8.GetString(buffer, 0, length);
    }

    private string FetchLargeString(int op, string? strArg)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var buffer = new byte[65536];
        int code = EditorBridgeApi.EngineHost_Fetch(_host, op, 0, strArg, null, null,
                                                    buffer, buffer.Length, ref result);
        if (code < 0) return string.Empty;
        int length = Array.IndexOf(buffer, (byte)0);
        if (length < 0) length = buffer.Length;
        return Encoding.UTF8.GetString(buffer, 0, length);
    }

    private ulong FetchU64(int op, int arg0 = 0, string? strArg = null)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var buffer = new byte[8];
        int code = EditorBridgeApi.EngineHost_Fetch(_host, op, arg0, strArg, null, null,
                                                    buffer, buffer.Length, ref result);
        if (code < 0) throw Failure("fetch entity id", result);
        return BitConverter.ToUInt64(buffer, 0);
    }

    private string FetchLarge(int op, int arg0)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var buffer = new byte[65536];
        int code = EditorBridgeApi.EngineHost_Fetch(_host, op, arg0, null, null, null,
                                                    buffer, buffer.Length, ref result);
        if (code < 0) return string.Empty;
        int length = Array.IndexOf(buffer, (byte)0);
        if (length < 0) length = buffer.Length;
        return Encoding.UTF8.GetString(buffer, 0, length);
    }

    public bool OpenProject(string manifestPath, string scenePath)
        => OpenProjectAttempt("open project", () =>
        {
            var result = default(EditorBridgeApi.RuntimeResult);
            int code = EditorBridgeApi.EngineHost_OpenProject(_host, manifestPath, scenePath, ref result);
            return (code, result);
        });

    public bool OpenProjectRooted(string projectRoot, string manifestPath, string scenePath)
        => OpenProjectAttempt("open project (rooted)", () =>
        {
            var result = default(EditorBridgeApi.RuntimeResult);
            int code = EditorBridgeApi.EngineHost_OpenProjectRooted(
                _host, projectRoot, manifestPath, scenePath, ref result);
            return (code, result);
        });

    /// <summary>
    /// T-6-A/D-5：两阶段打开。候选代次由 Begin 建立，以 <c>EV_PROJECT_LOADED</c>
    /// 作为 native 提交证据；调用返回码只决定“是否报告失败”，不决定代次归属。
    /// </summary>
    private bool OpenProjectAttempt(string operation,
        Func<(int code, EditorBridgeApi.RuntimeResult result)> call)
    {
        LastOpenOutcome = null;
        OpenAttemptTracker.Attempt attempt;
        try
        {
            attempt = _openAttempts.Begin();
        }
        catch (InvalidOperationException ex)
        {
            var failure = new HostOperationException(operation,
                EditorBridgeApi.EngineHostStatusInvalidState,
                EditorBridgeApi.EngineHostStageOpenProject,
                "open attempt rejected: " + ex.Message);
            long generation = _openAttempts.ActiveGeneration;
            LastOpenOutcome = new OpenProjectOutcome(0, generation, generation,
                false, false, false, failure.Status, failure.Stage, failure.Diagnostic);
            throw failure;
        }

        try
        {
            var (code, result) = call();
            if (code != 0) throw Failure(operation, result);

            var resolution = _openAttempts.Resolve(attempt, callSucceeded: true);
            if (resolution.ProtocolViolated)
            {
                var failure = new HostOperationException(operation,
                    EditorBridgeApi.EngineHostStatusSessionFailed,
                    EditorBridgeApi.EngineHostStageOpenProject,
                    "protocol violation: native open succeeded without EV_PROJECT_LOADED");
                LastOpenOutcome = Outcome(attempt, resolution, callSucceeded: true, failure);
                ApplyResolution(resolution);
                throw failure;
            }

            LastOpenOutcome = Outcome(attempt, resolution, callSucceeded: true, null);
            ApplyResolution(resolution);
            return true;
        }
        catch (HostOperationException ex)
        {
            if (_openAttempts.IsActive(attempt))
            {
                var resolution = _openAttempts.Resolve(attempt, callSucceeded: false);
                LastOpenOutcome = Outcome(attempt, resolution, callSucceeded: false, ex);
                ApplyResolution(resolution);
            }
            throw;
        }
        catch
        {
            if (_openAttempts.IsActive(attempt))
            {
                var resolution = _openAttempts.Resolve(attempt, callSucceeded: false);
                LastOpenOutcome = new OpenProjectOutcome(
                    attempt.Id,
                    attempt.CandidateGeneration,
                    resolution.ActiveGeneration,
                    resolution.Committed,
                    false,
                    false,
                    EditorBridgeApi.EngineHostStatusInitFailed,
                    EditorBridgeApi.EngineHostStageOpenProject,
                    "unexpected managed failure during open");
                ApplyResolution(resolution);
            }
            throw;
        }
    }

    private static OpenProjectOutcome Outcome(
        OpenAttemptTracker.Attempt attempt,
        OpenAttemptTracker.Resolution resolution,
        bool callSucceeded,
        HostOperationException? failure)
        => new(
            attempt.Id,
            attempt.CandidateGeneration,
            resolution.ActiveGeneration,
            resolution.Committed,
            callSucceeded,
            resolution.ProtocolViolated,
            failure?.Status ?? EditorBridgeApi.EngineHostStatusSuccess,
            failure?.Stage ?? EditorBridgeApi.EngineHostStageSession,
            failure?.Diagnostic ?? string.Empty);

    private void ApplyResolution(OpenAttemptTracker.Resolution resolution)
    {
        // native 工程切换已提交：从这一刻起事件属于新工程，teardown 抑制必须解除，
        // 否则 reopen 的 EV_PROJECT_LOADED 会被 CloseProject 留下的 suppress 吞掉。
        if (resolution.Committed)
            Interlocked.Exchange(ref _suppressEvents, 0);
        if (resolution.DroppedPending > 0)
            Interlocked.Add(ref _droppedLateEvents, resolution.DroppedPending);
        foreach (var pending in resolution.PendingEvents)
            MarshalEvent(pending.Generation, pending.EventType, pending.Payload);
    }

    public bool SaveProject() => Dispatch(EditorBridgeApi.EngineHostOpSaveProject) == 0;
    public (int entities, int assets) GetCounts()
    {
        int entities = Dispatch(EditorBridgeApi.EngineHostOpGetEntityCount);
        int assets = Dispatch(EditorBridgeApi.EngineHostOpGetAssetCount);
        return (entities, assets);
    }

    public int CreateEntity(string? name) => Dispatch(EditorBridgeApi.EngineHostOpCreateEntity, strArg: name);
    public string? GetEntityName(int index) => Fetch(EditorBridgeApi.EngineHostOpGetEntityName, index);

    public (float x, float y, float z) GetEntityPosition(int index)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var buffer = new byte[12];
        int code = EditorBridgeApi.EngineHost_Fetch(_host, EditorBridgeApi.EngineHostOpGetEntityPosition,
                                                    index, null, null, null, buffer, buffer.Length, ref result);
        if (code < 0) throw Failure("get entity position", result);
        return (BitConverter.ToSingle(buffer, 0), BitConverter.ToSingle(buffer, 4), BitConverter.ToSingle(buffer, 8));
    }

    public bool SetEntityPosition(int index, float x, float y, float z)
        => Dispatch(EditorBridgeApi.EngineHostOpSetEntityPosition, index, floatArg: new[] { x, y, z }) == 0;

    public float[] GetEntityTransform(int index)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var buffer = new byte[36];
        int code = EditorBridgeApi.EngineHost_Fetch(_host, EditorBridgeApi.EngineHostOpGetEntityTransform,
                                                    index, null, null, null, buffer, buffer.Length, ref result);
        if (code < 0) throw Failure("get entity transform", result);
        var values = new float[9];
        for (int i = 0; i < 9; ++i) values[i] = BitConverter.ToSingle(buffer, i * 4);
        return values;
    }

    public float[] GetEditorViewProjection()
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var buffer = new byte[64];
        int code = EditorBridgeApi.EngineHost_Fetch(_host, EditorBridgeApi.EngineHostOpGetEditorViewProjection,
                                                    0, null, null, null, buffer, buffer.Length, ref result);
        if (code < 0) throw Failure("get editor camera", result);
        var values = new float[16];
        for (int i = 0; i < 16; ++i) values[i] = BitConverter.ToSingle(buffer, i * 4);
        return values;
    }
    public bool SetEntityTransform(int index, float[] transform9)
    {
        if (transform9 is null || transform9.Length != 9) return false;
        return Dispatch(EditorBridgeApi.EngineHostOpSetEntityTransform, index,
                        floatArg: transform9) == 0;
    }
    public ulong GetEntitySceneId(int rootIndex)
        => FetchU64(EditorBridgeApi.EngineHostOpGetEntitySceneId, rootIndex);
    public int GetTotalEntityCount()
        => Dispatch(EditorBridgeApi.EngineHostOpGetTotalEntityCount);
    public ulong GetEntityParentId(ulong entityId)
        => FetchU64(EditorBridgeApi.EngineHostOpGetEntityParentId, 0, entityId.ToString(System.Globalization.CultureInfo.InvariantCulture));
    public int GetEntityChildCount(ulong entityId)
        => Dispatch(EditorBridgeApi.EngineHostOpGetEntityChildCount,
                    strArg: entityId.ToString(System.Globalization.CultureInfo.InvariantCulture));
    public ulong GetEntityChildId(ulong entityId, int childIndex)
        => FetchU64(EditorBridgeApi.EngineHostOpGetEntityChildId, childIndex,
                    entityId.ToString(System.Globalization.CultureInfo.InvariantCulture));
    public string GetEntityNameById(ulong entityId)
        => Fetch(EditorBridgeApi.EngineHostOpGetEntityNameById, 0,
                 entityId.ToString(System.Globalization.CultureInfo.InvariantCulture));
    public float[] GetEntityTransformById(ulong entityId)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var buffer = new byte[36];
        int code = EditorBridgeApi.EngineHost_Fetch(_host, EditorBridgeApi.EngineHostOpGetEntityTransformById,
                                                    0, entityId.ToString(System.Globalization.CultureInfo.InvariantCulture),
                                                    null, null, buffer, buffer.Length, ref result);
        if (code < 0) throw Failure("get entity transform by id", result);
        var values = new float[9];
        for (int i = 0; i < 9; ++i) values[i] = BitConverter.ToSingle(buffer, i * 4);
        return values;
    }
    public bool SetEntityTransformById(ulong entityId, float[] transform9)
    {
        if (transform9 is null || transform9.Length != 9) return false;
        return Dispatch(EditorBridgeApi.EngineHostOpSetEntityTransformById,
                        strArg: entityId.ToString(System.Globalization.CultureInfo.InvariantCulture),
                        floatArg: transform9) == 0;
    }
    public bool SetEntityParent(ulong childId, ulong parentId, int mode)
        => Dispatch(EditorBridgeApi.EngineHostOpSetEntityParent,
                    strArg: $"{childId};{parentId};{mode}") == 0;
    public bool DeleteEntityById(ulong entityId)
        => Dispatch(EditorBridgeApi.EngineHostOpDeleteEntityById,
                    strArg: entityId.ToString(System.Globalization.CultureInfo.InvariantCulture)) == 0;
    public bool RenameEntityById(ulong entityId, string newName)
        => Dispatch(EditorBridgeApi.EngineHostOpRenameEntityById,
                    strArg: entityId.ToString(System.Globalization.CultureInfo.InvariantCulture),
                    strArg2: newName) == 0;
    public ulong DuplicateEntity(ulong entityId, bool includeSubtree)
    {
        if (Dispatch(EditorBridgeApi.EngineHostOpDuplicateEntity,
                arg0: includeSubtree ? 1 : 0,
                strArg: entityId.ToString(System.Globalization.CultureInfo.InvariantCulture)) != 0)
            return 0;
        return FetchU64(EditorBridgeApi.EngineHostOpGetLastDuplicatedEntityId);
    }
    public int CreatePrefabFromEntity(ulong entityId, string? assetName)
        => Dispatch(EditorBridgeApi.EngineHostOpCreatePrefabFromEntity,
                    strArg: entityId.ToString(System.Globalization.CultureInfo.InvariantCulture),
                    strArg2: assetName ?? string.Empty);
    public ulong InstantiatePrefab(int assetIndex, ulong parentEntityId)
    {
        if (Dispatch(EditorBridgeApi.EngineHostOpInstantiatePrefab, assetIndex,
                strArg: parentEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture)) != 0)
            return 0;
        return FetchU64(EditorBridgeApi.EngineHostOpGetLastInstantiatedEntityId);
    }
    public string GetPrefabInstanceJson(ulong entityId)
        => Fetch(EditorBridgeApi.EngineHostOpGetPrefabInstanceJson,
                 strArg: entityId.ToString(System.Globalization.CultureInfo.InvariantCulture))
           ?? string.Empty;


    public bool RevertPrefabOverride(ulong rootEntityId, ulong localId,
                                      string component, string field)
        => Dispatch(EditorBridgeApi.EngineHostOpRevertOverride,
                    strArg: rootEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture) + ";" +
                            localId.ToString(System.Globalization.CultureInfo.InvariantCulture) + ";" +
                            component + ";" + field) == 0;
    public bool RevertPrefabInstance(ulong rootEntityId)
        => Dispatch(EditorBridgeApi.EngineHostOpRevertOverride,
                    strArg: rootEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture) + ";*") == 0;
    public bool ApplyPrefabOverrides(ulong rootEntityId)
        => Dispatch(EditorBridgeApi.EngineHostOpApplyPrefabOverrides,
                    strArg: rootEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture)) == 0;

    public string GetPrefabReconciliationStatus(ulong rootEntityId)
        => FetchLargeString(EditorBridgeApi.EngineHostOpGetPrefabReconciliationStatus,
                            rootEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture));

    public string PreviewPrefabReconciliation(ulong rootEntityId)
        => FetchLargeString(EditorBridgeApi.EngineHostOpPreviewPrefabReconciliation,
                            rootEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture));

    public bool ApplyPrefabReconciliation(ulong rootEntityId)
        => Dispatch(EditorBridgeApi.EngineHostOpApplyPrefabReconciliation,
                    strArg: rootEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture)) == 0;

    public bool ResolvePrefabReconciliationConflict(ulong rootEntityId,
                                                    string conflictId,
                                                    string action,
                                                    string? valueJson)
        => Dispatch(EditorBridgeApi.EngineHostOpResolveReconciliationConflict,
                    strArg: rootEntityId.ToString(System.Globalization.CultureInfo.InvariantCulture) +
                            ";" + conflictId + ";" + action,
                    strArg2: valueJson) == 0;

    public bool BeginSceneEdit(string label)
        => Dispatch(EditorBridgeApi.EngineHostOpBeginSceneEdit, strArg: label) == 0;
    public bool CommitSceneEdit()
        => Dispatch(EditorBridgeApi.EngineHostOpCommitSceneEdit) == 0;
    public bool CancelSceneEdit()
        => Dispatch(EditorBridgeApi.EngineHostOpCancelSceneEdit) == 0;
    public bool UndoSceneEdit()
        => Dispatch(EditorBridgeApi.EngineHostOpUndoScene) == 0;
    public bool RedoSceneEdit()
        => Dispatch(EditorBridgeApi.EngineHostOpRedoScene) == 0;
    public bool CanUndoSceneEdit()
        => Dispatch(EditorBridgeApi.EngineHostOpCanUndoScene) == 1;
    public bool CanRedoSceneEdit()
        => Dispatch(EditorBridgeApi.EngineHostOpCanRedoScene) == 1;

    public string? GetAssetPath(int index) => Fetch(EditorBridgeApi.EngineHostOpGetAssetPath, index);
    public int GetAssetType(int index) => Dispatch(EditorBridgeApi.EngineHostOpGetAssetType, index);
        public int GetAssetStatus(int index) => Dispatch(EditorBridgeApi.EngineHostOpGetAssetStatus, index);
    public string GetMaterialJson(int assetIndex) => FetchLarge(EditorBridgeApi.EngineHostOpGetMaterialJson, assetIndex);
    public bool UpdateMaterial(int assetIndex, string fieldsJson)
        => Dispatch(EditorBridgeApi.EngineHostOpUpdateMaterial, assetIndex, strArg: fieldsJson) == 0;
    public string GetAssetDependencies(int assetIndex)
        => FetchLarge(EditorBridgeApi.EngineHostOpGetAssetDependencies, assetIndex);
    public int ReimportAsset(int assetIndex, bool discardLocalEdits)
        => Dispatch(EditorBridgeApi.EngineHostOpReimportAsset, assetIndex,
                    discardLocalEdits ? 1 : 0);
    public string GetAssetGuid(int index) => Fetch(EditorBridgeApi.EngineHostOpGetAssetGuid, index);
    public int ImportAsset(string path, int type) => Dispatch(EditorBridgeApi.EngineHostOpImportAsset, type, strArg: path);
    public bool RenameAsset(int assetIndex, string newName) => Dispatch(EditorBridgeApi.EngineHostOpRenameAsset, assetIndex, strArg: newName) == 0;
    public bool DeleteEntity(int index) => Dispatch(EditorBridgeApi.EngineHostOpDeleteEntity, index) == 0;
    public bool RenameEntity(int index, string newName) => Dispatch(EditorBridgeApi.EngineHostOpRenameEntity, index, strArg: newName) == 0;
    public string GetEntitySprite(int index) => Fetch(EditorBridgeApi.EngineHostOpGetEntitySprite, index);
    public string GetEntityScript(int index) => Fetch(EditorBridgeApi.EngineHostOpGetEntityScript, index);

    /// <summary>
    /// HRC-3 P2：原子取整帧（Fetch-only op，ABI v1.2）。
    ///
    /// 这一层**只镜像/解码** native packet：不读 FBO、不调 GL、不生成 frame id、
    /// 不缓存旧帧冒充新帧、不改 pump、不等帧完成、不引入第二条 transport。
    ///
    /// 语义：
    ///   - native 失败（code &lt; 0，含 capacity 不足）：抛异常，**保留 native 原始
    ///     status/stage/diagnostic**，并且**不返回半成品帧**；
    ///   - 没有新帧：返回 NoNewFrame，Frame 为 null，**不会**用上一次的结果顶替；
    ///   - 有新帧：按冻结 offset 解码为 <see cref="PresentationFrame"/>。
    /// </summary>
    public FrameFetchResult TryFetchPresentationFrame()
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        // Slice E：容量按**最大尺寸**分配**一次**并复用。
        // 每次 fetch 都 new 一个最大容量缓冲会在 30Hz 下产生数百 MB/s 垃圾。
        // 复用是安全的：解码只读 header 声明的前 `16 + w*h*4` 字节，
        // 且每次 fetch 前不清零（native 要么写满该范围，要么不写任何字节）。
        if (_frameBuffer is null)
        {
            _frameBuffer = new byte[EditorBridgeApi.EngineHostFramePacketBytes];
            _frameBufferAllocations++;
        }
        var buffer = _frameBuffer;

        int code = EditorBridgeApi.EngineHost_Fetch(
            _host,
            EditorBridgeApi.EngineHostOpGetPresentationFrame,
            0, null, null, null,
            buffer, buffer.Length,
            ref result);

        if (code < 0)
        {
            // 失败语义完整透传（含 capacity 不足这类"不生成部分帧"的情况）
            throw Failure("fetch presentation frame", result);
        }

        if (result.Status == EditorBridgeApi.EngineHostStatusNoNewFrame || code == 0)
        {
            // 明确"没有新帧"。绝不复用旧帧。
            return FrameFetchResult.NoNewFrame(result.Status);
        }

        if (!PresentationFrame.TryDecode(buffer, code, out var frame, out var error) || frame is null)
        {
            throw Failure($"decode presentation frame packet ({error})", result);
        }

        return FrameFetchResult.New(frame, result.Status);
    }

    /// <summary>
    /// VP4-C4: read a bounded depth region from the presentation FBO through
    /// the existing GET_PRESENTATION_FRAME fetch op (arg0 = 1). This is an
    /// additive mode, not a new op/export; it does not change the ABI surface.
    /// Region is canonical top-left pixels; destination receives row-major
    /// depth values in [0,1].
    /// </summary>
    public bool TryFetchViewportDepthRegion(int x, int y, int width, int height,
                                            float[] destination)
    {
        if (width <= 0 || height <= 0 || destination is null ||
            destination.Length < width * height)
            return false;
        if (_depthBuffer is null)
        {
            _depthBuffer = new byte[EditorBridgeApi.EngineHostFramePacketBytes];
            _depthBufferAllocations++;
        }
        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_Fetch(
            _host,
            EditorBridgeApi.EngineHostOpGetPresentationFrame,
            1,
            $"{x},{y},{width},{height}",
            null, null,
            _depthBuffer, _depthBuffer.Length,
            ref result);
        if (code < 0 ||
            result.Status != EditorBridgeApi.EngineHostStatusSuccess ||
            code < width * height * sizeof(float))
            return false;
        Buffer.BlockCopy(_depthBuffer, 0, destination, 0,
                         width * height * sizeof(float));
        return true;
    }

    // ── HRC-3 D3：pick 两段式（Dispatch(PICK) → 既有 pump → Fetch(PICK_RESULT)）──
    //
    // 只做 typed plumbing：不新增 pump、不调 GL、不缓存 latest result。
    // outstanding request 由 native 侧以 capacity=1 持有；managed 只跟踪
    // operation_id 用于配对校验。
    private ulong _pickRequestId;
    private bool _regionPickOutstanding;

    /// <summary>
    /// 提交 pick 请求。返回的 <see cref="PickRequestResult.RequestId"/> 必须
    /// 与后续 packet 的 request_id 一致。
    ///
    /// <summary>
    /// Slice E：提交 viewport 尺寸。只登记；真正生效在下一帧的
    /// current-context 窗口内、渲染之前（native 侧 last-wins）。
    /// 拒绝时返回 false 且**不**改变当前 FBO 尺寸。
    /// </summary>
    public bool SetViewportSize(int width, int height)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_Dispatch(_host,
            EditorBridgeApi.EngineHostOpSetViewportSize, 0, 0, null, null, null,
            new[] { (float)width, (float)height }, ref result);
        return code == 0 && result.Status == EditorBridgeApi.EngineHostStatusSuccess;
    }

    public bool SetViewportGridConfig(bool visible, float cellSize, float opacity)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_Dispatch(_host,
            EditorBridgeApi.EngineHostOpSetViewportGrid, 0, 0, null, null, null,
            new[] { visible ? 1.0f : 0.0f, cellSize, opacity }, ref result);
        return code == 0 && result.Status == EditorBridgeApi.EngineHostStatusSuccess;
    }

    public bool SetViewportOverlays(int mask)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_Dispatch(_host,
            EditorBridgeApi.EngineHostOpSetViewportOverlays, mask, 0, null, null,
            null, null, ref result);
        return code == 0 && result.Status == EditorBridgeApi.EngineHostStatusSuccess;
    }

    public bool TryGetEditorCameraState(out EditorBridgeApi.EditorCameraState state)
    {
        state = default;
        state.StructSize = (uint)Marshal.SizeOf<EditorBridgeApi.EditorCameraState>();
        var value = state;
        if (EditorBridgeApi.EngineHost_GetEditorCameraState(_host, ref value) != 0)
            return false;
        state = value;
        return true;
    }

    public bool SetEditorCameraState(EditorBridgeApi.EditorCameraState state)
    {
        state.StructSize = (uint)Marshal.SizeOf<EditorBridgeApi.EditorCameraState>();
        return EditorBridgeApi.EngineHost_SetEditorCameraState(_host, ref state) == 0;
    }

    public void CameraPointerMoved(float dx, float dy)
    {
        lock (_cameraInputLock) { _camDx += dx; _camDy += dy; }
    }

    public void CameraHoverPosition(float x, float y, bool inside)
    {
        lock (_cameraInputLock)
        {
            _hoverX = x;
            _hoverY = y;
            _hoverInside = inside;
        }
    }

    public void SetViewportSelection(IReadOnlyList<ulong> sceneEntityIds)
    {
        const int max = 16;
        lock (_cameraInputLock)
        {
            _selectionSceneIds = sceneEntityIds
                .Where(id => id != 0)
                .Distinct()
                .Take(max)
                .ToArray();
        }
    }

    public void CameraWheel(float delta)
    {
        lock (_cameraInputLock) { _camWheel += delta; }
    }

    public void CameraButton(int button, bool pressed)
    {
        lock (_cameraInputLock)
        {
            if (button == 1) _camRight = pressed;
            else if (button == 2) _camMiddle = pressed;
            else if (button == 0) _camLeft = pressed;
        }
    }

    public void ReleaseCameraInput()
    {
        lock (_cameraInputLock)
        {
            _camDx = _camDy = _camWheel = 0.0f;
            _camLeft = _camRight = _camMiddle = false;
            _camW = _camS = _camA = _camD = _camE = _camQ = false;
            _camUp = _camDown = _camLeftKey = _camRightKey = false;
            _camAlt = _camShift = false;
            _hoverInside = false;
        }
    }
    public void CameraKey(Avalonia.Input.Key key, bool down)
    {
        lock (_cameraInputLock)
        {
            switch (key)
            {
                case Avalonia.Input.Key.W: _camW = down; break;
                case Avalonia.Input.Key.S: _camS = down; break;
                case Avalonia.Input.Key.A: _camA = down; break;
                case Avalonia.Input.Key.D: _camD = down; break;
                case Avalonia.Input.Key.E: _camE = down; break;
                case Avalonia.Input.Key.Q: _camQ = down; break;
                case Avalonia.Input.Key.Up: _camUp = down; break;
                case Avalonia.Input.Key.Down: _camDown = down; break;
                case Avalonia.Input.Key.Left: _camLeftKey = down; break;
                case Avalonia.Input.Key.Right: _camRightKey = down; break;
            }
        }
    }

    public void SetCameraModifiers(bool alt, bool shift)
    {
        lock (_cameraInputLock) { _camAlt = alt; _camShift = shift; }
    }

    public float[] BuildCameraInput()
    {
        lock (_cameraInputLock)
        {
            var arr = new float[39];
            arr[0] = _camDx;
            arr[1] = _camDy;
            arr[2] = _camWheel;
            arr[3] = _camRight ? 1f : 0f;
            arr[4] = _camMiddle ? 1f : 0f;
            arr[5] = _camLeft ? 1f : 0f;
            arr[6] = _camAlt ? 1f : 0f;
            arr[7] = _camShift ? 1f : 0f;
            arr[8] = _camW ? 1f : 0f;
            arr[9] = _camS ? 1f : 0f;
            arr[10] = _camA ? 1f : 0f;
            arr[11] = _camD ? 1f : 0f;
            arr[12] = _camE ? 1f : 0f;
            arr[13] = _camQ ? 1f : 0f;
            arr[14] = _camUp ? 1f : 0f;
            arr[15] = _camDown ? 1f : 0f;
            arr[16] = _camLeftKey ? 1f : 0f;
            arr[17] = _camRightKey ? 1f : 0f;
            arr[18] = 0.016f;
            arr[19] = _hoverX;
            arr[20] = _hoverY;
            arr[21] = _hoverInside ? 1f : 0f;
            arr[22] = _selectionSceneIds.Length;
            for (int i = 0; i < _selectionSceneIds.Length; ++i)
                arr[23 + i] = (float)_selectionSceneIds[i];
            _camDx = 0f;
            _camDy = 0f;
            _camWheel = 0f;
            return arr;
        }
    }

    /// capacity=1：第二个请求返回 <see cref="PickRequestResult.Busy"/>，
    /// <b>绝不替换</b>已受理的 outstanding request（也不改写 _pickRequestId）。
    /// </summary>
    public PickRequestResult RequestRegionPick(float x0, float y0, float x1, float y1)
    {
        if (!float.IsFinite(x0) || !float.IsFinite(y0) ||
            !float.IsFinite(x1) || !float.IsFinite(y1))
        {
            return PickRequestResult.Rejected(EditorBridgeApi.EngineHostStatusInvalidState);
        }

        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_Dispatch(_host,
            EditorBridgeApi.EngineHostOpPick,
            EditorBridgeApi.EngineHostPickArgRegion, 0,
            null, null, null, new[] { x0, y0, x1, y1 }, ref result);

        if (result.Status == EditorBridgeApi.EngineHostStatusPickBusy)
            return PickRequestResult.Busy_(result.Status);
        if (code <= 0)
            return PickRequestResult.Rejected(result.Status);

        _pickRequestId = 0;
        _regionPickOutstanding = true;
        return PickRequestResult.Accepted_(result.OperationId, result.Status);
    }

    public RegionPickFetchResult TryFetchRegionPickResult()
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var headerBuffer = new byte[EditorBridgeApi.EngineHostRegionPickHeaderBytes];
        int code = EditorBridgeApi.EngineHost_Fetch(_host,
            EditorBridgeApi.EngineHostOpFetchViewportRegionPickResult,
            0, null, null, null, headerBuffer, headerBuffer.Length, ref result);

        if (result.Status == EditorBridgeApi.EngineHostStatusInvalidState)
            return RegionPickFetchResult.NoResult(result.Status, result.Stage);
        if (code < 0)
            throw Failure("fetch region pick header", result);
        if (result.Status != EditorBridgeApi.EngineHostStatusSuccess)
            return RegionPickFetchResult.NoResult(result.Status, result.Stage);

        if (!RegionPickResult.TryDecodeHeader(headerBuffer, headerBuffer.Length,
                                              out var header, out string error))
            throw Failure($"decode region pick header ({error})", result);

        if (header.TotalCount == 0 ||
            header.Status == EditorBridgeApi.EngineHostRegionPickOverflow)
        {
            _regionPickOutstanding = false;
            return RegionPickFetchResult.New(RegionPickResult.FromHeader(header), result.Status);
        }
        if (header.TotalCount > EditorBridgeApi.EngineHostRegionPickMaxEntities)
            throw Failure("region pick result exceeds entity safety cap", result);

        int required = EditorBridgeApi.EngineHostRegionPickHeaderBytes +
            (int)header.TotalCount * EditorBridgeApi.EngineHostRegionPickEntityBytes;
        var packet = new byte[required];
        int fetchCode = EditorBridgeApi.EngineHost_Fetch(_host,
            EditorBridgeApi.EngineHostOpFetchViewportRegionPickResult,
            0, null, null, null, packet, packet.Length, ref result);
        if (result.Status == EditorBridgeApi.EngineHostStatusInvalidState)
            return RegionPickFetchResult.NoResult(result.Status, result.Stage);
        if (fetchCode < 0)
            throw Failure("fetch region pick packet", result);
        if (result.Status != EditorBridgeApi.EngineHostStatusSuccess)
            throw Failure("region pick packet was not delivered", result);

        if (!RegionPickResult.TryDecode(packet, packet.Length,
                                        out var decoded, out error) || decoded is null)
            throw Failure($"decode region pick packet ({error})", result);

        if (decoded.FrameId != header.FrameId ||
            decoded.RequestSequence != header.RequestSequence ||
            decoded.TotalCount != header.TotalCount)
            throw Failure("region pick capacity query/delivery mismatch", result);

        _regionPickOutstanding = false;
        return RegionPickFetchResult.New(decoded, result.Status);
    }
    public PickRequestResult RequestPick(float x, float y)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        // 直接调 P/Invoke（而非私有 Dispatch 助手），因为需要读回
        // RuntimeResult.Status（区分 PICK_BUSY）与 OperationId（配对键）。
        int code = EditorBridgeApi.EngineHost_Dispatch(_host,
            EditorBridgeApi.EngineHostOpPick, 0, 0, null, null, null,
            new[] { x, y }, ref result);

        if (result.Status == EditorBridgeApi.EngineHostStatusPickBusy)
        {
            // 保持 outstanding 不变。
            return PickRequestResult.Busy_(result.Status);
        }
        if (code <= 0)
        {
            return PickRequestResult.Rejected(result.Status);
        }

        _pickRequestId = result.OperationId;
        return PickRequestResult.Accepted_(_pickRequestId, result.Status);
    }

    /// <summary>
    /// 取回 pick 结果。
    ///
    /// 语义（与 P2 同构的 fail-closed 取数）：
    ///   - native 硬失败（code &lt; 0）：抛异常，保留原始 status/stage/diagnostic；
    ///   - INVALID_STATE（stage=EDIT）：已受理但尚未产出，只观察、不消费；
    ///   - INVALID_STATE（stage=SHUTDOWN）：被 teardown 作废，<b>不产生 packet</b>；
    ///   - SUCCESS：按冻结 offset 严格解码，并校验 request_id 与 outstanding 配对。
    /// </summary>
    public PickFetchResult TryFetchPickResult()
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        // 静态容量 32B：编译期固定，不协商、不做 partial read。
        var buffer = new byte[EditorBridgeApi.EngineHostPickPacketBytes];

        int code = EditorBridgeApi.EngineHost_Fetch(_host,
            EditorBridgeApi.EngineHostOpPick,
            0, null, null, null,
            buffer, buffer.Length,
            ref result);

        // * native FetchPickResult 的返回码**不能**当成功/失败信号：
        //   - 成功时返回 0，packet 写进 outBuffer（与 FetchPresentationFrame 返回字节数不同）；
        //   - 结构化拒绝时 rejectAt 返回 -1，**同时**写入 status/stage。
        //   因此判据必须是 status。
        //
        // INVALID_STATE 有两个合法子情形，都**没有 packet**：
        //   stage=EDIT     → 已受理但尚未产出结果（只观察、不消费）
        //   stage=SHUTDOWN → 被 teardown 作废（依冻结契约不产生 packet）
        if (result.Status == EditorBridgeApi.EngineHostStatusInvalidState)
        {
            return PickFetchResult.NoResult(result.Status, result.Stage);
        }

        if (code < 0)
        {
            throw Failure("fetch pick result", result);
        }

        if (result.Status != EditorBridgeApi.EngineHostStatusSuccess)
        {
            return PickFetchResult.NoResult(result.Status, result.Stage);
        }

        if (!PickResult.TryDecode(buffer, EditorBridgeApi.EngineHostPickPacketBytes,
                                  out var pick, out var error) || pick is null)
        {
            throw Failure($"decode pick result packet ({error})", result);
        }

        // 配对校验：request_id 必须 == 我们 outstanding 的 operation_id。
        // 不匹配意味着 stale/旧 generation 的结果回流 —— fail-closed，不返回。
        if (_pickRequestId != 0 && pick.RequestId != _pickRequestId)
        {
            throw Failure(
                $"pick request_id mismatch: got {pick.RequestId}, expected {_pickRequestId}", result);
        }

        _pickRequestId = 0;   // 消费即释放；不缓存结果本身
        return PickFetchResult.New(pick, result.Status);
    }

    public bool AssignScript(int assetIndex, int entityIndex) => Dispatch(EditorBridgeApi.EngineHostOpAssignScript, assetIndex, entityIndex) == 0;
    public string ScriptRead(int assetIndex) => Fetch(EditorBridgeApi.EngineHostOpScriptRead, assetIndex);
    public bool ScriptSave(int assetIndex, string text) => Dispatch(EditorBridgeApi.EngineHostOpScriptSave, assetIndex, strArg: text) == 0;

    /// <summary>GL 依赖：返回 accepted，执行结果下一帧后由 PendingEditCompleted 给出。</summary>
    public bool AssignSprite(int assetIndex, int entityIndex)
    {
        int code = Dispatch(EditorBridgeApi.EngineHostOpAssignSprite, assetIndex, entityIndex);
        if (code <= 0) return false;
        _pendingEditId = code;
        return true;
    }

    public bool Play(int assetIndex)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_Play(_host, assetIndex, ref result);
        if (code != 0) throw Failure("play", result);
        return true;
    }

    public bool Reload()
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_Reload(_host, ref result);
        if (code != 0) throw Failure("reload", result);
        return true;
    }

    public void Stop()
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_Stop(_host, ref result);
        if (code != 0) throw Failure("stop", result);
    }

    /// <summary>
    /// 显式 pump：**仅供 gate / 诊断**逐帧取证。产品 UI 的唯一驱动是 service 定时器；
    /// UI 调用本方法就等于新增第二个 pump 源。
    /// </summary>
    public void RuntimeTick(float dt)
    {
        Interlocked.Increment(ref _pumpInvocations);
        var effectiveDt = (float)EditorHostService.ClampPumpDeltaSeconds(dt);
        _lastPumpDeltaSeconds = effectiveDt;
        var result = default(EditorBridgeApi.RuntimeResult);
        int code = EditorBridgeApi.EngineHost_PumpOneFrame(_host, effectiveDt, ref result);
        if (code != 0 || !IsFrameOk(result.Status))
            Interlocked.Increment(ref _pumpFailures);
        ResolvePendingEdit();
    }

    /// <summary>A7-0：GetRuntimeError / GetLastError 统一走 host diagnostic。</summary>
    public string GetRuntimeError() => ReadDiagnostic();
    public string GetLastError() => ReadDiagnostic();
    public string GetWarnings() => Fetch(EditorBridgeApi.EngineHostOpGetWarnings);
    public bool IsDirty() => Dispatch(EditorBridgeApi.EngineHostOpIsDirty) == 1;
    public bool AddComponent(int entityIndex, string typeName) => Dispatch(EditorBridgeApi.EngineHostOpAddComponent, entityIndex, strArg: typeName) == 0;
    public bool RemoveComponent(int entityIndex, string typeName) => Dispatch(EditorBridgeApi.EngineHostOpRemoveComponent, entityIndex, strArg: typeName) == 0;
    public int GetComponentCountById(ulong entityId)
        => Dispatch(EditorBridgeApi.EngineHostOpGetComponentCountById,
                    strArg: entityId.ToString(System.Globalization.CultureInfo.InvariantCulture));
    public string GetComponentTypeAtById(ulong entityId, int compIndex)
        => Fetch(EditorBridgeApi.EngineHostOpGetComponentTypeAtById, compIndex,
                 entityId.ToString(System.Globalization.CultureInfo.InvariantCulture)) ?? string.Empty;
    /// <summary>
    /// Reads one component property. The native fetch reports:
    /// <c>&gt; 0</c> value length, <c>0</c> success with an empty value, and
    /// <c>&lt; 0</c> a rejected read. The managed boundary keeps those cases
    /// distinct: <c>null</c> means the property could not be read (missing
    /// entity/component/property or a bridge failure), while an empty string is
    /// a real value that must not be defaulted as if the read had failed.
    /// </summary>
    public string? GetComponentPropertyById(ulong entityId, string typeName, string propName)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var buffer = new byte[512];
        int code = EditorBridgeApi.EngineHost_Fetch(_host, EditorBridgeApi.EngineHostOpGetComponentPropertyById,
            0, entityId.ToString(System.Globalization.CultureInfo.InvariantCulture), typeName, propName,
            buffer, buffer.Length, ref result);
        return ComponentPropertyBoundary.Decode(code, buffer);
    }
    public bool SetComponentPropertyById(ulong entityId, string typeName, string propName, string value)
    {
        string id = entityId.ToString(System.Globalization.CultureInfo.InvariantCulture);
        return Dispatch(EditorBridgeApi.EngineHostOpSetComponentPropertyById,
                        strArg: id + ";" + typeName + ";" + propName, strArg2: value) == 0;
    }
    public bool MoveEntitySibling(ulong entityId, int siblingIndex)
    {
        string id = entityId.ToString(System.Globalization.CultureInfo.InvariantCulture);
        return Dispatch(EditorBridgeApi.EngineHostOpMoveEntitySibling,
                        strArg: id + ";" + siblingIndex.ToString(System.Globalization.CultureInfo.InvariantCulture)) == 0;
    }
    public bool HasComponent(int entityIndex, string typeName) => Dispatch(EditorBridgeApi.EngineHostOpHasComponent, entityIndex, strArg: typeName) == 1;
    /// <summary>Index-based twin of <see cref="GetComponentPropertyById"/>.</summary>
    public string? GetComponentProperty(int entityIndex, string typeName, string propName)
    {
        var result = default(EditorBridgeApi.RuntimeResult);
        var buffer = new byte[512];
        int code = EditorBridgeApi.EngineHost_Fetch(_host, EditorBridgeApi.EngineHostOpGetComponentProperty,
                                                    entityIndex, typeName, propName, null, buffer, buffer.Length, ref result);
        return ComponentPropertyBoundary.Decode(code, buffer);
    }

    public bool SetComponentProperty(int entityIndex, string typeName, string propName, string value)
        => Dispatch(EditorBridgeApi.EngineHostOpSetComponentProperty, entityIndex,
                    strArg: typeName, strArg2: propName, strArg3: value) == 0;

    private string ReadDiagnostic()
    {
        if (_host == IntPtr.Zero) return string.Empty;
        int len = EditorBridgeApi.EngineHost_GetLastDiagnostic(_host, IntPtr.Zero, 0);
        if (len <= 0) return string.Empty;
        IntPtr ptr = Marshal.AllocHGlobal(len + 1);
        try
        {
            EditorBridgeApi.EngineHost_GetLastDiagnostic(_host, ptr, len + 1);
            return Marshal.PtrToStringUTF8(ptr) ?? string.Empty;
        }
        finally { Marshal.FreeHGlobal(ptr); }
    }

    private Exception Failure(string what, EditorBridgeApi.RuntimeResult result)
    {
        string diag = ReadDiagnostic();
        if (string.IsNullOrEmpty(diag))
            diag = $"status={result.Status} stage={result.Stage}";
        return new HostOperationException(what, result.Status, result.Stage, diag);
    }
}

/// <summary>
/// HRC-1 gate 专用 legacy channel。仅在 <see cref="HostBackend.LegacySession"/> 下构造。
/// </summary>
internal sealed class LegacySessionChannel : IEditorOps
{
    private IntPtr _session = IntPtr.Zero;
    private EditorBridgeApi.EditorEventCallback? _pinnedCallback;
    private long _generation = 1;

    public bool IsCreated => _session != IntPtr.Zero;
    public long Generation => Interlocked.Read(ref _generation);

    public void Create()
    {
        if (_session != IntPtr.Zero) return;
        if (EditorBridgeApi.EditorBridge_RegisterMainThread() != 1)
            throw new HostOperationException("bootstrap",
                EditorBridgeApi.EngineHostStatusWrongThread,
                EditorBridgeApi.EngineHostStagePlatform,
                "EditorBridge main-thread registration failed");
        int version = EditorBridgeApi.EditorBridge_GetVersion();
        if (version != EditorBridgeApi.ExpectedVersion)
            throw new HostOperationException("bootstrap",
                EditorBridgeApi.EngineHostStatusInitFailed,
                EditorBridgeApi.EngineHostStageBootstrap,
                $"EditorBridge ABI version mismatch: got 0x{version:X8}, expected 0x{EditorBridgeApi.ExpectedVersion:X8}");
        var session = EditorBridgeApi.EditorSession_Create();
        if (session == IntPtr.Zero)
            throw new HostOperationException("bootstrap",
                EditorBridgeApi.EngineHostStatusInitFailed,
                EditorBridgeApi.EngineHostStageBootstrap,
                "EditorSession_Create returned null (legacy backend)");
        try
        {
            _session = session;
            _pinnedCallback = (type, payload, _) => RaiseEvent(type, payload);
            EditorBridgeApi.EditorSession_SetEventCallback(session, _pinnedCallback, IntPtr.Zero);
        }
        catch
        {
            _session = IntPtr.Zero;
            _pinnedCallback = null;
            try { EditorBridgeApi.EditorSession_Destroy(session); } catch { }
            throw;
        }
    }

    public void DestroySession()
    {
        Interlocked.Increment(ref _generation);
        var session = _session;
        _session = IntPtr.Zero;
        _pinnedCallback = null;
        if (session == IntPtr.Zero) return;
        try { EditorBridgeApi.EditorSession_SetEventCallback(session, null, IntPtr.Zero); }
        finally { EditorBridgeApi.EditorSession_Destroy(session); }
    }

    internal Action<int, string>? NativeEventHook;
    private void RaiseEvent(int type, string payload) => NativeEventHook?.Invoke(type, payload);

    private IntPtr Require() => _session != IntPtr.Zero
        ? _session
        : throw new InvalidOperationException("native session not created");

    public bool OpenProject(string manifestPath, string scenePath) => EditorBridgeApi.EditorSession_OpenProject(Require(), manifestPath, scenePath);
    public bool OpenProjectRooted(string projectRoot, string manifestPath, string scenePath) => EditorBridgeApi.EditorSession_OpenProjectRooted(Require(), projectRoot, manifestPath, scenePath);
    public bool SaveProject() => EditorBridgeApi.EditorSession_SaveProject(Require());
    public (int entities, int assets) GetCounts() => (EditorBridgeApi.EditorSession_GetEntityCount(Require()), EditorBridgeApi.EditorSession_GetAssetCount(Require()));
    public int CreateEntity(string? name) => EditorBridgeApi.EditorSession_CreateEntity(Require(), name);

    public string? GetEntityName(int index) => ReadString(256, buf => EditorBridgeApi.EditorSession_GetEntityName(Require(), index, buf, 256), allowEmpty: true);

    public (float x, float y, float z) GetEntityPosition(int index)
    {
        var buf = Marshal.AllocHGlobal(12);
        try
        {
            if (EditorBridgeApi.EditorSession_GetEntityPosition(Require(), index, buf) != 0)
                throw new InvalidOperationException("GetEntityPosition failed");
            var f = new float[3];
            Marshal.Copy(buf, f, 0, 3);
            return (f[0], f[1], f[2]);
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    public bool SetEntityPosition(int index, float x, float y, float z)
    {
        var buf = Marshal.AllocHGlobal(12);
        try
        {
            Marshal.Copy(new[] { x, y, z }, 0, buf, 3);
            return EditorBridgeApi.EditorSession_SetEntityPosition(Require(), index, buf) == 0;
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    public float[] GetEntityTransform(int index)
    {
        var buf = Marshal.AllocHGlobal(36);
        try
        {
            if (EditorBridgeApi.EditorSession_GetEntityTransform(Require(), index, buf) != 0)
                throw new InvalidOperationException("GetEntityTransform failed");
            var values = new float[9];
            Marshal.Copy(buf, values, 0, 9);
            return values;
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    public float[] GetEditorViewProjection()
    {
        var buf = Marshal.AllocHGlobal(64);
        try
        {
            if (EditorBridgeApi.EditorSession_GetEditorViewProjection(Require(), buf) != 0)
                throw new InvalidOperationException("GetEditorViewProjection failed");
            var values = new float[16];
            Marshal.Copy(buf, values, 0, 16);
            return values;
        }
        finally { Marshal.FreeHGlobal(buf); }
    }
    public ulong GetEntitySceneId(int rootIndex) => EditorBridgeApi.EditorSession_GetEntitySceneId(Require(), rootIndex);
    public int GetTotalEntityCount() => EditorBridgeApi.EditorSession_GetTotalEntityCount(Require());
    public ulong GetEntityParentId(ulong entityId) => EditorBridgeApi.EditorSession_GetEntityParentId(Require(), entityId);
    public int GetEntityChildCount(ulong entityId) => EditorBridgeApi.EditorSession_GetEntityChildCount(Require(), entityId);
    public ulong GetEntityChildId(ulong entityId, int childIndex) => EditorBridgeApi.EditorSession_GetEntityChildId(Require(), entityId, childIndex);
    public string GetEntityNameById(ulong entityId) => ReadString(256, buf => EditorBridgeApi.EditorSession_GetEntityNameById(Require(), entityId, buf, 256), allowEmpty: true) ?? string.Empty;
    public float[] GetEntityTransformById(ulong entityId)
    {
        var buf = Marshal.AllocHGlobal(36);
        try {
            if (EditorBridgeApi.EditorSession_GetEntityTransformById(Require(), entityId, buf) != 0) throw new InvalidOperationException("GetEntityTransformById failed");
            var values = new float[9]; Marshal.Copy(buf, values, 0, 9); return values;
        } finally { Marshal.FreeHGlobal(buf); }
    }
    public bool SetEntityTransformById(ulong entityId, float[] transform9)
    {
        if (transform9 is null || transform9.Length != 9) return false;
        var buf = Marshal.AllocHGlobal(36);
        try {
            Marshal.Copy(transform9, 0, buf, 9);
            return EditorBridgeApi.EditorSession_SetEntityTransformById(Require(), entityId, buf, buf + 12, buf + 24) == 0;
        } finally { Marshal.FreeHGlobal(buf); }
    }
    public bool SetEntityParent(ulong childId, ulong parentId, int mode) => EditorBridgeApi.EditorSession_SetEntityParent(Require(), childId, parentId, mode) == 0;
    public bool DeleteEntityById(ulong entityId) => EditorBridgeApi.EditorSession_DeleteEntityById(Require(), entityId) == 0;
    public bool RenameEntityById(ulong entityId, string newName) => EditorBridgeApi.EditorSession_RenameEntityById(Require(), entityId, newName) == 0;
    public ulong DuplicateEntity(ulong entityId, bool includeSubtree)
    {
        return EditorBridgeApi.EditorSession_DuplicateEntity(Require(), entityId,
            includeSubtree ? 1 : 0, out ulong created) == 0 ? created : 0;
    }
    public int CreatePrefabFromEntity(ulong entityId, string? assetName)
        => EditorBridgeApi.EditorSession_CreatePrefabFromEntity(
            Require(), entityId, assetName);
    public ulong InstantiatePrefab(int assetIndex, ulong parentEntityId)
        => EditorBridgeApi.EditorSession_InstantiatePrefab(
            Require(), assetIndex, parentEntityId, out ulong root) == 0 ? root : 0;
    public string GetPrefabInstanceJson(ulong entityId)
        => ReadString(65536, buf => EditorBridgeApi.EditorSession_GetPrefabInstanceJson(
            Require(), entityId, buf, 65536), allowEmpty: false) ?? string.Empty;
    public bool RevertPrefabOverride(ulong rootEntityId, ulong localId,
                                      string component, string field)
        => EditorBridgeApi.EditorSession_RevertOverride(
            Require(), rootEntityId, localId, component, field) == 0;
    public bool RevertPrefabInstance(ulong rootEntityId)
        => EditorBridgeApi.EditorSession_RevertPrefabInstance(
            Require(), rootEntityId) == 0;
    public bool ApplyPrefabOverrides(ulong rootEntityId)
        => EditorBridgeApi.EditorSession_ApplyPrefabOverrides(Require(), rootEntityId) == 0;

    public string GetPrefabReconciliationStatus(ulong rootEntityId) => string.Empty;
    public string PreviewPrefabReconciliation(ulong rootEntityId) => string.Empty;
    public bool ApplyPrefabReconciliation(ulong rootEntityId) => false;
    public bool ResolvePrefabReconciliationConflict(ulong rootEntityId,
                                                    string conflictId,
                                                    string action,
                                                    string? valueJson) => false;

    public bool SetEntityTransform(int index, float[] transform9)
    {
        if (transform9 is null || transform9.Length != 9) return false;
        var buf = Marshal.AllocHGlobal(36);
        try
        {
            Marshal.Copy(transform9, 0, buf, 9);
            return EditorBridgeApi.EditorSession_SetEntityTransform(
                       Require(), index, buf, buf + 12, buf + 24) == 0;
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    public bool BeginSceneEdit(string label) =>
        EditorBridgeApi.EditorSession_BeginSceneEdit(Require(), label) == 0;
    public bool CommitSceneEdit() =>
        EditorBridgeApi.EditorSession_CommitSceneEdit(Require()) == 0;
    public bool CancelSceneEdit() =>
        EditorBridgeApi.EditorSession_CancelSceneEdit(Require()) == 0;
    public bool UndoSceneEdit() =>
        EditorBridgeApi.EditorSession_UndoSceneEdit(Require()) == 0;
    public bool RedoSceneEdit() =>
        EditorBridgeApi.EditorSession_RedoSceneEdit(Require()) == 0;
    public bool CanUndoSceneEdit() =>
        EditorBridgeApi.EditorSession_CanUndoSceneEdit(Require()) == 1;
    public bool CanRedoSceneEdit() =>
        EditorBridgeApi.EditorSession_CanRedoSceneEdit(Require()) == 1;

    public string? GetAssetPath(int index) => ReadString(512, buf => EditorBridgeApi.EditorSession_GetAssetPath(Require(), index, buf, 512), allowEmpty: true);
    public int GetAssetType(int index) => EditorBridgeApi.EditorSession_GetAssetType(Require(), index);
        public int GetAssetStatus(int index) => EditorBridgeApi.EditorSession_GetAssetStatus(Require(), index);
        public string GetMaterialJson(int assetIndex) =>
            ReadString(65536, buf => EditorBridgeApi.EditorSession_GetMaterialJson(Require(), assetIndex, buf, 65536), allowEmpty: false) ?? string.Empty;
        public bool UpdateMaterial(int assetIndex, string fieldsJson) =>
            EditorBridgeApi.EditorSession_UpdateMaterial(Require(), assetIndex, fieldsJson) == 0;
        public string GetAssetDependencies(int assetIndex) =>
            ReadString(65536, buf => EditorBridgeApi.EditorSession_GetAssetDependencies(Require(), assetIndex, buf, 65536), allowEmpty: false) ?? string.Empty;
        public int ReimportAsset(int assetIndex, bool discardLocalEdits) =>
            EditorBridgeApi.EditorSession_ReimportAsset(Require(), assetIndex, discardLocalEdits ? 1 : 0);

    public string GetAssetGuid(int index) => ReadString(64, buf => EditorBridgeApi.EditorSession_GetAssetGuid(Require(), index, buf, 64), allowEmpty: false) ?? string.Empty;

    public int ImportAsset(string path, int type) => EditorBridgeApi.EditorSession_ImportAsset(Require(), path, type);
    public bool RenameAsset(int assetIndex, string newName) => EditorBridgeApi.EditorSession_RenameAsset(Require(), assetIndex, newName) == 0;
    public bool DeleteEntity(int index) => EditorBridgeApi.EditorSession_DeleteEntity(Require(), index) == 0;
    public bool RenameEntity(int index, string newName) => EditorBridgeApi.EditorSession_RenameEntity(Require(), index, newName) == 0;
    public string GetEntitySprite(int index) => ReadString(512, buf => EditorBridgeApi.EditorSession_GetEntitySprite(Require(), index, buf, 512), allowEmpty: false) ?? string.Empty;
    public bool AssignSprite(int assetIndex, int entityIndex) => EditorBridgeApi.EditorSession_AssignSprite(Require(), assetIndex, entityIndex) == 0;
    public string GetEntityScript(int index) => ReadString(512, buf => EditorBridgeApi.EditorSession_GetEntityScript(Require(), index, buf, 512), allowEmpty: false) ?? string.Empty;

    public bool AssignScript(int assetIndex, int entityIndex) => EditorBridgeApi.EditorSession_AssignScript(Require(), assetIndex, entityIndex) == 0;

    public string ScriptRead(int assetIndex)
    {
        var probe = Marshal.AllocHGlobal(8);
        int size;
        try { size = EditorBridgeApi.EditorSession_ScriptRead(Require(), assetIndex, probe, 8); }
        finally { Marshal.FreeHGlobal(probe); }
        if (size <= 0) return string.Empty;
        var buf = Marshal.AllocHGlobal(size + 1);
        try
        {
            if (EditorBridgeApi.EditorSession_ScriptRead(Require(), assetIndex, buf, size + 1) < 0) return string.Empty;
            return Marshal.PtrToStringUTF8(buf) ?? string.Empty;
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    public bool ScriptSave(int assetIndex, string text) => EditorBridgeApi.EditorSession_ScriptSave(Require(), assetIndex, text) == 0;
    public bool Play(int assetIndex) => EditorBridgeApi.EditorSession_Play(Require(), assetIndex) != 0;
    public bool Reload() => EditorBridgeApi.EditorSession_Reload(Require()) != 0;
    public void Stop() => EditorBridgeApi.EditorSession_Stop(Require());
    public void RuntimeTick(float dt) => EditorBridgeApi.EditorSession_RuntimeTick(Require(), dt);
    public string GetRuntimeError() => ReadString(512, buf => EditorBridgeApi.EditorSession_GetRuntimeError(Require(), buf, 512), allowEmpty: false) ?? string.Empty;

    public int RuntimePersistInt(string key, int defaultVal)
        => _session == IntPtr.Zero ? defaultVal : EditorBridgeApi.EditorSession_RuntimePersistInt(_session, key, defaultVal);

    public bool IsDirty() => EditorBridgeApi.EditorSession_IsDirty(Require()) != 0;

    public string GetLastError() => _session == IntPtr.Zero
        ? "(no session)"
        : (ReadString(512, buf => EditorBridgeApi.EditorSession_GetLastError(Require(), buf, 512), allowEmpty: false) ?? string.Empty);

    public string GetWarnings() => _session == IntPtr.Zero
        ? string.Empty
        : (ReadString(4096, buf => EditorBridgeApi.EditorSession_GetWarnings(Require(), buf, 4096), allowEmpty: false) ?? string.Empty);

    public bool AddComponent(int entityIndex, string typeName) => EditorBridgeApi.EditorSession_AddComponent(Require(), entityIndex, typeName) == 0;
    public bool RemoveComponent(int entityIndex, string typeName) => EditorBridgeApi.EditorSession_RemoveComponent(Require(), entityIndex, typeName) == 0;
    public int GetComponentCountById(ulong entityId) => -1;
    public string GetComponentTypeAtById(ulong entityId, int compIndex) => string.Empty;
    public string? GetComponentPropertyById(ulong entityId, string typeName, string propName) => null;
    public bool SetComponentPropertyById(ulong entityId, string typeName, string propName, string value) => false;
    public bool MoveEntitySibling(ulong entityId, int siblingIndex) => false;    public bool HasComponent(int entityIndex, string typeName) => _session != IntPtr.Zero && EditorBridgeApi.EditorSession_HasComponent(_session, entityIndex, typeName) == 1;

    public string? GetComponentProperty(int entityIndex, string typeName, string propName)
    {
        var probe = Marshal.AllocHGlobal(8);
        int len;
        try { len = EditorBridgeApi.EditorSession_GetComponentProperty(Require(), entityIndex, typeName, propName, probe, 8); }
        finally { Marshal.FreeHGlobal(probe); }
        if (len < 0) return null;
        var buf = Marshal.AllocHGlobal(len + 1);
        try
        {
            if (EditorBridgeApi.EditorSession_GetComponentProperty(Require(), entityIndex, typeName, propName, buf, len + 1) < 0)
                return null;
            return Marshal.PtrToStringUTF8(buf) ?? string.Empty;
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    public bool SetComponentProperty(int entityIndex, string typeName, string propName, string value)
        => EditorBridgeApi.EditorSession_SetComponentProperty(Require(), entityIndex, typeName, propName, value) == 0;

    // ── Viewport / Gizmo（A7 范围外，仅 legacy）─────────────

    public uint GetViewportTextureHandle() => _session == IntPtr.Zero ? 0u : EditorBridgeApi.EditorSession_GetViewportTextureHandle(_session);
    public (int width, int height) GetViewportSize() { EditorBridgeApi.EditorSession_GetViewportSize(Require(), out int w, out int h); return (w, h); }
    public void SetViewportSize(int width, int height) => EditorBridgeApi.EditorSession_SetViewportSize(Require(), width, height);
    public void ViewportTick(float dt) => EditorBridgeApi.EditorSession_ViewportTick(Require(), dt);
    public bool TryGetEditorCameraState(out EditorBridgeApi.EditorCameraState state)
    {
        state = default;
        return false;
    }

    public bool SetEditorCameraState(EditorBridgeApi.EditorCameraState state) => false;
    public void SetViewportCameraPosition(float x, float y, float z) => EditorBridgeApi.EditorSession_SetViewportCameraPosition(Require(), x, y, z);

    public (float x, float y, float z) GetViewportCameraPosition()
    {
        var buf = Marshal.AllocHGlobal(12);
        try
        {
            EditorBridgeApi.EditorSession_GetViewportCameraPosition(Require(), buf);
            var f = new float[3];
            Marshal.Copy(buf, f, 0, 3);
            return (f[0], f[1], f[2]);
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    public void SetViewportCameraProjection(int type) => EditorBridgeApi.EditorSession_SetViewportCameraProjection(Require(), type);
    public void SetViewportCameraZoom(float zoom) => EditorBridgeApi.EditorSession_SetViewportCameraZoom(Require(), zoom);
    public void ViewportMouseMove(float x, float y) => EditorBridgeApi.EditorSession_ViewportMouseMove(Require(), x, y);
    public void ViewportMouseButton(int button, bool pressed) => EditorBridgeApi.EditorSession_ViewportMouseButton(Require(), button, pressed ? 1 : 0);
    public void ViewportScroll(float delta) => EditorBridgeApi.EditorSession_ViewportScroll(Require(), delta);
    public void ViewportKeyDown(int key) => EditorBridgeApi.EditorSession_ViewportKeyDown(Require(), key);
    public void ViewportKeyUp(int key) => EditorBridgeApi.EditorSession_ViewportKeyUp(Require(), key);
    public int ViewportPick(float ndcX, float ndcY) => EditorBridgeApi.EditorSession_ViewportPick(Require(), ndcX, ndcY);
    public void SetGizmoMode(int mode) => EditorBridgeApi.EditorSession_SetGizmoMode(Require(), mode);
    public void SetGizmoSpace(int space) => EditorBridgeApi.EditorSession_SetGizmoSpace(Require(), space);
    public void SetGizmoSnap(bool enabled, float value) => EditorBridgeApi.EditorSession_SetGizmoSnap(Require(), enabled ? 1 : 0, value);
    public int GetGizmoMode() => _session == IntPtr.Zero ? 0 : EditorBridgeApi.EditorSession_GetGizmoMode(_session);
    public int GetGizmoSpace() => _session == IntPtr.Zero ? 0 : EditorBridgeApi.EditorSession_GetGizmoSpace(_session);
    public bool GetGizmoSnapEnabled() => _session != IntPtr.Zero && EditorBridgeApi.EditorSession_GetGizmoSnapEnabled(_session) != 0;
    public float GetGizmoSnapValue() => _session == IntPtr.Zero ? 0.5f : EditorBridgeApi.EditorSession_GetGizmoSnapValue(_session);
    public void SetViewportGridVisible(bool visible) => EditorBridgeApi.EditorSession_SetViewportGridVisible(Require(), visible ? 1 : 0);
    public bool GetViewportGridVisible() => _session == IntPtr.Zero || EditorBridgeApi.EditorSession_GetViewportGridVisible(_session) != 0;

    public (int width, int height, byte[]? pixels) GetViewportPixels()
    {
        if (_session == IntPtr.Zero) return (0, 0, null);
        int requiredSize = EditorBridgeApi.EditorSession_GetViewportPixels(_session, IntPtr.Zero, 0);
        if (requiredSize <= 8) return (0, 0, null);
        IntPtr buf = Marshal.AllocHGlobal(requiredSize);
        try
        {
            int written = EditorBridgeApi.EditorSession_GetViewportPixels(_session, buf, requiredSize);
            if (written < requiredSize) return (0, 0, null);
            int w = Marshal.ReadInt32(buf, 0);
            int h = Marshal.ReadInt32(buf, 4);
            if (w <= 0 || h <= 0) return (0, 0, null);
            var pixels = new byte[w * h * 4];
            Marshal.Copy(buf + 8, pixels, 0, w * h * 4);
            return (w, h, pixels);
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    public void SetCameraExternalInput(bool enabled)
    {
        if (_session != IntPtr.Zero)
            EditorBridgeApi.EditorSession_SetCameraExternalInput(_session, enabled ? 1 : 0);
    }

    public bool GetCameraExternalInput()
        => _session != IntPtr.Zero && EditorBridgeApi.EditorSession_GetCameraExternalInput(_session) != 0;

    private static string? ReadString(int capacity, Func<IntPtr, int> call, bool allowEmpty)
    {
        var buf = Marshal.AllocHGlobal(capacity);
        try
        {
            int len = call(buf);
            if (len < 0) return allowEmpty ? null : string.Empty;
            return Marshal.PtrToStringUTF8(buf) ?? string.Empty;
        }
        finally { Marshal.FreeHGlobal(buf); }
    }
}
