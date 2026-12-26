using System.Numerics;
using System.Text;

namespace Nova.EngineAgent.Sdk;

public enum EngineAgentUvProjection
{
    Box = 0,
    PlanarX = 1,
    PlanarY = 2,
    PlanarZ = 3,
    CylindricalX = 4,
    CylindricalY = 5,
    CylindricalZ = 6,
    SphericalX = 7,
    SphericalY = 8,
    SphericalZ = 9
}

public enum EngineAgentAnimationPropertyType
{
    Float = 0,
    Vec2 = 1,
    Vec3 = 2,
    Vec4 = 3
}

public enum EngineAgentSculptBrushType
{
    Draw = 0,
    Inflate = 1,
    Smooth = 2,
    Pinch = 3,
    Flatten = 4,
    Grab = 5,
    Clay = 6,
    Scrape = 7,
    Mask = 8,
    Crease = 9
}

public enum EngineAgentMeshPrimitive
{
    Cube = 0,
    Sphere = 1,
    Plane = 2,
    Cylinder = 3
}

public readonly record struct EngineAgentUvMetrics(
    uint DegenerateFaces,
    uint OverlappingFaces,
    float MaxAreaDistortion,
    float MaxAngleDistortionDegrees,
    float MaxOverlapFraction);

public readonly record struct EngineAgentMaterialIssue(
    uint Severity,
    uint NodeId,
    uint LinkId,
    string Code,
    string Message);

public sealed record EngineAgentMaterialCompileResult(
    bool Compiled,
    string Glsl,
    IReadOnlyList<EngineAgentMaterialIssue> Issues);

public readonly record struct EngineAgentAnimationPose(
    Vector3 Position,
    Vector3 Rotation,
    Vector3 Scale,
    bool HasPosition,
    bool HasRotation,
    bool HasScale);

public readonly record struct EngineAgentMeshCounts(
    uint VertexCount,
    uint TriangleCount);

public readonly record struct EngineAgentSculptBrush(
    EngineAgentSculptBrushType Type,
    Vector3 Center,
    float Radius,
    float Strength)
{
    public float Falloff { get; init; } = 2.0f;
    public Vector3 GrabDelta { get; init; }
    public Vector3 FlattenNormal { get; init; } = Vector3.UnitY;
    public uint MirrorMask { get; init; }
}

public readonly record struct EngineAgentSculptVertex(
    Vector3 Position,
    Vector3 Normal,
    float Mask,
    bool Locked);

public readonly record struct EngineAgentDomainMeshStats(
    uint VertexCount,
    uint TriangleCount,
    float SurfaceArea,
    float SignedVolume,
    Vector3 BoundsMin,
    Vector3 BoundsMax,
    bool IsClosedManifold)
{
    public Vector3 BoundsSize => BoundsMax - BoundsMin;
}

internal static unsafe class EngineAgentDomainInterop
{
    internal const int MaxVertices = 100000;

    internal static void ThrowIfFailed(int code)
    {
        if (code != EngineAgentErrorCodes.Ok)
        {
            throw new EngineAgentException(code,
                EngineAgentClient.DefaultErrorMessage(code));
        }
    }

    internal static EngineAgentException Invalid(string message) =>
        new(EngineAgentErrorCodes.InvalidArgument, message);

    internal static void RequireVertexCount(int count, bool requireNonEmpty,
        string label)
    {
        if ((requireNonEmpty && count <= 0) || count < 0 ||
            count > MaxVertices)
        {
            throw Invalid($"{label} count out of range");
        }
    }

    internal static EngineAgentNative.Vec3Raw ToRaw(Vector3 value) =>
        new() { x = value.X, y = value.Y, z = value.Z };

    internal static Vector3 FromRaw(EngineAgentNative.Vec3Raw value) =>
        new(value.x, value.y, value.z);

    internal static EngineAgentNative.Vec3Raw[] ToRaw(
        IReadOnlyList<Vector3> values, string label, bool requireNonEmpty = true)
    {
        ArgumentNullException.ThrowIfNull(values);
        RequireVertexCount(values.Count, requireNonEmpty, label);
        var result = new EngineAgentNative.Vec3Raw[values.Count];
        for (var i = 0; i < result.Length; ++i)
            result[i] = ToRaw(values[i]);
        return result;
    }

