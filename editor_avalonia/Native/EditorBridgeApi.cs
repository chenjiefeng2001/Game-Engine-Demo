using System;
using System.Runtime.InteropServices;

namespace AvaloniaEditor.Native;

/// <summary>
/// EditorBridge C ABI 的 P/Invoke 面（AV-002）。
/// C# 只见句柄与 UTF-8 文本，绝无 C++ 指针/STL 泄漏（迁移方案 §3/§4）。
/// </summary>
public static class EditorBridgeApi
{
    public const int EvProjectLoaded = 1;
    public const int EvEntityCreated = 2;
    public const int EvEntityMoved = 3;
    public const int EvProjectSaved = 4;
    public const int EvEntityDeleted = 5;
    public const int EvEntityRenamed = 6;
    public const int EvEntityAssigned = 7;
    public const int EvEntityScriptAssigned = 8;
    public const int EvAssetImported = 9;
    public const int EvAssetRenamed = 10;

    // ── Phase 3-D (P3-D) 运行时 ──
    public const int EvPlayStarted = 11;
    public const int EvPlayStopped = 12;
    // ── F1 (Component Contract)：契约组件变更（Camera 等）──
    public const int EvComponentChanged = 13;
    public const int EvCount = 14;

    /// <summary>EditorBridge 自身的 ABI 版本（与 EngineHost 的版本号是两套，不随 P2 递增）。</summary>
    /// EditorBridge_GetVersion 未发生变化，仍为 v1.1。</summary>
    public const int ExpectedVersion = (1 << 16) | 1;
    /// <summary>
    /// EngineHost ABI 版本。HRC-3 P2 做了明确的 ABI increment：v1.1 -> v1.2。
    /// 增量只有一个：在既有 EngineHost_Fetch 的 op 空间内新增
    /// ENGINE_HOST_OP_GET_PRESENTATION_FRAME；没有新增 export function，
    /// RuntimeResult 仍是 76B 且结构不变，既有 op 编号/容量/语义全部不动。
    /// </summary>
    /// <remarks>
    /// HRC-3 D3：v1.2 -> v1.3。仍然**没有新增 export function**，只是在既有
    /// EngineHost_Dispatch / EngineHost_Fetch 的 op 空间内新增
    /// ENGINE_HOST_OP_PICK，并新增一个状态码 PICK_BUSY。
    /// RuntimeResult 仍是 76B 且结构不变。
    ///
    /// Slice D / P-1：v1.3 -> v1.4。**仍然没有新增 export / op / status**，
    /// 只把 `PickResultPacket` 的 `reserved` 正名为 `entity_index`
    /// （布局不变，仍 32B、offset 28）。因为 v1.3 的契约是"`reserved` 必须为 0"，
    /// 改用该字段是一次真实契约变更 ⇒ 必须升版本，使 native/managed 混搭
    /// 被 lockstep 校验抓住，而不是让 v1.4 被静默当作 v1.3。
    ///
    /// Slice E：v1.4 -> v1.5。新增 append-only op `SET_VIEWPORT_SIZE = 30`
    /// （`OP_COUNT` 30 -> 31），并把 presentation 容量常量拆成
    /// 「默认尺寸 / 最大尺寸 / 分配容量」。**不新增导出、不新增 status、
    /// 不改任何 packet 结构**。升版本的理由与 P-1 同构：容量常量的语义与数值都变了。
    ///
    /// Content v2 M1-A：v1.5 -> v1.6。新增两个导出
    /// `EditorSession_OpenProjectRooted` / `EngineHost_OpenProjectRooted`
    /// （显式 ProjectRoot 打开，K4.1）。既有导出/结构/op 不变；升版本使
    /// v1.5 native 与 v1.6 managed 的混搭在 `Create()` lockstep 处失败，
    /// 而不是等 rooted 调用在运行期缺符号。
    ///
    /// T-6-B：v1.8 -> v1.9。新增导出 `EngineHost_PollEngineLogs` 与两个
    /// 自然对齐 POD（`EngineLogRecordV1` 2392B / `EngineLogPollStatsV1` 40B）。
    /// 既有导出、`EV_*`、op、status、`RuntimeResult`（仍 76B）全部不变。
    /// 升版本使 v1.8/v1.9 混搭在 `Create()` lockstep 处失败，而不是让
    /// managed 用错误布局解释 native 输出。
    /// </remarks>
    public const int EngineHostExpectedVersion = (1 << 16) | 31;

