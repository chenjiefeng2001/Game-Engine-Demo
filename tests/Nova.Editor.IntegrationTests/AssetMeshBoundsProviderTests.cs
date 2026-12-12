using System.Buffers.Binary;
using System.IO.Compression;
using System.Numerics;
using System.Text;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// The asset-catalog mesh bounds provider turns an OBJ's vertex extents into a
/// mesh-local AABB. SelectionBounds then transforms it through the node. The
/// provider must tolerate the native "assets/" prefix, fall back for non-OBJ
/// formats, and refresh its cache when the source file changes.
/// </summary>
[TestClass]
public sealed class AssetMeshBoundsProviderTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(
            Path.GetTempPath(), "nova-mesh-bounds", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path.Combine(_root, "models"));
        File.WriteAllText(Path.Combine(_root, "models", "box.obj"),
            "# test mesh\n" +
            "v -1 0 0\n" +
            "v 2 1 0\n" +
            "v 0 -2 3\n" +
            "f 1 2 3\n");
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); }
        catch { /* best effort */ }
    }

    [TestMethod]
    public void Obj_vertex_bounds_are_read_and_the_assets_prefix_is_tolerated()
    {
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "assets/models/box.obj");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-1f, -2f, 0f), min);
        Assert.AreEqual(new Vector3(2f, 1f, 3f), max);
    }

    [TestMethod]
    public void Gltf_position_accessor_min_max_drive_the_bounds()
    {
        File.WriteAllText(Path.Combine(_root, "models", "tri.gltf"),
            """
            {
              "meshes": [
                { "primitives": [ { "attributes": { "POSITION": 0 } } ] }
              ],
              "accessors": [
                { "type": "VEC3", "min": [-2, -1, -0.5], "max": [3, 2, 1.5] }
              ]
            }
            """);
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/tri.gltf");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-2f, -1f, -0.5f), min);
        Assert.AreEqual(new Vector3(3f, 2f, 1.5f), max);
    }

    [TestMethod]
    public void Glb_json_chunk_bounds_are_read_without_a_sidecar()
    {
        WriteGlb(Path.Combine(_root, "models", "cube.glb"),
            """
            {
              "meshes": [
                { "primitives": [ { "attributes": { "POSITION": 0 } } ] }
              ],
              "accessors": [
                { "type": "VEC3", "min": [-1, -2, -3], "max": [4, 5, 6] }
              ]
            }
            """);
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/cube.glb");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-1f, -2f, -3f), min);
        Assert.AreEqual(new Vector3(4f, 5f, 6f), max);
    }

    [TestMethod]
    public void Gltf_position_without_min_max_reads_the_external_buffer()
    {
        // The native importer reads POSITION straight from buffer data, so an
        // exporter that omits accessor min/max must still frame correctly.
        File.WriteAllText(Path.Combine(_root, "models", "fallback.gltf"),
            """
            {
              "buffers": [ { "uri": "fallback.bin", "byteLength": 36 } ],
              "bufferViews": [ { "buffer": 0, "byteLength": 36 } ],
              "accessors": [
                { "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3" }
              ],
              "meshes": [
                { "primitives": [ { "attributes": { "POSITION": 0 } } ] }
              ]
            }
            """);
        File.WriteAllBytes(Path.Combine(_root, "models", "fallback.bin"),
            FloatBin(-2f, -1f, 0f, 3f, 2f, 0f, 0f, 0f, 4f));

        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/fallback.gltf");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-2f, -1f, 0f), min);
        Assert.AreEqual(new Vector3(3f, 2f, 4f), max);
    }

    [TestMethod]
    public void Glb_position_without_min_max_reads_the_binary_chunk()
    {
        const string json =
            """
            {
              "buffers": [ { "byteLength": 36 } ],
              "bufferViews": [ { "buffer": 0, "byteLength": 36 } ],
              "accessors": [
                { "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3" }
              ],
              "meshes": [
                { "primitives": [ { "attributes": { "POSITION": 0 } } ] }
              ]
            }
            """;
        WriteGlbWithBin(Path.Combine(_root, "models", "fallback.glb"), json,
            FloatBin(-4f, 0f, 1f, 2f, 5f, -1f, 0f, 0f, 0f));

        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/fallback.glb");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-4f, 0f, -1f), min);
        Assert.AreEqual(new Vector3(2f, 5f, 1f), max);
    }

    [TestMethod]
    public void Gltf_external_buffer_outside_the_asset_directory_is_rejected()
    {
        File.WriteAllText(Path.Combine(_root, "models", "unsafe.gltf"),
            """
            {
              "buffers": [ { "uri": "../escape.bin", "byteLength": 12 } ],
              "bufferViews": [ { "buffer": 0, "byteLength": 12 } ],
              "accessors": [
                { "bufferView": 0, "componentType": 5126, "count": 1, "type": "VEC3" }
              ],
              "meshes": [
                { "primitives": [ { "attributes": { "POSITION": 0 } } ] }
              ]
            }
            """);

        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/unsafe.gltf");

        Assert.IsFalse(provider.TryGetNodeBounds(node, out _, out _));
    }

    [TestMethod]
    public void Non_obj_meshes_fall_back_instead_of_guessing()
    {
        File.WriteAllText(Path.Combine(_root, "models", "mesh.ply"),
            "ply\nformat ascii 1.0\n");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/mesh.ply");

        Assert.IsFalse(provider.TryGetNodeBounds(node, out _, out _));
    }

    [TestMethod]
    public void Cached_bounds_refresh_when_the_source_file_changes()
    {
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/box.obj");
        Assert.IsTrue(provider.TryGetNodeBounds(node, out _, out _));

        // A size change invalidates the cache regardless of timestamp
        // granularity, which keeps the test deterministic on fast disks.
        File.WriteAllText(Path.Combine(_root, "models", "box.obj"),
            "v 0 0 0\n" +
            "v 10 10 10\n" +
            "f 1 2\n");
        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(0f, 0f, 0f), min);
        Assert.AreEqual(new Vector3(10f, 10f, 10f), max);
    }

    [TestMethod]
    public void Missing_mesh_asset_returns_false()
    {
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/missing.obj");

        Assert.IsFalse(provider.TryGetNodeBounds(node, out _, out _));
    }

    [TestMethod]
    public void Fbx_files_classify_as_mesh_assets()
    {
        Assert.AreEqual(AssetKind.Mesh, AssetCatalog.Classify("models/hero.fbx"));
    }

    [TestMethod]
    public void Binary_fbx_v7400_raw_double_vertices_drive_the_bounds()
    {
        var path = Path.Combine(_root, "models", "box.fbx");
        WriteBinaryFbx(path, wide: false, version: 7400,
            new FbxNodeSpec("Objects", Array.Empty<byte[]>(),
                new[]
                {
                    FbxGeometry(FbxDoubleArrayProp(-1, 0, 0, 2, 1, 0, 0, -2, 3)),
                }));
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/box.fbx");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-1f, -2f, 0f), min);
        Assert.AreEqual(new Vector3(2f, 1f, 3f), max);
    }

    [TestMethod]
    public void Binary_fbx_v7500_compressed_float_vertices_aggregate_geometries()
    {
        var path = Path.Combine(_root, "models", "pair.fbx");
        WriteBinaryFbx(path, wide: true, version: 7500,
            new FbxNodeSpec("Objects", Array.Empty<byte[]>(),
                new[]
                {
                    FbxGeometry(FbxFloatArrayPropCompressed(0, 0, -5, 1, 1, 1)),
                    FbxGeometry(FbxDoubleArrayProp(3, -1, 2)),
                }));
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/pair.fbx");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(0f, -1f, -5f), min);
        Assert.AreEqual(new Vector3(3f, 1f, 2f), max);
    }

    [TestMethod]
    public void Ascii_fbx_vertices_drive_the_bounds()
    {
        File.WriteAllText(Path.Combine(_root, "models", "ascii.fbx"),
            "; FBX 7.4.0 project file\n" +
            "Objects:  {\n" +
            "    Geometry: 123, \"Mesh\", \"Mesh\" {\n" +
            "        Vertices: *9 {\n" +
            "            a: -1,0,0,2,1,0,\n" +
            "0,-2,3\n" +
            "        }\n" +
            "        PolygonVertexIndex: *3 {\n" +
            "            a: 0,1,-3\n" +
            "        }\n" +
            "    }\n" +
            "}\n");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/ascii.fbx");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-1f, -2f, 0f), min);
        Assert.AreEqual(new Vector3(2f, 1f, 3f), max);
    }

    [TestMethod]
    public void Truncated_binary_fbx_falls_back_without_bounds()
    {
        var path = Path.Combine(_root, "models", "broken.fbx");
        WriteBinaryFbx(path, wide: false, version: 7400,
            new FbxNodeSpec("Objects", Array.Empty<byte[]>(),
                new[]
                {
                    FbxGeometry(FbxDoubleArrayProp(-1, 0, 0, 2, 1, 0, 0, -2, 3)),
                }));
        var bytes = File.ReadAllBytes(path);
        File.WriteAllBytes(path, bytes.AsSpan(0, bytes.Length / 2).ToArray());
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/broken.fbx");

        Assert.IsFalse(provider.TryGetNodeBounds(node, out _, out _));
    }

    [TestMethod]
    public void Ascii_ply_vertex_bounds_are_read()
    {
        File.WriteAllText(Path.Combine(_root, "models", "tri.ply"),
            "ply\n" +
            "format ascii 1.0\n" +
            "element vertex 3\n" +
            "property float x\n" +
            "property float y\n" +
            "property float z\n" +
            "property float nx\n" +
            "property uchar red\n" +
            "element face 1\n" +
            "property list uchar int vertex_indices\n" +
            "end_header\n" +
            "-1 0 0 0 255\n" +
            "2 1 0 0 0\n" +
            "0 -2 3 1 7\n" +
            "3 0 1 2\n");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/tri.ply");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-1f, -2f, 0f), min);
        Assert.AreEqual(new Vector3(2f, 1f, 3f), max);
    }

    [TestMethod]
    public void Ascii_ply_bounds_honor_property_order()
    {
        File.WriteAllText(Path.Combine(_root, "models", "swap.ply"),
            "ply\n" +
            "format ascii 1.0\n" +
            "element vertex 2\n" +
            "property float confidence\n" +
            "property float z\n" +
            "property float y\n" +
            "property float x\n" +
            "end_header\n" +
            "9 30 -2 -1\n" +
            "9 3 1 2\n");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/swap.ply");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-1f, -2f, 3f), min);
        Assert.AreEqual(new Vector3(2f, 1f, 30f), max);
    }

    [TestMethod]
    public void Binary_little_endian_ply_bounds_are_read()
    {
        WriteBinaryPly(Path.Combine(_root, "models", "binle.ply"),
            "binary_little_endian", bigEndian: false);
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/binle.ply");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-1f, -2f, 0f), min);
        Assert.AreEqual(new Vector3(2f, 1f, 3f), max);
    }

    [TestMethod]
    public void Binary_big_endian_double_ply_bounds_are_read()
    {
        WriteBinaryPly(Path.Combine(_root, "models", "bebig.ply"),
            "binary_big_endian", bigEndian: true, doubles: true);
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/bebig.ply");

        Assert.IsTrue(provider.TryGetNodeBounds(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-1f, -2f, 0f), min);
        Assert.AreEqual(new Vector3(2f, 1f, 3f), max);
    }

    [TestMethod]
    public void Malformed_ply_files_fall_back_without_bounds()
    {
        // No x/y/z vertex properties.
        File.WriteAllText(Path.Combine(_root, "models", "bad.ply"),
            "ply\nformat ascii 1.0\nelement vertex 1\n" +
            "property float nx\nend_header\n0\n");
        // Truncated binary payload (declares 3 vertices, carries 1).
        var truncated = Path.Combine(_root, "models", "trunc.ply");
        WriteBinaryPly(truncated, "binary_little_endian", bigEndian: false);
        var bytes = File.ReadAllBytes(truncated);
        File.WriteAllBytes(truncated, bytes[..(bytes.Length - 20)]);

        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        foreach (var asset in new[] { "models/bad.ply", "models/trunc.ply" })
        {
            var node = Node();
            node.AttachComponent(SceneComponentTypes.Mesh);
            node.SetProperty("mesh.asset", asset);
            Assert.IsFalse(provider.TryGetNodeBounds(node, out _, out _), asset);
        }
    }

    private static void WriteBinaryPly(string path, string format,
        bool bigEndian, bool doubles = false)
    {
        var coordType = doubles ? "double" : "float";
        var header =
            "ply\n" +
            $"format {format} 1.0\n" +
            "element vertex 3\n" +
            $"property {coordType} x\n" +
            $"property {coordType} y\n" +
            $"property {coordType} z\n" +
            "property uchar red\n" +
            "end_header\n";
        using var stream = File.Create(path);
        var headerBytes = Encoding.ASCII.GetBytes(header);
        stream.Write(headerBytes, 0, headerBytes.Length);
        Span<byte> scratch = stackalloc byte[8];
        foreach (var (x, y, z, red) in new[]
                 {
                     (-1.0, 0.0, 0.0, (byte)255),
                     (2.0, 1.0, 0.0, (byte)0),
                     (0.0, -2.0, 3.0, (byte)7),
                 })
        {
            foreach (var value in new[] { x, y, z })
            {
                if (doubles)
                {
                    if (bigEndian)
                        BinaryPrimitives.WriteDoubleBigEndian(scratch, value);
                    else
                        BinaryPrimitives.WriteDoubleLittleEndian(scratch, value);
                    stream.Write(scratch[..8]);
                }
                else
                {
                    if (bigEndian)
                        BinaryPrimitives.WriteSingleBigEndian(scratch, (float)value);
                    else
                        BinaryPrimitives.WriteSingleLittleEndian(scratch, (float)value);
                    stream.Write(scratch[..4]);
                }
            }
            stream.WriteByte(red);
        }
    }

    [TestMethod]
    public void Committed_mesh_vertices_are_loaded_for_inspection()
    {
        File.WriteAllText(Path.Combine(_root, "models", "tri.mesh"),
            """
            {"format":"mesh","formatVersion":1,"sourceFile":"tri.obj",
             "vertices":[
               {"position":[-1,0,0],"normal":[0,0,1],"uv0":[0,0],"tangent":[1,0,0],"flags":7},
               {"position":[2,1,0],"normal":[0,1,0],"uv0":[0.5,0.25],"tangent":[1,0,0],"flags":7}],
             "indices":[0,1,1],
             "primitives":[{"firstIndex":0,"indexCount":3,"materialIndex":null,
               "nodeName":"Root","sourceTransform":[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]}],
             "materialNames":[],"imageUris":[]}
            """);
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "assets/models/tri.mesh");

        Assert.IsTrue(provider.TryLoadMeshVertices(node, out var vertices));
        Assert.AreEqual(2, vertices.Count);
        Assert.AreEqual(new Vector3(-1f, 0f, 0f), vertices[0].Position);
        Assert.AreEqual(new Vector3(0f, 1f, 0f), vertices[1].Normal);
        Assert.AreEqual(new Vector2(0.5f, 0.25f), vertices[1].Uv);

        Assert.IsTrue(provider.TryLoadMeshTriangles(node, out _, out var indices));
        CollectionAssert.AreEqual(new[] { 0, 1, 1 }, indices.ToArray());
    }

    [TestMethod]
    public void Obj_faces_are_loaded_as_triangles()
    {
        File.WriteAllText(Path.Combine(_root, "models", "quad.obj"),
            "v 0 0 0\n" +
            "v 1 0 0\n" +
            "v 1 1 0\n" +
            "v 0 1 0\n" +
            "f 1 2 3 4\n" +
            "f -4 -3 -2\n");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/quad.obj");
        Assert.IsTrue(provider.TryLoadMeshTriangles(node, out var vertices,
            out var indices));
        Assert.AreEqual(4, vertices.Count);
        // Quad fan (0,1,2)(0,2,3) + negative-index tri (0,1,2).
        CollectionAssert.AreEqual(new[] { 0, 1, 2, 0, 2, 3, 0, 1, 2 },
            indices.ToArray());
    }

    [TestMethod]
    public void Obj_and_ply_vertices_are_loaded_for_inspection()
    {
        File.WriteAllText(Path.Combine(_root, "models", "pair.obj"),
            "v -1 0 0\n" +
            "v 2 1 3\n" +
            "vn 0 0 1\n" +
            "vn 0 1 0\n" +
            "vt 0 0\n" +
            "vt 0.5 0.75\n");
        File.WriteAllText(Path.Combine(_root, "models", "pair.ply"),
            "ply\nformat ascii 1.0\nelement vertex 2\n" +
            "property float x\nproperty float y\nproperty float z\n" +
            "property float nx\nproperty float ny\nproperty float nz\n" +
            "property float s\nproperty float t\nend_header\n" +
            "-1 0 0 0 0 1 0 0\n" +
            "2 1 3 0 1 0 0.5 0.25\n");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var objNode = Node();
        objNode.AttachComponent(SceneComponentTypes.Mesh);
        objNode.SetProperty("mesh.asset", "models/pair.obj");
        Assert.IsTrue(provider.TryLoadMeshVertices(objNode, out var objVertices));
        Assert.AreEqual(2, objVertices.Count);
        Assert.AreEqual(new Vector3(2f, 1f, 3f), objVertices[1].Position);
        Assert.AreEqual(new Vector3(0f, 1f, 0f), objVertices[1].Normal);
        // OBJ vt is flipped to runtime UV space (1 - v) like the importer.
        Assert.AreEqual(new Vector2(0.5f, 0.25f), objVertices[1].Uv);

        var plyNode = Node();
        plyNode.AttachComponent(SceneComponentTypes.Mesh);
        plyNode.SetProperty("mesh.asset", "models/pair.ply");
        Assert.IsTrue(provider.TryLoadMeshVertices(plyNode, out var plyVertices));
        Assert.AreEqual(2, plyVertices.Count);
        Assert.AreEqual(new Vector3(2f, 1f, 3f), plyVertices[1].Position);
        Assert.AreEqual(new Vector3(0f, 1f, 0f), plyVertices[1].Normal);
        Assert.AreEqual(new Vector2(0.5f, 0.25f), plyVertices[1].Uv);
    }

    [TestMethod]
    public void Unsupported_mesh_format_reports_no_vertices()
    {
        File.WriteAllText(Path.Combine(_root, "models", "tri.gltf"),
            """
            {"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
             "accessors":[{"type":"VEC3","min":[-1,0,0],"max":[2,1,3]}]}
            """);
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var provider = new AssetMeshBoundsProvider(catalog);

        var node = Node();
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("mesh.asset", "models/tri.gltf");
        Assert.IsFalse(provider.TryLoadMeshVertices(node, out _));
    }

    private static SceneNode Node()
    {
        var node = new SceneNode(new UiId("mesh.bounds"), "Mesh", "Entity");
        node.AttachComponent(SceneComponentTypes.Transform);
        return node;
    }

    private static void WriteGlb(string path, string json)
    {
        var jsonBytes = Encoding.UTF8.GetBytes(json);
        var padding = (4 - jsonBytes.Length % 4) % 4;
        var chunk = new byte[jsonBytes.Length + padding];
        Array.Fill(chunk, (byte)' ');  // GLB JSON chunk padding is spaces
        Array.Copy(jsonBytes, chunk, jsonBytes.Length);
        using var stream = File.Create(path);
        using var writer = new BinaryWriter(stream);
        writer.Write(0x46546C67u);  // "glTF"
        writer.Write(1u);           // version
        writer.Write((uint)(12 + 8 + chunk.Length));
        writer.Write((uint)chunk.Length);
        writer.Write(0x4E4F534Au);  // "JSON"
        writer.Write(chunk);
    }

    private static void WriteGlbWithBin(string path, string json, byte[] bin)
    {
        var jsonBytes = Encoding.UTF8.GetBytes(json);
        var jsonPadding = (4 - jsonBytes.Length % 4) % 4;
        var jsonChunk = new byte[jsonBytes.Length + jsonPadding];
        Array.Fill(jsonChunk, (byte)' ');
        Array.Copy(jsonBytes, jsonChunk, jsonBytes.Length);
        var binPadding = (4 - bin.Length % 4) % 4;
        var binChunk = new byte[bin.Length + binPadding];
        Array.Copy(bin, binChunk, bin.Length);
        using var stream = File.Create(path);
        using var writer = new BinaryWriter(stream);
        writer.Write(0x46546C67u);  // "glTF"
        writer.Write(1u);           // version
        writer.Write((uint)(12 + 8 + jsonChunk.Length + 8 + binChunk.Length));
        writer.Write((uint)jsonChunk.Length);
        writer.Write(0x4E4F534Au);  // "JSON"
        writer.Write(jsonChunk);
        writer.Write((uint)binChunk.Length);
        writer.Write(0x004E4942u);  // "BIN\0"
        writer.Write(binChunk);
    }

    private static byte[] FloatBin(params float[] values)
    {
        var bytes = new byte[values.Length * sizeof(float)];
        for (var index = 0; index < values.Length; index++)
            BinaryPrimitives.WriteSingleLittleEndian(
                bytes.AsSpan(index * sizeof(float)), values[index]);
        return bytes;
    }

    // ── Binary FBX fixture builder ───────────────────────────────────────
    // Writes the real sentinel-terminated node layout with absolute end
    // offsets so the provider exercises its production parse path.

    private sealed record FbxNodeSpec(
        string Name, byte[][] Props, FbxNodeSpec[] Children);

    private static FbxNodeSpec FbxGeometry(byte[] verticesProperty)
        => new("Geometry",
            new[] { FbxStringProp("Mesh\0\x01Geometry"), FbxInt64Prop(12345) },
            new[]
            {
                new FbxNodeSpec("Vertices", new[] { verticesProperty },
                    Array.Empty<FbxNodeSpec>()),
            });

    private static int FbxHeaderSize(bool wide) => wide ? 25 : 13;

    private static int FbxNodeSize(FbxNodeSpec node, bool wide)
        => FbxHeaderSize(wide) + node.Name.Length +
           node.Props.Sum(prop => prop.Length) +
           node.Children.Sum(child => FbxNodeSize(child, wide)) +
           FbxHeaderSize(wide);

    private static void WriteFbxHeader(BinaryWriter writer, bool wide,
        ulong endOffset, ulong propertyCount, ulong propertyLength,
        byte nameLength)
    {
        if (wide)
        {
            writer.Write(endOffset);
            writer.Write(propertyCount);
            writer.Write(propertyLength);
        }
        else
        {
            writer.Write((uint)endOffset);
            writer.Write((uint)propertyCount);
            writer.Write((uint)propertyLength);
        }
        writer.Write(nameLength);
    }

    private static void WriteFbxNode(BinaryWriter writer, FbxNodeSpec node,
        bool wide)
    {
        var start = writer.BaseStream.Position;
        WriteFbxHeader(writer, wide,
            (ulong)(start + FbxNodeSize(node, wide)),
            (ulong)node.Props.Length,
            (ulong)node.Props.Sum(prop => prop.Length),
            (byte)node.Name.Length);
        writer.Write(Encoding.ASCII.GetBytes(node.Name));
        foreach (var prop in node.Props)
            writer.Write(prop);
        foreach (var child in node.Children)
            WriteFbxNode(writer, child, wide);
        WriteFbxHeader(writer, wide, 0, 0, 0, 0);
    }

    private static void WriteBinaryFbx(string path, bool wide, uint version,
        params FbxNodeSpec[] roots)
    {
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.ASCII,
                   leaveOpen: true))
        {
            writer.Write(Encoding.ASCII.GetBytes("Kaydara FBX Binary  \0\x1A\0"));
            writer.Write(version);
            foreach (var root in roots)
                WriteFbxNode(writer, root, wide);
            WriteFbxHeader(writer, wide, 0, 0, 0, 0);
        }
        File.WriteAllBytes(path, stream.ToArray());
    }

    private static byte[] FbxDoubleArrayProp(params double[] values)
    {
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.ASCII,
                   leaveOpen: true))
        {
            writer.Write((byte)'d');
            writer.Write((uint)values.Length);
            writer.Write(0u);
            writer.Write((uint)(values.Length * sizeof(double)));
            foreach (var value in values)
                writer.Write(value);
        }
        return stream.ToArray();
    }

    private static byte[] FbxFloatArrayPropCompressed(params float[] values)
    {
        using var raw = new MemoryStream();
        using (var writer = new BinaryWriter(raw, Encoding.ASCII,
                   leaveOpen: true))
        {
            foreach (var value in values)
                writer.Write(value);
        }
        using var compressed = new MemoryStream();
        using (var zlib = new ZLibStream(compressed, CompressionMode.Compress,
                   leaveOpen: true))
        {
            zlib.Write(raw.ToArray());
        }
        var compressedBytes = compressed.ToArray();
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.ASCII,
                   leaveOpen: true))
        {
            writer.Write((byte)'f');
            writer.Write((uint)values.Length);
            writer.Write(1u);
            writer.Write((uint)compressedBytes.Length);
            writer.Write(compressedBytes);
        }
        return stream.ToArray();
    }

    private static byte[] FbxStringProp(string value)
    {
        var bytes = Encoding.UTF8.GetBytes(value);
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.ASCII,
                   leaveOpen: true))
        {
            writer.Write((byte)'S');
            writer.Write((uint)bytes.Length);
            writer.Write(bytes);
        }
        return stream.ToArray();
    }

    private static byte[] FbxInt64Prop(long value)
    {
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.ASCII,
                   leaveOpen: true))
        {
            writer.Write((byte)'L');
            writer.Write(value);
        }
        return stream.ToArray();
    }
}