    internal static uint[] ToIndexArray(IReadOnlyList<int> indices,
        string label)
    {
        ArgumentNullException.ThrowIfNull(indices);
        if (indices.Count == 0 || indices.Count % 3 != 0 ||
            indices.Count > MaxVertices * 6)
        {
            throw Invalid($"{label} must be a non-empty triangle list");
        }
        var result = new uint[indices.Count];
        for (var i = 0; i < result.Length; ++i)
        {
            if (indices[i] < 0)
                throw Invalid($"{label} contains a negative index");
            result[i] = (uint)indices[i];
        }
        return result;
    }

    internal static uint[] ToUIntArray(IReadOnlyList<int> values, string label,
        int maxCount)
    {
        ArgumentNullException.ThrowIfNull(values);
        if (values.Count == 0 || values.Count > maxCount)
            throw Invalid($"{label} count out of range");
        var result = new uint[values.Count];
        for (var i = 0; i < result.Length; ++i)
        {
            if (values[i] < 0)
                throw Invalid($"{label} contains a negative index");
            result[i] = (uint)values[i];
        }
        return result;
    }

    internal static string ReadFixedUtf8(byte* pointer, int capacity)
    {
        var length = 0;
        while (length < capacity && pointer[length] != 0) length++;
        return length == 0
            ? string.Empty
            : Encoding.UTF8.GetString(pointer, length);
    }

    internal static void ThrowCountChanged() =>
        throw Invalid("domain result count changed between queries");
}

public sealed unsafe class EngineAgentUvAdapter : IDisposable
{
    private IntPtr _handle;

    public EngineAgentUvAdapter(
        IReadOnlyList<Vector3> positions,
        IReadOnlyList<int> indices,
        IReadOnlyList<Vector2>? uvs = null)
    {
        ArgumentNullException.ThrowIfNull(positions);
        EngineAgentDomainInterop.RequireVertexCount(positions.Count, true,
            "uv vertex");
        if (uvs is not null && uvs.Count != positions.Count)
            throw EngineAgentDomainInterop.Invalid(
                "uvs length must match positions");
        var rawPositions = EngineAgentDomainInterop.ToRaw(positions,
            "uv vertex");
        var rawIndices = EngineAgentDomainInterop.ToIndexArray(indices,
            "indices");
        for (var i = 0; i < rawIndices.Length; ++i)
        {
            if (rawIndices[i] >= rawPositions.Length)
                throw EngineAgentDomainInterop.Invalid(
                    "index out of range");
        }
        float[]? rawUvs = null;
        if (uvs is not null)
        {
            rawUvs = new float[uvs.Count * 2];
            for (var i = 0; i < uvs.Count; ++i)
            {
                rawUvs[i * 2] = uvs[i].X;
                rawUvs[i * 2 + 1] = uvs[i].Y;
            }
        }
        if (rawUvs is null)
        {
            fixed (EngineAgentNative.Vec3Raw* positionsPtr = rawPositions)
            fixed (uint* indicesPtr = rawIndices)
            {
                _handle = EngineAgentNative.EngineAgent_UvCreate(
                    positionsPtr, (uint)rawPositions.Length, indicesPtr,
                    (uint)rawIndices.Length, null);
            }
        }
        else
        {
            fixed (EngineAgentNative.Vec3Raw* positionsPtr = rawPositions)
            fixed (uint* indicesPtr = rawIndices)
            fixed (float* uvsPtr = rawUvs)
            {
                _handle = EngineAgentNative.EngineAgent_UvCreate(
                    positionsPtr, (uint)rawPositions.Length, indicesPtr,
                    (uint)rawIndices.Length, uvsPtr);
            }
        }
        if (_handle == IntPtr.Zero)
        {
            throw EngineAgentDomainInterop.Invalid(
                "UV adapter creation failed");
        }
    }

    public bool IsDisposed => _handle == IntPtr.Zero;

