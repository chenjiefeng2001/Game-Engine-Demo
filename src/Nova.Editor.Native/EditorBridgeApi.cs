using System.Runtime.InteropServices;

namespace Nova.Editor.Native;

/// <summary>
/// P/Invoke mirror of the frozen ABI surface Nova needs for the viewport.
/// v1.29 appends runtime camera/transport observation (ops 88..89), v1.30
/// appends presentation-surface ops (90..91), v1.31 adds the additive V2
/// engine-log poll export, v1.32 adds camera roll plus pick/snap detail, v1.33
/// adds multi-viewport camera slots (exports) and the shared-texture capability
/// probe (op 92), v1.34 adds quad layout exports, v1.35 adds the asymmetric
/// quad split exports, v1.36 adds top-left async frame rows, v1.37 adds
/// overlay opacity/tint/marker-scale style, v1.38 adds tangent and UV-seam
/// mask bits, and v1.39 adds the overlay line-width float on the same op-77
/// payload; v1.40 extends EngineHost_SetViewportLayout with two-pane
/// columns/rows ids on the same export; v1.41 makes op 92 report a real
/// D3D11/WGL shared texture producer; v1.42 adds op 93 for the Shaded-channel
/// screen-space AO toggle and strength (count 93 -> 94). v1.43 adds op 94
/// GET_RENDER_STATS (RenderStatsV1, 32B) with the per-frame draw-call,
/// triangle, vertex and entity counters (count 94 -> 95). v1.44 adds op 95
/// GET_ENVIRONMENT_STATE (EnvironmentStateV1, 160B) and op 96
/// SET_ENVIRONMENT_ENABLED for the real baked IBL state and toggle
/// (count 95 -> 97). v1.45 adds overlay mask bit 11 for the real skeleton pose
/// and v1.46 adds bit 12 for the real per-vertex bone weights; v1.47 adds op 97
/// GET_SKINNING_BONES and op 98 SET_WEIGHT_BONE for per-bone filtering
/// (count 97 -> 99); v1.48 adds op 99 SET_ENVIRONMENT_SOURCE to rebake the
/// production IBL from a chosen Radiance .hdr (count 99 -> 100); v1.49 adds
/// fetch-only op 100 GET_MATERIAL_PREVIEW rendering the preview sphere
/// (count 100 -> 101); v1.50 adds op 101 BAKE_LIGHT_PROBE and op 102
/// GET_LIGHT_PROBE_STATE for the probe runtime (count 101 -> 103); v1.51
/// adds ops 103..106 baking/querying the flat navmesh (count 103 -> 107);
/// v1.52 adds op 107 EXECUTE_EDITOR_SCRIPT and op 108
/// GET_EDITOR_SCRIPT_RESULT for Lua editor scripts (count 107 -> 109);
/// v1.53 adds op 109 SET_SHADOW_ENABLED and op 110 GET_SHADOW_STATE for
/// production shadow mapping (count 109 -> 111); v1.54 adds ops 111/112
/// for ephemeral gizmo-drag transform overrides (count 111 -> 113);
/// v1.55 adds op 113 GET_OP_CAPABILITIES returning the implemented-op
/// bitmask for per-op probing (count 113 -> 114); v1.56 adds ops 114/115
/// for edit-mode animation scrubbing (count 114 -> 116); v1.57 adds op 116
/// SET_RENDER_EXPOSURE for the Rendered view mode (count 116 -> 117);
/// v1.58 adds ops 117/118 for the edit-mode animation transport
/// (count 117 -> 119); v1.59 adds ops 119/120 for per-entity animation
/// clip selection (count 119 -> 121); v1.60 adds op 121 for
/// session-scoped mesh vertex editing (count 121 -> 122); v1.61 adds
/// ops 122-124 for mesh topology editing (count 122 -> 125); v1.62 adds
/// op 125 to save mesh edits back to the asset (count 125 -> 126);
/// v1.63 adds op 126 for mesh-edit undo geometry replace (126 -> 127);
/// v1.64 adds op 127 for mesh edge splitting (127 -> 128); v1.65 adds
/// op 128 SET_CUSTOM_GIZMO for custom native gizmo shapes (128 -> 129).
/// </summary>
public static class EditorBridgeApi
{
    public const int ExpectedAbiVersion = (1 << 16) | 65;
    public const int OpCount = 129;

