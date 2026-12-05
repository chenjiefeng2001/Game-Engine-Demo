using System.Globalization;
using System.Numerics;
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
/// Reads OBJ vertex bounds through the managed asset catalog. The parse is
/// cached by file path plus write stamp/size, so frame-selected, the bounds
/// pivot and Enclose filtering do not re-read the same asset on every call.
/// Non-OBJ meshes deliberately fall back to the conservative component
/// metadata in <see cref="SelectionBounds"/>.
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
        if (record is null || !string.Equals(
                Path.GetExtension(record.FullPath), ".obj",
                StringComparison.OrdinalIgnoreCase))
        {
            return false;
        }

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

        if (!TryReadObjBounds(record.FullPath, out min, out max))
            return false;

        _cache[record.RelativePath] = new CachedBounds(stamp, size, min, max);
        return true;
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

    private readonly record struct CachedBounds(
        long StampTicks, long Size, Vector3 Min, Vector3 Max);
}