    public void Dispose()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero) return;
        _handle = IntPtr.Zero;
        EngineAgentNative.EngineAgent_UvDestroy(handle);
    }

    public EngineAgentUvMetrics Analyze()
    {
        var handle = RequireHandle();
        EngineAgentNative.UvMetricsRaw raw = default;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_UvAnalyze(handle, &raw));
        return FromRaw(raw);
    }

    public EngineAgentUvMetrics Repair(
        EngineAgentUvProjection projection,
        float padding = 0.01f,
        float maxAreaDistortion = 1.0f,
        float maxAngleDistortionDegrees = 15.0f,
        float maxOverlapFraction = 1e-4f)
    {
        var handle = RequireHandle();
        EngineAgentNative.UvMetricsRaw raw = default;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_UvRepair(handle, (int)projection,
                padding, maxAreaDistortion, maxAngleDistortionDegrees,
                maxOverlapFraction, &raw));
        return FromRaw(raw);
    }

    public Vector2[] GetUvs()
    {
        var handle = RequireHandle();
        uint count = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_UvGetUvs(handle, null, 0, &count));
        if (count == 0) return Array.Empty<Vector2>();
        var flat = new float[count * 2];
        fixed (float* flatPtr = flat)
        {
            uint written = 0;
            EngineAgentDomainInterop.ThrowIfFailed(
                EngineAgentNative.EngineAgent_UvGetUvs(handle, flatPtr,
                    count, &written));
            if (written != count)
                EngineAgentDomainInterop.ThrowCountChanged();
        }
        var result = new Vector2[count];
        for (var i = 0; i < result.Length; ++i)
            result[i] = new Vector2(flat[i * 2], flat[i * 2 + 1]);
        return result;
    }

    private IntPtr RequireHandle()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero)
            throw new ObjectDisposedException(nameof(EngineAgentUvAdapter));
        return handle;
    }

    private static EngineAgentUvMetrics FromRaw(
        EngineAgentNative.UvMetricsRaw raw) =>
        new(raw.degenerate_faces, raw.overlapping_faces,
            raw.max_area_distortion, raw.max_angle_distortion_degrees,
            raw.max_overlap_fraction);
}

public sealed unsafe class EngineAgentMaterialGraphAdapter : IDisposable
{
    private const int InitialGlslCapacity = 4096;
    private const int MaxGlslCapacity = 64 * 1024 * 1024;
    private IntPtr _handle;

