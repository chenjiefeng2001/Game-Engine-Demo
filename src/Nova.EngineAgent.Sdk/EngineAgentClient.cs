using System.Numerics;
using System.Runtime.InteropServices;
using System.Text;

namespace Nova.EngineAgent.Sdk;

/// <summary>
/// Managed wrapper over the native EngineAgent C ABI (in-process, no IPC).
/// Each instance owns one native session; calls throw
/// <see cref="EngineAgentException"/> with the stable ABI error code when the
/// native boundary rejects an operation. The wrapper is not thread-safe; callers
/// must serialize access to one session (the same rule as the native ABI).
/// </summary>
public sealed unsafe class EngineAgentClient : IDisposable
{
    private IntPtr _handle;

    private EngineAgentClient(IntPtr handle)
    {
        _handle = handle;
    }

    public static int AbiVersion =>
        EngineAgentNative.EngineAgent_GetAbiVersion();

    public static bool TryResolveNative(out string? path) =>
        EngineAgentNativeLocator.TryLoad(out path);

    public static EngineAgentClient Create(EngineAgentOptions? options = null)
    {
        options ??= new EngineAgentOptions();
        ValidateOptions(options);
        var desc = default(EngineAgentNative.CreateDesc);
        desc.struct_size =
            (uint)Marshal.SizeOf<EngineAgentNative.CreateDesc>();
        desc.permission_mask = options.PermissionMask;
        desc.max_entities_per_transaction =
            options.MaxEntitiesPerTransaction;
        desc.max_step_milliseconds = options.MaxStepMilliseconds;
        WriteFixedUtf8(desc.actor_tag, EngineAgentLimits.ActorTagCapacity,
            options.ActorTag, nameof(options.ActorTag));
        var handle = EngineAgentNative.EngineAgent_Create(ref desc);
        if (handle == IntPtr.Zero)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                "session creation rejected (permissions, limits, or actor tag)");
        }
        return new EngineAgentClient(handle);
    }

    public bool IsDisposed => _handle == IntPtr.Zero;

    public void Dispose()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero) return;
        _handle = IntPtr.Zero;
        EngineAgentNative.EngineAgent_Destroy(handle);
    }

    public string ActorTag
    {
        get
        {
            var handle = RequireHandle();
            return ReadOutString(128,
                (buffer, cap) =>
                    EngineAgentNative.EngineAgent_GetActorTag(handle, buffer,
                        cap),
                "actor tag query failed");
        }
    }

    public uint PermissionMask
    {
        get
        {
            var handle = RequireHandle();
            ThrowIfFailed(
                EngineAgentNative.EngineAgent_GetPermissionMask(handle,
                    out var mask));
            return mask;
        }
    }

    public bool HasPermission(uint requiredMask)
    {
        var handle = RequireHandle();
        var code = EngineAgentNative.EngineAgent_CheckPermission(handle,
            requiredMask);
        if (code == EngineAgentErrorCodes.Ok) return true;
        if (code == EngineAgentErrorCodes.PermissionDenied) return false;
        throw CreateException(code);
    }

    public bool IsPreempted
    {
        get
        {
            var handle = RequireHandle();
            var code = EngineAgentNative.EngineAgent_IsPreempted(handle);
            if (code < 0) throw CreateException(code);
            return code != 0;
        }
    }

    public int EntityCount
    {
        get
        {
            var handle = RequireHandle();
            var code = EngineAgentNative.EngineAgent_GetEntityCount(handle);
            if (code < 0) throw CreateException(code);
            return code;
        }
    }

    public int AuditCount
    {
        get
        {
            var handle = RequireHandle();
            var code = EngineAgentNative.EngineAgent_GetAuditCount(handle);
            if (code < 0) throw CreateException(code);
            return code;
        }
    }

    public int SchemaCount
    {
        get
        {
            var handle = RequireHandle();
            var code = EngineAgentNative.EngineAgent_GetSchemaCount(handle);
            if (code < 0) throw CreateException(code);
            return code;
        }
    }

    public int ActionCount
    {
        get
        {
            var handle = RequireHandle();
            var code = EngineAgentNative.EngineAgent_GetActionCount(handle);
            if (code < 0) throw CreateException(code);
            return code;
        }
    }

    public int TraceCount
    {
        get
        {
            var handle = RequireHandle();
            var code = EngineAgentNative.EngineAgent_GetTraceCount(handle);
            if (code < 0) throw CreateException(code);
            return code;
        }
    }

    public EngineAgentEntityHandle CreateEntity(string name)
    {
        ValidateNoNul(name, nameof(name));
        var handle = RequireHandle();
        var raw = EngineAgentNative.EngineAgent_CreateEntity(handle, name);
        if (raw.value == 0) throw LastErrorException("entity creation failed");
        return new EngineAgentEntityHandle(raw.value);
    }

    public void DestroyEntity(EngineAgentEntityHandle entity)
    {
        var handle = RequireHandle();
        ThrowIfFailed(
            EngineAgentNative.EngineAgent_DestroyEntity(handle, entity.Raw));
    }

    public bool IsEntityHandleValid(EngineAgentEntityHandle entity)
    {
        var handle = RequireHandle();
        var code = EngineAgentNative.EngineAgent_IsEntityHandleValid(handle,
            entity.Raw);
        if (code < 0) throw CreateException(code);
        return code != 0;
    }

    public EngineAgentAuditEntry GetAuditEntry(int index)
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_GetAuditEntry(handle,
            index, out var entry));
        return new EngineAgentAuditEntry(
            entry.sequence,
            entry.status,
            entry.permission_mask,
            EngineAgentNative.ReadFixedUtf8(entry.actor_tag, 64),
            EngineAgentNative.ReadFixedUtf8(entry.action, 64));
    }

    public EngineAgentSchemaInfo GetSchema(int index)
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_GetSchemaInfo(handle,
            index, out var info));
        return new EngineAgentSchemaInfo(
            EngineAgentNative.ReadFixedUtf8(info.name, 64),
            info.field_count);
    }

    public EngineAgentSchemaFieldInfo GetSchemaField(int schemaIndex,
        int fieldIndex)
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_GetSchemaFieldInfo(handle,
            schemaIndex, fieldIndex, out var info));
        return new EngineAgentSchemaFieldInfo(
            EngineAgentNative.ReadFixedUtf8(info.name, 64),
            info.type,
            info.has_range != 0,
            info.required != 0,
            info.min_value,
            info.max_value);
    }

    public EngineAgentActionInfo GetAction(int index)
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_GetActionInfo(handle,
            index, out var info));
        return new EngineAgentActionInfo(
            EngineAgentNative.ReadFixedUtf8(info.name, 64),
            info.permission_mask,
            info.side_effects,
            EngineAgentNative.ReadFixedUtf8(info.precondition, 128),
            EngineAgentNative.ReadFixedUtf8(info.description, 256));
    }

    public void SetProjectRoot(string absoluteRoot)
    {
        ValidateNoNul(absoluteRoot, nameof(absoluteRoot));
        var handle = RequireHandle();
        ThrowIfFailed(
            EngineAgentNative.EngineAgent_SetProjectRoot(handle,
                absoluteRoot));
    }

    public string ValidatePath(string path)
    {
        ValidateNoNul(path, nameof(path));
        var handle = RequireHandle();
        return ReadOutString(512,
            (buffer, cap) =>
                EngineAgentNative.EngineAgent_ValidatePath(handle, path,
                    buffer, cap),
            "path validation failed");
    }

    public void BeginTransaction()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_BeginTransaction(handle));
    }

    public void CommitTransaction()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_CommitTransaction(handle));
    }

    public void CancelTransaction()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_CancelTransaction(handle));
    }

    public void RecordEntityModifications(uint count)
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_RecordEntityModifications(
            handle, count));
    }

    public void RecordStepTime(uint milliseconds)
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_RecordStepTime(handle,
            milliseconds));
    }

    public EngineAgentBudgetInfo BudgetInfo
    {
        get
        {
            var handle = RequireHandle();
            ThrowIfFailed(EngineAgentNative.EngineAgent_GetBudgetInfo(handle,
                out var info));
            return new EngineAgentBudgetInfo(
                info.transaction_active != 0,
                info.modified_entities,
                info.max_entities_per_transaction,
                info.last_step_milliseconds,
                info.max_step_milliseconds,
                info.step_violations);
        }
    }

    public void NotifyHumanInput()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_NotifyHumanInput(handle));
    }

    public void ClearPreemption()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_ClearPreemption(handle));
    }

    public void ConfigureStepper(ulong seed, float fixedDt)
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_ConfigureStepper(handle,
            seed, fixedDt));
    }

    public void StepFrames(uint frames)
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_StepFrames(handle,
            frames));
    }

    public EngineAgentStepInfo StepperInfo
    {
        get
        {
            var handle = RequireHandle();
            ThrowIfFailed(EngineAgentNative.EngineAgent_GetStepperInfo(handle,
                out var info));
            return new EngineAgentStepInfo(
                info.configured != 0,
                info.max_frames_per_call,
                info.seed,
                info.frame_index,
                info.state_hash,
                info.elapsed_seconds,
                info.fixed_dt);
        }
    }

    public EngineAgentBranchScope BeginBranch()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_ForkBranch(handle));
        return new EngineAgentBranchScope(this);
    }

    public EngineAgentBranchInfo BranchInfo
    {
        get
        {
            var handle = RequireHandle();
            ThrowIfFailed(EngineAgentNative.EngineAgent_GetBranchInfo(handle,
                out var info));
            return new EngineAgentBranchInfo(info.depth, info.max_depth,
                info.modifications);
        }
    }

    public void ClearDiffSummary()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_ClearDiffSummary(handle));
    }

    public EngineAgentDiffInfo DiffInfo
    {
        get
        {
            var handle = RequireHandle();
            ThrowIfFailed(EngineAgentNative.EngineAgent_GetDiffInfo(handle,
                out var info));
            return new EngineAgentDiffInfo(
                info.entity_count,
                info.property_count,
                info.log_count,
                info.pass_count,
                info.cpu_total_ms,
                info.gpu_total_ms);
        }
    }

    public void RecordPassTiming(string passName, bool isGpu,
        double milliseconds)
    {
        ValidateNoNul(passName, nameof(passName));
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_RecordPassTiming(handle,
            passName, isGpu ? 1 : 0, milliseconds));
    }

    public string ExportTraceJsonl()
    {
        var handle = RequireHandle();
        return ReadOutString(4096,
            (buffer, cap) =>
                EngineAgentNative.EngineAgent_ExportTraceJsonl(handle,
                    buffer, cap),
            "trace export failed");
    }

    public static ulong ReplayStepperTraceJsonl(string jsonl)
    {
        ValidateNoNul(jsonl, nameof(jsonl));
        var code = EngineAgentNative.EngineAgent_ReplayStepperTraceJsonl(jsonl,
            out var hash);
        if (code != EngineAgentErrorCodes.Ok)
            throw new EngineAgentException(code, DefaultErrorMessage(code));
        return hash;
    }

    public EngineAgentEntityHandle[] BatchCreateEntities(
        IReadOnlyList<EngineAgentBatchCreate> items)
    {
        ArgumentNullException.ThrowIfNull(items);
        CheckBatchCount(items.Count);
        var handle = RequireHandle();
        var count = items.Count;
        var native = new EngineAgentNative.BatchCreateDesc[count];
        var output = new EngineAgentNative.EntityHandleRaw[count];
        fixed (EngineAgentNative.BatchCreateDesc* itemsPtr = native)
        fixed (EngineAgentNative.EntityHandleRaw* outputPtr = output)
        {
            for (var i = 0; i < count; ++i)
            {
                FillBatchCreate(&itemsPtr[i], items[i]);
            }
            ThrowIfFailed(EngineAgentNative.EngineAgent_BatchCreateEntities(
                handle, itemsPtr, (uint)count, outputPtr));
        }
        var result = new EngineAgentEntityHandle[count];
        for (var i = 0; i < count; ++i)
            result[i] = new EngineAgentEntityHandle(output[i].value);
        return result;
    }

    public void BatchSetTransforms(
        IReadOnlyList<EngineAgentBatchTransform> items)
    {
        ArgumentNullException.ThrowIfNull(items);
        CheckBatchCount(items.Count);
        var handle = RequireHandle();
        var count = items.Count;
        var native = new EngineAgentNative.BatchTransformItem[count];
        fixed (EngineAgentNative.BatchTransformItem* itemsPtr = native)
        {
            for (var i = 0; i < count; ++i)
            {
                itemsPtr[i].handle = items[i].Handle.Value;
                itemsPtr[i].transform =
                    ToNativeTransform(items[i].Transform);
            }
            ThrowIfFailed(EngineAgentNative.EngineAgent_BatchSetTransforms(
                handle, itemsPtr, (uint)count));
        }
    }

    public void BatchSetProperties(
        IReadOnlyList<EngineAgentBatchProperty> items)
    {
        ArgumentNullException.ThrowIfNull(items);
        CheckBatchCount(items.Count);
        var handle = RequireHandle();
        var count = items.Count;
        var native = new EngineAgentNative.BatchPropertyItem[count];
        fixed (EngineAgentNative.BatchPropertyItem* itemsPtr = native)
        {
            for (var i = 0; i < count; ++i)
            {
                itemsPtr[i].handle = items[i].Handle.Value;
                WriteFixedUtf8(itemsPtr[i].key, 64, items[i].Key,
                    nameof(items));
                WriteFixedUtf8(itemsPtr[i].value, 128, items[i].Value,
                    nameof(items));
            }
            ThrowIfFailed(EngineAgentNative.EngineAgent_BatchSetProperties(
                handle, itemsPtr, (uint)count));
        }
    }

    public void BatchAlignEntities(
        IReadOnlyList<EngineAgentEntityHandle> handles, int axis,
        float targetValue)
    {
        ArgumentNullException.ThrowIfNull(handles);
        CheckBatchCount(handles.Count);
        var nativeHandle = RequireHandle();
        var count = handles.Count;
        var raw = new ulong[count];
        for (var i = 0; i < count; ++i) raw[i] = handles[i].Value;
        fixed (ulong* rawPtr = raw)
        {
            ThrowIfFailed(EngineAgentNative.EngineAgent_BatchAlignEntities(
                nativeHandle, rawPtr, (uint)count, axis, targetValue));
        }
    }

    public void BatchScatterEntities(
        IReadOnlyList<EngineAgentEntityHandle> handles, Vector3 origin,
        Vector3 spacing, int columns)
    {
        ArgumentNullException.ThrowIfNull(handles);
        CheckBatchCount(handles.Count);
        var nativeHandle = RequireHandle();
        var count = handles.Count;
        var raw = new ulong[count];
        for (var i = 0; i < count; ++i) raw[i] = handles[i].Value;
        var originValues = new[] { origin.X, origin.Y, origin.Z };
        var spacingValues = new[] { spacing.X, spacing.Y, spacing.Z };
        fixed (ulong* rawPtr = raw)
        fixed (float* originPtr = originValues)
        fixed (float* spacingPtr = spacingValues)
        {
            ThrowIfFailed(EngineAgentNative.EngineAgent_BatchScatterEntities(
                nativeHandle, rawPtr, (uint)count, originPtr, spacingPtr,
                columns));
        }
    }

    public EngineAgentTransform GetEntityTransform(
        EngineAgentEntityHandle entity)
    {
        var handle = RequireHandle();
        ThrowIfFailed(
            EngineAgentNative.EngineAgent_GetEntityTransform(handle,
                entity.Raw, out var raw));
        return new EngineAgentTransform(
            new Vector3(raw.position[0], raw.position[1], raw.position[2]),
            new Vector3(raw.rotation[0], raw.rotation[1], raw.rotation[2]),
            new Vector3(raw.scale[0], raw.scale[1], raw.scale[2]));
    }

    public string GetEntityProperty(EngineAgentEntityHandle entity,
        string key)
    {
        ValidateNoNul(key, nameof(key));
        if (key.Length == 0)
            throw new ArgumentException("Property key is required.",
                nameof(key));
        var handle = RequireHandle();
        return ReadOutString(256,
            (buffer, cap) =>
                EngineAgentNative.EngineAgent_GetEntityProperty(handle,
                    entity.Raw, key, buffer, cap),
            "entity property query failed");
    }

    public void PiePlay()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_PiePlay(handle));
    }

    public void PiePause()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_PiePause(handle));
    }

    public void PieStep()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_PieStep(handle));
    }

    public void PieStop()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_PieStop(handle));
    }

    public void PieInjectInput(IReadOnlyList<EngineAgentInputEvent> events)
    {
        ArgumentNullException.ThrowIfNull(events);
        if (events.Count == 0)
            throw new EngineAgentException(EngineAgentErrorCodes.InvalidArgument,
                "input batch is empty");
        if (events.Count > EngineAgentLimits.MaxPieInputEvents)
            throw new EngineAgentException(
                EngineAgentErrorCodes.BudgetExceeded,
                "input batch exceeds PIE queue capacity (4096)");
        var handle = RequireHandle();
        var count = events.Count;
        var native = new EngineAgentNative.InputEventDesc[count];
        for (var i = 0; i < count; ++i)
        {
            native[i].code = events[i].Code;
            native[i].value = events[i].Value;
            native[i].device = events[i].Device;
            native[i].action = events[i].Action;
        }
        fixed (EngineAgentNative.InputEventDesc* eventsPtr = native)
        {
            ThrowIfFailed(EngineAgentNative.EngineAgent_PieInjectInput(
                handle, eventsPtr, (uint)count));
        }
    }

    public EngineAgentPieInfo PieInfo
    {
        get
        {
            var handle = RequireHandle();
            ThrowIfFailed(EngineAgentNative.EngineAgent_GetPieInfo(handle,
                out var info));
            return new EngineAgentPieInfo(
                (EngineAgentPieState)info.state,
                info.step_requested != 0,
                info.frame_index,
                info.play_count,
                info.stop_count,
                info.input_pending,
                info.input_consumed);
        }
    }

    internal void CommitBranchInternal()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_CommitBranch(handle));
    }

    internal void RollbackBranchInternal()
    {
        var handle = RequireHandle();
        ThrowIfFailed(EngineAgentNative.EngineAgent_RollbackBranch(handle));
    }

    private IntPtr RequireHandle()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero)
            throw new ObjectDisposedException(nameof(EngineAgentClient));
        return handle;
    }

    private EngineAgentException CreateException(int code,
        string? fallbackMessage = null)
    {
        var message = fallbackMessage ?? DefaultErrorMessage(code);
        ulong auditSequence = 0;
        var handle = _handle;
        if (handle != IntPtr.Zero)
        {
            if (EngineAgentNative.EngineAgent_GetLastError(handle,
                    out var info) == EngineAgentErrorCodes.Ok &&
                info.status == code)
            {
                var nativeMessage =
                    EngineAgentNative.ReadFixedUtf8(info.message, 256);
                if (!string.IsNullOrEmpty(nativeMessage))
                    message = nativeMessage;
                auditSequence = info.audit_sequence;
            }
        }
        return new EngineAgentException(code, message, auditSequence);
    }

    private EngineAgentException LastErrorException(string fallback)
    {
        var handle = _handle;
        if (handle != IntPtr.Zero)
        {
            if (EngineAgentNative.EngineAgent_GetLastError(handle,
                    out var info) == EngineAgentErrorCodes.Ok &&
                info.status != EngineAgentErrorCodes.Ok)
            {
                var message =
                    EngineAgentNative.ReadFixedUtf8(info.message, 256);
                if (string.IsNullOrEmpty(message))
                    message = DefaultErrorMessage(info.status);
                return new EngineAgentException(info.status, message,
                    info.audit_sequence);
            }
        }
        return new EngineAgentException(EngineAgentErrorCodes.InvalidArgument,
            fallback);
    }

    private void ThrowIfFailed(int code, string? fallbackMessage = null)
    {
        if (code != EngineAgentErrorCodes.Ok)
            throw CreateException(code, fallbackMessage);
    }

    private string ReadOutString(int initialCapacity,
        Func<IntPtr, int, int> call, string fallbackMessage)
    {
        var capacity = initialCapacity > 0 ? initialCapacity : 256;
        for (var attempt = 0; attempt < 16; ++attempt)
        {
            var buffer = Marshal.AllocHGlobal(capacity);
            try
            {
                var code = call(buffer, capacity);
                if (code == EngineAgentErrorCodes.Ok)
                    return Marshal.PtrToStringUTF8(buffer) ?? string.Empty;
                if (code != EngineAgentErrorCodes.InvalidArgument)
                    throw CreateException(code, fallbackMessage);
            }
            finally
            {
                Marshal.FreeHGlobal(buffer);
            }
            if (capacity >= 64 * 1024 * 1024) break;
            capacity *= 2;
        }
        throw new EngineAgentException(EngineAgentErrorCodes.InvalidArgument,
            "output buffer too small for string result");
    }

    private static void CheckBatchCount(int count)
    {
        if (count <= 0 || count > EngineAgentLimits.MaxBatchItems)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                "batch count must be in [1, 100000]");
        }
    }

    private static void FillBatchCreate(
        EngineAgentNative.BatchCreateDesc* destination,
        EngineAgentBatchCreate item)
    {
        WriteFixedUtf8(destination->name, 64, item.Name, nameof(item.Name));
        destination->transform = ToNativeTransform(item.Transform);
    }

    private static EngineAgentNative.TransformRaw ToNativeTransform(
        EngineAgentTransform transform)
    {
        var raw = default(EngineAgentNative.TransformRaw);
        raw.position[0] = transform.Position.X;
        raw.position[1] = transform.Position.Y;
        raw.position[2] = transform.Position.Z;
        raw.rotation[0] = transform.Rotation.X;
        raw.rotation[1] = transform.Rotation.Y;
        raw.rotation[2] = transform.Rotation.Z;
        raw.scale[0] = transform.Scale.X;
        raw.scale[1] = transform.Scale.Y;
        raw.scale[2] = transform.Scale.Z;
        return raw;
    }

    private static void WriteFixedUtf8(byte* destination, int capacity,
        string value, string parameterName)
    {
        ArgumentNullException.ThrowIfNull(value, parameterName);
        ValidateNoNul(value, parameterName);
        var bytes = Encoding.UTF8.GetBytes(value);
        if (bytes.Length >= capacity)
        {
            throw new ArgumentException(
                $"UTF-8 length must be < {capacity - 1} bytes.",
                parameterName);
        }
        new Span<byte>(destination, capacity).Clear();
        bytes.AsSpan().CopyTo(new Span<byte>(destination, bytes.Length));
    }

    private static void ValidateNoNul(string value, string parameterName)
    {
        ArgumentNullException.ThrowIfNull(value, parameterName);
        if (value.Contains('\0'))
            throw new ArgumentException("Value contains embedded NUL.",
                parameterName);
    }

    private static void ValidateOptions(EngineAgentOptions options)
    {
        if (string.IsNullOrEmpty(options.ActorTag))
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                "actor tag must be non-empty and shorter than 64 bytes");
        }
        ValidateNoNul(options.ActorTag, nameof(options.ActorTag));
        if (Encoding.UTF8.GetByteCount(options.ActorTag) >=
            EngineAgentLimits.ActorTagCapacity)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                "actor tag must be shorter than 64 UTF-8 bytes");
        }
        if ((options.PermissionMask & ~EngineAgentPermissions.All) != 0)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                "permission mask contains unknown bits");
        }
        if (options.MaxEntitiesPerTransaction == 0 ||
            options.MaxEntitiesPerTransaction > 1000000)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                "max entities per transaction must be in [1, 1000000]");
        }
        if (options.MaxStepMilliseconds == 0 ||
            options.MaxStepMilliseconds > 60000)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                "max step milliseconds must be in [1, 60000]");
        }
    }

    internal static string DefaultErrorMessage(int code) => code switch
    {
        EngineAgentErrorCodes.Ok => "ok",
        EngineAgentErrorCodes.InvalidArgument => "invalid argument",
        EngineAgentErrorCodes.InvalidStructSize => "invalid struct size",
        EngineAgentErrorCodes.InvalidHandle => "invalid handle",
        EngineAgentErrorCodes.NotFound => "not found",
        EngineAgentErrorCodes.PermissionDenied => "permission denied",
        EngineAgentErrorCodes.BudgetExceeded => "budget exceeded",
        EngineAgentErrorCodes.Preempted => "preempted by human input",
        EngineAgentErrorCodes.PathRejected => "path rejected",
        EngineAgentErrorCodes.NotSupported => "not supported",
        EngineAgentErrorCodes.RuntimeException => "runtime exception",
        EngineAgentErrorCodes.ReplayMismatch => "replay mismatch",
        EngineAgentErrorCodes.InvalidState => "invalid state",
        _ => "unknown error"
    };
}

/// <summary>
/// RAII branch scope: forks on create, rolls back on Dispose unless Commit()
/// succeeded. Mirrors the C++ SDK BranchScope semantics.
/// </summary>
public sealed class EngineAgentBranchScope : IDisposable
{
    private EngineAgentClient? _client;
    private bool _active;

    internal EngineAgentBranchScope(EngineAgentClient client)
    {
        _client = client;
        _active = true;
    }

    public bool IsActive => _active;

    public void Commit()
    {
        if (!_active || _client is null)
        {
            throw new EngineAgentException(EngineAgentErrorCodes.InvalidState,
                "branch scope is not active");
        }
        _client.CommitBranchInternal();
        _active = false;
    }

    public void Rollback()
    {
        if (!_active || _client is null)
        {
            throw new EngineAgentException(EngineAgentErrorCodes.InvalidState,
                "branch scope is not active");
        }
        _client.RollbackBranchInternal();
        _active = false;
    }

    public void Dispose()
    {
        if (!_active) return;
        _active = false;
        var client = _client;
        _client = null;
        if (client is null) return;
        try
        {
            client.RollbackBranchInternal();
        }
        catch
        {
            // Dispose must not throw; a destroyed session/branch is already
            // cleaned up by the native side.
        }
    }
}