    public const int EngineHostStatusSuccess = 0;
    public const int EngineHostStatusSkippedNotPlaying = 1;
    public const int EngineHostStatusInvalidState = 2;
    public const int EngineHostStatusWrongThread = 3;
    public const int EngineHostStatusInitFailed = 4;
    public const int EngineHostStatusGlFailed = 5;
    public const int EngineHostStatusSessionFailed = 6;
    public const int EngineHostStatusTickFault = 7;
    public const int EngineHostStatusShutdownComplete = 8;
    public const int EngineHostStatusShutdownFailed = 9;
    public const int EngineHostStatusEditAccepted = 10;

    /// <summary>
    /// HRC-3 P2：自上次成功 fetch 之后**没有新帧**。这不是失败。
    /// 此时 native 返回 0 且**不写任何 packet 字节** —— managed 绝不可复用旧帧冒充新帧。
    /// </summary>
    public const int EngineHostStatusNoNewFrame = 11;

    /// <summary>
    /// HRC-3 D3：pick pending capacity = 1，第二个 request 返回此状态而
    /// **不替换**已受理的第一个。outstanding request 可能处于
    /// "已受理但尚未 dispatch" 或 "已 dispatch 尚未取走" 两种状态。
    /// </summary>
    public const int EngineHostStatusPickBusy = 12;

    public const int EngineHostStageBootstrap = 0;
    public const int EngineHostStagePlatform = 1;
    public const int EngineHostStageGlContext = 2;
    public const int EngineHostStageGlad = 3;
    public const int EngineHostStageEngineSubsystem = 4;
    public const int EngineHostStageFbo = 5;
    public const int EngineHostStageSession = 6;
    public const int EngineHostStageOpenProject = 7;
    public const int EngineHostStagePlay = 8;
    public const int EngineHostStageTick = 9;
    public const int EngineHostStageShutdown = 10;
    public const int EngineHostStageEdit = 11;

    public const int EngineHostOpCreateEntity = 1;
    public const int EngineHostOpDeleteEntity = 2;
    public const int EngineHostOpRenameEntity = 3;
    public const int EngineHostOpSetEntityPosition = 4;
    public const int EngineHostOpGetEntityCount = 5;
    public const int EngineHostOpGetEntityName = 6;
    public const int EngineHostOpGetAssetCount = 7;
    public const int EngineHostOpGetAssetPath = 8;
    public const int EngineHostOpGetAssetType = 9;
    public const int EngineHostOpGetAssetGuid = 10;
    public const int EngineHostOpImportAsset = 11;
    public const int EngineHostOpRenameAsset = 12;
    public const int EngineHostOpGetEntitySprite = 13;
    public const int EngineHostOpGetEntityScript = 14;
    public const int EngineHostOpAssignScript = 15;
    public const int EngineHostOpScriptRead = 16;
    public const int EngineHostOpScriptSave = 17;
    public const int EngineHostOpSaveProject = 18;
    public const int EngineHostOpAddComponent = 19;
    public const int EngineHostOpRemoveComponent = 20;
    public const int EngineHostOpHasComponent = 21;
    public const int EngineHostOpGetComponentProperty = 22;
    public const int EngineHostOpSetComponentProperty = 23;
    public const int EngineHostOpIsDirty = 24;
    public const int EngineHostOpGetWarnings = 25;
    public const int EngineHostOpAssignSprite = 26;
    public const int EngineHostOpGetEntityPosition = 27;

    // ── HRC-3 P2：presentation frame（**Fetch-only**，ABI v1.2）──
    /// <summary>原子取整帧。通过既有 EngineHost_Fetch 使用，不新增 export。</summary>
    public const int EngineHostOpGetPresentationFrame = 28;