    public EngineAgentMaterialGraphAdapter()
    {
        _handle = EngineAgentNative.EngineAgent_MaterialGraphCreate();
        if (_handle == IntPtr.Zero)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.RuntimeException,
                "material graph creation failed");
        }
    }

    public bool IsDisposed => _handle == IntPtr.Zero;

    public void Dispose()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero) return;
        _handle = IntPtr.Zero;
        EngineAgentNative.EngineAgent_MaterialGraphDestroy(handle);
    }

    public uint AddNode(string? kind, float x = 0.0f, float y = 0.0f,
        string? name = "")
    {
        var handle = RequireHandle();
        uint id = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MaterialGraphAddNode(handle, kind,
                name, x, y, &id));
        return id;
    }

    public uint AddLink(uint fromNode, uint fromOutput, uint toNode,
        uint toInput)
    {
        var handle = RequireHandle();
        uint id = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MaterialGraphAddLink(handle,
                fromNode, fromOutput, toNode, toInput, &id));
        return id;
    }

    public void SetNodeValues(uint nodeId, Vector4 values) =>
        SetNodeValues(nodeId, values.X, values.Y, values.Z, values.W);

    public void SetNodeValues(uint nodeId, float x, float y, float z,
        float w)
    {
        var handle = RequireHandle();
        var values = stackalloc float[4] { x, y, z, w };
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MaterialGraphSetNodeValues(handle,
                nodeId, values));
    }

    public void SetTexturePath(uint nodeId, string path)
    {
        ArgumentNullException.ThrowIfNull(path);
        var handle = RequireHandle();
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MaterialGraphSetTexturePath(handle,
                nodeId, path));
    }

    public EngineAgentMaterialCompileResult Compile() =>
        RunCompile(autoRepair: false, maxIterations: 0);

    public EngineAgentMaterialCompileResult AutoRepairCompile(
        int maxIterations = 8)
    {
        if (maxIterations <= 0 || maxIterations > 64)
        {
            throw EngineAgentDomainInterop.Invalid(
                "maxIterations must be in [1, 64]");
        }
        return RunCompile(autoRepair: true, maxIterations);
    }

    private EngineAgentMaterialCompileResult RunCompile(bool autoRepair,
        int maxIterations)
    {
        var handle = RequireHandle();
        int compiled = 0;
        uint issueCount = 0;
        var queryCode = autoRepair
            ? EngineAgentNative.EngineAgent_MaterialGraphAutoRepairCompile(
                handle, maxIterations, &compiled, null, 0, null, 0,
                &issueCount)
            : EngineAgentNative.EngineAgent_MaterialGraphCompile(handle,
                &compiled, null, 0, null, 0, &issueCount);
        EngineAgentDomainInterop.ThrowIfFailed(queryCode);

        var capacity = InitialGlslCapacity;
        while (true)
        {
            var glslBuffer = new byte[capacity];
            var issues = issueCount == 0
                ? Array.Empty<EngineAgentNative.MaterialIssueRaw>()
                : new EngineAgentNative.MaterialIssueRaw[issueCount];
            int outCompiled = 0;
            uint outIssueCount = 0;
            int code;
            fixed (byte* glslPtr = glslBuffer)
            fixed (EngineAgentNative.MaterialIssueRaw* issuePtr = issues)
            {
                code = autoRepair
                    ? EngineAgentNative
                        .EngineAgent_MaterialGraphAutoRepairCompile(handle,
                            maxIterations, &outCompiled, glslPtr, capacity,
                            issuePtr, issueCount, &outIssueCount)
                    : EngineAgentNative.EngineAgent_MaterialGraphCompile(
                        handle, &outCompiled, glslPtr, capacity, issuePtr,
                        issueCount, &outIssueCount);
            }
            if (code == EngineAgentErrorCodes.InvalidArgument &&
                capacity < MaxGlslCapacity)
            {
                capacity *= 2;
                continue;
            }
            EngineAgentDomainInterop.ThrowIfFailed(code);
            if (outIssueCount != issueCount)
                EngineAgentDomainInterop.ThrowCountChanged();
            var glslLength = Array.IndexOf(glslBuffer, (byte)0);
            if (glslLength < 0)
            {
                throw EngineAgentDomainInterop.Invalid(
                    "compiled shader is not null-terminated");
            }
            var glsl = Encoding.UTF8.GetString(glslBuffer, 0, glslLength);
            var parsed = new EngineAgentMaterialIssue[issueCount];
            fixed (EngineAgentNative.MaterialIssueRaw* issuePtr = issues)
            {
                for (var i = 0; i < parsed.Length; ++i)
                {
                    var entry = &issuePtr[i];
                    parsed[i] = new EngineAgentMaterialIssue(
                        entry->severity, entry->node_id, entry->link_id,
                        EngineAgentDomainInterop.ReadFixedUtf8(entry->code, 64),
                        EngineAgentDomainInterop.ReadFixedUtf8(entry->message,
                            256));
                }
            }
            return new EngineAgentMaterialCompileResult(outCompiled != 0,
                glsl, parsed);
        }
    }

    private IntPtr RequireHandle()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero)
        {
            throw new ObjectDisposedException(
                nameof(EngineAgentMaterialGraphAdapter));
        }
        return handle;
    }
}

public sealed unsafe class EngineAgentAnimationAdapter : IDisposable
{
    private IntPtr _handle;

    public EngineAgentAnimationAdapter()
    {
        _handle = EngineAgentNative.EngineAgent_AnimationCreate();
        if (_handle == IntPtr.Zero)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.RuntimeException,
                "animation adapter creation failed");
        }
    }

    public bool IsDisposed => _handle == IntPtr.Zero;

    public void Dispose()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero) return;
        _handle = IntPtr.Zero;
        EngineAgentNative.EngineAgent_AnimationDestroy(handle);
    }

    public uint AddTrack(string name, EngineAgentAnimationPropertyType type,
        string? targetPath = null, string? property = null)
    {
        var handle = RequireHandle();
        uint id = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_AnimationAddTrack(handle, name,
                (int)type, targetPath, property, &id));
        return id;
    }

    public uint AddKeyframe(uint trackId, float time, params float[] values)
    {
        ArgumentNullException.ThrowIfNull(values);
        if (values.Length < 1 || values.Length > 4)
        {
            throw EngineAgentDomainInterop.Invalid(
                "values must have 1..4 elements");
        }
        var handle = RequireHandle();
        var padded = stackalloc float[4];
        for (var i = 0; i < values.Length; ++i) padded[i] = values[i];
        uint id = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_AnimationAddKeyframe(handle,
                trackId, time, padded, &id));
        return id;
    }

    public EngineAgentAnimationPose SamplePose(string targetPath, float time)
    {
        ArgumentNullException.ThrowIfNull(targetPath);
        var handle = RequireHandle();
        EngineAgentNative.AnimationPoseRaw raw = default;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_AnimationSamplePose(handle,
                targetPath, time, &raw));
        return new EngineAgentAnimationPose(
            EngineAgentDomainInterop.FromRaw(raw.position),
            EngineAgentDomainInterop.FromRaw(raw.rotation),
            EngineAgentDomainInterop.FromRaw(raw.scale),
            raw.has_position != 0, raw.has_rotation != 0,
            raw.has_scale != 0);
    }

    public void Retime(float scale, float offset)
    {
        var handle = RequireHandle();
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_AnimationRetime(handle, scale,
                offset));
    }

    private IntPtr RequireHandle()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero)
        {
            throw new ObjectDisposedException(
                nameof(EngineAgentAnimationAdapter));
        }
        return handle;
    }
}

