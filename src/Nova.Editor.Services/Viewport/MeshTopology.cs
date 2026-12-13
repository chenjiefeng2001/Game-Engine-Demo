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

    /// <summary>
    /// Splits edges at their midpoints: each requested edge gains one
    /// new vertex (appended in face-traversal order: faces ascending,
    /// per-face edges (0,1),(1,2),(2,0)) and every touched face is
    /// retriangulated around the midpoints. Appended records average
    /// endpoint normals (normalized) and UVs; their base position is the
    /// cache-position midpoint, and <paramref name="appendedOffsets"/>
    /// carries the extra offset making base+offset equal the midpoint
    /// of the endpoints' final (offset-applied) positions. The native
    /// op127 handler mirrors this ordering and triangulation exactly.
    /// </summary>
    public static List<MeshVertexData> SplitEdges(
        IReadOnlyList<MeshVertexData> vertices, List<int> indices,
        IReadOnlySet<(int A, int B)> edges,
        IReadOnlyDictionary<int, Vector3> offsets,
        out Dictionary<int, Vector3> appendedOffsets)
    {
        var localOffsets = new Dictionary<int, Vector3>();
        appendedOffsets = localOffsets;
        var appended = new List<MeshVertexData>();
        var midpointOf = new Dictionary<(int, int), int>();
        var faceCount = indices.Count / 3;

        int Midpoint(int a, int b)
        {
            var key = (Math.Min(a, b), Math.Max(a, b));
            if (midpointOf.TryGetValue(key, out var existing))
                return existing;
            var newIndex = vertices.Count + appended.Count;
            var va = vertices[a];
            var vb = vertices[b];
            var baseMid = (va.Position + vb.Position) * 0.5f;
            var offA = offsets.TryGetValue(a, out var oa) ? oa : Vector3.Zero;
            var offB = offsets.TryGetValue(b, out var ob) ? ob : Vector3.Zero;
            var finalMid = (va.Position + offA + vb.Position + offB) * 0.5f;
            var normal = va.Normal + vb.Normal;
            var normalLen = normal.Length();
            normal = normalLen > 1e-9f ? normal / normalLen : va.Normal;
            appended.Add(new MeshVertexData(baseMid, normal,
                (va.Uv + vb.Uv) * 0.5f));
            localOffsets[newIndex] = finalMid - baseMid;
            midpointOf[key] = newIndex;
            return newIndex;
        }

        var result = new List<int>();
        for (var f = 0; f < faceCount; f++)
        {
            var c0 = indices[f * 3];
            var c1 = indices[f * 3 + 1];
            var c2 = indices[f * 3 + 2];
            var corners = new[] { c0, c1, c2 };
            var mids = new[] { -1, -1, -1 };
            var splits = 0;
            for (var e = 0; e < 3; e++)
            {
                var a = corners[e];
                var b = corners[(e + 1) % 3];
                var key = (Math.Min(a, b), Math.Max(a, b));
                if (!edges.Contains(key))
                    continue;
                if (a < 0 || b < 0 || a >= vertices.Count ||
                    b >= vertices.Count)
                    continue;
                mids[e] = Midpoint(a, b);
                splits++;
            }
            if (splits == 0)
            {
                result.Add(c0);
                result.Add(c1);
                result.Add(c2);
                continue;
            }
            if (splits == 3)
            {
                result.Add(c0); result.Add(mids[0]); result.Add(mids[2]);
                result.Add(mids[0]); result.Add(c1); result.Add(mids[1]);
                result.Add(mids[1]); result.Add(c2); result.Add(mids[2]);
                result.Add(mids[0]); result.Add(mids[1]); result.Add(mids[2]);
                continue;
            }
            if (splits == 1)
            {
                var k = Array.IndexOf(mids, mids.First(m => m >= 0));
                var a = corners[k];
                var b = corners[(k + 1) % 3];
                var c = corners[(k + 2) % 3];
                result.Add(a); result.Add(mids[k]); result.Add(c);
                result.Add(mids[k]); result.Add(b); result.Add(c);
                continue;
            }
            // Two splits: rotate so the unsplit edge is (C,A).
            var u = Array.IndexOf(mids, -1);
            var cc = corners[u];
            var aa = corners[(u + 1) % 3];
            var bb = corners[(u + 2) % 3];
            var m0 = mids[(u + 1) % 3];
            var m1 = mids[(u + 2) % 3];
            result.Add(cc); result.Add(aa); result.Add(m0);
            result.Add(m0); result.Add(bb); result.Add(m1);
            result.Add(m0); result.Add(m1); result.Add(cc);
        }
        indices.Clear();
        indices.AddRange(result);
        return appended;
    }

    /// <summary>All vertices sharing a face with any selected vertex.</summary>
    public static HashSet<int> ExpandVertices(IReadOnlyList<int> indices,
        IReadOnlySet<int> selected)
    {
        var result = new HashSet<int>(selected);
        var faceCount = indices.Count / 3;
        for (var f = 0; f < faceCount; f++)
        {
            var a = indices[f * 3];
            var b = indices[f * 3 + 1];
            var c = indices[f * 3 + 2];
            if (selected.Contains(a) || selected.Contains(b) ||
                selected.Contains(c))
            {
                result.Add(a);
                result.Add(b);
                result.Add(c);
            }
        }
        return result;
    }

    /// <summary>Faces sharing an edge with any selected face.</summary>
    public static HashSet<int> ExpandFaces(IReadOnlyList<int> indices,
        IReadOnlySet<int> selected)
    {
        var result = new HashSet<int>(selected);
        var faceCount = indices.Count / 3;
        var byEdge = new Dictionary<(int, int), List<int>>();
        for (var f = 0; f < faceCount; f++)
        {
            for (var e = 0; e < 3; e++)
            {
                var a = indices[f * 3 + e];
                var b = indices[f * 3 + (e + 1) % 3];
                var key = (Math.Min(a, b), Math.Max(a, b));
                if (!byEdge.TryGetValue(key, out var list))
                    byEdge[key] = list = [];
                list.Add(f);
            }
        }
        foreach (var face in selected)
        {
            if (face < 0 || face >= faceCount)
                continue;
            for (var e = 0; e < 3; e++)
            {
                var a = indices[face * 3 + e];
                var b = indices[face * 3 + (e + 1) % 3];
                var key = (Math.Min(a, b), Math.Max(a, b));
                foreach (var neighbor in byEdge[key])
                    result.Add(neighbor);
            }
        }
        return result;
    }

    /// <summary>All edges of faces incident to any selected edge.</summary>
    public static HashSet<(int A, int B)> ExpandEdges(
        IReadOnlyList<int> indices, IReadOnlySet<(int A, int B)> selected)
    {
        var result = new HashSet<(int, int)>(selected);
        var faceCount = indices.Count / 3;
        for (var f = 0; f < faceCount; f++)
        {
            var corners = new[]
            {
                indices[f * 3], indices[f * 3 + 1], indices[f * 3 + 2],
            };
            var hit = false;
            for (var e = 0; e < 3 && !hit; e++)
            {
                var a = Math.Min(corners[e], corners[(e + 1) % 3]);
                var b = Math.Max(corners[e], corners[(e + 1) % 3]);
                hit = selected.Contains((a, b));
            }
            if (!hit)
                continue;
            for (var e = 0; e < 3; e++)
            {
                var a = Math.Min(corners[e], corners[(e + 1) % 3]);
                var b = Math.Max(corners[e], corners[(e + 1) % 3]);
                result.Add((a, b));
            }
        }
        return result;
    }

    /// <summary>
    /// Connected component of <paramref name="seed"/> through faces
    /// sharing a vertex. The component of the smallest seed is taken
    /// when several seeds are given.
    /// </summary>
    public static HashSet<int> ConnectedVertices(IReadOnlyList<int> indices,
        IReadOnlySet<int> seed)
    {
        var result = new HashSet<int>();
        if (seed.Count == 0)
            return result;
        var start = seed.Min();
        var faceCount = indices.Count / 3;
        var facesOf = new Dictionary<int, List<int>>();
        for (var f = 0; f < faceCount; f++)
        {
            for (var e = 0; e < 3; e++)
            {
                var v = indices[f * 3 + e];
                if (!facesOf.TryGetValue(v, out var list))
                    facesOf[v] = list = [];
                list.Add(f);
            }
        }
        var seenFaces = new HashSet<int>();
        var frontier = new Stack<int>();
        frontier.Push(start);
        result.Add(start);
        while (frontier.Count > 0)
        {
            var v = frontier.Pop();
            if (!facesOf.TryGetValue(v, out var faces))
                continue;
            foreach (var f in faces)
            {
                if (!seenFaces.Add(f))
                    continue;
                for (var e = 0; e < 3; e++)
                {
                    var next = indices[f * 3 + e];
                    if (result.Add(next))
                        frontier.Push(next);
                }
            }
        }
        return result;
    }

    /// <summary>
    /// Connected component of <paramref name="seed"/> faces through
    /// shared edges (smallest seed wins when several are given).
    /// </summary>
    public static HashSet<int> ConnectedFaces(IReadOnlyList<int> indices,
        IReadOnlySet<int> seed)
    {
        var result = new HashSet<int>();
        if (seed.Count == 0)
            return result;
        var faceCount = indices.Count / 3;
        var byEdge = EdgeFaceMap(indices, out _);
        var frontier = new Stack<int>();
        frontier.Push(seed.Min());
        while (frontier.Count > 0)
        {
            var f = frontier.Pop();
            if (f < 0 || f >= faceCount || !result.Add(f))
                continue;
            for (var e = 0; e < 3; e++)
            {
                var a = indices[f * 3 + e];
                var b = indices[f * 3 + (e + 1) % 3];
                var key = (Math.Min(a, b), Math.Max(a, b));
                foreach (var neighbor in byEdge[key])
                    if (!result.Contains(neighbor))
                        frontier.Push(neighbor);
            }
        }
        return result;
    }

    /// <summary>
    /// Connected component of <paramref name="seed"/> edges: faces flood
    /// across shared edges from the seed edge's faces, and every edge of
    /// a reached face joins the component. Smallest seed edge wins.
    /// </summary>
    public static HashSet<(int A, int B)> ConnectedEdges(
        IReadOnlyList<int> indices, IReadOnlySet<(int A, int B)> seed)
    {
        var result = new HashSet<(int, int)>();
        if (seed.Count == 0)
            return result;
        var start = seed.Min();
        var faceCount = indices.Count / 3;
        var byEdge = EdgeFaceMap(indices, out var edgeOfFace);
        if (!byEdge.TryGetValue(start, out var startFaces))
            return result;
        var seenFaces = new HashSet<int>();
        var frontier = new Stack<int>(startFaces);
        while (frontier.Count > 0)
        {
            var f = frontier.Pop();
            if (f < 0 || f >= faceCount || !seenFaces.Add(f))
                continue;
            foreach (var edge in edgeOfFace[f])
            {
                result.Add(edge);
                foreach (var neighbor in byEdge[edge])
                    if (!seenFaces.Contains(neighbor))
                        frontier.Push(neighbor);
            }
        }
        return result;
    }

    /// <summary>
    /// Edge loop through <paramref name="seed"/>: walks the face strip
    /// in both directions, at each face exiting via the edge from the
    /// exit vertex to the face's third vertex and crossing into the
    /// neighboring face. Returns the loop edges in path order,
    /// starting from one dead end through the seed to the other.
    /// A seed edge absent from the mesh yields just the seed.
    /// </summary>
    public static List<(int A, int B)> FindEdgeLoop(
        IReadOnlyList<int> indices, (int A, int B) seed)
    {
        var result = new List<(int, int)>();
        var faceCount = indices.Count / 3;
        var byEdge = EdgeFaceMap(indices, out _);
        (int A, int B) seedKey =
            (Math.Min(seed.A, seed.B), Math.Max(seed.A, seed.B));
        if (!byEdge.TryGetValue(seedKey, out var seedFaces) ||
            seedFaces.Count == 0)
        {
            result.Add(seedKey);
            return result;
        }

        List<(int, int)> Walk(int face, int exitVertex)
        {
            var path = new List<(int, int)>();
            var seenFaces = new HashSet<int> { face };
            var currentFace = face;
            var vertex = exitVertex;
            var entryEdge = seedKey;
            while (true)
            {
                var corners = new[]
                {
                    indices[currentFace * 3], indices[currentFace * 3 + 1],
                    indices[currentFace * 3 + 2],
                };
                var third = corners.First(c =>
                    c != entryEdge.A && c != entryEdge.B);
                var exitEdge = (Math.Min(vertex, third),
                                Math.Max(vertex, third));
                path.Add(exitEdge);
                if (!byEdge.TryGetValue(exitEdge, out var neighbors))
                    break;
                var nextFace = neighbors.FirstOrDefault(
                    f => f != currentFace, -1);
                if (nextFace < 0 || !seenFaces.Add(nextFace))
                    break;
                vertex = third;
                entryEdge = exitEdge;
                currentFace = nextFace;
            }
            return path;
        }

        var forward = Walk(seedFaces[0], seedKey.Item2);
        var backward = Walk(seedFaces.Count > 1 ? seedFaces[1] : seedFaces[0],
                            seedKey.Item1);
        backward.Reverse();
        result.AddRange(backward);
        result.Add(seedKey);
        result.AddRange(forward);
        return result;
    }

    private static Dictionary<(int, int), List<int>> EdgeFaceMap(
        IReadOnlyList<int> indices,
        out List<(int, int)[]> edgeOfFace)
    {
        var byEdge = new Dictionary<(int, int), List<int>>();
        var faceCount = indices.Count / 3;
        edgeOfFace = [];
        for (var f = 0; f < faceCount; f++)
        {
            var edges = new (int, int)[3];
            for (var e = 0; e < 3; e++)
            {
                var a = indices[f * 3 + e];
                var b = indices[f * 3 + (e + 1) % 3];
                var key = (Math.Min(a, b), Math.Max(a, b));
                edges[e] = key;
                if (!byEdge.TryGetValue(key, out var list))
                    byEdge[key] = list = [];
                list.Add(f);
            }
            edgeOfFace.Add(edges);
        }
        return byEdge;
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
