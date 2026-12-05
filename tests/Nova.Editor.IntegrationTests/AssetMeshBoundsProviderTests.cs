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
}
