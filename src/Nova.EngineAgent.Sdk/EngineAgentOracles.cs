using System.Numerics;
using System.Text;

namespace Nova.EngineAgent.Sdk;

public readonly record struct EngineAgentAabb(Vector3 Min, Vector3 Max);

public readonly record struct EngineAgentSpatialEntity(
    ulong Id,
    EngineAgentAabb Bounds);

public readonly record struct EngineAgentRaycastHit(
    ulong Id,
    float Distance,
    Vector3 Point,
    Vector3 Normal);

public readonly record struct EngineAgentAabbPair(ulong A, ulong B);

public readonly record struct EngineAgentAabbPenetration(
    ulong A,
    ulong B,
    Vector3 Normal,
    float Depth);

public readonly record struct EngineAgentSpatialOcclusion(
    bool Occluded,
    ulong OccluderId,
    float Distance);

public enum EngineAgentRelativeRelation : byte
{
    Disjoint = 0,
    Inside = 1,
    Overlapping = 2,
    Above = 3,
    Below = 4,
    Left = 5,
    Right = 6,
    InFront = 7,
    Behind = 8
}

public enum EngineAgentHealthSeverity : byte
{
    Info = 0,
    Warning = 1,
    Error = 2
}

public enum EngineAgentHealthIssueCode : byte
{
    MissingAssetGuid = 1,
    BrokenAssetReference = 2,
    ZeroWeightVertex = 3,
    NonNormalizedWeight = 4,
    UvOverlap = 5,
    UvStretch = 6,
    FlippedNormal = 7,
    NonManifoldEdge = 8,
    ShaderCompileError = 9,
    LargeScale = 10,
    InvalidScale = 11
}

public sealed record EngineAgentHealthEntity
{
    public ulong EntityId { get; init; }
    public string Name { get; init; } = string.Empty;
    public Vector3 Scale { get; init; } = Vector3.One;
    public uint MissingAssetRefs { get; init; }
    public uint BrokenAssetRefs { get; init; }
    public uint ZeroWeightVertices { get; init; }
    public uint NonNormalizedWeightVertices { get; init; }
    public uint UvOverlapCount { get; init; }
    public float UvMaxStretch { get; init; } = 1.0f;
    public uint FlippedNormals { get; init; }
    public uint NonManifoldEdges { get; init; }
}

public sealed record EngineAgentHealthShaderError
{
    public int NodeId { get; init; }
    public string Message { get; init; } = string.Empty;
}

public sealed record EngineAgentHealthIssue(
    ulong EntityId,
    EngineAgentHealthSeverity Severity,
    EngineAgentHealthIssueCode Code,
    string Subject,
    string Detail,
    string SuggestedActionId);

internal static unsafe class EngineAgentOracleInterop
{
    internal const int MaxSpatialEntities = 100000;
    internal const int MaxSpatialPairEntities = 1024;
    internal const int MaxHealthEntities = 100000;
    internal const int MaxHealthShaderErrors = 100000;

    internal static void Throw(int code)
    {
        if (code != EngineAgentErrorCodes.Ok)
        {
            throw new EngineAgentException(code,
                EngineAgentClient.DefaultErrorMessage(code));
        }
    }