    // ── HRC-3 D3：pick（**两段式**：Dispatch(PICK) → PumpOneFrame → Fetch(PICK_RESULT)）──
    /// <summary>
    /// 提交一次 pick 请求。通过既有 EngineHost_Dispatch，不新增 export。
    /// 请求经 floatArg[0]=x, floatArg[1]=y 传入；受理后返回的
    /// RuntimeResult.OperationId 即后续 packet 的 request_id 配对键。
    /// </summary>
    public const int EngineHostOpPick = 29;
    /// <summary>Slice E：设置 presentation viewport 尺寸（只登记，下一帧生效）。</summary>
    public const int EngineHostOpSetViewportSize = 30;
    public const int EngineHostOpSetCameraInput = 31;
    /// <summary>B6: committed asset availability (0=available,1=missing,2=path rejected,-1=bad index).</summary>
    public const int EngineHostOpGetAssetStatus = 32;
    public const int EngineHostOpGetMaterialJson = 33;
    public const int EngineHostOpUpdateMaterial = 34;
    public const int EngineHostOpGetAssetDependencies = 35;
    public const int EngineHostOpReimportAsset = 36;
    public const int EngineHostOpGetEntityTransform = 37;
    public const int EngineHostOpSetEntityTransform = 38;
    public const int EngineHostOpUndoScene = 39;
    public const int EngineHostOpRedoScene = 40;
    public const int EngineHostOpCanUndoScene = 41;
    public const int EngineHostOpCanRedoScene = 42;
    public const int EngineHostOpBeginSceneEdit = 43;
    public const int EngineHostOpCommitSceneEdit = 44;
    public const int EngineHostOpCancelSceneEdit = 45;
    public const int EngineHostOpGetEditorViewProjection = 46;
    public const int EngineHostOpGetEntitySceneId = 47;
    public const int EngineHostOpGetTotalEntityCount = 48;
    public const int EngineHostOpGetEntityParentId = 49;
    public const int EngineHostOpGetEntityChildCount = 50;
    public const int EngineHostOpGetEntityChildId = 51;
    public const int EngineHostOpGetEntityNameById = 52;
    public const int EngineHostOpGetEntityTransformById = 53;
    public const int EngineHostOpSetEntityTransformById = 54;
    public const int EngineHostOpSetEntityParent = 55;
    public const int EngineHostOpDeleteEntityById = 56;
    public const int EngineHostOpRenameEntityById = 57;
    public const int EngineHostOpDuplicateEntity = 58;
    public const int EngineHostOpGetLastDuplicatedEntityId = 59;
    public const int EngineHostOpCreatePrefabFromEntity = 60;
    public const int EngineHostOpInstantiatePrefab = 61;
    public const int EngineHostOpGetLastInstantiatedEntityId = 62;
    public const int EngineHostOpGetPrefabInstanceJson = 63;
    public const int EngineHostOpRevertOverride = 64;
    public const int EngineHostOpApplyPrefabOverrides = 65;
    public const int EngineHostOpGetPrefabReconciliationStatus = 66;
    public const int EngineHostOpPreviewPrefabReconciliation = 67;
    public const int EngineHostOpApplyPrefabReconciliation = 68;
    public const int EngineHostOpResolveReconciliationConflict = 69;
    public const int EngineHostOpGetComponentCountById = 70;
    public const int EngineHostOpGetComponentTypeAtById = 71;
    public const int EngineHostOpGetComponentPropertyById = 72;
    public const int EngineHostOpSetComponentPropertyById = 73;
    public const int EngineHostOpMoveEntitySibling = 74;
    public const int EngineHostOpFetchViewportRegionPickResult = 75;
    public const int EngineHostOpSetViewportGrid = 76;
    public const int EngineHostOpSetViewportOverlays = 77;
    public const int EngineHostOpSetViewMode = 78;
    public const int EngineHostOpGetViewMode = 79;
    public const int EngineHostOpGetDrawCalls = 80;
    public const int EngineHostOpSetFlySpeed = 81;
    public const int EngineHostOpGetFlySpeed = 82;
    /// <summary>v1.27 additive Dispatch: strArg = managed scene projection JSON.</summary>
    public const int EngineHostOpApplySceneProjection = 83;
    /// <summary>v1.27 additive Fetch-only: RenderFrameMetadataV1 (64 bytes).</summary>
    public const int EngineHostOpGetRenderFrameMetadata = 84;
    /// <summary>v1.27 additive Fetch-only: SceneProjectionStateV1 (40 bytes).</summary>
    public const int EngineHostOpGetSceneProjectionState = 85;
    /// <summary>v1.28 additive Dispatch: arg0 = enabled, floatArg[0..1] = size.</summary>
    public const int EngineHostOpSetGameView = 86;
    /// <summary>v1.28 additive Fetch-only: the latest Game View frame packet.</summary>
    public const int EngineHostOpGetGameViewFrame = 87;
    public const int EngineHostOpGetRuntimeGameCamera = 88;
    public const int EngineHostOpGetTransportState = 89;
    public const int EngineHostOpSetPresentationSurface = 90;
    public const int EngineHostOpGetPresentationSurfaceState = 91;
    public const int EngineHostOpCount = 92;
    public const int EngineHostPickArgRegion = 1;
    public const int EngineHostRegionPickHeaderBytes = 64;
    public const int EngineHostRegionPickEntityBytes = 8;
    public const int EngineHostRegionPickMaxEntities = 4096;
    public const int EngineHostRegionPickCompleted = 0;
    public const int EngineHostRegionPickStale = 1;
    public const int EngineHostRegionPickFailed = 2;
    public const int EngineHostRegionPickOverflow = 3;

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct EditorCameraState
    {
        public uint StructSize;
        public uint StateRevision;
        public int Projection;
        public float PositionX, PositionY, PositionZ;
        public float FocusX, FocusY, FocusZ;
        public float Yaw, Pitch, Distance;
        public float FieldOfView, OrthographicSize;
        public float NearPlane, FarPlane;
    }