public sealed unsafe class EngineAgentRigAdapter : IDisposable
{
    private IntPtr _handle;

    public EngineAgentRigAdapter()
    {
        _handle = EngineAgentNative.EngineAgent_RigCreate();
        if (_handle == IntPtr.Zero)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.RuntimeException,
                "rig adapter creation failed");
        }
    }

    public bool IsDisposed => _handle == IntPtr.Zero;

    public void Dispose()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero) return;
        _handle = IntPtr.Zero;
        EngineAgentNative.EngineAgent_RigDestroy(handle);
    }

    public uint AddBone(string name, uint parentBoneId = 0,
        Vector3? translation = null, Vector3? rotation = null,
        Vector3? scale = null)
    {
        var handle = RequireHandle();
        var translationRaw = EngineAgentDomainInterop.ToRaw(
            translation ?? Vector3.Zero);
        var rotationRaw = EngineAgentDomainInterop.ToRaw(
            rotation ?? Vector3.Zero);
        var scaleRaw = EngineAgentDomainInterop.ToRaw(scale ?? Vector3.One);
        uint id = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_RigAddBone(handle, name,
                parentBoneId,
                translation.HasValue ? &translationRaw : null,
                rotation.HasValue ? &rotationRaw : null,
                scale.HasValue ? &scaleRaw : null, &id));
        return id;
    }

    public void SetVertexPositions(IReadOnlyList<Vector3> positions)
    {
        var handle = RequireHandle();
        var raw = EngineAgentDomainInterop.ToRaw(positions, "rig vertex");
        fixed (EngineAgentNative.Vec3Raw* positionsPtr = raw)
        {
            EngineAgentDomainInterop.ThrowIfFailed(
                EngineAgentNative.EngineAgent_RigSetVertexPositions(handle,
                    positionsPtr, (uint)raw.Length));
        }
    }

    public void AutoBind(uint maxInfluences = 4)
    {
        var handle = RequireHandle();
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_RigAutoBind(handle,
                maxInfluences));
    }

    public void SetBoneLocalPose(uint boneId, Vector3 translation,
        Vector3 rotation, Vector3? scale = null)
    {
        var handle = RequireHandle();
        var translationRaw = EngineAgentDomainInterop.ToRaw(translation);
        var rotationRaw = EngineAgentDomainInterop.ToRaw(rotation);
        var scaleRaw = EngineAgentDomainInterop.ToRaw(scale ?? Vector3.One);
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_RigSetBoneLocalPose(handle, boneId,
                &translationRaw, &rotationRaw,
                scale.HasValue ? &scaleRaw : null));
    }

    public void ResetPoseToBind()
    {
        var handle = RequireHandle();
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_RigResetPoseToBind(handle));
    }

    public Vector3[] DeformVertices()
    {
        var handle = RequireHandle();
        uint count = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_RigDeformVertices(handle, null, 0,
                &count));
        if (count == 0) return Array.Empty<Vector3>();
        var raw = new EngineAgentNative.Vec3Raw[count];
        fixed (EngineAgentNative.Vec3Raw* positionsPtr = raw)
        {
            uint written = 0;
            EngineAgentDomainInterop.ThrowIfFailed(
                EngineAgentNative.EngineAgent_RigDeformVertices(handle,
                    positionsPtr, count, &written));
            if (written != count)
                EngineAgentDomainInterop.ThrowCountChanged();
        }
        var result = new Vector3[count];
        for (var i = 0; i < result.Length; ++i)
            result[i] = EngineAgentDomainInterop.FromRaw(raw[i]);
        return result;
    }

    private IntPtr RequireHandle()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero)
            throw new ObjectDisposedException(nameof(EngineAgentRigAdapter));
        return handle;
    }
}