    /// <summary>v1.39 op-77 arg1 marker: floatArg also carries [5] line width.</summary>
    public const int OverlayArgStyleExtended = 1;

    public const int MaxFrameWidth = 3840;
    public const int MaxFrameHeight = 2160;
    public const int FrameHeaderBytes = 16;

    public const int StatusSuccess = 0;
    public const int StatusNoNewFrame = 11;
    public const int StatusEditAccepted = 10;

    public const int OpGetPresentationFrame = 28;
    public const int OpPick = 29;
    public const int OpSetViewportSize = 30;
    public const int OpSetCameraInput = 31;
    public const int OpGetEditorViewProjection = 46;
    public const int OpGetEntitySceneId = 47;
    public const int OpFetchViewportRegionPickResult = 75;
    public const int PickArgRegion = 1;
    public const int PickArgCircle = 2;
    public const int PickArgPolygon = 3;
    public const int PickMaxPolygonPoints = 256;
    public const int ViewportSlotCount = 4;

    /// <summary>v1.34: single full-frame layout.</summary>
    public const int ViewportLayoutSingle = 0;

    /// <summary>v1.34: 2x2 quad layout over the four camera slots.</summary>
    public const int ViewportLayoutQuad = 1;

    /// <summary>v1.40: left/right two-pane layout over camera slots 1..2.</summary>
    public const int ViewportLayoutColumns = 2;

    /// <summary>v1.40: top/bottom two-pane layout over camera slots 1..2.</summary>
    public const int ViewportLayoutRows = 3;
    public const int RegionPickHeaderBytes = 64;
    public const int RegionPickEntityBytes = 8;
    public const int RegionPickMaxEntities = 4096;
    public const uint RegionPickCompleted = 0;
    public const uint RegionPickStale = 1;
    public const uint RegionPickFailed = 2;
    public const uint RegionPickOverflow = 3;
    public const int OpSetViewportGrid = 76;
    public const int OpSetViewportOverlays = 77;
    public const int OpSetViewMode = 78;
    public const int OpGetViewMode = 79;
    public const int OpGetDrawCalls = 80;
    public const int OpSetFlySpeed = 81;
    public const int OpGetFlySpeed = 82;
    public const int OpSaveProject = 18;
    public const int OpApplySceneProjection = 83;
    public const int OpGetRenderFrameMetadata = 84;
    public const int OpGetSceneProjectionState = 85;
    public const int OpSetGameView = 86;
    public const int OpGetGameViewFrame = 87;
    public const int OpGetRuntimeGameCamera = 88;
    public const int OpGetTransportState = 89;
    public const int OpSetPresentationSurface = 90;
    public const int OpGetPresentationSurfaceState = 91;
    public const int OpGetPresentationSharedTexture = 92;
    public const int OpSetViewportSsao = 93;
    public const int OpGetRenderStats = 94;
    public const int OpGetEnvironmentState = 95;
    public const int OpSetEnvironmentEnabled = 96;
    public const int OpGetSkinningBones = 97;
    public const int OpSetWeightBone = 98;
    public const int OpSetEnvironmentSource = 99;
    public const int OpGetMaterialPreview = 100;
    public const int OpBakeLightProbe = 101;
    public const int OpGetLightProbeState = 102;
    public const int OpBakeNavMesh = 103;
    public const int OpFindNavMeshPath = 104;
    public const int OpGetNavMeshPath = 105;
    public const int OpGetNavMeshState = 106;
    public const int OpExecuteEditorScript = 107;
    public const int OpGetEditorScriptResult = 108;
    public const int OpSetShadowEnabled = 109;
    public const int OpGetShadowState = 110;
    public const int OpSetTransformOverride = 111;
    public const int OpClearTransformOverrides = 112;
    public const int OpGetOpCapabilities = 113;
    public const int OpSetAnimationScrub = 114;
    public const int OpGetAnimationScrubState = 115;
    public const int OpSetRenderExposure = 116;
    public const int OpSetAnimationTransport = 117;
    public const int OpGetAnimationTransportState = 118;
    public const int OpGetAnimationClips = 119;
    public const int OpSetAnimationClip = 120;
    public const int OpSetMeshVertexPositions = 121;
    public const int OpDeleteMeshFaces = 122;
    public const int OpDeleteMeshVertices = 123;
    public const int OpExtrudeMeshFaces = 124;
    public const int OpSaveMeshAsset = 125;
    public const int OpReplaceMeshGeometry = 126;
    public const int OpSplitMeshEdges = 127;
    public const int OpSetCustomGizmo = 128;