    internal static void RequireCount(int count, int max, string label)
    {
        if (count < 0 || count > max)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                $"{label} count exceeds limit {max}");
        }
    }

    internal static EngineAgentNative.Vec3Raw ToRaw(Vector3 value) =>
        new() { x = value.X, y = value.Y, z = value.Z };

    internal static EngineAgentNative.AabbRaw ToRaw(EngineAgentAabb value) =>
        new() { min = ToRaw(value.Min), max = ToRaw(value.Max) };

    internal static EngineAgentNative.SpatialEntityRaw[] ToRaw(
        IReadOnlyList<EngineAgentSpatialEntity> entities, int max)
    {
        ArgumentNullException.ThrowIfNull(entities);
        RequireCount(entities.Count, max, "spatial entity");
        var result = new EngineAgentNative.SpatialEntityRaw[entities.Count];
        for (var i = 0; i < result.Length; ++i)
        {
            result[i].id = entities[i].Id;
            result[i].bounds = ToRaw(entities[i].Bounds);
        }
        return result;
    }

    internal static void WriteFixedUtf8(byte* destination, int capacity,
        string? value, bool requireNonEmpty, string label)
    {
        if (value is null)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                $"{label} is required");
        }
        if (requireNonEmpty && value.Length == 0)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                $"{label} must be non-empty");
        }
        if (value.Contains('\0'))
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                $"{label} contains embedded NUL");
        }
        var bytes = Encoding.UTF8.GetBytes(value);
        if (bytes.Length >= capacity)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                $"{label} UTF-8 length must be < {capacity} bytes");
        }
        new Span<byte>(destination, capacity).Clear();
        bytes.AsSpan().CopyTo(new Span<byte>(destination, bytes.Length));
    }

    internal static Vector3 FromRaw(EngineAgentNative.Vec3Raw value) =>
        new(value.x, value.y, value.z);
}

public static unsafe class EngineAgentSpatialOracle
{
    public static EngineAgentRaycastHit[] Raycast(
        Vector3 origin,
        Vector3 direction,
        IReadOnlyList<EngineAgentSpatialEntity> entities,
        float maxDistance)
    {
        var native = EngineAgentOracleInterop.ToRaw(
            entities, EngineAgentOracleInterop.MaxSpatialEntities);
        var nativeOrigin = EngineAgentOracleInterop.ToRaw(origin);
        var nativeDirection = EngineAgentOracleInterop.ToRaw(direction);
        fixed (EngineAgentNative.SpatialEntityRaw* entitiesPtr = native)
        {
            uint count = 0;
            EngineAgentOracleInterop.Throw(
                EngineAgentNative.EngineAgent_SpatialRaycast(
                    &nativeOrigin, &nativeDirection, entitiesPtr,
                    (uint)native.Length, maxDistance, null, 0, &count));
            if (count == 0) return Array.Empty<EngineAgentRaycastHit>();
            var hits = new EngineAgentNative.RaycastHitRaw[count];
            uint written = 0;
            fixed (EngineAgentNative.RaycastHitRaw* hitsPtr = hits)
            {
                EngineAgentOracleInterop.Throw(
                    EngineAgentNative.EngineAgent_SpatialRaycast(
                        &nativeOrigin, &nativeDirection, entitiesPtr,
                        (uint)native.Length, maxDistance, hitsPtr, count,
                        &written));
            }
            if (written != count)
            {
                throw new EngineAgentException(
                    EngineAgentErrorCodes.InvalidArgument,
                    "oracle result count changed between queries");
            }
            var result = new EngineAgentRaycastHit[count];
            for (var i = 0; i < result.Length; ++i)
            {
                result[i] = new EngineAgentRaycastHit(
                    hits[i].id,
                    hits[i].distance,
                    EngineAgentOracleInterop.FromRaw(hits[i].point),
                    EngineAgentOracleInterop.FromRaw(hits[i].normal));
            }
            return result;
        }
    }

    public static EngineAgentAabbPair[] FindAabbOverlaps(
        IReadOnlyList<EngineAgentSpatialEntity> entities)
    {
        var native = EngineAgentOracleInterop.ToRaw(
            entities, EngineAgentOracleInterop.MaxSpatialPairEntities);
        fixed (EngineAgentNative.SpatialEntityRaw* entitiesPtr = native)
        {
            uint count = 0;
            EngineAgentOracleInterop.Throw(
                EngineAgentNative.EngineAgent_SpatialFindAabbOverlaps(
                    entitiesPtr, (uint)native.Length, null, 0, &count));
            if (count == 0) return Array.Empty<EngineAgentAabbPair>();
            var pairs = new EngineAgentNative.AabbPairRaw[count];
            uint written = 0;
            fixed (EngineAgentNative.AabbPairRaw* pairsPtr = pairs)
            {
                EngineAgentOracleInterop.Throw(
                    EngineAgentNative.EngineAgent_SpatialFindAabbOverlaps(
                        entitiesPtr, (uint)native.Length, pairsPtr, count,
                        &written));
            }
            if (written != count)
                throw new EngineAgentException(
                    EngineAgentErrorCodes.InvalidArgument,
                    "oracle result count changed between queries");
            var result = new EngineAgentAabbPair[count];
            for (var i = 0; i < result.Length; ++i)
                result[i] = new EngineAgentAabbPair(pairs[i].a, pairs[i].b);
            return result;
        }
    }