public sealed unsafe class EngineAgentSculptAdapter : IDisposable
{
    private IntPtr _handle;

    public EngineAgentSculptAdapter(
        IReadOnlyList<Vector3> positions,
        IReadOnlyList<int> indices,
        string name = "SculptMesh",
        IReadOnlyList<Vector3>? normals = null)
    {
        ArgumentNullException.ThrowIfNull(positions);
        EngineAgentDomainInterop.RequireVertexCount(positions.Count, true,
            "sculpt vertex");
        if (normals is not null && normals.Count != positions.Count)
        {
            throw EngineAgentDomainInterop.Invalid(
                "normals length must match positions");
        }
        var rawPositions = EngineAgentDomainInterop.ToRaw(positions,
            "sculpt vertex");
        var rawIndices = EngineAgentDomainInterop.ToIndexArray(indices,
            "indices");
        if (normals is null)
        {
            fixed (EngineAgentNative.Vec3Raw* positionsPtr = rawPositions)
            fixed (uint* indicesPtr = rawIndices)
            {
                _handle = EngineAgentNative.EngineAgent_SculptCreateFromMesh(
                    positionsPtr, null, (uint)rawPositions.Length, indicesPtr,
                    (uint)rawIndices.Length, name);
            }
        }
        else
        {
            var rawNormals = EngineAgentDomainInterop.ToRaw(normals,
                "sculpt normal");
            fixed (EngineAgentNative.Vec3Raw* positionsPtr = rawPositions)
            fixed (EngineAgentNative.Vec3Raw* normalsPtr = rawNormals)
            fixed (uint* indicesPtr = rawIndices)
            {
                _handle = EngineAgentNative.EngineAgent_SculptCreateFromMesh(
                    positionsPtr, normalsPtr, (uint)rawPositions.Length,
                    indicesPtr, (uint)rawIndices.Length, name);
            }
        }
        if (_handle == IntPtr.Zero)
        {
            throw EngineAgentDomainInterop.Invalid(
                "sculpt adapter creation failed");
        }
    }

    public bool IsDisposed => _handle == IntPtr.Zero;