    /// <summary>v1.59: clip packet capacity (16B header + 64 x 56B).</summary>
    public const int AnimationClipsPacketBytes = 16 + 64 * 56;

    /// <summary>v1.52: editor script result JSON capacity.</summary>
    /// <summary>
    /// Chunk buffer size for op-108 chunked fetch (strArg != null, arg0 =
    /// byte offset). Native results are no longer capped at 64 KiB; up to
    /// 4 MiB is streamed in these chunks.
    /// </summary>
    public const int EditorScriptResultBytes = 65536;

    /// <summary>v1.51: navmesh path packet capacity (2 x u32 + 4096 waypoints).</summary>
    public const int NavMeshPathPacketBytes = 8 + 4096 * 12;

    /// <summary>v1.49: fixed 256x256 preview packet (16B header + RGBA).</summary>
    public const int MaterialPreviewSize = 256;
    public const int MaterialPreviewPacketBytes =
        FrameHeaderBytes + MaterialPreviewSize * MaterialPreviewSize * 4;

    /// <summary>v1.47: op 97 returns at most 64 KiB of joined bone names.</summary>
    public const int SkinningBonesBufferBytes = 65536;

    // Engine log channel (ABI v1.9; V2 metadata is additive in v1.31).
    public const int EngineLogCategoryBytes = 64;
    public const int EngineLogSourceBytes = 256;
    public const int EngineLogMessageBytes = 2048;
    public const int EngineLogStackBytes = 4096;
    public const int EngineLogRecordBytes = 2392;
    public const int EngineLogRecordV2Bytes = 6520;
    public const int EngineLogPollBatch = 32;
    public const int EngineLogPollBufferBytes = EngineLogRecordBytes * EngineLogPollBatch;
    public const int EngineLogPollBufferV2Bytes = EngineLogRecordV2Bytes * EngineLogPollBatch;
    public const byte EngineLogFlagCategoryTruncated = 0x01;
    public const byte EngineLogFlagSourceTruncated = 0x02;
    public const byte EngineLogFlagMessageTruncated = 0x04;
    public const byte EngineLogFlagStackTruncated = 0x08;

    public static int MaxPacketBytes =>
        FrameHeaderBytes + MaxFrameWidth * MaxFrameHeight * 4;

