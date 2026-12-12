using System.Numerics;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Pure index/vertex topology transforms for mesh edit mode. These run
/// on the managed geometry cache and are mirrored by the native
/// op122-124 handlers on the runtime mesh; both sides must agree on
/// vertex/index ordering (deleted faces removed in place, deleted
/// vertices compacted with remap, extrude appends per-face vertices
/// followed by cap + side indices per face).
/// </summary>
public static class MeshTopology
{
    /// <summary>Removes the given triangles (by face index) from the index list.</summary>
    public static List<int> DeleteFaces(IReadOnlyList<int> indices,
        IReadOnlySet<int> faces)
    {
        var result = new List<int>();
        var faceCount = indices.Count / 3;
        for (var f = 0; f < faceCount; f++)
        {
            if (faces.Contains(f))
                continue;
            result.Add(indices[f * 3]);
            result.Add(indices[f * 3 + 1]);
            result.Add(indices[f * 3 + 2]);
        }
        return result;
    }

    /// <summary>
    /// Removes vertices (dropping every face that references them) and
    /// remaps surviving indices. Returns the old→new index map (-1 for
    /// deleted) via <paramref name="remap"/>.
    /// </summary>
    public static List<int> DeleteVertices(IReadOnlyList<int> indices,
        int vertexCount, IReadOnlySet<int> vertices, out int[] remap)
    {
        remap = new int[vertexCount];
        var next = 0;
        for (var i = 0; i < vertexCount; i++)
            remap[i] = vertices.Contains(i) ? -1 : next++;
        var result = new List<int>();
        var faceCount = indices.Count / 3;
        for (var f = 0; f < faceCount; f++)
        {
            var a = indices[f * 3];
            var b = indices[f * 3 + 1];
            var c = indices[f * 3 + 2];
            if (a < 0 || b < 0 || c < 0 || a >= vertexCount ||
                b >= vertexCount || c >= vertexCount)
                continue;
            if (remap[a] < 0 || remap[b] < 0 || remap[c] < 0)
                continue;
            result.Add(remap[a]);
            result.Add(remap[b]);
            result.Add(remap[c]);
        }
        return result;
    }

    /// <summary>Surviving vertex positions after DeleteVertices compaction.</summary>
    public static List<Vector3> CompactPositions(
        IReadOnlyList<Vector3> positions, IReadOnlySet<int> delete,
        int[] remap)
    {
        var result = new List<Vector3>();
        for (var i = 0; i < positions.Count; i++)
        {
            if (remap[i] >= 0)
                result.Add(positions[i]);
        }
        return result;
    }

    /// <summary>
    /// Extrudes faces by an offset vector: appends three new vertices
    /// per face (source corners + offset), then for each face appends
    /// the cap triangle followed by two triangles per side edge.
    /// Returns the appended vertex positions; indices are appended to
    /// <paramref name="indices"/> in place.
    /// </summary>
    public static List<Vector3> ExtrudeFaces(IReadOnlyList<Vector3> positions,
        List<int> indices, IReadOnlyList<int> faces, Vector3 offset)
    {
        var appended = new List<Vector3>();
        var baseIndex = positions.Count;
        foreach (var face in faces)
        {
            if (face < 0 || face * 3 + 2 >= indices.Count)
                continue;
            var a = indices[face * 3];
            var b = indices[face * 3 + 1];
            var c = indices[face * 3 + 2];
            if (a < 0 || b < 0 || c < 0 || a >= positions.Count ||
                b >= positions.Count || c >= positions.Count)
                continue;
            var na = baseIndex + appended.Count;
            appended.Add(positions[a] + offset);
            appended.Add(positions[b] + offset);
            appended.Add(positions[c] + offset);
            indices.Add(na);
            indices.Add(na + 1);
            indices.Add(na + 2);
            // Side quads per edge (a,b), (b,c), (c,a): (x,y,y'), (x,y',x').
            AddSide(indices, a, b, na, na + 1);
            AddSide(indices, b, c, na + 1, na + 2);
            AddSide(indices, c, a, na + 2, na);
        }
        return appended;
    }

    private static void AddSide(List<int> indices, int x, int y, int nx,
        int ny)
    {
        indices.Add(x);
        indices.Add(y);
        indices.Add(ny);
        indices.Add(x);
        indices.Add(ny);
        indices.Add(nx);
    }
}