    public void Dispose()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero) return;
        _handle = IntPtr.Zero;
        EngineAgentNative.EngineAgent_SculptDestroy(handle);
    }

    public void ApplyBrush(EngineAgentSculptBrush brush)
    {
        var handle = RequireHandle();
        var raw = new EngineAgentNative.SculptBrushRaw
        {
            type = (int)brush.Type,
            radius = brush.Radius,
            strength = brush.Strength,
            falloff = brush.Falloff,
            mirror_mask = brush.MirrorMask,
            center = EngineAgentDomainInterop.ToRaw(brush.Center),
            grab_delta = EngineAgentDomainInterop.ToRaw(brush.GrabDelta),
            flatten_normal =
                EngineAgentDomainInterop.ToRaw(brush.FlattenNormal)
        };
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_SculptApplyBrush(handle, &raw));
    }

    public void Subdivide(int iterations)
    {
        var handle = RequireHandle();
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_SculptSubdivide(handle,
                iterations));
    }

    public void Symmetrize(int axis, bool keepPositive = true,
        float epsilon = 1e-4f)
    {
        var handle = RequireHandle();
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_SculptSymmetrize(handle, axis,
                keepPositive ? 1 : 0, epsilon));
    }

    public void SetLocked(IReadOnlyList<int> indices, bool locked = true)
    {
        var handle = RequireHandle();
        var raw = EngineAgentDomainInterop.ToUIntArray(indices, "indices",
            EngineAgentDomainInterop.MaxVertices);
        fixed (uint* indicesPtr = raw)
        {
            EngineAgentDomainInterop.ThrowIfFailed(
                EngineAgentNative.EngineAgent_SculptSetLocked(handle,
                    indicesPtr, (uint)raw.Length, locked ? 1 : 0));
        }
    }

    public void PaintMask(Vector3 center, float radius, float value)
    {
        var handle = RequireHandle();
        var rawCenter = EngineAgentDomainInterop.ToRaw(center);
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_SculptPaintMask(handle, &rawCenter,
                radius, value));
    }

    public EngineAgentMeshCounts GetCounts()
    {
        var handle = RequireHandle();
        uint vertices = 0;
        uint triangles = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_SculptGetCounts(handle, &vertices,
                &triangles));
        return new EngineAgentMeshCounts(vertices, triangles);
    }

    public EngineAgentSculptVertex[] ExportVertices()
    {
        var handle = RequireHandle();
        uint count = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_SculptExportVertices(handle, null,
                0, &count));
        if (count == 0) return Array.Empty<EngineAgentSculptVertex>();
        var raw = new EngineAgentNative.SculptVertexRaw[count];
        fixed (EngineAgentNative.SculptVertexRaw* verticesPtr = raw)
        {
            uint written = 0;
            EngineAgentDomainInterop.ThrowIfFailed(
                EngineAgentNative.EngineAgent_SculptExportVertices(handle,
                    verticesPtr, count, &written));
            if (written != count)
                EngineAgentDomainInterop.ThrowCountChanged();
        }
        var result = new EngineAgentSculptVertex[count];
        for (var i = 0; i < result.Length; ++i)
        {
            result[i] = new EngineAgentSculptVertex(
                EngineAgentDomainInterop.FromRaw(raw[i].position),
                EngineAgentDomainInterop.FromRaw(raw[i].normal),
                raw[i].mask, raw[i].locked != 0);
        }
        return result;
    }

    public int[] ExportIndices()
    {
        var handle = RequireHandle();
        uint count = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_SculptExportIndices(handle, null,
                0, &count));
        if (count == 0) return Array.Empty<int>();
        var raw = new uint[count];
        fixed (uint* indicesPtr = raw)
        {
            uint written = 0;
            EngineAgentDomainInterop.ThrowIfFailed(
                EngineAgentNative.EngineAgent_SculptExportIndices(handle,
                    indicesPtr, count, &written));
            if (written != count)
                EngineAgentDomainInterop.ThrowCountChanged();
        }
        var result = new int[count];
        for (var i = 0; i < result.Length; ++i)
        {
            if (raw[i] > int.MaxValue)
            {
                throw EngineAgentDomainInterop.Invalid(
                    "mesh index exceeds Int32 range");
            }
            result[i] = (int)raw[i];
        }
        return result;
    }

    private IntPtr RequireHandle()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero)
            throw new ObjectDisposedException(nameof(EngineAgentSculptAdapter));
        return handle;
    }
}

public sealed unsafe class EngineAgentMeshAdapter : IDisposable
{
    private IntPtr _handle;