    public static EngineAgentAabbPenetration[] FindAabbPenetrations(
        IReadOnlyList<EngineAgentSpatialEntity> entities)
    {
        var native = EngineAgentOracleInterop.ToRaw(
            entities, EngineAgentOracleInterop.MaxSpatialPairEntities);
        fixed (EngineAgentNative.SpatialEntityRaw* entitiesPtr = native)
        {
            uint count = 0;
            EngineAgentOracleInterop.Throw(
                EngineAgentNative.EngineAgent_SpatialFindAabbPenetrations(
                    entitiesPtr, (uint)native.Length, null, 0, &count));
            if (count == 0) return Array.Empty<EngineAgentAabbPenetration>();
            var items = new EngineAgentNative.AabbPenetrationRaw[count];
            uint written = 0;
            fixed (EngineAgentNative.AabbPenetrationRaw* itemsPtr = items)
            {
                EngineAgentOracleInterop.Throw(
                    EngineAgentNative.EngineAgent_SpatialFindAabbPenetrations(
                        entitiesPtr, (uint)native.Length, itemsPtr, count,
                        &written));
            }
            if (written != count)
                throw new EngineAgentException(
                    EngineAgentErrorCodes.InvalidArgument,
                    "oracle result count changed between queries");
            var result = new EngineAgentAabbPenetration[count];
            for (var i = 0; i < result.Length; ++i)
            {
                result[i] = new EngineAgentAabbPenetration(
                    items[i].a,
                    items[i].b,
                    EngineAgentOracleInterop.FromRaw(items[i].normal),
                    items[i].depth);
            }
            return result;
        }
    }

    public static ulong[] FindFloatingEntities(
        IReadOnlyList<EngineAgentSpatialEntity> entities,
        float groundY,
        float tolerance)
    {
        var native = EngineAgentOracleInterop.ToRaw(
            entities, EngineAgentOracleInterop.MaxSpatialEntities);
        fixed (EngineAgentNative.SpatialEntityRaw* entitiesPtr = native)
        {
            uint count = 0;
            EngineAgentOracleInterop.Throw(
                EngineAgentNative.EngineAgent_SpatialFindFloatingEntities(
                    entitiesPtr, (uint)native.Length, groundY, tolerance,
                    null, 0, &count));
            if (count == 0) return Array.Empty<ulong>();
            var ids = new ulong[count];
            uint written = 0;
            fixed (ulong* idsPtr = ids)
            {
                EngineAgentOracleInterop.Throw(
                    EngineAgentNative.EngineAgent_SpatialFindFloatingEntities(
                        entitiesPtr, (uint)native.Length, groundY, tolerance,
                        idsPtr, count, &written));
            }
            if (written != count)
                throw new EngineAgentException(
                    EngineAgentErrorCodes.InvalidArgument,
                    "oracle result count changed between queries");
            return ids;
        }
    }

    public static bool IsSupported(
        EngineAgentAabb box,
        ulong selfId,
        IReadOnlyList<EngineAgentSpatialEntity> others,
        float groundY,
        float tolerance)
    {
        var native = EngineAgentOracleInterop.ToRaw(
            others, EngineAgentOracleInterop.MaxSpatialEntities);
        var nativeBox = EngineAgentOracleInterop.ToRaw(box);
        fixed (EngineAgentNative.SpatialEntityRaw* othersPtr = native)
        {
            int supported = 0;
            EngineAgentOracleInterop.Throw(
                EngineAgentNative.EngineAgent_SpatialIsSupported(
                    &nativeBox, selfId, othersPtr, (uint)native.Length,
                    groundY, tolerance, &supported));
            return supported != 0;
        }
    }