    // ── HRC-3 D3：PickResultPacket 静态容量（编译期常量）──
    /// <summary>packet 定长 32B。pick 只需一个像素 readback，不把 ID 表面搬过 ABI。</summary>
    public const int EngineHostPickPacketBytes = 32;

    /// <summary>
    /// v1.4：<c>entity_index</c> 的"无法解析"哨兵。
    /// 不用 0 —— 0 是合法的第一个场景索引，用它当哨兵会与"第一个实体"混同。
    /// </summary>
    public const uint EngineHostPickIndexNone = 0xFFFFFFFFu;

    /// <summary>packet 内的 pick 结局码（native <c>ENGINE_HOST_PICK_*</c>）。</summary>
    public const int EngineHostPickHit = 0;
    /// <summary>查询有效、该处无实体（背景 sentinel -1）。这不是失败。</summary>
    public const int EngineHostPickNoHit = 1;
    /// <summary>越界：查询无效。与 <see cref="EngineHostPickNoHit"/> 必须结构化区分。</summary>
    public const int EngineHostPickOutsideViewport = 2;
    /// <summary>坐标非法（NaN / Inf / 无效值）。</summary>
    public const int EngineHostPickInvalidCoordinate = 3;
    /// <summary>未启用 pick pass / 非 owner thread / 无 GL context。</summary>
    public const int EngineHostPickNotReady = 4;
    /// <summary>host faulted 或 teardown 中。</summary>
    public const int EngineHostPickFault = 5;

    // ── HRC-3 P2：presentation target 尺寸与 packet 静态容量（编译期常量）──
    /// <summary>
    /// 默认呈现尺寸（project 打开后、尚未收到 SET_VIEWPORT_SIZE 时的尺寸）。
    /// 保持 800×600：既有 P1/P2 证据面与非 resize gate 依赖它。
    /// </summary>
    public const int EngineHostPresentationDefaultWidth = 800;
    public const int EngineHostPresentationDefaultHeight = 600;

    /// <summary>协议允许的最大呈现尺寸（超出即拒绝，不截断）。</summary>
    public const int EngineHostPresentationMaxWidth = 1920;
    public const int EngineHostPresentationMaxHeight = 1080;

    /// <summary>兼容别名：沿用既有名字，语义是**默认尺寸**。</summary>
    public const int EngineHostPresentationWidth = EngineHostPresentationDefaultWidth;
    public const int EngineHostPresentationHeight = EngineHostPresentationDefaultHeight;

    public const int EngineHostFramePacketHeaderBytes = 16;

    /// <summary>
    /// 分配容量（按最大尺寸）。调用方**一次分配、逐帧复用**。
    /// v1.5 起它的语义是"最大容量"，不再是"默认帧的大小"。
    /// </summary>
    public const int EngineHostFramePacketBytes =
        EngineHostFramePacketHeaderBytes +
        EngineHostPresentationMaxWidth * EngineHostPresentationMaxHeight * 4;

    /// <summary>给定帧尺寸所需的确切字节数（header + w*h*4）。</summary>
    public static int FramePacketBytesFor(int width, int height)
        => EngineHostFramePacketHeaderBytes + width * height * 4;

