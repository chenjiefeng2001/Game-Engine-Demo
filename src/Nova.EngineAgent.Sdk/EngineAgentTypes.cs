using System.Numerics;

namespace Nova.EngineAgent.Sdk;

public static class EngineAgentErrorCodes
{
    public const int Ok = 0;
    public const int InvalidArgument = -1;
    public const int InvalidStructSize = -2;
    public const int InvalidHandle = -3;
    public const int NotFound = -4;
    public const int PermissionDenied = -5;
    public const int BudgetExceeded = -6;
    public const int Preempted = -7;
    public const int PathRejected = -8;
    public const int NotSupported = -9;
    public const int RuntimeException = -10;
    public const int ReplayMismatch = -11;
    public const int InvalidState = -12;
}

public static class EngineAgentPermissions
{
    public const uint ReadOnly = 1u << 0;
    public const uint SceneAuthoring = 1u << 1;
    public const uint AssetPipeline = 1u << 2;
    public const uint ShaderCompile = 1u << 3;
    public const uint RuntimePlay = 1u << 4;
    public const uint FileIo = 1u << 5;
    public const uint All = ReadOnly | SceneAuthoring | AssetPipeline |
                           ShaderCompile | RuntimePlay | FileIo;
}

public static class EngineAgentLimits
{
    public const int MaxBatchItems = 100000;
    public const int MaxPieInputEvents = 4096;
    public const int ActorTagCapacity = 64;
}

public sealed class EngineAgentException : Exception
{
    public EngineAgentException(
        int code,
        string message,
        ulong auditSequence = 0,
        Exception? innerException = null)
        : base(message, innerException)
    {
        Code = code;
        AuditSequence = auditSequence;
    }

    public int Code { get; }
    public ulong AuditSequence { get; }
}

public sealed class EngineAgentOptions
{
    public uint PermissionMask { get; init; } =
        EngineAgentPermissions.ReadOnly | EngineAgentPermissions.SceneAuthoring;
    public uint MaxEntitiesPerTransaction { get; init; } = 1024u;
    public uint MaxStepMilliseconds { get; init; } = 16u;
    public string ActorTag { get; init; } = "agent:default";
}

public readonly record struct EngineAgentEntityHandle(ulong Value)
{
    public bool IsValid => Value != 0;
    public static EngineAgentEntityHandle Invalid => default;
    internal EngineAgentNative.EntityHandleRaw Raw => new() { value = Value };
}

public readonly record struct EngineAgentAssetHandle(ulong Value)
{
    public bool IsValid => Value != 0;
}

public readonly record struct EngineAgentNodeHandle(ulong Value)
{
    public bool IsValid => Value != 0;
}

public readonly record struct EngineAgentBoneHandle(ulong Value)
{
    public bool IsValid => Value != 0;
}

public readonly record struct EngineAgentTrackHandle(ulong Value)
{
    public bool IsValid => Value != 0;
}

public readonly record struct EngineAgentTransform(
    Vector3 Position,
    Vector3 Rotation,
    Vector3 Scale)
{
    public static EngineAgentTransform Identity => new(
        Vector3.Zero, Vector3.Zero, Vector3.One);

    public static EngineAgentTransform At(float x, float y, float z) => new(
        new Vector3(x, y, z), Vector3.Zero, Vector3.One);
}

public readonly record struct EngineAgentBatchCreate(
    string Name,
    EngineAgentTransform Transform);

public readonly record struct EngineAgentBatchTransform(
    EngineAgentEntityHandle Handle,
    EngineAgentTransform Transform);

public readonly record struct EngineAgentBatchProperty(
    EngineAgentEntityHandle Handle,
    string Key,
    string Value);

public readonly record struct EngineAgentInputEvent(
    int Code,
    float Value,
    byte Device,
    byte Action);

public enum EngineAgentPieState
{
    Stopped = 0,
    Playing = 1,
    Paused = 2
}

public sealed record EngineAgentPieInfo(
    EngineAgentPieState State,
    bool StepRequested,
    ulong FrameIndex,
    ulong PlayCount,
    ulong StopCount,
    ulong InputPending,
    ulong InputConsumed);

public sealed record EngineAgentBudgetInfo(
    bool TransactionActive,
    uint ModifiedEntities,
    uint MaxEntitiesPerTransaction,
    uint LastStepMilliseconds,
    uint MaxStepMilliseconds,
    uint StepViolations);

public sealed record EngineAgentStepInfo(
    bool Configured,
    uint MaxFramesPerCall,
    ulong Seed,
    ulong FrameIndex,
    ulong StateHash,
    double ElapsedSeconds,
    float FixedDt);

public sealed record EngineAgentBranchInfo(
    uint Depth,
    uint MaxDepth,
    ulong Modifications);

public sealed record EngineAgentAuditEntry(
    ulong Sequence,
    int Status,
    uint PermissionMask,
    string ActorTag,
    string Action);

public sealed record EngineAgentSchemaFieldInfo(
    string Name,
    byte Type,
    bool HasRange,
    bool Required,
    double MinValue,
    double MaxValue);

public sealed record EngineAgentSchemaInfo(string Name, int FieldCount);

public sealed record EngineAgentActionInfo(
    string Name,
    uint PermissionMask,
    uint SideEffects,
    string Precondition,
    string Description);

public sealed record EngineAgentDiffInfo(
    uint EntityCount,
    uint PropertyCount,
    uint LogCount,
    uint PassCount,
    double CpuTotalMilliseconds,
    double GpuTotalMilliseconds);