    public static EngineAgentRelativeRelation ClassifyRelation(
        EngineAgentAabb subject,
        EngineAgentAabb reference,
        Vector3 viewForward)
    {
        var nativeSubject = EngineAgentOracleInterop.ToRaw(subject);
        var nativeReference = EngineAgentOracleInterop.ToRaw(reference);
        var nativeForward = EngineAgentOracleInterop.ToRaw(viewForward);
        byte relation = 0;
        EngineAgentOracleInterop.Throw(
            EngineAgentNative.EngineAgent_SpatialClassifyRelation(
                &nativeSubject, &nativeReference, &nativeForward,
                &relation));
        return (EngineAgentRelativeRelation)relation;
    }

    public static ulong[] FindAabbsInFrustum(
        IReadOnlyList<EngineAgentSpatialEntity> entities,
        ReadOnlySpan<float> columnMajorViewProjection)
    {
        if (columnMajorViewProjection.Length != 16)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                "view-projection matrix must have 16 elements");
        }
        var native = EngineAgentOracleInterop.ToRaw(
            entities, EngineAgentOracleInterop.MaxSpatialEntities);
        var matrix = stackalloc float[16];
        for (var i = 0; i < 16; ++i)
            matrix[i] = columnMajorViewProjection[i];
        fixed (EngineAgentNative.SpatialEntityRaw* entitiesPtr = native)
        {
            uint count = 0;
            EngineAgentOracleInterop.Throw(
                EngineAgentNative.EngineAgent_SpatialFindAabbsInFrustum(
                    entitiesPtr, (uint)native.Length, matrix, null, 0,
                    &count));
            if (count == 0) return Array.Empty<ulong>();
            var ids = new ulong[count];
            uint written = 0;
            fixed (ulong* idsPtr = ids)
            {
                EngineAgentOracleInterop.Throw(
                    EngineAgentNative.EngineAgent_SpatialFindAabbsInFrustum(
                        entitiesPtr, (uint)native.Length, matrix, idsPtr,
                        count, &written));
            }
            if (written != count)
                throw new EngineAgentException(
                    EngineAgentErrorCodes.InvalidArgument,
                    "oracle result count changed between queries");
            return ids;
        }
    }

    public static EngineAgentSpatialOcclusion QueryOcclusion(
        Vector3 observer,
        EngineAgentAabb target,
        IReadOnlyList<EngineAgentSpatialEntity> occluders)
    {
        var native = EngineAgentOracleInterop.ToRaw(
            occluders, EngineAgentOracleInterop.MaxSpatialEntities);
        var nativeObserver = EngineAgentOracleInterop.ToRaw(observer);
        var nativeTarget = EngineAgentOracleInterop.ToRaw(target);
        EngineAgentNative.SpatialOcclusionRaw result = default;
        result.struct_size =
            (uint)System.Runtime.InteropServices.Marshal.SizeOf<
                EngineAgentNative.SpatialOcclusionRaw>();
        fixed (EngineAgentNative.SpatialEntityRaw* occludersPtr = native)
        {
            EngineAgentOracleInterop.Throw(
                EngineAgentNative.EngineAgent_SpatialQueryOcclusion(
                    &nativeObserver, &nativeTarget, occludersPtr,
                    (uint)native.Length, &result));
        }
        return new EngineAgentSpatialOcclusion(
            result.occluded != 0, result.occluder_id, result.distance);
    }
}

