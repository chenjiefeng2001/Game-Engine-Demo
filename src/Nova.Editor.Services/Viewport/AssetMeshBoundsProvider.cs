using System.Buffers.Binary;
using System.Globalization;
using System.Numerics;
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

/// <summary>
/// Reads mesh vertex bounds through the managed asset catalog: OBJ 'v' lines
/// are scanned directly, while glTF/GLB POSITION accessor min/max supply the
/// AABB without parsing buffers. The parse is cached by file path plus write
/// stamp/size, so frame-selected, the bounds pivot and Enclose filtering do
/// not re-read the same asset on every call. Formats without available bounds
/// fall back to the conservative component metadata in
/// <see cref="SelectionBounds"/>.
/// </summary>
public sealed class AssetMeshBoundsProvider(AssetCatalog catalog)
    : IMeshBoundsProvider
{
    private const int MaxLines = 500_000;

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

    private static bool TryReadBounds(string fullPath, out Vector3 min,
        out Vector3 max)
    {
        min = default;
        max = default;
        var extension = Path.GetExtension(fullPath);
        if (string.Equals(extension, ".obj", StringComparison.OrdinalIgnoreCase))
            return TryReadObjBounds(fullPath, out min, out max);
        try
        {
            if (string.Equals(extension, ".gltf",
                    StringComparison.OrdinalIgnoreCase))
            {
                return TryReadGltfBounds(
                    File.ReadAllBytes(fullPath), out min, out max);
            }

            if (string.Equals(extension, ".glb",
                    StringComparison.OrdinalIgnoreCase))
            {
                return TryReadGlbBounds(
                    File.ReadAllBytes(fullPath), out min, out max);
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

    private static bool TryReadGltfBounds(ReadOnlyMemory<byte> json,
        out Vector3 min, out Vector3 max)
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
                if (!accessor.TryGetProperty("min", out var accessorMin) ||
                    !accessor.TryGetProperty("max", out var accessorMax) ||
                    !TryGetVec3(accessorMin, out var localMin) ||
                    !TryGetVec3(accessorMax, out var localMax))
                {
                    continue;
                }

                min = any ? Vector3.Min(min, localMin) : localMin;
                max = any ? Vector3.Max(max, localMax) : localMax;
                any = true;
            }
        }

        return any;
    }

    private static bool TryReadGlbBounds(byte[] bytes, out Vector3 min,
        out Vector3 max)
    {
        // GLB header: magic, version, total length; then length/type chunks.
        // Only the JSON chunk is inspected because it carries accessor min/max.
        const uint magic = 0x46546C67u;  // "glTF"
        const uint jsonChunk = 0x4E4F534Au;  // "JSON"
        min = default;
        max = default;
        if (bytes.Length < 12 ||
            BinaryPrimitives.ReadUInt32LittleEndian(bytes) != magic)
        {
            return false;
        }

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
                return TryReadGltfBounds(
                    bytes.AsMemory(offset, (int)chunkLength), out min, out max);
            }

            offset += (int)chunkLength;
        }

        return false;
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

    private readonly record struct CachedBounds(
        long StampTicks, long Size, Vector3 Min, Vector3 Max);
}