    // ── T-6-B：Engine 日志通道（ABI v1.9，自然对齐）──
    /// <summary>message 2048B / category 64B / source 256B，UTF-8 字符边界截断。</summary>
    public const int EngineLogCategoryBytes = 64;
    public const int EngineLogSourceBytes = 256;
    public const int EngineLogMessageBytes = 2048;
    /// <summary>EngineLogRecordV1 定长 2392B（自然对齐，非 Pack=1）。</summary>
    public const int EngineLogRecordBytes = 2392;
    /// <summary>单次 poll 最多 32 条。</summary>
    public const int EngineLogPollBatch = 32;
    /// <summary>poll 缓冲最小容量 = 32 * 2392 = 76544 字节。</summary>
    public const int EngineLogPollBufferBytes = EngineLogRecordBytes * EngineLogPollBatch;

    /// <summary>EngineLogRecordV1.flags 位；其他位 v1 保留，必须为 0。</summary>
    public const byte EngineLogFlagCategoryTruncated = 0x01;
    public const byte EngineLogFlagSourceTruncated = 0x02;
    public const byte EngineLogFlagMessageTruncated = 0x04;

    /// <summary>
    /// T-6-B：单条 Engine 日志记录（镜像 native <c>EngineLogRecordV1</c>）。
    ///
    /// native 侧**不使用** <c>#pragma pack(1)</c>，因此镜像使用自然对齐
    /// （<c>Pack = 8</c>，与默认平台对齐一致）；布局权威证据是
    /// <c>Marshal.SizeOf</c> / <c>Marshal.OffsetOf</c> 的运行时实测值，
    /// 由 T6BLoggingAbiTests / native static_assert 双侧冻结：
    /// size=2392，offset(sequence)=0、timestampUtcUs=8、level=16、flags=17、
    /// categoryLength=18、sourceLength=20、messageLength=22、
    /// category=24、source=88、message=344。
    /// </summary>
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct EngineLogRecordV1
    {
        /// <summary>从 1 起单调递增；0 仅作 poll 的 afterSequence sentinel。</summary>
        public ulong Sequence;
        /// <summary>源端 Unix epoch UTC 微秒。</summary>
        public long TimestampUtcUs;
        /// <summary>0 Trace .. 5 Critical。</summary>
        public byte Level;
        /// <summary>EngineLogFlag* 位。</summary>
        public byte Flags;
        public ushort CategoryLength;
        public ushort SourceLength;
        public ushort MessageLength;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = EngineLogCategoryBytes)]
        public byte[] Category;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = EngineLogSourceBytes)]
        public byte[] Source;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = EngineLogMessageBytes)]
        public byte[] Message;
    }

    /// <summary>
    /// T-6-B：<c>EngineHost_PollEngineLogs</c> 输出统计（镜像 native
    /// <c>EngineLogPollStatsV1</c>）。size=40，offset 0/4/8/16/24/32。
    /// </summary>
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct EngineLogPollStatsV1
    {
        /// <summary>native 填写 sizeof(EngineLogPollStatsV1)；managed 必须校验 == 40。</summary>
        public uint StructSize;
        /// <summary>本次写入的记录数（0..32）。</summary>
        public uint RecordCount;
        /// <summary>本次返回最后一条的 sequence；无记录时回显 afterSequence。</summary>
        public ulong NextSequence;
        /// <summary>进程生命周期累计丢弃数；poll 不清零。</summary>
        public ulong DroppedTotal;
        /// <summary>ring 当前最旧可读 sequence；空 ring 为 0。</summary>
        public ulong OldestSequence;
        /// <summary>ring 当前最新 sequence；空 ring 为 0。</summary>
        public ulong NewestSequence;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct RuntimeResult
    {
        public uint StructSize;
        public uint AbiVersion;
        public int Status;
        public int Stage;
        public ulong OperationId;
        public ulong FrameId;
        public ulong Generation;
        public ulong OwnerThreadId;
        public int StateBefore;
        public int StateAfter;
        public int ErrorCode;
        public uint DiagnosticLength;
        public uint DiagnosticTruncated;
        public float RawDtSeconds;
        public float EffectiveDtSeconds;
    }

    /// <summary>
    /// v1.23 Region Pick result header: 64B, followed by sorted stable Scene
    /// Entity IDs. Fetch is two-stage (header/count, then full delivery).
    /// </summary>
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct RegionPickResultHeader
    {
        public uint StructSize;
        public uint Version;
        public ulong RequestSequence;
        public ulong ViewportId;
        public ulong FrameId;
        public ulong SurfaceGeneration;
        public ulong SceneGeneration;
        public uint Status;
        public uint TotalCount;
        public uint WrittenCount;
        public uint Reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct RegionPickEntity
    {
        public ulong EntityId;
    }

    public const int RegionPickResultHeaderBytes = 64;
    public const int RegionPickEntityBytes = 8;
    /// <summary>HRC-3 D3 typed pick result packet: fixed 32B.</summary>
[StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct PickResultPacket
    {
        /// <summary>必须 == sizeof(PickResultPacket) == 32。</summary>
        public uint StructSize;
        /// <summary>EngineHostPick* 之一。</summary>
        public int Status;
        /// <summary>产生该结果的那一帧。必带（D3-C4）。</summary>
        public ulong FrameId;
        /// <summary>配对键，必须 == Dispatch 返回的 OperationId。</summary>
        public ulong RequestId;
        /// <summary>仅当 Status == Hit 时有效，且必须 &gt;= 1。</summary>
        public uint EntityId;
        /// <summary>保留，必须为 0。</summary>
        public uint Reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct EditorSessionRuntimeStats
    {
        public uint StructSize;
        public uint StopCount;
        public uint OnCreateCount;
        public uint OnDestroyCount;
        public uint GameplayHandleCount;
        public int Playing;
        public int RuntimeScenePresent;
        public int ScriptValid;
        public int CallbackAttached;
        public int GameplayScenePresent;
        public int HudDirty;
        public int SessionPresent;
        public int AllocatorPresent;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate void EditorEventCallback(int eventType,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string payload, IntPtr userData);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate void EngineHostEventCallback(int eventType, ulong generation,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string payload, IntPtr userData);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorBridge_GetVersion();

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorBridge_RegisterMainThread();

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetApiVersion();
    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetEditorCameraState(IntPtr host,
        ref EditorCameraState state);
    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_SetEditorCameraState(IntPtr host,
        ref EditorCameraState state);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr EngineHost_Create(ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_OpenProject(IntPtr host,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string manifestPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string scenePath,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_OpenProjectRooted(IntPtr host,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string projectRoot,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string manifestPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string scenePath,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Play(IntPtr host, int assetIndex,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Reload(IntPtr host,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Stop(IntPtr host,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_PumpOneFrame(IntPtr host,
        float requestedDtSeconds, ref RuntimeResult result);

    // P5-F1: Renderer path selection (additive)
    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EngineHost_SetProductionUseRenderGraph(IntPtr host, int enabled);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetProductionUseRenderGraph(IntPtr host);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_CloseProject(IntPtr host,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Shutdown(IntPtr host,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EngineHost_Destroy(IntPtr host);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetLastFrameResult(IntPtr host,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_SetEventCallback(IntPtr host,
        EngineHostEventCallback? callback, IntPtr userData);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetLastDiagnostic(IntPtr host,
        IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetGraphicsState(IntPtr host,
        out int ready, out int current);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetGraphicsCounters(IntPtr host,
        out ulong makeCurrent, out ulong uncurrent);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetGlobalProofState(IntPtr host,
        out int applicationPresent, out int timeInitialized,
        out int sceneInitialized, out int jobSystemPresent,
        out int resourceManagerPresent, out int fileWatcherPresent);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetSessionProofState(
        IntPtr host, ref EditorSessionRuntimeStats stats);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetRuntimeProofState(IntPtr host,
        out int applicationReady, out int fboReady, out int sessionAttached,
        out int readbackVerified, out uint fboId, out uint fboWidth,
        out uint fboHeight, out ulong frameCount, out ulong tickCount);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetTeardownState(IntPtr host,
        out int emergencyRequested, out int emergencyCompleted,
        out int graphicsTeardownAttempted, out int graphicsTeardownSucceeded,
        out int lifecycleTimedOut);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetGlfwLifetimeState(out int users,
        out int initCount, out int terminateCount);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Dispatch(IntPtr host, int op,
        int arg0, int arg1, string? strArg, string? strArg2, string? strArg3,
        float[]? floatArg, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Fetch(IntPtr host, int op, int arg0,
        string? strArg, string? strArg2, string? strArg3,
        [Out] byte[] outBuffer, int capacity, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_PollPendingEdit(IntPtr host, long editId,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetPendingEditProofState(IntPtr host,
        out int accepted, out int executed, out int failed,
        out int lastExecutedWithContextCurrent, out ulong lastExecutedFrameId);

    /// <summary>
    /// T-6-B（ABI v1.9）：批量读取 Engine 日志。
    /// 返回本次写入的记录数（0..32）；0 = 当前无记录（不是错误）；&lt; 0 = 错误。
    /// <paramref name="outBuffer"/> 必须至少 76544 字节且 8 字节对齐。
    /// </summary>
    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_PollEngineLogs(IntPtr host,
        ulong afterSequence, [Out] byte[] outBuffer, int capacity,
        ref EngineLogPollStatsV1 stats, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr EditorSession_Create();

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_Destroy(IntPtr session);

    [return: MarshalAs(UnmanagedType.I1)]
    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern bool EditorSession_OpenProject(IntPtr session,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string manifestPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string scenePath);

    [return: MarshalAs(UnmanagedType.I1)]
    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern bool EditorSession_OpenProjectRooted(IntPtr session,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string projectRoot,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string manifestPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string scenePath);

    [return: MarshalAs(UnmanagedType.I1)]
    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern bool EditorSession_SaveProject(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetEntityCount(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetAssetCount(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_CreateEntity(IntPtr session,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? name);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetEntityName(IntPtr session,
        int index, IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetEntityPosition(IntPtr session,
        int index, IntPtr outPos3);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_SetEntityPosition(IntPtr session,
        int index, IntPtr pos3);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetAssetPath(IntPtr session,
        int index, IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetAssetType(IntPtr session,
        int index);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetAssetStatus(IntPtr session,
        int index);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetMaterialJson(IntPtr session,
        int assetIndex, IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_UpdateMaterial(IntPtr session,
        int assetIndex, [MarshalAs(UnmanagedType.LPUTF8Str)] string fieldsJson);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetAssetDependencies(IntPtr session,
        int assetIndex, IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_ReimportAsset(IntPtr session,
        int assetIndex, int discardLocalEdits);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetEntityTransform(IntPtr session,
        int index, IntPtr out9);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_SetEntityTransform(IntPtr session,
        int index, IntPtr pos3, IntPtr euler3, IntPtr scale3);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern ulong EditorSession_GetEntitySceneId(IntPtr session, int index);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetTotalEntityCount(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern ulong EditorSession_GetEntityParentId(IntPtr session, ulong entityId);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetEntityChildCount(IntPtr session, ulong entityId);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern ulong EditorSession_GetEntityChildId(IntPtr session, ulong entityId, int childIndex);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetEntityNameById(IntPtr session, ulong entityId, IntPtr outUtf8, int cap);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetEntityTransformById(IntPtr session, ulong entityId, IntPtr out9);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_SetEntityTransformById(IntPtr session, ulong entityId, IntPtr pos3, IntPtr euler3, IntPtr scale3);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_SetEntityParent(IntPtr session, ulong childId, ulong parentId, int mode);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_DeleteEntityById(IntPtr session, ulong entityId);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_RenameEntityById(IntPtr session, ulong entityId, [MarshalAs(UnmanagedType.LPUTF8Str)] string newName);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_DuplicateEntity(IntPtr session, ulong entityId,
        int includeSubtree, out ulong newRootId);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_CreatePrefabFromEntity(IntPtr session,
        ulong entityId, [MarshalAs(UnmanagedType.LPUTF8Str)] string? assetName);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_InstantiatePrefab(IntPtr session,
        int assetIndex, ulong parentEntityId, out ulong rootEntityId);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetPrefabInstanceJson(IntPtr session,
        ulong entityId, IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_RevertOverride(IntPtr session,
        ulong rootEntityId, ulong localId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string component,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string field);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_RevertPrefabInstance(IntPtr session,
        ulong rootEntityId);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_ApplyPrefabOverrides(IntPtr session,
        ulong rootEntityId);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_BeginSceneEdit(IntPtr session,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string label);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_CommitSceneEdit(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_CancelSceneEdit(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_UndoSceneEdit(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_RedoSceneEdit(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_CanUndoSceneEdit(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_CanRedoSceneEdit(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetEditorViewProjection(IntPtr session, IntPtr out16);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_DeleteEntity(IntPtr session,
        int index);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_RenameEntity(IntPtr session,
        int index, [MarshalAs(UnmanagedType.LPUTF8Str)] string newName);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetEntitySprite(IntPtr session,
        int index, IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_AssignSprite(IntPtr session,
        int assetIndex, int entityIndex);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetEntityScript(IntPtr session,
        int index, IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_AssignScript(IntPtr session,
        int assetIndex, int entityIndex);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetAssetGuid(IntPtr session,
        int index, IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_ImportAsset(IntPtr session,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string path, int type);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_RenameAsset(IntPtr session,
        int assetIndex, [MarshalAs(UnmanagedType.LPUTF8Str)] string newName);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_ScriptRead(IntPtr session,
        int assetIndex, IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_ScriptSave(IntPtr session,
        int assetIndex, [MarshalAs(UnmanagedType.LPUTF8Str)] string text);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_IsDirty(IntPtr session);

    // ── Phase 3-D (P3-D)：运行时 Play / Reload / Stop ──

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_Play(IntPtr session, int assetIndex);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_Reload(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_Stop(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_RuntimeTick(IntPtr session, float dt);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetRuntimeStats(
        IntPtr session, ref EditorSessionRuntimeStats stats);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_IsPlaying(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetRuntimeError(IntPtr session,
        IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_RuntimePersistInt(IntPtr session,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string key, int defaultVal);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_SetEventCallback(IntPtr session,
        EditorEventCallback? callback, IntPtr userData);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetLastError(IntPtr session,
        IntPtr outBuffer, int capacity);

    // ── Phase 3-G (AV-G3)：OpenProject 非致命告警（缺失 GUID 资产，实体保留）──
    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetWarnings(IntPtr session,
        IntPtr outBuffer, int capacity);

    // ── F1 (Component Contract)：契约组件（Camera 等）──
    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_AddComponent(IntPtr session,
        int entityIndex,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string typeName);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_RemoveComponent(IntPtr session,
        int entityIndex,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string typeName);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_HasComponent(IntPtr session,
        int entityIndex,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string typeName);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetComponentProperty(IntPtr session,
        int entityIndex,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string typeName,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string propName,
        IntPtr outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_SetComponentProperty(IntPtr session,
        int entityIndex,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string typeName,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string propName,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string valueStr);

    // ── Viewport（Phase 7）──

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern uint EditorSession_GetViewportTextureHandle(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetViewportSize(IntPtr session,
        out int outWidth, out int outHeight);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_SetViewportSize(IntPtr session,
        int width, int height);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_ViewportTick(IntPtr session, float dt);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_SetViewportCameraPosition(IntPtr session,
        float x, float y, float z);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_GetViewportCameraPosition(IntPtr session,
        IntPtr outPos3);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_SetViewportCameraProjection(IntPtr session,
        int type);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_SetViewportCameraZoom(IntPtr session,
        float zoom);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_ViewportMouseMove(IntPtr session,
        float x, float y);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_ViewportMouseButton(IntPtr session,
        int button, int pressed);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_ViewportScroll(IntPtr session,
        float delta);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_ViewportKeyDown(IntPtr session, int key);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_ViewportKeyUp(IntPtr session, int key);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_ViewportPick(IntPtr session,
        float ndcX, float ndcY);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_SetGizmoMode(IntPtr session, int mode);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_SetGizmoSpace(IntPtr session, int space);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_SetGizmoSnap(IntPtr session,
        int enabled, float value);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetGizmoMode(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetGizmoSpace(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetGizmoSnapEnabled(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern float EditorSession_GetGizmoSnapValue(IntPtr session);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_SetViewportGridVisible(IntPtr session,
        int visible);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetViewportGridVisible(IntPtr session);

    // ── Phase 7: Viewport pixel readback ──

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetViewportPixels(IntPtr session,
        IntPtr outBuffer, int bufferSize);

    // ── Phase 7-B: Camera external input mode ──

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EditorSession_SetCameraExternalInput(IntPtr session,
        int enabled);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorSession_GetCameraExternalInput(IntPtr session);
}