public static unsafe class EngineAgentHealthOracle
{
    public static EngineAgentHealthIssue[] CollectIssues(
        IReadOnlyList<EngineAgentHealthEntity> entities,
        IReadOnlyList<EngineAgentHealthShaderError>? shaderErrors = null,
        float scaleMin = 0.001f,
        float scaleMax = 100.0f,
        float maxUvStretch = 3.0f)
    {
        ArgumentNullException.ThrowIfNull(entities);
        shaderErrors ??= Array.Empty<EngineAgentHealthShaderError>();
        EngineAgentOracleInterop.RequireCount(
            entities.Count, EngineAgentOracleInterop.MaxHealthEntities,
            "health entity");
        EngineAgentOracleInterop.RequireCount(
            shaderErrors.Count,
            EngineAgentOracleInterop.MaxHealthShaderErrors,
            "health shader error");
        var nativeEntities =
            new EngineAgentNative.HealthEntityRaw[entities.Count];
        for (var i = 0; i < nativeEntities.Length; ++i)
        {
            var source = entities[i];
            nativeEntities[i].entity_id = source.EntityId;
            fixed (byte* name = nativeEntities[i].name)
            {
                EngineAgentOracleInterop.WriteFixedUtf8(
                    name, 128, source.Name, false, "health entity name");
            }
            nativeEntities[i].scale[0] = source.Scale.X;
            nativeEntities[i].scale[1] = source.Scale.Y;
            nativeEntities[i].scale[2] = source.Scale.Z;
            nativeEntities[i].missing_asset_refs = source.MissingAssetRefs;
            nativeEntities[i].broken_asset_refs = source.BrokenAssetRefs;
            nativeEntities[i].zero_weight_vertices =
                source.ZeroWeightVertices;
            nativeEntities[i].non_normalized_weight_vertices =
                source.NonNormalizedWeightVertices;
            nativeEntities[i].uv_overlap_count = source.UvOverlapCount;
            nativeEntities[i].uv_max_stretch = source.UvMaxStretch;
            nativeEntities[i].flipped_normals = source.FlippedNormals;
            nativeEntities[i].non_manifold_edges = source.NonManifoldEdges;
        }
        var nativeErrors =
            new EngineAgentNative.HealthShaderErrorRaw[shaderErrors.Count];
        for (var i = 0; i < nativeErrors.Length; ++i)
        {
            var source = shaderErrors[i];
            nativeErrors[i].node_id = source.NodeId;
            fixed (byte* message = nativeErrors[i].message)
            {
                EngineAgentOracleInterop.WriteFixedUtf8(
                    message, 256, source.Message, true,
                    "shader error message");
            }
        }
        fixed (EngineAgentNative.HealthEntityRaw* entitiesPtr =
                   nativeEntities)
        fixed (EngineAgentNative.HealthShaderErrorRaw* errorsPtr =
                   nativeErrors)
        {
            uint count = 0;
            EngineAgentOracleInterop.Throw(
                EngineAgentNative.EngineAgent_HealthCollectIssues(
                    entitiesPtr, (uint)nativeEntities.Length, errorsPtr,
                    (uint)nativeErrors.Length, scaleMin, scaleMax,
                    maxUvStretch, null, 0, &count));
            if (count == 0) return Array.Empty<EngineAgentHealthIssue>();
            var nativeIssues =
                new EngineAgentNative.HealthIssueDescRaw[count];
            uint written = 0;
            fixed (EngineAgentNative.HealthIssueDescRaw* issuesPtr =
                       nativeIssues)
            {
                EngineAgentOracleInterop.Throw(
                    EngineAgentNative.EngineAgent_HealthCollectIssues(
                        entitiesPtr, (uint)nativeEntities.Length, errorsPtr,
                        (uint)nativeErrors.Length, scaleMin, scaleMax,
                        maxUvStretch, issuesPtr, count, &written));
            }
            if (written != count)
                throw new EngineAgentException(
                    EngineAgentErrorCodes.InvalidArgument,
                    "oracle result count changed between queries");
            var result = new EngineAgentHealthIssue[count];
            for (var i = 0; i < result.Length; ++i)
            {
                var issue = nativeIssues[i];
                result[i] = new EngineAgentHealthIssue(
                    issue.entity_id,
                    (EngineAgentHealthSeverity)issue.severity,
                    (EngineAgentHealthIssueCode)issue.code,
                    EngineAgentNative.ReadFixedUtf8(issue.subject, 64),
                    EngineAgentNative.ReadFixedUtf8(issue.detail, 256),
                    EngineAgentNative.ReadFixedUtf8(
                        issue.suggested_action_id, 64));
            }
            return result;
        }
    }
}
