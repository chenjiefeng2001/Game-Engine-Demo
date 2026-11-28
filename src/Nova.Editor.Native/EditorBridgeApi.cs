using System.Runtime.InteropServices;

namespace Nova.Editor.Native;

/// <summary>
/// P/Invoke mirror of the frozen ABI v1.28 surface Nova needs for the viewport.
/// v1.28 appends Game View/PiP ops 86..87; ids 0..85 keep their meaning.
/// </summary>
internal static class EditorBridgeApi
{
    public const int ExpectedAbiVersion = (1 << 16) | 29;
    public const int OpCount = 90;

    public const int MaxFrameWidth = 1920;
    public const int MaxFrameHeight = 1080;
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

    [StructLayout(LayoutKind.Sequential)]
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
        string? strArg, string? strArg2, string? strArg3,
        float[]? floatArg, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Fetch(
        IntPtr host, int op, int arg0,
        string? strArg, string? strArg2, string? strArg3,
        [Out] byte[] outBuffer, int capacity, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_GetEditorCameraState(IntPtr host, ref EditorCameraState state);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_SetEditorCameraState(IntPtr host, ref EditorCameraState state);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_CloseProject(IntPtr host, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern int EngineHost_Shutdown(IntPtr host, ref RuntimeResult result);

    [DllImport("EditorBridge", CallingConvention = CallingConvention.Cdecl)]
    public static extern void EngineHost_Destroy(IntPtr host);
}