    public EngineAgentMeshAdapter()
    {
        _handle = EngineAgentNative.EngineAgent_MeshCreate();
        if (_handle == IntPtr.Zero)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.RuntimeException,
                "mesh adapter creation failed");
        }
    }

    public bool IsDisposed => _handle == IntPtr.Zero;

    public void Dispose()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero) return;
        _handle = IntPtr.Zero;
        EngineAgentNative.EngineAgent_MeshDestroy(handle);
    }

    public void CreatePrimitive(EngineAgentMeshPrimitive primitive, float a,
        float b = 0.0f, int segments = 0)
    {
        var handle = RequireHandle();
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MeshCreatePrimitive(handle,
                (int)primitive, a, b, segments));
    }

    public void CreateCube(float size) =>
        CreatePrimitive(EngineAgentMeshPrimitive.Cube, size);

    public void CreateSphere(float radius, int segments = 16) =>
        CreatePrimitive(EngineAgentMeshPrimitive.Sphere, radius, 0.0f,
            segments);

    public void CreatePlane(float width, float height) =>
        CreatePrimitive(EngineAgentMeshPrimitive.Plane, width, height);

    public void CreateCylinder(float radius, float height, int segments = 16) =>
        CreatePrimitive(EngineAgentMeshPrimitive.Cylinder, radius, height,
            segments);

    public EngineAgentDomainMeshStats Analyze()
    {
        var handle = RequireHandle();
        EngineAgentNative.DomainMeshStatsRaw raw = default;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MeshAnalyze(handle, &raw));
        return new EngineAgentDomainMeshStats(
            raw.vertex_count, raw.triangle_count, raw.surface_area,
            raw.signed_volume,
            EngineAgentDomainInterop.FromRaw(raw.bounds_min),
            EngineAgentDomainInterop.FromRaw(raw.bounds_max),
            raw.is_closed_manifold != 0);
    }

    public Vector3 CenterToOrigin()
    {
        var handle = RequireHandle();
        EngineAgentNative.Vec3Raw raw = default;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MeshCenterToOrigin(handle, &raw));
        return EngineAgentDomainInterop.FromRaw(raw);
    }

    public void BakeTransform(Matrix4x4 transform)
    {
        var handle = RequireHandle();
        var matrix = new float[16]
        {
            transform.M11, transform.M12, transform.M13, transform.M14,
            transform.M21, transform.M22, transform.M23, transform.M24,
            transform.M31, transform.M32, transform.M33, transform.M34,
            transform.M41, transform.M42, transform.M43, transform.M44
        };
        fixed (float* matrixPtr = matrix)
        {
            EngineAgentDomainInterop.ThrowIfFailed(
                EngineAgentNative.EngineAgent_MeshBakeTransform(handle,
                    matrixPtr));
        }
    }

    public void SubdivideFaces(IReadOnlyList<int> faces)
    {
        var handle = RequireHandle();
        var raw = EngineAgentDomainInterop.ToUIntArray(faces, "faces",
            EngineAgentDomainInterop.MaxVertices);
        fixed (uint* facesPtr = raw)
        {
            EngineAgentDomainInterop.ThrowIfFailed(
                EngineAgentNative.EngineAgent_MeshSubdivideFaces(handle,
                    facesPtr, (uint)raw.Length));
        }
    }

    public void Symmetrize(int axis, bool keepPositive = true,
        float epsilon = 1e-4f)
    {
        var handle = RequireHandle();
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MeshSymmetrize(handle, axis,
                keepPositive ? 1 : 0, epsilon));
    }

    public EngineAgentMeshCounts GetCounts()
    {
        var handle = RequireHandle();
        uint vertices = 0;
        uint triangles = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MeshGetCounts(handle, &vertices,
                &triangles));
        return new EngineAgentMeshCounts(vertices, triangles);
    }

    public Vector3[] ExportPositions()
    {
        var handle = RequireHandle();
        uint count = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MeshExportPositions(handle, null,
                0, &count));
        if (count == 0) return Array.Empty<Vector3>();
        var raw = new EngineAgentNative.Vec3Raw[count];
        fixed (EngineAgentNative.Vec3Raw* positionsPtr = raw)
        {
            uint written = 0;
            EngineAgentDomainInterop.ThrowIfFailed(
                EngineAgentNative.EngineAgent_MeshExportPositions(handle,
                    positionsPtr, count, &written));
            if (written != count)
                EngineAgentDomainInterop.ThrowCountChanged();
        }
        var result = new Vector3[count];
        for (var i = 0; i < result.Length; ++i)
            result[i] = EngineAgentDomainInterop.FromRaw(raw[i]);
        return result;
    }

    public int[] ExportIndices()
    {
        var handle = RequireHandle();
        uint count = 0;
        EngineAgentDomainInterop.ThrowIfFailed(
            EngineAgentNative.EngineAgent_MeshExportIndices(handle, null, 0,
                &count));
        if (count == 0) return Array.Empty<int>();
        var raw = new uint[count];
        fixed (uint* indicesPtr = raw)
        {
            uint written = 0;
            EngineAgentDomainInterop.ThrowIfFailed(
                EngineAgentNative.EngineAgent_MeshExportIndices(handle,
                    indicesPtr, count, &written));
            if (written != count)
                EngineAgentDomainInterop.ThrowCountChanged();
        }
        var result = new int[count];
        for (var i = 0; i < result.Length; ++i)
        {
            if (raw[i] > int.MaxValue)
            {
                throw EngineAgentDomainInterop.Invalid(
                    "mesh index exceeds Int32 range");
            }
            result[i] = (int)raw[i];
        }
        return result;
    }

    private IntPtr RequireHandle()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero)
            throw new ObjectDisposedException(nameof(EngineAgentMeshAdapter));
        return handle;
    }
}
