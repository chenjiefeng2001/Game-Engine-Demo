using System.Runtime.InteropServices;

namespace Nova.EngineAgent.Sdk;

/// <summary>
/// Raw C ABI structs and P/Invoke entry points matching
/// agent/include/engine_agent/capi.h (ABI v1.x). All layouts are sequential
/// and blittable; sizes are validated by integration tests against the C ABI.
/// </summary>
internal static unsafe class EngineAgentNative
{
    internal const string LibraryName = "EngineAgentNative";

    static EngineAgentNative()
    {
        EngineAgentNativeLocator.EnsureResolver();
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct EntityHandleRaw
    {
        public ulong value;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct CreateDesc
    {
        public uint struct_size;
        public uint permission_mask;
        public uint max_entities_per_transaction;
        public uint max_step_milliseconds;
        public fixed byte actor_tag[64];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct ErrorInfo
    {
        public uint struct_size;
        public int status;
        public ulong audit_sequence;
        public fixed byte actor_tag[64];
        public fixed byte message[256];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct AuditEntry
    {
        public ulong sequence;
        public int status;
        public uint permission_mask;
        public fixed byte actor_tag[64];
        public fixed byte action[64];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct BudgetInfo
    {
        public uint struct_size;
        public int transaction_active;
        public uint modified_entities;
        public uint max_entities_per_transaction;
        public uint last_step_milliseconds;
        public uint max_step_milliseconds;
        public uint step_violations;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct SchemaInfo
    {
        public uint struct_size;
        public int field_count;
        public fixed byte name[64];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct FieldInfo
    {
        public uint struct_size;
        public byte type;
        public byte has_range;
        public byte required;
        public byte reserved;
        public double min_value;
        public double max_value;
        public fixed byte name[64];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct ActionInfo
    {
        public uint struct_size;
        public uint permission_mask;
        public uint side_effects;
        public uint reserved;
        public fixed byte name[64];
        public fixed byte precondition[128];
        public fixed byte description[256];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct StepInfo
    {
        public uint struct_size;
        public int configured;
        public uint max_frames_per_call;
        public uint reserved;
        public ulong seed;
        public ulong frame_index;
        public ulong state_hash;
        public double elapsed_seconds;
        public float fixed_dt;
        public uint reserved2;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct BranchInfo
    {
        public uint struct_size;
        public uint depth;
        public uint max_depth;
        public uint reserved;
        public ulong modifications;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct DiffInfo
    {
        public uint struct_size;
        public uint entity_count;
        public uint property_count;
        public uint log_count;
        public uint pass_count;
        public uint reserved;
        public double cpu_total_ms;
        public double gpu_total_ms;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct TransformRaw
    {
        public fixed float position[3];
        public fixed float rotation[3];
        public fixed float scale[3];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct BatchCreateDesc
    {
        public fixed byte name[64];
        public TransformRaw transform;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct BatchTransformItem
    {
        public ulong handle;
        public TransformRaw transform;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct BatchPropertyItem
    {
        public ulong handle;
        public fixed byte key[64];
        public fixed byte value[128];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct InputEventDesc
    {
        public int code;
        public float value;
        public byte device;
        public byte action;
        public fixed byte reserved[2];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct PieInfo
    {
        public uint struct_size;
        public int state;
        public uint step_requested;
        public uint reserved;
        public ulong frame_index;
        public ulong play_count;
        public ulong stop_count;
        public ulong input_pending;
        public ulong input_consumed;
    }

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetAbiVersion();

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern IntPtr EngineAgent_Create(ref CreateDesc desc);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern void EngineAgent_Destroy(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetLastError(IntPtr session,
        out ErrorInfo info);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetActorTag(IntPtr session,
        nint outBuffer, int cap);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern EntityHandleRaw EngineAgent_CreateEntity(
        IntPtr session,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? name);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_DestroyEntity(IntPtr session,
        EntityHandleRaw entity);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_IsEntityHandleValid(
        IntPtr session, EntityHandleRaw entity);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetEntityCount(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetAuditCount(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetAuditEntry(IntPtr session,
        int index, out AuditEntry entry);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_CheckPermission(IntPtr session,
        uint requiredMask);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetPermissionMask(IntPtr session,
        out uint mask);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SetProjectRoot(IntPtr session,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? absoluteRoot);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_ValidatePath(IntPtr session,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? path, nint outBuffer,
        int cap);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_BeginTransaction(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_CommitTransaction(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_CancelTransaction(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_RecordEntityModifications(
        IntPtr session, uint count);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_RecordStepTime(IntPtr session,
        uint milliseconds);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetBudgetInfo(IntPtr session,
        out BudgetInfo info);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_NotifyHumanInput(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_ClearPreemption(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_IsPreempted(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetSchemaCount(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetSchemaInfo(IntPtr session,
        int index, out SchemaInfo info);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetSchemaFieldInfo(IntPtr session,
        int schemaIndex, int fieldIndex, out FieldInfo info);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetActionCount(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetActionInfo(IntPtr session,
        int index, out ActionInfo info);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_ConfigureStepper(IntPtr session,
        ulong seed, float fixedDt);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_StepFrames(IntPtr session,
        uint frames);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetStepperInfo(IntPtr session,
        out StepInfo info);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_ForkBranch(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_CommitBranch(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_RollbackBranch(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetBranchInfo(IntPtr session,
        out BranchInfo info);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_ClearDiffSummary(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetDiffInfo(IntPtr session,
        out DiffInfo info);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_RecordPassTiming(IntPtr session,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? passName, int isGpu,
        double milliseconds);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetTraceCount(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_ExportTraceJsonl(IntPtr session,
        nint outBuffer, int cap);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_ReplayStepperTraceJsonl(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? jsonl,
        out ulong outFinalHash);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_BatchCreateEntities(IntPtr session,
        BatchCreateDesc* items, uint count, EntityHandleRaw* outHandles);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_BatchSetTransforms(IntPtr session,
        BatchTransformItem* items, uint count);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_BatchSetProperties(IntPtr session,
        BatchPropertyItem* items, uint count);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_BatchAlignEntities(IntPtr session,
        ulong* handles, uint count, int axis, float targetValue);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_BatchScatterEntities(IntPtr session,
        ulong* handles, uint count, float* origin, float* spacing,
        int columns);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetEntityTransform(IntPtr session,
        EntityHandleRaw entity, out TransformRaw outTransform);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetEntityProperty(IntPtr session,
        EntityHandleRaw entity,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? key, nint outBuffer,
        int cap);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_PiePlay(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_PiePause(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_PieStep(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_PieStop(IntPtr session);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_PieInjectInput(IntPtr session,
        InputEventDesc* events, uint count);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetPieInfo(IntPtr session,
        out PieInfo info);

    [StructLayout(LayoutKind.Sequential)]
    internal struct Vec3Raw
    {
        public float x;
        public float y;
        public float z;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct AabbRaw
    {
        public Vec3Raw min;
        public Vec3Raw max;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct SpatialEntityRaw
    {
        public ulong id;
        public AabbRaw bounds;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct RaycastHitRaw
    {
        public ulong id;
        public float distance;
        public Vec3Raw point;
        public Vec3Raw normal;
        public uint reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct AabbPairRaw
    {
        public ulong a;
        public ulong b;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct AabbPenetrationRaw
    {
        public ulong a;
        public ulong b;
        public Vec3Raw normal;
        public float depth;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct SpatialOcclusionRaw
    {
        public uint struct_size;
        public uint occluded;
        public ulong occluder_id;
        public float distance;
        public uint reserved0;
        public uint reserved1;
        public uint reserved2;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct HealthEntityRaw
    {
        public ulong entity_id;
        public fixed byte name[128];
        public fixed float scale[3];
        public uint missing_asset_refs;
        public uint broken_asset_refs;
        public uint zero_weight_vertices;
        public uint non_normalized_weight_vertices;
        public uint uv_overlap_count;
        public float uv_max_stretch;
        public uint flipped_normals;
        public uint non_manifold_edges;
        public uint reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct HealthShaderErrorRaw
    {
        public int node_id;
        public uint reserved;
        public fixed byte message[256];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct HealthIssueDescRaw
    {
        public ulong entity_id;
        public byte severity;
        public byte code;
        public ushort reserved;
        public fixed byte subject[64];
        public fixed byte detail[256];
        public fixed byte suggested_action_id[64];
        public uint reserved2;
    }

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SpatialRaycast(Vec3Raw* origin,
        Vec3Raw* direction, SpatialEntityRaw* entities, uint entityCount,
        float maxDistance, RaycastHitRaw* outHits, uint capacity,
        uint* outCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SpatialFindAabbOverlaps(
        SpatialEntityRaw* entities, uint entityCount, AabbPairRaw* outPairs,
        uint capacity, uint* outCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SpatialFindAabbPenetrations(
        SpatialEntityRaw* entities, uint entityCount,
        AabbPenetrationRaw* outPenetrations, uint capacity, uint* outCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SpatialFindFloatingEntities(
        SpatialEntityRaw* entities, uint entityCount, float groundY,
        float tolerance, ulong* outIds, uint capacity, uint* outCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SpatialIsSupported(AabbRaw* box,
        ulong selfId, SpatialEntityRaw* others, uint otherCount,
        float groundY, float tolerance, int* outSupported);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SpatialClassifyRelation(
        AabbRaw* subject, AabbRaw* reference, Vec3Raw* viewForward,
        byte* outRelation);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SpatialFindAabbsInFrustum(
        SpatialEntityRaw* entities, uint entityCount, float* matrix,
        ulong* outIds, uint capacity, uint* outCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SpatialQueryOcclusion(
        Vec3Raw* observer, AabbRaw* target, SpatialEntityRaw* occluders,
        uint occluderCount, SpatialOcclusionRaw* outOcclusion);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_HealthCollectIssues(
        HealthEntityRaw* entities, uint entityCount,
        HealthShaderErrorRaw* shaderErrors, uint shaderErrorCount,
        float scaleMin, float scaleMax, float maxUvStretch,
        HealthIssueDescRaw* outIssues, uint capacity, uint* outCount);

    [StructLayout(LayoutKind.Sequential)]
    internal struct FrameSurfaceRaw
    {
        public ulong data;
        public uint width;
        public uint height;
        public ulong row_pitch_bytes;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct FrameSourceRaw
    {
        public ulong frame_id;
        public uint width;
        public uint height;
        public FrameSurfaceRaw color;
        public FrameSurfaceRaw depth;
        public FrameSurfaceRaw object_id;
        public FrameSurfaceRaw normal;
        public FrameSurfaceRaw velocity;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct FrameChannelViewRaw
    {
        public uint channel;
        public uint element_bytes;
        public ulong data;
        public uint width;
        public uint height;
        public ulong row_stride_bytes;
        public ulong pixel_stride_bytes;
        public uint valid;
        public uint reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct FrameObservationRaw
    {
        public uint struct_size;
        public uint requested_mask;
        public uint full_width;
        public uint full_height;
        public uint roi_x;
        public uint roi_y;
        public uint roi_width;
        public uint roi_height;
        public uint downsample;
        public uint complete;
        public ulong frame_id;
        public FrameChannelViewRaw channel0;
        public FrameChannelViewRaw channel1;
        public FrameChannelViewRaw channel2;
        public FrameChannelViewRaw channel3;
        public FrameChannelViewRaw channel4;

        internal readonly FrameChannelViewRaw GetChannel(int index) =>
            index switch
            {
                0 => channel0,
                1 => channel1,
                2 => channel2,
                3 => channel3,
                4 => channel4,
                _ => default
            };
    }

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern IntPtr EngineAgent_CreateFrameObserver();

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern void EngineAgent_DestroyFrameObserver(
        IntPtr observer);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_FrameObserverObserve(
        IntPtr observer, FrameSourceRaw* source, uint requestedMask,
        uint roiX, uint roiY, uint roiWidth, uint roiHeight,
        uint downsample, FrameObservationRaw* outObservation);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_GetFrameObserverCount(
        IntPtr observer, out ulong count);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_ResetFrameObserver(
        IntPtr observer);

    [StructLayout(LayoutKind.Sequential)]
    internal struct UvMetricsRaw
    {
        public uint degenerate_faces;
        public uint overlapping_faces;
        public float max_area_distortion;
        public float max_angle_distortion_degrees;
        public float max_overlap_fraction;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct MaterialIssueRaw
    {
        public uint severity;
        public uint node_id;
        public uint link_id;
        public uint reserved;
        public fixed byte code[64];
        public fixed byte message[256];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct AnimationPoseRaw
    {
        public Vec3Raw position;
        public Vec3Raw rotation;
        public Vec3Raw scale;
        public uint has_position;
        public uint has_rotation;
        public uint has_scale;
        public uint reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct SculptBrushRaw
    {
        public int type;
        public float radius;
        public float strength;
        public float falloff;
        public uint mirror_mask;
        public Vec3Raw center;
        public Vec3Raw grab_delta;
        public Vec3Raw flatten_normal;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct SculptVertexRaw
    {
        public Vec3Raw position;
        public Vec3Raw normal;
        public float mask;
        public uint locked;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct DomainMeshStatsRaw
    {
        public uint struct_size;
        public uint vertex_count;
        public uint triangle_count;
        public uint reserved;
        public float surface_area;
        public float signed_volume;
        public Vec3Raw bounds_min;
        public Vec3Raw bounds_max;
        public uint is_closed_manifold;
        public uint reserved2;
    }

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern IntPtr EngineAgent_UvCreate(Vec3Raw* positions,
        uint vertexCount, uint* indices, uint indexCount, float* uvs);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern void EngineAgent_UvDestroy(IntPtr handle);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_UvAnalyze(IntPtr handle,
        UvMetricsRaw* outMetrics);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_UvRepair(IntPtr handle, int projection,
        float padding, float maxAreaDistortion,
        float maxAngleDistortionDegrees, float maxOverlapFraction,
        UvMetricsRaw* outMetrics);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_UvGetUvs(IntPtr handle,
        float* outUvs, uint capacityVertices, uint* outCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern IntPtr EngineAgent_MaterialGraphCreate();

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern void EngineAgent_MaterialGraphDestroy(IntPtr handle);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MaterialGraphAddNode(IntPtr handle,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? kind,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? name, float x, float y,
        uint* outNodeId);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MaterialGraphAddLink(IntPtr handle,
        uint fromNode, uint fromOutput, uint toNode, uint toInput,
        uint* outLinkId);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MaterialGraphSetNodeValues(
        IntPtr handle, uint nodeId, float* values);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MaterialGraphSetTexturePath(
        IntPtr handle, uint nodeId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? path);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MaterialGraphCompile(IntPtr handle,
        int* outCompiled, byte* outGlsl, int glslCap,
        MaterialIssueRaw* outIssues, uint issueCapacity, uint* outIssueCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MaterialGraphAutoRepairCompile(
        IntPtr handle, int maxIterations, int* outCompiled, byte* outGlsl,
        int glslCap, MaterialIssueRaw* outIssues, uint issueCapacity,
        uint* outIssueCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern IntPtr EngineAgent_AnimationCreate();

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern void EngineAgent_AnimationDestroy(IntPtr handle);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_AnimationAddTrack(IntPtr handle,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? name,
        int propertyType,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? targetPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? property,
        uint* outTrackId);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_AnimationAddKeyframe(IntPtr handle,
        uint trackId, float time, float* values, uint* outKeyframeId);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_AnimationSamplePose(IntPtr handle,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? targetPath, float time,
        AnimationPoseRaw* outPose);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_AnimationRetime(IntPtr handle,
        float scale, float offset);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern IntPtr EngineAgent_RigCreate();

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern void EngineAgent_RigDestroy(IntPtr handle);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_RigAddBone(IntPtr handle,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? name,
        uint parentBoneId, Vec3Raw* translation, Vec3Raw* rotation,
        Vec3Raw* scale, uint* outBoneId);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_RigSetVertexPositions(IntPtr handle,
        Vec3Raw* positions, uint count);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_RigAutoBind(IntPtr handle,
        uint maxInfluences);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_RigSetBoneLocalPose(IntPtr handle,
        uint boneId, Vec3Raw* translation, Vec3Raw* rotation, Vec3Raw* scale);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_RigResetPoseToBind(IntPtr handle);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_RigDeformVertices(IntPtr handle,
        Vec3Raw* outPositions, uint capacity, uint* outCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern IntPtr EngineAgent_SculptCreateFromMesh(
        Vec3Raw* positions, Vec3Raw* normals, uint vertexCount,
        uint* indices, uint indexCount,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? name);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern void EngineAgent_SculptDestroy(IntPtr handle);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SculptApplyBrush(IntPtr handle,
        SculptBrushRaw* brush);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SculptSubdivide(IntPtr handle,
        int iterations);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SculptSymmetrize(IntPtr handle,
        int axis, int keepPositive, float epsilon);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SculptSetLocked(IntPtr handle,
        uint* indices, uint count, int locked);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SculptPaintMask(IntPtr handle,
        Vec3Raw* center, float radius, float value);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SculptGetCounts(IntPtr handle,
        uint* outVertices, uint* outTriangles);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SculptExportVertices(IntPtr handle,
        SculptVertexRaw* outVertices, uint capacity, uint* outCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_SculptExportIndices(IntPtr handle,
        uint* outIndices, uint capacity, uint* outCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern IntPtr EngineAgent_MeshCreate();

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern void EngineAgent_MeshDestroy(IntPtr handle);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MeshCreatePrimitive(IntPtr handle,
        int primitive, float a, float b, int segments);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MeshAnalyze(IntPtr handle,
        DomainMeshStatsRaw* outStats);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MeshCenterToOrigin(IntPtr handle,
        Vec3Raw* outCenter);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MeshBakeTransform(IntPtr handle,
        float* matrix);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MeshSubdivideFaces(IntPtr handle,
        uint* faces, uint count);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MeshSymmetrize(IntPtr handle,
        int axis, int keepPositive, float epsilon);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MeshGetCounts(IntPtr handle,
        uint* outVertices, uint* outTriangles);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MeshExportPositions(IntPtr handle,
        Vec3Raw* outPositions, uint capacity, uint* outCount);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl,
        ExactSpelling = true)]
    internal static extern int EngineAgent_MeshExportIndices(IntPtr handle,
        uint* outIndices, uint capacity, uint* outCount);

    internal static unsafe string ReadFixedUtf8(byte* pointer, int capacity)
    {
        int length = 0;
        while (length < capacity && pointer[length] != 0) length++;
        return length == 0
            ? string.Empty
            : System.Text.Encoding.UTF8.GetString(pointer, length);
    }

    internal static unsafe string ReadFixedUtf8(ReadOnlySpan<byte> buffer)
    {
        int length = 0;
        while (length < buffer.Length && buffer[length] != 0) length++;
        return length == 0
            ? string.Empty
            : System.Text.Encoding.UTF8.GetString(buffer[..length]);
    }
}
