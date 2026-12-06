using System.Text.Json;
using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class InspectorCompleteFixTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-inspector-complete-fix", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { /* best effort */ }
    }

    [TestMethod]
    public void Inspector_schema_matches_the_native_component_contract()
    {
        var camera = SceneNodeSchema.DefinitionsFor(SceneComponentTypes.Camera)
            .Select(property => property.Key).ToArray();
        CollectionAssert.Contains(camera, "camera.enabled");
        CollectionAssert.Contains(camera, "camera.zoom");
        CollectionAssert.Contains(camera, "camera.viewport");
        CollectionAssert.Contains(camera, "camera.bounds");
        CollectionAssert.Contains(camera, "camera.fov");
        CollectionAssert.Contains(camera, "camera.near");
        CollectionAssert.Contains(camera, "camera.far");

        var light = SceneNodeSchema.DefinitionsFor(SceneComponentTypes.Light)
            .Select(property => property.Key).ToArray();
        CollectionAssert.Contains(light, "light.type");
        CollectionAssert.Contains(light, "light.radius");

        CollectionAssert.DoesNotContain(
            SceneNodeSchema.DefinitionsFor(SceneComponentTypes.MeshRenderer)
                .Select(property => property.Key).ToArray(),
            "meshRenderer.material");
        CollectionAssert.DoesNotContain(
            SceneNodeSchema.DefinitionsFor(SceneComponentTypes.RigidBody)
                .Select(property => property.Key).ToArray(),
            "rigidbody.mass");

        Assert.IsFalse(ComponentRegistry.Find(SceneComponentTypes.MeshRenderer)!.CanAdd);

        foreach (var component in ComponentRegistry.BuiltIn.Where(descriptor => descriptor.CanAdd))
        {
            Assert.AreEqual(
                SceneNodeSchema.DefinitionsFor(component.TypeId).Count,
                component.Fields.Count,
                component.TypeId);
        }
    }

    [TestMethod]
    public void Component_reset_is_one_undo_transaction()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "position.x", 4d).Success);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "position.y", -3d).Success);
        var historyBefore = workspace.History.UndoCount;

        var result = workspace.ResetComponent(player.Id, SceneComponentTypes.Transform);

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual(historyBefore + 1, workspace.History.UndoCount);
        Assert.AreEqual(0d, player.GetProperty("position.x"));
        Assert.AreEqual(0d, player.GetProperty("position.y"));
        workspace.History.Undo();
        Assert.AreEqual(4d, player.GetProperty("position.x"));
        Assert.AreEqual(-3d, player.GetProperty("position.y"));
    }

    [TestMethod]
    public void Inspector_asset_edits_validate_path_and_kind()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;

        Assert.IsFalse(workspace.TryEditProperty(player.Id, "sprite.asset", "../escape.png").Success);
        Assert.IsFalse(workspace.TryEditProperty(player.Id, "sprite.asset", "C:/assets/player.png").Success);
        Assert.IsFalse(workspace.TryEditProperty(player.Id, "sprite.asset", "assets/gp01/editor.exe").Success);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "sprite.asset", "sprites/player.png").Success);
    }

    [TestMethod]
    public void Collider_integer_fields_reject_fractional_values()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.TryAddComponent(player.Id, SceneComponentTypes.Collider).Success);

        Assert.IsFalse(workspace.TryEditProperty(player.Id, "collider.category", 1.5d).Success);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "collider.category", 2d).Success);
        Assert.AreEqual(2d, player.GetProperty("collider.category"));
    }

    [TestMethod]
    public void Explicit_light_color_is_validated_before_projection()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.TryAddComponent(player.Id, SceneComponentTypes.Light).Success);

        Assert.IsFalse(workspace.TryEditProperty(player.Id, "light.color", "not-a-color").Success);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "light.color", "#FF336699").Success);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "light.type", "Point").Success);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "light.radius", 12.5d).Success);
    }

    [TestMethod]
    public void Clearing_imported_mesh_asset_removes_the_native_guid()
    {
        const string meshGuid = "33333333333333333333333333333333";
        var directory = Path.Combine(_root, "mesh-clear");
        Directory.CreateDirectory(Path.Combine(directory, "assets", "gp01"));
        File.WriteAllText(Path.Combine(directory, "assets", "gp01", "manifest.json"),
            "{\"version\":1,\"assets\":[]}");
        File.WriteAllText(Path.Combine(directory, "assets", "gp01", "Main.scene"),
            "{\"format\":\"engine.scene\",\"version\":2,\"entities\":[{\"id\":1,\"name\":\"Mesh\","
            + "\"components\":[{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" + meshGuid
            + "\",\"visible\":true,\"roughness\":0.35,\"metallic\":0.6}}]}]}");
        var document = NativeSceneDocumentLoader.Load(
            Path.Combine(directory, "assets", "gp01", "Main.scene"),
            Path.Combine(directory, "assets", "gp01", "manifest.json"));
        var node = document.Find(new UiId("native.0000000000000001"))!;
        Assert.AreEqual(string.Empty, node.GetProperty("mesh.asset"));
        Assert.AreEqual(meshGuid, node.NativeComponents["Mesh"].GetProperty("meshGuid").GetString());
        Assert.AreEqual(0.35d, node.GetProperty("mesh.roughness"));
        Assert.AreEqual(0.6d, node.GetProperty("mesh.metallic"));

        Assert.IsTrue(SceneNodeSchema.ApplyExplicitClear(node, "mesh.asset"));
        var json = SceneProjectionSerializer.SerializeFull(
            document, new SceneProjectionIdentity(), document.Revision, 1);
        using var parsed = JsonDocument.Parse(json);
        var mesh = parsed.RootElement.GetProperty("entities")[0]
            .GetProperty("components").EnumerateArray()
            .Single(component => component.GetProperty("type").GetString() == "Mesh")
            .GetProperty("data");
        Assert.IsFalse(mesh.TryGetProperty("meshGuid", out _));
        Assert.IsFalse(mesh.TryGetProperty("meshPath", out _));
    }

    [TestMethod]
    public void Native_prefab_metadata_validation_rejects_malformed_envelopes()
    {
        var valid = NativeInstance(digest: "0123456789abcdef", syncState: "clean");
        Assert.IsTrue(NativePrefabInstance.TryValidate(valid, out var reason), reason);

        Assert.IsFalse(NativePrefabInstance.TryValidate(
            NativeInstance(digest: "NOTHEX", syncState: "clean"), out _));
        Assert.IsFalse(NativePrefabInstance.TryValidate(
            NativeInstance(digest: "0123456789abcdef", syncState: "overrides", overrideLocalId: 7), out _));
        Assert.IsFalse(NativePrefabInstance.TryValidate(
            NativeInstance(digest: "0123456789abcdef", syncState: "conflict"), out _));
    }

    [TestMethod]
    public void Native_prefab_metadata_copy_and_prune_preserve_identity()
    {
        var original = NativeInstance(digest: "0123456789abcdef", syncState: "overrides");
        var pruned = original.Prune(_ => false);

        Assert.AreEqual(original.PrefabId, pruned.PrefabId);
        Assert.AreEqual(original.SourceDigest, pruned.SourceDigest);
        Assert.AreEqual(original.SourcePath, pruned.SourcePath);
        Assert.AreEqual(original.SyncState, pruned.SyncState);
        Assert.AreEqual(0, pruned.Overrides.Count);
        Assert.AreEqual(1, original.Overrides.Count);
        Assert.IsFalse(NativePrefabInstance.TryValidate(pruned, out var reason), reason);
    }

    [TestMethod]
    public void Native_prefab_subtree_validation_uses_the_actual_graph()
    {
        var instance = NativeInstance(digest: "0123456789abcdef", syncState: "clean");
        Assert.IsTrue(NativePrefabInstance.TryValidate(instance, 1, [1], out var reason), reason);
        Assert.IsFalse(NativePrefabInstance.TryValidate(instance, 2, [1], out _));
        Assert.IsFalse(NativePrefabInstance.TryValidate(instance, 1, [1, 2], out _));
    }

    private static NativePrefabInstance NativeInstance(
        string digest, string syncState, ulong overrideLocalId = 1)
    {
        using var value = JsonDocument.Parse("2");
        IReadOnlyList<NativePrefabOverride> overrides = syncState == "overrides"
            ? [new NativePrefabOverride(overrideLocalId, "Transform", "positionX", value.RootElement.Clone())]
            : [];
        return new NativePrefabInstance
        {
            PrefabId = Guid.Parse("11111111111111111111111111111111"),
            SourceRevision = 1,
            SourceDigest = digest,
            SourcePath = "prefabs/hero.prefab",
            SyncState = syncState,
            Overrides = overrides,
            LocalToScene = new Dictionary<ulong, ulong> { [1] = 1 },
        };
    }

    private EditorWorkspace CreateWorkspace()
        => EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
}