    [StructLayout(LayoutKind.Sequential)]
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

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct EngineLogRecordV1
    {
        public ulong Sequence;
        public long TimestampUtcUs;
        public byte Level;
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

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct EngineLogRecordV2
    {
        public ulong Sequence;
        public long TimestampUtcUs;
        public byte Level;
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
        public ulong FrameId;
        public ulong ThreadId;
        public ulong ContextId;
        public uint StackLength;
        public uint Reserved;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = EngineLogStackBytes)]
        public byte[] Stack;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct EngineLogPollStatsV1
    {
        public uint StructSize;
        public uint RecordCount;
        public ulong NextSequence;
        public ulong DroppedTotal;
        public ulong OldestSequence;
        public ulong NewestSequence;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct RuntimeGameCameraStateV1
    {
        public uint StructSize;
        public uint Version;
        public uint HasRuntimeCamera;
        public uint IsFallback;
        public ulong ActiveCameraId;
        public ulong SceneGeneration;
        public uint Reserved0, Reserved1, Reserved2, Reserved3;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct TransportStateV1
    {
        public uint StructSize;
        public uint Version;
        public uint State;
        public uint PlayCount;
        public uint StopCount;
        public uint PauseCount;
        public uint StepCount;
        public uint Generation;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct PresentationSurfaceStateV1
    {
        public uint StructSize;
        public uint Version;
        public uint Backend;
        public uint Available;
        public ulong Hwnd;
        public uint Width;
        public uint Height;
        public uint BufferCount;
        public uint SurfaceGeneration;
        public ulong FrameCount;
        public uint BackBufferIndex;
        public uint PresentStatus;
        public uint DeviceLost;
        public uint Reserved0;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct PresentationSharedTextureV1
    {
        public uint StructSize;
        public uint Version;
        public uint Backend;
        public uint Available;
        public ulong Handle;
        public uint Width;
        public uint Height;
        public uint Format;
        public uint Generation;
        public ulong FrameId;
        public uint Status;
        public uint Reserved0;
        public uint Reserved1;
        public uint Reserved2;
    }

    [StructLayout(LayoutKind.Sequential)]
    /// <summary>Editor camera state. v1.32 appended <c>roll</c>; the size check
    /// in the host makes the extension additive.</summary>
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
        public float Roll;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct ViewportPickDetailV1
    {
        public uint StructSize;
        public uint Version;
        public ulong FrameId;
        public ulong EntityId;
        public float HitX, HitY, HitZ;
        public float NormalX, NormalY, NormalZ;
        public float Distance;
        public uint Valid;
        public uint Reserved0;
        public uint Reserved1;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct ViewportSnapDetailV1
    {
        public uint StructSize;
        public uint Version;
        public ulong FrameId;
        public ulong EntityId;
        public float HitX, HitY, HitZ;
        public float NormalX, NormalY, NormalZ;
        public float VertexX, VertexY, VertexZ;
        public float EdgeAX, EdgeAY, EdgeAZ;
        public float EdgeBX, EdgeBY, EdgeBZ;
        public float FaceX, FaceY, FaceZ;
        public float Distance;
        public uint SnapKind;
        public uint Valid;
        public float VertexNormalX, VertexNormalY, VertexNormalZ;
        public uint Reserved0, Reserved1;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct RenderFrameMetadataV1
    {
        public uint StructSize;
        public uint Version;
        public ulong FrameId;
        public ulong DocumentRevision;
        public ulong ProjectionGeneration;
        public ulong SceneGeneration;
        public ulong SurfaceGeneration;
        public uint ViewportId;
        public uint DrawCalls;
        public uint EntityCount;
        public uint Reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct SceneProjectionStateV1
    {
        public uint StructSize;
        public uint Version;
        public ulong AppliedRevision;
        public ulong ProjectionGeneration;
        public ulong SceneGeneration;
        public uint EntityCount;
        public uint Reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct RenderStatsV1
    {
        public uint StructSize;
        public uint Version;
        public uint DrawCalls;
        public uint Triangles;
        public uint Vertices;
        public uint EntityCount;
        public uint Reserved0;
        public uint Reserved1;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct EnvironmentStateV1Header
    {
        public uint StructSize;
        public uint Version;
        public uint Active;
        public uint Enabled;
        public uint Baked;
        public uint Reserved;
    }

    /// <summary>v1.51: NavMeshStateV1 mirror (24B).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct NavMeshStateV1Header
    {
        public uint StructSize;
        public uint Version;
        public uint Built;
        public uint WalkableCells;
        public uint PathPoints;
        public uint Reserved;
    }

    /// <summary>v1.53: ShadowStateV1 mirror (24B).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct ShadowStateV1Header
    {
        public uint StructSize;
        public uint Version;
        public uint Enabled;
        public uint Valid;
        public uint MapSize;
        public uint Reserved;
    }

    /// <summary>v1.55: OpCapabilitiesV1 mirror (40B).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct OpCapabilitiesV1Header
    {
        public uint StructSize;
        public uint Version;
        public ulong Words0;
        public ulong Words1;
        public ulong Words2;
        public ulong Words3;
    }

    /// <summary>v1.56: AnimationScrubStateV1 mirror (24B).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct AnimationScrubStateV1Header
    {
        public uint StructSize;
        public uint Version;
        public uint Enabled;
        public uint Reserved;
        public float TimeSeconds;
        public float DurationSeconds;
    }

    /// <summary>v1.58: AnimationTransportStateV1 mirror (32B).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct AnimationTransportStateV1Header
    {
        public uint StructSize;
        public uint Version;
        public uint Playing;
        public uint Loop;
        public float Speed;
        public float TimeSeconds;
        public float DurationSeconds;
        public uint Reserved;
    }

    /// <summary>v1.59: AnimationClipsHeaderV1 mirror (16B).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct AnimationClipsHeaderV1Header
    {
        public uint StructSize;
        public uint Version;
        public uint Count;
        public uint ActiveIndex;
    }

    /// <summary>v1.59: AnimationClipEntryV1 mirror (56B).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct AnimationClipEntryV1Header
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 48)]
        public byte[] Name;
        public float DurationSeconds;
        public uint Reserved;

        public AnimationClipEntryV1Header()
        {
            Name = new byte[48];
            DurationSeconds = 0f;
            Reserved = 0;
        }
    }

    /// <summary>v1.50: LightProbeStateV1 mirror (24B).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct LightProbeStateV1Header
    {
        public uint StructSize;
        public uint Version;
        public uint Baked;
        public uint Enabled;
        public float Range;
        public uint Reserved;
    }

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EditorBridge_RegisterMainThread();

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetApiVersion();

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr EngineHost_Create(ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_OpenProjectRooted(
        IntPtr host,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string projectRoot,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string manifestPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string scenePath,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_PumpOneFrame(IntPtr host, float requestedDtSeconds, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Play(IntPtr host, int assetIndex, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Stop(IntPtr host, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_PollPendingEdit(
        IntPtr host, long editId, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetLastDiagnostic(IntPtr host, byte[] outBuffer, int capacity);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Dispatch(
        IntPtr host, int op, int arg0, int arg1,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? strArg,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? strArg2,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? strArg3,
        float[]? floatArg, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Fetch(
        IntPtr host, int op, int arg0,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? strArg,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? strArg2,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? strArg3,
        [Out] byte[] outBuffer, int capacity, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetEditorCameraState(IntPtr host, ref EditorCameraState state);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_SetEditorCameraState(IntPtr host, ref EditorCameraState state);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetViewportCameraState(
        IntPtr host, uint viewportId, ref EditorCameraState state);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_SetViewportCameraState(
        IntPtr host, uint viewportId, ref EditorCameraState state);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_SetViewportLayout(
        IntPtr host, int layout, int activeSlot);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetViewportLayout(
        IntPtr host, out int layout, out int activeSlot);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_SetViewportSplit(
        IntPtr host, float splitX, float splitY);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetViewportSplit(
        IntPtr host, out float splitX, out float splitY);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetViewportPickDetail(
        IntPtr host, float x, float y, ref ViewportPickDetailV1 detail);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetViewportSnapDetail(
        IntPtr host, float x, float y, ref ViewportSnapDetailV1 detail);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_CloseProject(IntPtr host, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Shutdown(IntPtr host, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EngineHost_Destroy(IntPtr host);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_PollEngineLogs(
        IntPtr host,
        ulong afterSequence,
        [Out] byte[] outBuffer,
        int capacity,
        ref EngineLogPollStatsV1 stats,
        ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_PollEngineLogsV2(
        IntPtr host,
        ulong afterSequence,
        [Out] byte[] outBuffer,
        int capacity,
        ref EngineLogPollStatsV1 stats,
        ref RuntimeResult result);
}
