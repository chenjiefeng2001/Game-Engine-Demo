using System.Buffers.Binary;
using System.Globalization;
using System.IO.Compression;
using System.Numerics;
using System.Text;
using System.Text.Json;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Model;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Optional source of real mesh-local AABB data for the selection bounds.
/// Implementations return the asset's vertex extents in mesh space; callers
/// transform those corners through the node's world matrix so an offset pivot
/// or a rotated mesh is framed accurately instead of using the unit-cube
/// fallback.
/// </summary>
public interface IMeshBoundsProvider
{
    bool TryGetNodeBounds(SceneNode node, out Vector3 min, out Vector3 max);
}

/// <summary>One inspectable source vertex (position/normal/uv in mesh space).</summary>
public sealed record MeshVertexData(Vector3 Position, Vector3 Normal, Vector2 Uv);

/// <summary>
/// Reads mesh vertex bounds through the managed asset catalog: OBJ 'v' lines
/// are scanned directly, glTF/GLB POSITION accessor min/max supply the AABB
/// without parsing buffers, FBX Geometry Vertices arrays (binary or ASCII)
/// are decoded, and PLY vertex elements are scanned (ASCII and binary
/// little/big-endian). The parse is cached by file path plus write stamp/size,
/// so frame-selected, the bounds pivot and Enclose filtering do not re-read
/// the same asset on every call. Formats without available bounds fall back
/// to the conservative component metadata in <see cref="SelectionBounds"/>.
/// </summary>
public sealed class AssetMeshBoundsProvider(AssetCatalog catalog)
    : IMeshBoundsProvider
{
    private const int MaxLines = 500_000;
    private const int MaxVertices = 8_000_000;

    /// <summary>Hard cap for in-memory vertex inspection (read-only probe).</summary>
    public const int MaxInspectVertices = 200_000;
    private const long MaxBufferBytes = 64L * 1024L * 1024L;
    private const int GltfFloat = 5126;

    private readonly AssetCatalog _catalog = catalog;
    private readonly Dictionary<string, CachedBounds> _cache =
        new(StringComparer.OrdinalIgnoreCase);

    public bool TryGetNodeBounds(SceneNode node, out Vector3 min, out Vector3 max)
    {
        min = default;
        max = default;
        if (!TryGetMeshAsset(node, out var assetPath))
            return false;

        var record = _catalog.FindByRelativePath(assetPath);
        if (record is null)
            return false;

        var info = new FileInfo(record.FullPath);
        if (!info.Exists)
            return false;

        var stamp = info.LastWriteTimeUtc.Ticks;
        var size = info.Length;
        if (_cache.TryGetValue(record.RelativePath, out var cached) &&
            cached.StampTicks == stamp && cached.Size == size)
        {
            min = cached.Min;
            max = cached.Max;
            return true;
        }

        if (!TryReadBounds(record.FullPath, out min, out max))
            return false;

        _cache[record.RelativePath] = new CachedBounds(stamp, size, min, max);
        return true;
    }

    /// <summary>
    /// Loads inspectable source vertices for the read-only vertex probe.
    /// Supports committed .mesh JSON, OBJ and PLY sources; other formats
    /// (glTF/GLB/FBX buffers) honestly report unavailable instead of
    /// fabricating data. Capped at <see cref="MaxInspectVertices"/>.
    /// </summary>
    public bool TryLoadMeshVertices(SceneNode node,
        out IReadOnlyList<MeshVertexData> vertices)
    {
        return TryLoadMeshGeometry(node, out vertices,
            out _);
    }

    /// <summary>
    /// Loads vertices plus triangle indices for mesh-element picking
    /// (edit mode). Committed .mesh and OBJ sources provide indices;
    /// PLY currently reports vertices with an empty index list.
    /// </summary>
    public bool TryLoadMeshTriangles(SceneNode node,
        out IReadOnlyList<MeshVertexData> vertices,
        out IReadOnlyList<int> indices)
    {
        return TryLoadMeshGeometry(node, out vertices, out indices);
    }

    private bool TryLoadMeshGeometry(SceneNode node,
        out IReadOnlyList<MeshVertexData> vertices,
        out IReadOnlyList<int> indices)
    {
        vertices = Array.Empty<MeshVertexData>();
        indices = Array.Empty<int>();
        if (!TryGetMeshAsset(node, out var assetPath))
            return false;
        var record = _catalog.FindByRelativePath(assetPath);
        if (record is null)
            return false;
        var info = new FileInfo(record.FullPath);
        if (!info.Exists)
            return false;
        var stamp = info.LastWriteTimeUtc.Ticks;
        var size = info.Length;
        if (_vertexCache.TryGetValue(record.RelativePath, out var cached) &&
            cached.StampTicks == stamp && cached.Size == size)
        {
            vertices = cached.Vertices;
            indices = cached.Indices ?? (IReadOnlyList<int>)Array.Empty<int>();
            return true;
        }
        if (!TryReadVertices(record.FullPath, out var loaded,
                out var loadedIndices) ||
            loaded.Count == 0 || loaded.Count > MaxInspectVertices)
            return false;
        _vertexCache[record.RelativePath] =
            new CachedVertices(stamp, size, loaded, loadedIndices);
        vertices = loaded;
        indices = loadedIndices;
        return true;
    }

    private readonly Dictionary<string, CachedVertices> _vertexCache =
        new(StringComparer.OrdinalIgnoreCase);

    private static bool TryReadVertices(string fullPath,
        out List<MeshVertexData> vertices, out List<int> indices)
    {
        vertices = new List<MeshVertexData>();
        indices = new List<int>();
        var extension = Path.GetExtension(fullPath);
        try
        {
            if (string.Equals(extension, ".obj",
                    StringComparison.OrdinalIgnoreCase))
                return TryReadObjVertices(fullPath, vertices, indices);
            if (string.Equals(extension, ".ply",
                    StringComparison.OrdinalIgnoreCase))
                return TryReadPlyVertices(fullPath, out vertices);
            if (string.Equals(extension, ".mesh",
                    StringComparison.OrdinalIgnoreCase))
                return TryReadCommittedMeshVertices(fullPath, vertices,
                    indices);
        }
        catch (IOException)
        {
            return false;
        }
        catch (UnauthorizedAccessException)
        {
            return false;
        }
        catch (JsonException)
        {
            return false;
        }
        return false;
    }

    private static bool TryReadObjVertices(string fullPath,
        List<MeshVertexData> vertices, List<int> indices)
    {
        var positions = new List<Vector3>();
        var normals = new List<Vector3>();
        var uvs = new List<Vector2>();
        var faces = new List<int[]>();
        try
        {
            foreach (var line in File.ReadLines(fullPath))
            {
                var trimmed = line.TrimStart();
                var parts = trimmed.Split(
                    ' ', StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length == 0)
                    continue;
                if (trimmed.StartsWith("v ", StringComparison.Ordinal))
                {
                    if (!float.TryParse(parts[1], NumberStyles.Float,
                            CultureInfo.InvariantCulture, out var x) ||
                        !float.TryParse(parts[2], NumberStyles.Float,
                            CultureInfo.InvariantCulture, out var y) ||
                        !float.TryParse(parts[3], NumberStyles.Float,
                            CultureInfo.InvariantCulture, out var z))
                        continue;
                    positions.Add(new Vector3(x, y, z));
                    if (positions.Count > MaxInspectVertices)
                        return false;
                }
                else if (trimmed.StartsWith("vn ", StringComparison.Ordinal))
                {
                    if (float.TryParse(parts[1], NumberStyles.Float,
                            CultureInfo.InvariantCulture, out var x) &&
                        float.TryParse(parts[2], NumberStyles.Float,
                            CultureInfo.InvariantCulture, out var y) &&
                        float.TryParse(parts[3], NumberStyles.Float,
                            CultureInfo.InvariantCulture, out var z))
                        normals.Add(new Vector3(x, y, z));
                }
                else if (trimmed.StartsWith("vt ", StringComparison.Ordinal))
                {
                    if (float.TryParse(parts[1], NumberStyles.Float,
                            CultureInfo.InvariantCulture, out var u) &&
                        float.TryParse(parts[2], NumberStyles.Float,
                            CultureInfo.InvariantCulture, out var v))
                        uvs.Add(new Vector2(u, 1.0f - v));
                }
                else if (trimmed.StartsWith("f ", StringComparison.Ordinal))
                {
                    var face = new List<int>();
                    var valid = parts.Length >= 4;
                    for (var pi = 1; pi < parts.Length && valid; pi++)
                    {
                        var token = parts[pi].Split('/');
                        if (!int.TryParse(token[0],
                                NumberStyles.Integer,
                                CultureInfo.InvariantCulture, out var raw) ||
                            raw == 0)
                        {
                            valid = false;
                            break;
                        }
                        face.Add(raw > 0 ? raw - 1 : positions.Count + raw);
                    }
                    if (valid && face.Count >= 3)
                        faces.Add(face.ToArray());
                }
            }
        }
        catch (IOException)
        {
            return false;
        }
        catch (UnauthorizedAccessException)
        {
            return false;
        }
        for (var i = 0; i < positions.Count; i++)
        {
            vertices.Add(new MeshVertexData(
                positions[i],
                i < normals.Count ? normals[i] : default,
                i < uvs.Count ? uvs[i] : default));
        }
        foreach (var face in faces)
        {
            var inRange = true;
            foreach (var index in face)
                inRange = inRange && index >= 0 && index < positions.Count;
            if (!inRange)
                continue;
            for (var i = 1; i + 1 < face.Length; i++)
            {
                indices.Add(face[0]);
                indices.Add(face[i]);
                indices.Add(face[i + 1]);
            }
        }
        return vertices.Count > 0;
    }

    private static bool TryReadCommittedMeshVertices(string fullPath,
        List<MeshVertexData> vertices, List<int> indices)
    {
        var info = new FileInfo(fullPath);
        if (!info.Exists || info.Length > MaxBufferBytes)
            return false;
        using var document = JsonDocument.Parse(File.ReadAllBytes(fullPath));
        if (!document.RootElement.TryGetProperty("vertices",
                out var array) ||
            array.ValueKind != JsonValueKind.Array ||
            array.GetArrayLength() == 0 ||
            array.GetArrayLength() > MaxInspectVertices)
            return false;
        foreach (var item in array.EnumerateArray())
        {
            bool TryReadVec(string name, out float a, out float b, out float c)
            {
                a = b = c = 0f;
                return item.TryGetProperty(name, out var vec) &&
                       vec.ValueKind == JsonValueKind.Array &&
                       vec.GetArrayLength() >= 3 &&
                       vec[0].TryGetSingle(out a) &&
                       vec[1].TryGetSingle(out b) &&
                       vec[2].TryGetSingle(out c);
            }
            if (!TryReadVec("position", out var x, out var y, out var z))
                return false;
            var normal = default(Vector3);
            if (TryReadVec("normal", out var nx, out var ny, out var nz))
                normal = new Vector3(nx, ny, nz);
            var uv = default(Vector2);
            if (item.TryGetProperty("uv0", out var uvVec) &&
                uvVec.ValueKind == JsonValueKind.Array &&
                uvVec.GetArrayLength() >= 2 &&
                uvVec[0].TryGetSingle(out var u) &&
                uvVec[1].TryGetSingle(out var v))
                uv = new Vector2(u, v);
            vertices.Add(new MeshVertexData(
                new Vector3(x, y, z), normal, uv));
        }
        if (document.RootElement.TryGetProperty("indices",
                out var indexArray) &&
            indexArray.ValueKind == JsonValueKind.Array &&
            indexArray.GetArrayLength() % 3 == 0)
        {
            var parsed = new List<int>();
            var inRange = true;
            foreach (var item in indexArray.EnumerateArray())
            {
                if (!item.TryGetInt32(out var index) || index < 0 ||
                    index >= vertices.Count)
                {
                    inRange = false;
                    break;
                }
                parsed.Add(index);
            }
            if (inRange)
                indices.AddRange(parsed);
        }
        return vertices.Count > 0;
    }

    private static bool TryReadBounds(string fullPath, out Vector3 min,
        out Vector3 max)
    {
        min = default;
        max = default;
        var extension = Path.GetExtension(fullPath);
        if (string.Equals(extension, ".obj", StringComparison.OrdinalIgnoreCase))
            return TryReadObjBounds(fullPath, out min, out max);
        if (string.Equals(extension, ".fbx", StringComparison.OrdinalIgnoreCase))
            return TryReadFbxBounds(fullPath, out min, out max);
        if (string.Equals(extension, ".ply", StringComparison.OrdinalIgnoreCase))
            return TryReadPlyBounds(fullPath, out min, out max);
        try
        {
            var directory = Path.GetDirectoryName(fullPath);
            if (string.Equals(extension, ".gltf",
                    StringComparison.OrdinalIgnoreCase))
            {
                return TryReadGltfBounds(
                    File.ReadAllBytes(fullPath), directory, null,
                    out min, out max);
            }

            if (string.Equals(extension, ".glb",
                    StringComparison.OrdinalIgnoreCase))
            {
                return TryReadGlbBounds(
                    File.ReadAllBytes(fullPath), directory, out min, out max);
            }
        }
        catch (IOException)
        {
            return false;
        }
        catch (UnauthorizedAccessException)
        {
            return false;
        }
        catch (JsonException)
        {
            return false;
        }

        return false;
    }

    private static bool TryGetMeshAsset(SceneNode node, out string assetPath)
    {
        assetPath = string.Empty;
        // Mesh is canonical when both components are attached; otherwise the
        // renderer alias owns the path, matching SceneProjectionSerializer.
        var key = node.HasComponent(SceneComponentTypes.Mesh)
            ? "mesh.asset"
            : "meshRenderer.mesh";
        if (node.GetProperty(key) is not string raw ||
            string.IsNullOrWhiteSpace(raw))
        {
            return false;
        }

        var normalizedPath = raw.Trim().Replace('\\', '/');
        const string assetsPrefix = "assets/";
        if (normalizedPath.StartsWith(assetsPrefix, StringComparison.OrdinalIgnoreCase))
            normalizedPath = normalizedPath[assetsPrefix.Length..];
        if (normalizedPath.Length == 0)
            return false;

        assetPath = normalizedPath;
        return true;
    }

    private static bool TryReadObjBounds(string fullPath, out Vector3 min,
        out Vector3 max)
    {
        min = new Vector3(float.MaxValue);
        max = new Vector3(float.MinValue);
        var any = false;
        var linesRead = 0;
        try
        {
            foreach (var line in File.ReadLines(fullPath))
            {
                if (++linesRead > MaxLines)
                    break;

                var trimmed = line.TrimStart();
                if (!trimmed.StartsWith("v ", StringComparison.Ordinal))
                    continue;

                var parts = trimmed.Split(
                    ' ', StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length < 4 ||
                    !float.TryParse(parts[1], NumberStyles.Float,
                        CultureInfo.InvariantCulture, out var x) ||
                    !float.TryParse(parts[2], NumberStyles.Float,
                        CultureInfo.InvariantCulture, out var y) ||
                    !float.TryParse(parts[3], NumberStyles.Float,
                        CultureInfo.InvariantCulture, out var z))
                {
                    continue;
                }

                var point = new Vector3(x, y, z);
                min = Vector3.Min(min, point);
                max = Vector3.Max(max, point);
                any = true;
            }
        }
        catch (IOException)
        {
            return false;
        }
        catch (UnauthorizedAccessException)
        {
            return false;
        }

        return any;
    }

    // PLY scalar types by canonical name -> byte width. List count/item
    // types share the same table; bounds only read the vertex element.
    private static readonly Dictionary<string, int> PlyTypeSizes = new()
    {
        ["char"] = 1,
        ["int8"] = 1,
        ["uchar"] = 1,
        ["uint8"] = 1,
        ["short"] = 2,
        ["int16"] = 2,
        ["ushort"] = 2,
        ["uint16"] = 2,
        ["int"] = 4,
        ["int32"] = 4,
        ["uint"] = 4,
        ["uint32"] = 4,
        ["float"] = 4,
        ["float32"] = 4,
        ["double"] = 8,
        ["float64"] = 8,
    };

    private static bool TryReadPlyBounds(string fullPath, out Vector3 min,
        out Vector3 max)
    {
        min = default;
        max = default;
        if (!TryReadPlyVertices(fullPath, out var vertices) ||
            vertices.Count == 0)
            return false;
        var lo = new Vector3(float.MaxValue);
        var hi = new Vector3(float.MinValue);
        foreach (var vertex in vertices)
        {
            lo = Vector3.Min(lo, vertex.Position);
            hi = Vector3.Max(hi, vertex.Position);
        }
        min = lo;
        max = hi;
        return true;
    }

    private static bool TryReadPlyVertices(string fullPath,
        out List<MeshVertexData> verticesOut)
    {
        verticesOut = new List<MeshVertexData>();
        byte[] bytes;
        try
        {
            var info = new FileInfo(fullPath);
            if (!info.Exists || info.Length > MaxBufferBytes)
                return false;
            bytes = File.ReadAllBytes(fullPath);
        }
        catch (IOException)
        {
            return false;
        }
        catch (UnauthorizedAccessException)
        {
            return false;
        }

        // Header: ASCII lines until end_header. Record the vertex element's
        // property order so x/y/z can be located wherever the exporter put
        // them; other elements matter only as the stop marker for that list.
        var format = string.Empty;
        var vertexCount = 0;
        var inVertexElement = false;
        var vertexProperties = new List<(string Type, string Name)>();
        var dataOffset = -1;
        var offset = 0;
        while (offset < bytes.Length)
        {
            var lineEnd = Array.IndexOf(bytes, (byte)'\n', offset);
            if (lineEnd < 0)
                return false;
            var line = Encoding.ASCII.GetString(
                bytes, offset, lineEnd - offset).TrimEnd('\r');
            offset = lineEnd + 1;
            var parts = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length == 0)
                continue;
            switch (parts[0])
            {
                case "ply":
                    break;
                case "format" when parts.Length >= 2:
                    format = parts[1];
                    break;
                case "element" when parts.Length >= 3:
                    inVertexElement = parts[1] == "vertex";
                    if (inVertexElement &&
                        (!int.TryParse(parts[2], out vertexCount) ||
                         vertexCount <= 0 || vertexCount > MaxVertices))
                        return false;
                    break;
                case "property" when parts.Length >= 3:
                    if (!inVertexElement)
                        break;
                    if (parts[1] == "list")
                    {
                        // Vertex properties are scalar in PLY; a list here
                        // means the header is not a plain vertex table.
                        return false;
                    }
                    vertexProperties.Add((parts[1], parts[2]));
                    break;
                case "end_header":
                    dataOffset = offset;
                    break;
                default:
                    break; // comment/obj_info/unknown directives are skipped
            }
            if (dataOffset >= 0)
                break;
        }
        if (dataOffset < 0 || vertexCount <= 0 || vertexProperties.Count == 0)
            return false;

        var xIndex = vertexProperties.FindIndex(p => p.Name == "x");
        var yIndex = vertexProperties.FindIndex(p => p.Name == "y");
        var zIndex = vertexProperties.FindIndex(p => p.Name == "z");
        if (xIndex < 0 || yIndex < 0 || zIndex < 0)
            return false;

        var nxIndex = vertexProperties.FindIndex(p => p.Name == "nx");
        var nyIndex = vertexProperties.FindIndex(p => p.Name == "ny");
        var nzIndex = vertexProperties.FindIndex(p => p.Name == "nz");
        var hasNormals = nxIndex >= 0 && nyIndex >= 0 && nzIndex >= 0;
        var uIndex = vertexProperties.FindIndex(p => p.Name == "s");
        var vIndex = vertexProperties.FindIndex(p => p.Name == "t");
        if (uIndex < 0 || vIndex < 0)
        {
            uIndex = vertexProperties.FindIndex(p => p.Name == "u");
            vIndex = vertexProperties.FindIndex(p => p.Name == "v");
        }
        var hasUv = uIndex >= 0 && vIndex >= 0;
        var vertices = verticesOut;

        if (format == "ascii")
        {
            var text = Encoding.ASCII.GetString(
                bytes, dataOffset, bytes.Length - dataOffset);
            var needed = Math.Max(xIndex, Math.Max(yIndex, zIndex)) + 1;
            if (hasNormals)
                needed = Math.Max(needed,
                    Math.Max(nxIndex, Math.Max(nyIndex, nzIndex)) + 1);
            if (hasUv)
                needed = Math.Max(needed, Math.Max(uIndex, vIndex) + 1);
            var parsed = 0;
            var linesRead = 0;
            foreach (var rawLine in text.Split('\n'))
            {
                if (parsed >= vertexCount || linesRead > MaxLines)
                    break;
                var line = rawLine.TrimEnd('\r');
                if (line.Length == 0)
                    continue;
                linesRead++;
                var parts = line.Split(
                    new[] { ' ', '\t' }, StringSplitOptions.RemoveEmptyEntries);
                bool TryToken(int index, out float value)
                {
                    value = 0f;
                    return index < 0 ||
                           (index < parts.Length &&
                            float.TryParse(parts[index], NumberStyles.Float,
                                CultureInfo.InvariantCulture, out value));
                }
                float pnx = 0f, pny = 0f, pnz = 0f, pu = 0f, pv = 0f;
                if (parts.Length < needed ||
                    !TryToken(xIndex, out var x) ||
                    !TryToken(yIndex, out var y) ||
                    !TryToken(zIndex, out var z) ||
                    (hasNormals &&
                     (!TryToken(nxIndex, out pnx) ||
                      !TryToken(nyIndex, out pny) ||
                      !TryToken(nzIndex, out pnz))) ||
                    (hasUv && (!TryToken(uIndex, out pu) ||
                              !TryToken(vIndex, out pv))))
                    continue;
                vertices.Add(new MeshVertexData(
                    new Vector3(x, y, z),
                    hasNormals ? new Vector3(pnx, pny, pnz) : default,
                    hasUv ? new Vector2(pu, pv) : default));
                parsed++;
            }
            return parsed > 0;
        }

        if (format != "binary_little_endian" &&
            format != "binary_big_endian")
            return false;
        var bigEndian = format == "binary_big_endian";
        var stride = 0;
        var propertyOffsets = new int[vertexProperties.Count];
        for (var i = 0; i < vertexProperties.Count; i++)
        {
            if (!PlyTypeSizes.TryGetValue(vertexProperties[i].Type, out var size))
                return false;
            propertyOffsets[i] = stride;
            stride += size;
        }
        if (stride <= 0 ||
            (long)dataOffset + (long)stride * vertexCount > bytes.Length)
            return false;

        for (var i = 0; i < vertexCount; i++)
        {
            float Read(int propertyIndex) => ReadPlyScalar(
                bytes.AsSpan(dataOffset + i * stride +
                             propertyOffsets[propertyIndex]),
                vertexProperties[propertyIndex].Type, bigEndian);
            vertices.Add(new MeshVertexData(
                new Vector3(Read(xIndex), Read(yIndex), Read(zIndex)),
                hasNormals
                    ? new Vector3(Read(nxIndex), Read(nyIndex), Read(nzIndex))
                    : default,
                hasUv ? new Vector2(Read(uIndex), Read(vIndex)) : default));
        }
        return vertices.Count > 0;
    }

    private static float ReadPlyScalar(ReadOnlySpan<byte> span, string type,
        bool bigEndian) => type switch
        {
            "float" or "float32" => bigEndian
                ? BinaryPrimitives.ReadSingleBigEndian(span)
                : BinaryPrimitives.ReadSingleLittleEndian(span),
            "double" or "float64" => bigEndian
                ? (float)BinaryPrimitives.ReadDoubleBigEndian(span)
                : (float)BinaryPrimitives.ReadDoubleLittleEndian(span),
            "char" or "int8" => (sbyte)span[0],
            "uchar" or "uint8" => span[0],
            "short" or "int16" => bigEndian
                ? BinaryPrimitives.ReadInt16BigEndian(span)
                : BinaryPrimitives.ReadInt16LittleEndian(span),
            "ushort" or "uint16" => bigEndian
                ? BinaryPrimitives.ReadUInt16BigEndian(span)
                : BinaryPrimitives.ReadUInt16LittleEndian(span),
            "int" or "int32" => bigEndian
                ? BinaryPrimitives.ReadInt32BigEndian(span)
                : BinaryPrimitives.ReadInt32LittleEndian(span),
            _ => bigEndian
                ? BinaryPrimitives.ReadUInt32BigEndian(span)
                : BinaryPrimitives.ReadUInt32LittleEndian(span),
        };

    private static bool TryReadGltfBounds(ReadOnlyMemory<byte> json,
        string? baseDirectory, byte[]? glbBinary, out Vector3 min,
        out Vector3 max)
    {
        min = default;
        max = default;
        using var document = JsonDocument.Parse(json);
        var root = document.RootElement;
        if (!root.TryGetProperty("accessors", out var accessors) ||
            accessors.ValueKind != JsonValueKind.Array ||
            !root.TryGetProperty("meshes", out var meshes) ||
            meshes.ValueKind != JsonValueKind.Array)
        {
            return false;
        }

        var bufferViews = root.TryGetProperty("bufferViews", out var views) &&
                          views.ValueKind == JsonValueKind.Array
            ? views
            : default;
        var buffers = root.TryGetProperty("buffers", out var buffersElement) &&
                      buffersElement.ValueKind == JsonValueKind.Array
            ? buffersElement
            : default;
        var bufferCache = new Dictionary<int, byte[]>();

        var any = false;
        var accessorCount = accessors.GetArrayLength();
        foreach (var mesh in meshes.EnumerateArray())
        {
            if (!mesh.TryGetProperty("primitives", out var primitives) ||
                primitives.ValueKind != JsonValueKind.Array)
            {
                continue;
            }

            foreach (var primitive in primitives.EnumerateArray())
            {
                if (!primitive.TryGetProperty("attributes", out var attributes) ||
                    !attributes.TryGetProperty("POSITION", out var position) ||
                    position.ValueKind != JsonValueKind.Number)
                {
                    continue;
                }

                var accessorIndex = position.GetInt32();
                if (accessorIndex < 0 || accessorIndex >= accessorCount)
                    continue;
                var accessor = accessors[accessorIndex];

                Vector3 localMin;
                Vector3 localMax;
                if (accessor.TryGetProperty("min", out var accessorMin) &&
                    accessor.TryGetProperty("max", out var accessorMax) &&
                    TryGetVec3(accessorMin, out localMin) &&
                    TryGetVec3(accessorMax, out localMax))
                {
                    // Fast path: conforming exporters publish POSITION min/max.
                }
                else if (!TryReadAccessorDataBounds(
                             accessors, accessorIndex, bufferViews, buffers,
                             baseDirectory, glbBinary, bufferCache,
                             out localMin, out localMax))
                {
                    // Matches the native importer, which reads the buffer data
                    // directly; assets without min/max still get real bounds
                    // instead of the conservative unit fallback.
                    continue;
                }

                min = any ? Vector3.Min(min, localMin) : localMin;
                max = any ? Vector3.Max(max, localMax) : localMax;
                any = true;
            }
        }

        return any;
    }

    private static bool TryReadAccessorDataBounds(
        JsonElement accessors, int accessorIndex, JsonElement bufferViews,
        JsonElement buffers, string? baseDirectory, byte[]? glbBinary,
        Dictionary<int, byte[]> bufferCache, out Vector3 min, out Vector3 max)
    {
        min = default;
        max = default;
        var accessor = accessors[accessorIndex];
        if (accessor.ValueKind != JsonValueKind.Object ||
            accessor.TryGetProperty("sparse", out _) ||
            !TryGetInt(accessor, "count", out var count) ||
            count <= 0 || count > MaxVertices ||
            !TryGetInt(accessor, "componentType", out var componentType) ||
            componentType != GltfFloat ||
            !accessor.TryGetProperty("type", out var type) ||
            type.ValueKind != JsonValueKind.String ||
            !string.Equals(type.GetString(), "VEC3", StringComparison.Ordinal) ||
            !TryGetInt(accessor, "bufferView", out var viewIndex))
        {
            return false;
        }

        if (bufferViews.ValueKind != JsonValueKind.Array ||
            viewIndex < 0 || viewIndex >= bufferViews.GetArrayLength())
        {
            return false;
        }

        var view = bufferViews[viewIndex];
        if (view.ValueKind != JsonValueKind.Object ||
            TryGetInt(view, "byteStride", out var stride) && stride != 0 ||
            !TryGetInt(view, "buffer", out var bufferIndex) ||
            !TryGetInt(view, "byteLength", out var viewLength) ||
            viewLength <= 0)
        {
            return false;
        }

        var viewOffset = 0;
        TryGetInt(view, "byteOffset", out viewOffset);
        var accessorOffset = 0;
        TryGetInt(accessor, "byteOffset", out accessorOffset);

        var elementSize = 3 * sizeof(float);
        if (accessorOffset < 0 || viewOffset < 0 ||
            (long)accessorOffset + (long)count * elementSize > viewLength)
        {
            return false;
        }

        if (!TryResolveBufferData(
                buffers, bufferIndex, baseDirectory, glbBinary, bufferCache,
                out var data))
        {
            return false;
        }

        if (viewOffset < 0 || viewOffset > data.Length ||
            (long)viewOffset + viewLength > data.Length)
        {
            return false;
        }

        var start = viewOffset + accessorOffset;
        if ((long)start + (long)count * elementSize > data.Length)
            return false;

        var span = data.AsSpan();
        var any = false;
        for (var index = 0; index < count; index++)
        {
            var point = start + index * elementSize;
            var x = BinaryPrimitives.ReadSingleLittleEndian(span[point..]);
            var y = BinaryPrimitives.ReadSingleLittleEndian(span[(point + 4)..]);
            var z = BinaryPrimitives.ReadSingleLittleEndian(span[(point + 8)..]);
            if (!float.IsFinite(x) || !float.IsFinite(y) || !float.IsFinite(z))
                continue;
            var vertex = new Vector3(x, y, z);
            min = any ? Vector3.Min(min, vertex) : vertex;
            max = any ? Vector3.Max(max, vertex) : vertex;
            any = true;
        }

        return any;
    }

    private static bool TryResolveBufferData(
        JsonElement buffers, int index, string? baseDirectory,
        byte[]? glbBinary, Dictionary<int, byte[]> cache, out byte[] data)
    {
        if (cache.TryGetValue(index, out var cached) && cached is not null)
        {
            data = cached;
            return true;
        }
        data = Array.Empty<byte>();
        if (buffers.ValueKind != JsonValueKind.Array ||
            index < 0 || index >= buffers.GetArrayLength())
        {
            return false;
        }

        var buffer = buffers[index];
        if (buffer.ValueKind != JsonValueKind.Object)
            return false;

        var declaredLength = long.MaxValue;
        if (buffer.TryGetProperty("byteLength", out var lengthElement) &&
            lengthElement.ValueKind == JsonValueKind.Number)
        {
            declaredLength = lengthElement.GetInt64();
        }

        if (buffer.TryGetProperty("uri", out var uriElement) &&
            uriElement.ValueKind == JsonValueKind.String)
        {
            var uri = uriElement.GetString() ?? string.Empty;
            if (!TryReadBufferUri(uri, baseDirectory, out data))
                return false;
        }
        else
        {
            // GLB stores buffer 0 inline in the BIN chunk; external accessors
            // must still carry an explicit URI.
            if (glbBinary is null || index != 0)
                return false;
            data = glbBinary;
        }

        if ((long)data.Length > MaxBufferBytes ||
            declaredLength > data.Length)
        {
            return false;
        }

        cache[index] = data;
        return true;
    }

    private static bool TryReadBufferUri(string uri, string? baseDirectory,
        out byte[] data)
    {
        data = Array.Empty<byte>();
        if (string.IsNullOrWhiteSpace(uri))
            return false;

        if (uri.StartsWith("data:", StringComparison.OrdinalIgnoreCase))
        {
            var comma = uri.IndexOf(',');
            if (comma <= 0 || !uri[..comma].EndsWith(
                    ";base64", StringComparison.OrdinalIgnoreCase))
            {
                return false;
            }
            try
            {
                data = Convert.FromBase64String(uri[(comma + 1)..]);
                return true;
            }
            catch (FormatException)
            {
                return false;
            }
        }

        // External buffers must stay beside the glTF file; reject schemes,
        // absolute paths, and parent traversal.
        if (baseDirectory is null || !IsSafeRelativeBufferPath(uri))
            return false;

        try
        {
            var path = Path.Combine(baseDirectory, uri.Replace('\\', '/'));
            var info = new FileInfo(path);
            if (!info.Exists || info.Length > MaxBufferBytes)
                return false;
            data = File.ReadAllBytes(path);
            return true;
        }
        catch (IOException)
        {
            return false;
        }
        catch (UnauthorizedAccessException)
        {
            return false;
        }
    }

    private static bool IsSafeRelativeBufferPath(string uri)
    {
        if (uri.IndexOf(':') >= 0 || Path.IsPathRooted(uri))
            return false;
        var normalized = uri.Replace('\\', '/');
        foreach (var segment in normalized.Split('/'))
        {
            if (segment.Length == 0 || segment == "..")
                return false;
        }
        return true;
    }

    private static bool TryReadGlbBounds(byte[] bytes, string? baseDirectory,
        out Vector3 min, out Vector3 max)
    {
        // GLB header: magic, version, total length; then length/type chunks.
        const uint magic = 0x46546C67u;  // "glTF"
        const uint jsonChunk = 0x4E4F534Au;  // "JSON"
        const uint binChunk = 0x004E4942u;  // "BIN\0"
        min = default;
        max = default;
        if (bytes.Length < 12 ||
            BinaryPrimitives.ReadUInt32LittleEndian(bytes) != magic)
        {
            return false;
        }

        ReadOnlyMemory<byte> json = default;
        byte[]? bin = null;
        var offset = 12;
        while (offset + 8 <= bytes.Length)
        {
            var chunkLength = BinaryPrimitives.ReadUInt32LittleEndian(
                bytes.AsSpan(offset));
            var chunkType = BinaryPrimitives.ReadUInt32LittleEndian(
                bytes.AsSpan(offset + 4));
            offset += 8;
            if (chunkLength > (uint)(bytes.Length - offset))
                return false;
            if (chunkType == jsonChunk)
            {
                json = bytes.AsMemory(offset, (int)chunkLength);
            }
            else if (chunkType == binChunk && bin is null)
            {
                bin = bytes.AsSpan(offset, (int)chunkLength).ToArray();
            }

            offset += (int)chunkLength;
        }

        return !json.IsEmpty && TryReadGltfBounds(
            json, baseDirectory, bin, out min, out max);
    }

    private static bool TryGetInt(JsonElement element, string name,
        out int value)
    {
        value = 0;
        return element.ValueKind == JsonValueKind.Object &&
               element.TryGetProperty(name, out var property) &&
               property.ValueKind == JsonValueKind.Number &&
               property.TryGetInt32(out value);
    }

    private static bool TryGetVec3(JsonElement element, out Vector3 value)
    {
        value = default;
        if (element.ValueKind != JsonValueKind.Array ||
            element.GetArrayLength() < 3)
        {
            return false;
        }

        var x = element[0];
        var y = element[1];
        var z = element[2];
        if (x.ValueKind != JsonValueKind.Number ||
            y.ValueKind != JsonValueKind.Number ||
            z.ValueKind != JsonValueKind.Number)
        {
            return false;
        }

        value = new Vector3(
            (float)x.GetDouble(), (float)y.GetDouble(), (float)z.GetDouble());
        return float.IsFinite(value.X) && float.IsFinite(value.Y) &&
               float.IsFinite(value.Z);
    }

    // ── FBX (binary + ASCII) vertex bounds ───────────────────────────────
    // Bounds only need the Vertices arrays under Geometry nodes. Binary FBX
    // carries them as (optionally zlib-compressed) double/float arrays in a
    // sentinel-terminated node tree; ASCII FBX lists them as comma-separated
    // numbers. Anything malformed fails closed to the metadata fallback.

    private static bool TryReadFbxBounds(string fullPath, out Vector3 min,
        out Vector3 max)
    {
        min = new Vector3(float.MaxValue);
        max = new Vector3(float.MinValue);
        byte[] bytes;
        try
        {
            bytes = File.ReadAllBytes(fullPath);
        }
        catch (IOException)
        {
            return false;
        }
        catch (UnauthorizedAccessException)
        {
            return false;
        }
        if (bytes.Length == 0 || bytes.Length > MaxBufferBytes)
            return false;

        var any = false;
        var vertexCount = 0;
        var ok = IsBinaryFbx(bytes)
            ? TryReadBinaryFbxBounds(bytes, ref min, ref max, ref any,
                ref vertexCount)
            : TryReadAsciiFbxBounds(bytes, ref min, ref max, ref any,
                ref vertexCount);
        return ok && any;
    }

    private static bool AccumulateVertex(double x, double y, double z,
        ref Vector3 min, ref Vector3 max, ref bool any, ref int vertexCount)
    {
        if (!double.IsFinite(x) || !double.IsFinite(y) || !double.IsFinite(z))
            return true;
        if (++vertexCount > MaxVertices)
            return false;
        var point = new Vector3((float)x, (float)y, (float)z);
        min = Vector3.Min(min, point);
        max = Vector3.Max(max, point);
        any = true;
        return true;
    }

    private static bool IsBinaryFbx(ReadOnlySpan<byte> bytes)
        => bytes.Length >= 18 &&
           Encoding.ASCII.GetString(bytes[..18]) == "Kaydara FBX Binary";

    private static bool ReadFbxNodeHeader(byte[] bytes, int offset, bool wide,
        out string name, out int propsStart, out int propsEnd, out int nodeEnd,
        out bool sentinel)
    {
        name = string.Empty;
        propsStart = 0;
        propsEnd = 0;
        nodeEnd = 0;
        sentinel = false;
        var headerSize = wide ? 25 : 13;
        if (offset < 0 || bytes.Length - offset < headerSize)
            return false;

        ulong endOffset;
        ulong numProperties;
        ulong propertyLength;
        if (wide)
        {
            endOffset = BinaryPrimitives.ReadUInt64LittleEndian(
                bytes.AsSpan(offset, 8));
            numProperties = BinaryPrimitives.ReadUInt64LittleEndian(
                bytes.AsSpan(offset + 8, 8));
            propertyLength = BinaryPrimitives.ReadUInt64LittleEndian(
                bytes.AsSpan(offset + 16, 8));
        }
        else
        {
            endOffset = BinaryPrimitives.ReadUInt32LittleEndian(
                bytes.AsSpan(offset, 4));
            numProperties = BinaryPrimitives.ReadUInt32LittleEndian(
                bytes.AsSpan(offset + 4, 4));
            propertyLength = BinaryPrimitives.ReadUInt32LittleEndian(
                bytes.AsSpan(offset + 8, 4));
        }

        if (endOffset == 0 && numProperties == 0 && propertyLength == 0)
        {
            sentinel = true;
            return true;
        }

        var nameLength = bytes[offset + headerSize - 1];
        var nameStart = offset + headerSize;
        if (nameLength == 0 || endOffset <= (ulong)offset ||
            endOffset > (ulong)bytes.Length ||
            (ulong)nameStart + nameLength + propertyLength > endOffset)
            return false;

        name = Encoding.ASCII.GetString(bytes, nameStart, nameLength);
        propsStart = nameStart + nameLength;
        propsEnd = propsStart + (int)propertyLength;
        nodeEnd = (int)endOffset;
        return true;
    }

    private static bool TryReadBinaryFbxBounds(byte[] bytes, ref Vector3 min,
        ref Vector3 max, ref bool any, ref int vertexCount)
    {
        if (bytes.Length < 27)
            return false;
        var version = BinaryPrimitives.ReadUInt32LittleEndian(
            bytes.AsSpan(23, 4));
        var wide = version >= 7500;
        return ParseFbxNodes(bytes, 27, bytes.Length, wide, 0,
            ref min, ref max, ref any, ref vertexCount);
    }

    private static bool ParseFbxNodes(byte[] bytes, int start, int limit,
        bool wide, int depth, ref Vector3 min, ref Vector3 max, ref bool any,
        ref int vertexCount)
    {
        if (depth > 32)
            return false;
        var headerSize = wide ? 25 : 13;
        var offset = start;
        while (offset < limit)
        {
            if (!ReadFbxNodeHeader(bytes, offset, wide, out var name,
                    out _, out var propsEnd, out var nodeEnd, out var sentinel))
                return false;
            if (sentinel)
                return true;

            if (name == "Geometry")
            {
                if (!ParseFbxGeometryVertices(bytes, propsEnd, nodeEnd, wide,
                        ref min, ref max, ref any, ref vertexCount))
                    return false;
            }
            else if (propsEnd < nodeEnd)
            {
                if (!ParseFbxNodes(bytes, propsEnd, nodeEnd, wide, depth + 1,
                        ref min, ref max, ref any, ref vertexCount))
                    return false;
            }

            offset = nodeEnd;
        }
        return true;
    }

    private static bool ParseFbxGeometryVertices(byte[] bytes, int start,
        int limit, bool wide, ref Vector3 min, ref Vector3 max, ref bool any,
        ref int vertexCount)
    {
        var offset = start;
        while (offset < limit)
        {
            if (!ReadFbxNodeHeader(bytes, offset, wide, out var name,
                    out var propsStart, out var propsEnd, out var nodeEnd,
                    out var sentinel))
                return false;
            if (sentinel)
                return true;

            if (name == "Vertices" &&
                !TryAccumulateFbxVertexArray(bytes, propsStart, propsEnd,
                    ref min, ref max, ref any, ref vertexCount))
                return false;

            offset = nodeEnd;
        }
        return true;
    }

    private static bool TryAccumulateFbxVertexArray(byte[] bytes, int start,
        int end, ref Vector3 min, ref Vector3 max, ref bool any,
        ref int vertexCount)
    {
        if (start >= end)
            return true;
        var type = (char)bytes[start];
        if (type is not ('d' or 'f'))
            return true; // first property is not a vertex array; contributes nothing
        if (end - (start + 1) < 12)
            return false;

        var count = BinaryPrimitives.ReadUInt32LittleEndian(
            bytes.AsSpan(start + 1, 4));
        var encoding = BinaryPrimitives.ReadUInt32LittleEndian(
            bytes.AsSpan(start + 5, 4));
        var compressedLength = BinaryPrimitives.ReadUInt32LittleEndian(
            bytes.AsSpan(start + 9, 4));
        var elementSize = type == 'd' ? 8 : 4;
        if (count > (ulong)MaxVertices * 3)
            return false;
        var expectedBytes = (long)count * elementSize;

        byte[] raw;
        var dataStart = start + 13;
        if (encoding == 0)
        {
            if (expectedBytes > bytes.Length - dataStart)
                return false;
            raw = bytes.AsSpan(dataStart, (int)expectedBytes).ToArray();
        }
        else if (encoding == 1)
        {
            if (compressedLength > (uint)(bytes.Length - dataStart))
                return false;
            var decompressed = TryDecompressZlib(
                bytes.AsSpan(dataStart, (int)compressedLength), expectedBytes);
            if (decompressed is null)
                return false;
            raw = decompressed;
        }
        else
        {
            return false;
        }

        for (uint i = 0; i + 2 < count; i += 3)
        {
            double x, y, z;
            if (type == 'd')
            {
                x = BinaryPrimitives.ReadDoubleLittleEndian(
                    raw.AsSpan((int)i * 8, 8));
                y = BinaryPrimitives.ReadDoubleLittleEndian(
                    raw.AsSpan((int)i * 8 + 8, 8));
                z = BinaryPrimitives.ReadDoubleLittleEndian(
                    raw.AsSpan((int)i * 8 + 16, 8));
            }
            else
            {
                x = BinaryPrimitives.ReadSingleLittleEndian(
                    raw.AsSpan((int)i * 4, 4));
                y = BinaryPrimitives.ReadSingleLittleEndian(
                    raw.AsSpan((int)i * 4 + 4, 4));
                z = BinaryPrimitives.ReadSingleLittleEndian(
                    raw.AsSpan((int)i * 4 + 8, 4));
            }
            if (!AccumulateVertex(x, y, z, ref min, ref max, ref any,
                    ref vertexCount))
                return false;
        }
        return true;
    }

    private static byte[]? TryDecompressZlib(ReadOnlySpan<byte> segment,
        long expectedBytes)
    {
        try
        {
            using var input = new MemoryStream(segment.ToArray());
            using var zlib = new ZLibStream(input, CompressionMode.Decompress);
            using var output = new MemoryStream();
            var buffer = new byte[81920];
            int read;
            while ((read = zlib.Read(buffer, 0, buffer.Length)) > 0)
            {
                if (output.Length + read > expectedBytes)
                    return null;
                output.Write(buffer, 0, read);
            }
            return output.Length == expectedBytes ? output.ToArray() : null;
        }
        catch (InvalidDataException)
        {
            return null;
        }
    }

    private static bool TryReadAsciiFbxBounds(byte[] bytes, ref Vector3 min,
        ref Vector3 max, ref bool any, ref int vertexCount)
    {
        var text = Encoding.UTF8.GetString(bytes);
        var inVertices = false;
        var verticesIndent = 0;
        var pending = new List<double>(3);
        foreach (var rawLine in text.Split('\n'))
        {
            var line = rawLine.TrimEnd('\r');
            var indent = 0;
            while (indent < line.Length &&
                   (line[indent] == ' ' || line[indent] == '\t'))
                indent++;
            var trimmed = line.Trim();

            if (!inVertices)
            {
                if (trimmed.StartsWith("Vertices:", StringComparison.Ordinal))
                {
                    inVertices = true;
                    verticesIndent = indent;
                }
                continue;
            }

            if (trimmed == "}" && indent <= verticesIndent)
            {
                inVertices = false;
                pending.Clear();
                continue;
            }

            var payload = trimmed.StartsWith("a:", StringComparison.Ordinal)
                ? trimmed[2..].TrimStart()
                : trimmed;
            if (payload.Length == 0 ||
                !(char.IsDigit(payload[0]) || payload[0] is '-' or '+' or '.'))
                continue;

            foreach (var part in payload.Split(
                         ',', StringSplitOptions.RemoveEmptyEntries))
            {
                if (!double.TryParse(part.Trim(), NumberStyles.Float,
                        CultureInfo.InvariantCulture, out var value))
                    continue;
                pending.Add(value);
                if (pending.Count == 3)
                {
                    if (!AccumulateVertex(pending[0], pending[1], pending[2],
                            ref min, ref max, ref any, ref vertexCount))
                        return false;
                    pending.Clear();
                }
            }
        }
        return true;
    }

    private readonly record struct CachedBounds(
        long StampTicks, long Size, Vector3 Min, Vector3 Max);

    private readonly record struct CachedVertices(
        long StampTicks, long Size, List<MeshVertexData> Vertices,
        List<int>? Indices);
}
