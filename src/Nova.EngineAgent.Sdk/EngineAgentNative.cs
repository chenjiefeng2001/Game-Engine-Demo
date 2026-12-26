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
