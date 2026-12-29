using System.Collections.ObjectModel;
using System.Text.Json;
using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.Editor.Services.Viewport;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class NativeComponentRoundtripTests
{
    private const string MissingSpriteGuid = "11111111111111111111111111111111";
    private const string MissingScriptGuid = "22222222222222222222222222222222";
    private const string MissingMeshGuid = "33333333333333333333333333333333";

    [TestMethod]
    public void Native_import_resolves_wasm_script_guid_and_round_trips_projection()
    {
        const string wasmGuid = "55555555555555555555555555555555";
        using var fixture = new NativeSceneFixture(
            "[{\"id\":3,\"name\":\"WasmAgent\",\"script\":\"" + wasmGuid + "\"}]",
            "{\"version\":1,\"assets\":[{\"guid\":\"" + wasmGuid +
            "\",\"path\":\"scripts/agent.wasm\",\"type\":1}]}");

        var document = fixture.Load();
        var node = document.Find(new UiId("native.0000000000000003"))!;
        Assert.IsTrue(node.HasComponent(SceneComponentTypes.Script));
        Assert.AreEqual("scripts/agent.wasm", node.GetProperty("script.asset"));

        var workspace = EditorWorkspace.CreateFromDocument(
            document,
            layoutPath: Path.Combine(Path.GetTempPath(),
                $"nova-wasm-script-{Guid.NewGuid():N}.json"));
        var projected = Project(workspace.Document, node.Id);
        Assert.IsFalse(projected.TryGetProperty("script", out _));
        Assert.AreEqual("assets/scripts/agent.wasm",
            projected.GetProperty("scriptPath").GetString());

        var persisted = EditorSceneSerializer.Deserialize(
            EditorSceneSerializer.Serialize(workspace.Document));
        projected = Project(persisted, node.Id);
        Assert.IsFalse(projected.TryGetProperty("script", out _));
        Assert.AreEqual("assets/scripts/agent.wasm",
            projected.GetProperty("scriptPath").GetString());
    }

    [TestMethod]
    public void Native_material_guid_resolves_to_the_managed_material_row()
    {
        const string materialGuid = "44444444444444444444444444444444";
        using var fixture = new NativeSceneFixture(
            "[{\"id\":9,\"name\":\"Coated\",\"components\":[" +
            "{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" + MissingMeshGuid +
            "\",\"materialGuid\":\"" + materialGuid + "\"}}]}]",
            "{\"version\":1,\"assets\":[" +
            "{\"guid\":\"" + materialGuid + "\",\"path\":\"materials/skin.mat\",\"type\":3}]}");

        var document = fixture.Load();
        var node = document.Find(new UiId("native.0000000000000009"))!;
        Assert.AreEqual("materials/skin.mat", node.GetProperty("mesh.material"));

        var workspace = EditorWorkspace.CreateFromDocument(
            document,
            layoutPath: Path.Combine(Path.GetTempPath(), $"nova-material-row-{Guid.NewGuid():N}.json"));
        var projected = Project(workspace.Document, node.Id);
        var mesh = Component(projected, SceneComponentTypes.Mesh);
        Assert.AreEqual("assets/materials/skin.mat",
            mesh.GetProperty("materialPath").GetString());

        Assert.IsTrue(workspace.TryEditProperty(node.Id, "mesh.material", string.Empty).Success);
        Assert.AreEqual(true, node.GetProperty("native.meshMaterialManaged"));
        projected = Project(workspace.Document, node.Id);
        Assert.IsFalse(Component(projected, SceneComponentTypes.Mesh)
            .TryGetProperty("materialGuid", out _));
        Assert.IsFalse(Component(projected, SceneComponentTypes.Mesh)
            .TryGetProperty("materialPath", out _));
    }

    [TestMethod]
    public void Managed_roundtrip_and_clone_preserve_native_payloads_and_read_only_views()
    {
        var root = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Scene", "Scene");
        var child = SceneNodeSchema.CreateNode(new UiId("entity.native"), "Native", "Entity");
        root.AddChild(child);
        var document = new SceneDocument(root);
        using var source = JsonDocument.Parse(
            "{\"skeleton\":[{\"name\":\"root\",\"bind\":[1,2,3]}],\"future\":{\"enabled\":true}}");
        child.SetNativeComponent("Skinning", source.RootElement);
        child.SetNativeComponent("Camera", Json("{\"enabled\":false,\"zoom\":2.5}"));
        child.SetProperty("custom.value", 7d);
        child.SetPrefabOverride("property:custom.value", 8d);

        Assert.IsInstanceOfType(child.Children, typeof(ReadOnlyCollection<SceneNode>));
        Assert.IsInstanceOfType(child.Components, typeof(ReadOnlyCollection<string>));
        Assert.IsInstanceOfType(child.Properties, typeof(ReadOnlyDictionary<string, object?>));
        Assert.IsInstanceOfType(child.PrefabOverrides, typeof(ReadOnlyDictionary<string, object?>));
        Assert.IsInstanceOfType(child.NativeComponents, typeof(ReadOnlyDictionary<string, JsonElement>));
        Assert.IsInstanceOfType(document.Roots, typeof(ReadOnlyCollection<SceneNode>));
        Assert.IsFalse(child.Children is List<SceneNode>);
        Assert.IsFalse(child.Components is List<string>);
        Assert.IsFalse(child.Properties is Dictionary<string, object?>);
        Assert.IsFalse(child.PrefabOverrides is Dictionary<string, object?>);
        Assert.IsFalse(child.NativeComponents is Dictionary<string, JsonElement>);
        Assert.IsFalse(document.Roots is List<SceneNode>);

        Assert.ThrowsException<NotSupportedException>(() =>
            ((IList<SceneNode>)child.Children).Add(new SceneNode(new UiId("blocked"), "Blocked", "Entity")));
        Assert.ThrowsException<NotSupportedException>(() =>
            ((IList<string>)child.Components).Add(SceneComponentTypes.Camera));
        Assert.ThrowsException<NotSupportedException>(() =>
            ((IDictionary<string, object?>)child.Properties)["blocked"] = true);
        Assert.ThrowsException<NotSupportedException>(() =>
            ((IDictionary<string, object?>)child.PrefabOverrides)["blocked"] = true);
        Assert.ThrowsException<NotSupportedException>(() =>
            ((IDictionary<string, JsonElement>)child.NativeComponents)["Blocked"] = Json("{}"));
        Assert.ThrowsException<NotSupportedException>(() =>
            ((IList<SceneNode>)document.Roots).Add(child));
        Assert.AreEqual(0, child.Children.Count);
        Assert.AreEqual(1, root.Children.Count);
        Assert.AreEqual(2, child.NativeComponentCount);
        Assert.IsFalse(child.HasProperty("blocked"));

        var restored = EditorSceneSerializer.Deserialize(EditorSceneSerializer.Serialize(document));
        var restoredChild = restored.Find(child.Id)!;
        Assert.AreEqual(source.RootElement.GetRawText(),
            restoredChild.NativeComponents["Skinning"].GetRawText());
        Assert.AreEqual(7d, restoredChild.GetProperty("custom.value"));
        Assert.AreEqual(8d, restoredChild.PrefabOverrides["property:custom.value"]);

        var clone = SceneNodeCloner.CloneWithNewIds(child);
        Assert.AreNotEqual(child.Id, clone.Id);
        Assert.AreEqual(source.RootElement.GetRawText(), clone.NativeComponents["Skinning"].GetRawText());
        clone.SetNativeComponent("Skinning", Json("{\"skeleton\":[],\"future\":{\"enabled\":false}}"));
        Assert.AreEqual(source.RootElement.GetRawText(), child.NativeComponents["Skinning"].GetRawText());
        Assert.IsTrue(clone.RemoveNativeComponent("Camera"));
        Assert.IsTrue(child.NativeComponents.ContainsKey("Camera"));

        var clonedComponents = child.CloneNativeComponents();
        Assert.IsInstanceOfType(clonedComponents, typeof(ReadOnlyDictionary<string, JsonElement>));
        Assert.AreEqual(source.RootElement.GetRawText(),
            clonedComponents["Skinning"].GetRawText());
        Assert.AreEqual(source.RootElement.GetRawText(),
            child.CloneNativeComponent("Skinning").GetRawText());
    }

    [TestMethod]
    public void Native_import_preserves_native_only_fields_and_unknown_components()
    {
        const string skinning = "{\"skeleton\":[{\"name\":\"root\",\"bind\":[1,2,3]}],\"custom\":{\"x\":1}}";
        const string unknown = "{\"payload\":[1,{\"nested\":true}],\"future\":\"kept\"}";
        using var fixture = new NativeSceneFixture(
            "[{\"id\":1,\"name\":\"Native\",\"components\":[" +
            "{\"type\":\"Camera\",\"data\":{\"enabled\":false,\"zoom\":2.5," +
            "\"viewport\":\"game\",\"bounds\":\"full\",\"fov\":47,\"near\":0.2,\"far\":900," +
            "\"futureCamera\":{\"mode\":\"kept\"}}}," +
            "{\"type\":\"Light\",\"data\":{\"type\":\"Point\",\"color\":[0.2,0.4,0.6]," +
            "\"intensity\":3.5,\"radius\":7.25}}," +
            "{\"type\":\"Collider\",\"data\":{\"enabled\":false,\"shape\":\"Circle\"," +
            "\"radius\":0.75,\"halfX\":0.5,\"halfY\":0.5,\"isSensor\":false," +
            "\"category\":2,\"mask\":65535,\"futureCollider\":[1,2]}}," +
            "{\"type\":\"Skinning\",\"data\":" + skinning + "}," +
            "{\"type\":\"FutureComponent\",\"data\":" + unknown + "}]}]");

        var document = fixture.Load();
        var node = document.Find(new UiId("native.0000000000000001"))!;
        Assert.AreEqual(5, node.NativeComponentCount);
        Assert.AreEqual(47d, node.GetProperty("camera.fov"));
        Assert.AreEqual(0.2d, node.GetProperty("camera.near"));
        Assert.AreEqual(900d, node.GetProperty("camera.far"));
        Assert.AreEqual(3.5d, node.GetProperty("light.intensity"));
        Assert.IsTrue(node.HasComponent(SceneComponentTypes.Camera));
        Assert.IsTrue(node.HasComponent(SceneComponentTypes.Light));
        Assert.IsTrue(node.HasComponent(SceneComponentTypes.Collider));
        Assert.IsFalse(node.HasComponent("Skinning"));
        Assert.IsFalse(node.HasComponent("FutureComponent"));

        var managed = EditorSceneSerializer.Deserialize(EditorSceneSerializer.Serialize(document));
        var restored = managed.Find(node.Id)!;
        Assert.AreEqual(skinning, restored.NativeComponents["Skinning"].GetRawText());
        Assert.AreEqual(unknown, restored.NativeComponents["FutureComponent"].GetRawText());

        var entity = Project(managed, node.Id);
        var camera = Component(entity, SceneComponentTypes.Camera);
        Assert.IsFalse(camera.GetProperty("enabled").GetBoolean());
        Assert.AreEqual(2.5d, camera.GetProperty("zoom").GetDouble());
        Assert.AreEqual("game", camera.GetProperty("viewport").GetString());
        Assert.AreEqual("full", camera.GetProperty("bounds").GetString());
        Assert.AreEqual("kept", camera.GetProperty("futureCamera").GetProperty("mode").GetString());
        // fov/near/far are now part of the native Camera contract, so they
        // project instead of being stripped as legacy authoring leftovers.
        Assert.AreEqual(47d, camera.GetProperty("fov").GetDouble());
        Assert.AreEqual(0.2d, camera.GetProperty("near").GetDouble());
        Assert.AreEqual(900d, camera.GetProperty("far").GetDouble());

        var light = Component(entity, SceneComponentTypes.Light);
        Assert.AreEqual("Point", light.GetProperty("type").GetString());
        Assert.AreEqual(7.25d, light.GetProperty("radius").GetDouble());
        Assert.AreEqual(3.5d, light.GetProperty("intensity").GetDouble());
        var collider = Component(entity, SceneComponentTypes.Collider);
        Assert.IsFalse(collider.GetProperty("enabled").GetBoolean());
        Assert.AreEqual(2, collider.GetProperty("futureCollider")[1].GetInt32());
        Assert.AreEqual(skinning, Component(entity, "Skinning").GetRawText());
        Assert.AreEqual(unknown, Component(entity, "FutureComponent").GetRawText());
    }

    [TestMethod]
    public void Light_probe_component_roundtrips_through_projection()
    {
        using var fixture = new NativeSceneFixture(
            "[{\"id\":7,\"name\":\"ProbeHost\",\"components\":[" +
            "{\"type\":\"LightProbe\",\"data\":{\"enabled\":false,\"range\":2.5}}]}]");

        var document = fixture.Load();
        var node = document.Find(new UiId("native.0000000000000007"))!;
        Assert.IsTrue(node.HasComponent(SceneComponentTypes.LightProbe));
        Assert.IsFalse((bool)node.GetProperty("lightProbe.enabled")!);
        Assert.AreEqual(2.5d, node.GetProperty("lightProbe.range"));

        var entity = Project(document, node.Id);
        var probe = Component(entity, SceneComponentTypes.LightProbe);
        Assert.IsFalse(probe.GetProperty("enabled").GetBoolean());
        Assert.AreEqual(2.5d, probe.GetProperty("range").GetDouble());
    }

    [TestMethod]
    public void Native_sprite_presentation_roundtrips_and_managed_edits_override_it()
    {
        using var fixture = new NativeSceneFixture(
            "[{\"id\":3,\"name\":\"Presented\",\"sprite\":\"" + MissingSpriteGuid + "\"," +
            "\"spriteVisible\":false,\"spriteLayer\":8}]");
        var document = fixture.Load();
        var node = document.Find(new UiId("native.0000000000000003"))!;
        Assert.IsFalse((bool)node.GetProperty("sprite.visible")!);
        Assert.AreEqual("Default", node.GetProperty("sprite.layer"));

        var projected = Project(document, node.Id);
        Assert.AreEqual(MissingSpriteGuid, projected.GetProperty("sprite").GetString());
        Assert.IsFalse(projected.GetProperty("spriteVisible").GetBoolean());
        Assert.AreEqual(8, projected.GetProperty("spriteLayer").GetInt32());

        var workspace = EditorWorkspace.CreateFromDocument(
            document, layoutPath: Path.Combine(Path.GetTempPath(), $"nova-sprite-presentation-{Guid.NewGuid():N}.json"));
        Assert.IsTrue(workspace.TryEditProperty(node.Id, "sprite.visible", true).Success);
        projected = Project(workspace.Document, node.Id);
        Assert.IsTrue(projected.GetProperty("spriteVisible").GetBoolean());
        Assert.AreEqual(8, projected.GetProperty("spriteLayer").GetInt32());

        Assert.IsTrue(workspace.TryEditProperty(node.Id, "sprite.layer", "Foreground").Success);
        projected = Project(workspace.Document, node.Id);
        Assert.AreEqual(2, projected.GetProperty("spriteLayer").GetInt32());

        workspace.History.Undo();
        projected = Project(workspace.Document, node.Id);
        Assert.AreEqual(8, projected.GetProperty("spriteLayer").GetInt32(),
            "undo must restore the exact imported native layer");
        Assert.AreEqual(false, node.GetProperty("native.spriteLayerManaged"));

        workspace.History.Redo();
        projected = Project(workspace.Document, node.Id);
        Assert.AreEqual(2, projected.GetProperty("spriteLayer").GetInt32());
        Assert.AreEqual(true, node.GetProperty("native.spriteLayerManaged"));
    }

    [TestMethod]
    public void Removing_imported_components_drops_native_payloads_and_undo_restores_them()
    {
        const string camera = "{\"enabled\":false,\"zoom\":2.5,\"futureCamera\":{\"mode\":\"kept\"}}";
        const string light = "{\"type\":\"Point\",\"color\":[0.2,0.4,0.6],\"intensity\":3.5,\"radius\":7.25}";
        const string mesh = "{\"meshGuid\":\"" + MissingMeshGuid + "\",\"visible\":false,\"futureMesh\":[1,2]}";
        const string collider = "{\"enabled\":false,\"shape\":\"Circle\",\"radius\":0.75,\"futureCollider\":true}";
        const string rigidBody = "{\"motionType\":\"Kinematic\",\"linearDamping\":0.2,\"futureBody\":\"kept\"}";
        using var fixture = new NativeSceneFixture(
            "[{\"id\":5,\"name\":\"Removable\",\"sprite\":\"" + MissingSpriteGuid + "\"," +
            "\"spriteVisible\":false,\"spriteLayer\":8,\"components\":[" +
            "{\"type\":\"Camera\",\"data\":" + camera + "}," +
            "{\"type\":\"Light\",\"data\":" + light + "}," +
            "{\"type\":\"Mesh\",\"data\":" + mesh + "}," +
            "{\"type\":\"Collider\",\"data\":" + collider + "}," +
            "{\"type\":\"RigidBody\",\"data\":" + rigidBody + "}]}]");
        var document = fixture.Load();
        var node = document.Find(new UiId("native.0000000000000005"))!;
        var workspace = EditorWorkspace.CreateFromDocument(
            document,
            layoutPath: Path.Combine(Path.GetTempPath(), $"nova-component-remove-{Guid.NewGuid():N}.json"));
        var componentTypes = new[]
        {
            SceneComponentTypes.Camera,
            SceneComponentTypes.Light,
            SceneComponentTypes.Mesh,
            SceneComponentTypes.Collider,
            SceneComponentTypes.RigidBody,
            SceneComponentTypes.Sprite,
        };

        foreach (var type in componentTypes)
            Assert.IsTrue(workspace.TryRemoveComponent(node.Id, type).Success, type);

        Assert.AreEqual(0, node.NativeComponentCount);
        Assert.IsFalse(node.HasProperty("native.spriteGuid"));
        Assert.IsFalse(node.HasProperty("native.spriteLayer"));
        var projected = Project(workspace.Document, node.Id);
        Assert.IsFalse(projected.TryGetProperty("sprite", out _));
        Assert.IsFalse(projected.TryGetProperty("spritePath", out _));
        Assert.AreEqual(0, projected.GetProperty("components").GetArrayLength());

        var persisted = EditorSceneSerializer.Deserialize(
            EditorSceneSerializer.Serialize(workspace.Document));
        projected = Project(persisted, node.Id);
        Assert.IsFalse(projected.TryGetProperty("sprite", out _));
        Assert.AreEqual(0, projected.GetProperty("components").GetArrayLength());

        for (var index = 0; index < componentTypes.Length; index++)
            workspace.History.Undo();

        Assert.AreEqual(camera, node.NativeComponents["Camera"].GetRawText());
        Assert.AreEqual(light, node.NativeComponents["Light"].GetRawText());
        Assert.AreEqual(mesh, node.NativeComponents["Mesh"].GetRawText());
        Assert.AreEqual(collider, node.NativeComponents["Collider"].GetRawText());
        Assert.AreEqual(rigidBody, node.NativeComponents["RigidBody"].GetRawText());
        Assert.AreEqual(MissingSpriteGuid, node.GetProperty("native.spriteGuid"));
        Assert.AreEqual(8d, node.GetProperty("native.spriteLayer"));
        projected = Project(workspace.Document, node.Id);
        Assert.AreEqual(MissingSpriteGuid, projected.GetProperty("sprite").GetString());
        Assert.AreEqual(8, projected.GetProperty("spriteLayer").GetInt32());
        CollectionAssert.AreEquivalent(
            componentTypes.Where(type => type != SceneComponentTypes.Sprite).ToArray(),
            projected.GetProperty("components").EnumerateArray()
                .Select(component => component.GetProperty("type").GetString()!)
                .ToArray());
    }

    [TestMethod]
    public void Removing_imported_script_and_mesh_drops_native_bindings_and_undo_restores_them()
    {
        using var fixture = new NativeSceneFixture(
            "[{\"id\":7,\"name\":\"Scripted\",\"script\":\"" + MissingScriptGuid + "\",\"components\":[" +
            "{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" + MissingMeshGuid + "\",\"visible\":true}}]}]");
        var document = fixture.Load();
        var node = document.Find(new UiId("native.0000000000000007"))!;
        Assert.IsTrue(node.HasComponent(SceneComponentTypes.Script));
        Assert.AreEqual(string.Empty, node.GetProperty("script.asset"));
        Assert.AreEqual(MissingScriptGuid, node.GetProperty("native.scriptGuid"));

        var workspace = EditorWorkspace.CreateFromDocument(
            document,
            layoutPath: Path.Combine(Path.GetTempPath(), $"nova-native-binding-{Guid.NewGuid():N}.json"));
        // Adopting the mesh asset creates the managed-ownership flag.
        Assert.IsTrue(workspace.TryEditProperty(node.Id, "mesh.asset", "meshes/box.glb").Success);
        Assert.AreEqual(true, node.GetProperty("native.meshAssetManaged"));
        var projected = Project(workspace.Document, node.Id);
        Assert.AreEqual(MissingScriptGuid, projected.GetProperty("script").GetString());
        Assert.AreEqual("assets/meshes/box.glb", Component(projected, SceneComponentTypes.Mesh)
            .GetProperty("meshPath").GetString());

        Assert.IsTrue(workspace.TryRemoveComponent(node.Id, SceneComponentTypes.Script).Success);
        Assert.IsFalse(node.HasProperty("native.scriptGuid"));
        Assert.IsFalse(node.HasProperty("native.scriptAssetManaged"));
        Assert.IsTrue(workspace.TryRemoveComponent(node.Id, SceneComponentTypes.Mesh).Success);
        Assert.IsFalse(node.HasProperty("native.meshAssetManaged"));
        Assert.IsFalse(node.NativeComponents.ContainsKey(SceneComponentTypes.Mesh));

        projected = Project(workspace.Document, node.Id);
        Assert.IsFalse(projected.TryGetProperty("script", out _));
        Assert.IsFalse(projected.TryGetProperty("scriptPath", out _));
        Assert.AreEqual(0, projected.GetProperty("components").GetArrayLength());

        // The removal must survive persistence: a stale entity-level script GUID
        // would otherwise resurrect the binding on the next load.
        var persisted = EditorSceneSerializer.Deserialize(
            EditorSceneSerializer.Serialize(workspace.Document));
        projected = Project(persisted, node.Id);
        Assert.IsFalse(projected.TryGetProperty("script", out _));
        Assert.AreEqual(0, projected.GetProperty("components").GetArrayLength());

        workspace.History.Undo();
        workspace.History.Undo();
        Assert.AreEqual(MissingMeshGuid,
            node.NativeComponents[SceneComponentTypes.Mesh].GetProperty("meshGuid").GetString());
        Assert.AreEqual("meshes/box.glb", node.GetProperty("mesh.asset"));
        Assert.AreEqual(true, node.GetProperty("native.meshAssetManaged"));
        Assert.AreEqual(MissingScriptGuid, node.GetProperty("native.scriptGuid"));
        projected = Project(workspace.Document, node.Id);
        Assert.AreEqual(MissingScriptGuid, projected.GetProperty("script").GetString());
        Assert.AreEqual("assets/meshes/box.glb", Component(projected, SceneComponentTypes.Mesh)
            .GetProperty("meshPath").GetString());
    }

    [TestMethod]
    public void Removing_mesh_keeps_shared_native_overrides_while_the_renderer_alias_remains()
    {
        var root = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Scene", "Scene");
        var node = SceneNodeSchema.CreateNode(new UiId("entity.dual"), "Dual", "Entity");
        root.AddChild(node);
        node.AttachComponent(SceneComponentTypes.Mesh);
        SceneNodeSchema.ApplyDefaults(node, SceneComponentTypes.Mesh);
        node.AttachComponent(SceneComponentTypes.MeshRenderer);
        SceneNodeSchema.ApplyDefaults(node, SceneComponentTypes.MeshRenderer);
        node.SetNativeComponent(SceneComponentTypes.Mesh, Json(
            "{\"meshGuid\":\"" + MissingMeshGuid + "\",\"visible\":true}"));
        var prefabId = Guid.Parse("44444444444444444444444444444444");
        node.PrefabSourceId = prefabId;
        node.PrefabLocalId = "1";
        node.IsPrefabRoot = true;
        node.NativePrefab = new NativePrefabInstance
        {
            PrefabId = prefabId,
            SourceRevision = 1,
            SourceDigest = "0123456789abcdef",
            SourcePath = "prefabs/dual.prefab",
            SyncState = "overrides",
            Overrides = [new NativePrefabOverride(1, "Mesh", "visible", Json("false"))],
            LocalToScene = new Dictionary<ulong, ulong> { [1] = 5 },
        };
        var workspace = EditorWorkspace.CreateFromDocument(
            new SceneDocument(root),
            layoutPath: Path.Combine(Path.GetTempPath(), $"nova-mesh-alias-{Guid.NewGuid():N}.json"));

        Assert.IsTrue(workspace.TryRemoveComponent(node.Id, SceneComponentTypes.Mesh).Success);

        // The renderer alias still projects native Mesh, so neither the payload
        // nor its native-only override record may be pruned.
        Assert.IsTrue(node.HasComponent(SceneComponentTypes.MeshRenderer));
        Assert.IsTrue(node.NativeComponents.ContainsKey(SceneComponentTypes.Mesh));
        Assert.AreEqual(1, node.NativePrefab!.Overrides.Count);
        var projected = Project(workspace.Document, node.Id);
        Assert.AreEqual("assets/meshes/placeholder.obj",
            Component(projected, SceneComponentTypes.Mesh).GetProperty("meshPath").GetString());
        var record = projected.GetProperty("prefabInstance")
            .GetProperty("overrides").EnumerateArray().Single();
        Assert.AreEqual("Mesh", record.GetProperty("component").GetString());
        Assert.AreEqual("visible", record.GetProperty("field").GetString());

        // Removing the last alias owner still prunes the shared records.
        Assert.IsTrue(workspace.TryRemoveComponent(
            node.Id, SceneComponentTypes.MeshRenderer).Success);
        Assert.IsFalse(node.NativeComponents.ContainsKey(SceneComponentTypes.Mesh));
        Assert.AreEqual(0, node.NativePrefab.Overrides.Count);
    }

    [TestMethod]
    public void Missing_asset_guids_keep_empty_managed_paths_and_raw_native_guids()
    {
        using var fixture = new NativeSceneFixture(
            "[{\"id\":2,\"name\":\"MissingAssets\",\"sprite\":\"" + MissingSpriteGuid + "\"," +
            "\"script\":\"" + MissingScriptGuid + "\",\"components\":[" +
            "{\"type\":\"Mesh\",\"data\":{\"meshGuid\":\"" + MissingMeshGuid + "\",\"visible\":false}}]}]");

        var document = fixture.Load();
        var node = document.Find(new UiId("native.0000000000000002"))!;
        Assert.AreEqual(string.Empty, node.GetProperty("sprite.asset"));
        Assert.AreEqual(MissingSpriteGuid, node.GetProperty("native.spriteGuid"));
        Assert.AreEqual(string.Empty, node.GetProperty("script.asset"));
        Assert.AreEqual(MissingScriptGuid, node.GetProperty("native.scriptGuid"));
        Assert.AreEqual(string.Empty, node.GetProperty("mesh.asset"));
        Assert.AreEqual(MissingMeshGuid, node.NativeComponents["Mesh"].GetProperty("meshGuid").GetString());

        var managed = EditorSceneSerializer.Deserialize(EditorSceneSerializer.Serialize(document));
        var entity = Project(managed, node.Id);
        Assert.AreEqual(MissingSpriteGuid, entity.GetProperty("sprite").GetString());
        Assert.AreEqual(MissingScriptGuid, entity.GetProperty("script").GetString());
        Assert.IsFalse(entity.TryGetProperty("spritePath", out _));
        Assert.IsFalse(entity.TryGetProperty("scriptPath", out _));
        var mesh = Component(entity, SceneComponentTypes.Mesh);
        Assert.AreEqual(MissingMeshGuid, mesh.GetProperty("meshGuid").GetString());
        Assert.IsFalse(mesh.TryGetProperty("meshPath", out _));
        Assert.IsFalse(mesh.GetProperty("visible").GetBoolean());
    }

    [TestMethod]
    public void Native_import_materializes_missing_transform_defaults_before_inspector_edit()
    {
        using var fixture = new NativeSceneFixture("[{\"id\":4,\"name\":\"Defaults\"}]");
        var document = fixture.Load();
        var node = document.Find(new UiId("native.0000000000000004"))!;
        Assert.AreEqual(0d, node.GetProperty("rotation.x"));
        Assert.AreEqual(1d, node.GetProperty("scale.x"));

        var workspace = EditorWorkspace.CreateFromDocument(
            document, layoutPath: Path.Combine(Path.GetTempPath(), $"nova-transform-defaults-{Guid.NewGuid():N}.json"));
        Assert.IsTrue(workspace.TryEditProperty(node.Id, "rotation.x", 25d).Success);
        Assert.IsTrue(workspace.TryEditProperty(node.Id, "scale.x", 2d).Success);
        Assert.AreEqual(25d, node.GetProperty("rotation.x"));
        Assert.AreEqual(2d, node.GetProperty("scale.x"));
    }

    [TestMethod]
    public void Native_import_rejects_duplicate_ids_missing_parents_and_cycles()
    {
        using (var duplicate = new NativeSceneFixture(
                   "[{\"id\":1,\"name\":\"A\"},{\"id\":1,\"name\":\"B\"}]"))
        {
            Assert.ThrowsException<InvalidDataException>(() => duplicate.Load());
        }
        using (var missingParent = new NativeSceneFixture(
                   "[{\"id\":1,\"name\":\"A\",\"parent\":99}]"))
        {
            Assert.ThrowsException<InvalidDataException>(() => missingParent.Load());
        }
        using (var cycle = new NativeSceneFixture(
                   "[{\"id\":1,\"name\":\"A\",\"parent\":2},{\"id\":2,\"name\":\"B\",\"parent\":1}]"))
        {
            Assert.ThrowsException<InvalidDataException>(() => cycle.Load());
        }
        using (var selfParent = new NativeSceneFixture(
                   "[{\"id\":1,\"name\":\"A\",\"parent\":1}]"))
        {
            Assert.ThrowsException<InvalidDataException>(() => selfParent.Load());
        }
    }

    [TestMethod]
    public void Projection_merges_raw_native_data_with_managed_overrides()
    {
        var root = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Scene", "Scene");
        var node = SceneNodeSchema.CreateNode(new UiId("entity.merge"), "Merge", "Entity");
        root.AddChild(node);
        foreach (var component in new[]
                 {
                     SceneComponentTypes.Camera,
                     SceneComponentTypes.Light,
                     SceneComponentTypes.Collider,
                     SceneComponentTypes.Mesh,
                 })
        {
            node.AttachComponent(component);
            SceneNodeSchema.ApplyDefaults(node, component);
        }
        node.SetNativeComponent(SceneComponentTypes.Camera, Json(
            "{\"enabled\":false,\"zoom\":2,\"viewport\":\"game\",\"bounds\":\"full\",\"fov\":88}"));
        node.SetNativeComponent(SceneComponentTypes.Light, Json(
            "{\"type\":\"Point\",\"color\":[0.1,0.2,0.3],\"intensity\":2,\"radius\":9}"));
        node.SetNativeComponent(SceneComponentTypes.Collider, Json(
            "{\"enabled\":false,\"shape\":\"Circle\",\"radius\":0.25,\"halfX\":0.5,\"halfY\":0.5," +
            "\"isSensor\":false,\"category\":3,\"mask\":7,\"nativeOnly\":{\"kept\":true}}"));
        node.SetNativeComponent(SceneComponentTypes.Mesh, Json(
            "{\"meshGuid\":\"" + MissingMeshGuid + "\",\"visible\":false,\"roughness\":0.35,\"metallic\":0.6,\"nativeOnly\":[1,2]}"));
        // Camera authoring fields are managed rows. A native import copies these
        // values out of the native component, so a hand-built document must state
        // them explicitly to override the schema defaults.
        node.SetProperty("camera.enabled", false);
        node.SetProperty("camera.zoom", 2d);
        node.SetProperty("camera.viewport", "game");
        node.SetProperty("camera.bounds", "full");
        node.SetProperty("camera.fov", 41d);
        node.SetProperty("camera.near", 0.3d);
        node.SetProperty("camera.far", 750d);
        node.SetProperty("light.type", "Point");
        node.SetProperty("light.radius", 9d);
        node.SetProperty("light.intensity", 6d);
        node.SetProperty("collider.enabled", false);
        node.SetProperty("collider.radius", 1.25d);
        node.SetProperty("collider.isSensor", true);
        node.SetProperty("mesh.asset", string.Empty);
        node.SetProperty("mesh.visible", true);
        node.SetProperty("mesh.roughness", 0.4d);
        node.SetProperty("mesh.metallic", 0.6d);
        var document = new SceneDocument(root);

        var entity = Project(document, node.Id);
        var camera = Component(entity, SceneComponentTypes.Camera);
        Assert.IsFalse(camera.GetProperty("enabled").GetBoolean());
        Assert.AreEqual(2d, camera.GetProperty("zoom").GetDouble());
        Assert.AreEqual("game", camera.GetProperty("viewport").GetString());
        // Managed rows win over the raw native payload, which still carries 88.
        Assert.AreEqual(41d, camera.GetProperty("fov").GetDouble());
        Assert.AreEqual(0.3d, camera.GetProperty("near").GetDouble());
        Assert.AreEqual(750d, camera.GetProperty("far").GetDouble());
        Assert.AreEqual(41d, node.GetProperty("camera.fov"));
        var light = Component(entity, SceneComponentTypes.Light);
        Assert.AreEqual("Point", light.GetProperty("type").GetString());
        Assert.AreEqual(9d, light.GetProperty("radius").GetDouble());
        Assert.AreEqual(6d, light.GetProperty("intensity").GetDouble());
        var collider = Component(entity, SceneComponentTypes.Collider);
        Assert.IsFalse(collider.GetProperty("enabled").GetBoolean());
        Assert.AreEqual(1.25d, collider.GetProperty("radius").GetDouble());
        Assert.IsTrue(collider.GetProperty("isSensor").GetBoolean());
        Assert.IsTrue(collider.GetProperty("nativeOnly").GetProperty("kept").GetBoolean());
        var mesh = Component(entity, SceneComponentTypes.Mesh);
        Assert.AreEqual(MissingMeshGuid, mesh.GetProperty("meshGuid").GetString());
        Assert.IsTrue(mesh.GetProperty("visible").GetBoolean());
        Assert.AreEqual(0.4d, mesh.GetProperty("roughness").GetDouble());
        Assert.AreEqual(0.6d, mesh.GetProperty("metallic").GetDouble());
        Assert.AreEqual(2, mesh.GetProperty("nativeOnly")[1].GetInt32());
        Assert.IsFalse(mesh.TryGetProperty("meshPath", out _));
    }

    [TestMethod]
    public void Prefab_instantiate_and_revert_deep_copy_native_components()
    {
        var root = Path.Combine(Path.GetTempPath(), "nova-native-prefab-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            var catalog = new PrefabCatalog(root);
            var source = SceneNodeSchema.CreateNode(new UiId("entity.source"), "Source", "Entity");
            source.SetNativeComponent("Skinning", Json("{\"version\":1,\"bones\":[\"root\"]}"));
            source.SetNativeComponent("Camera", Json("{\"enabled\":false,\"zoom\":2}"));
            var asset = catalog.Create(source, "Native Source");
            var instance = catalog.Instantiate(asset);

            asset.Template.SetNativeComponent("Skinning", Json("{\"version\":2,\"bones\":[\"root\",\"child\"]}"));
            Assert.IsTrue(catalog.Save(asset));
            Assert.AreEqual(1, instance.NativeComponents["Skinning"].GetProperty("version").GetInt32());

            catalog.RevertOverrides(instance, asset);

            Assert.AreEqual(2, instance.NativeComponents["Skinning"].GetProperty("version").GetInt32());
            Assert.IsFalse(instance.NativeComponents["Camera"].GetProperty("enabled").GetBoolean());
            instance.SetNativeComponent("Skinning", Json("{\"version\":3}"));
            Assert.AreEqual(2, asset.Template.NativeComponents["Skinning"].GetProperty("version").GetInt32());
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    private static JsonElement Json(string json)
    {
        using var document = JsonDocument.Parse(json);
        return document.RootElement.Clone();
    }

    private static JsonElement Project(SceneDocument document, UiId nodeId)
    {
        var identity = new SceneProjectionIdentity();
        var json = SceneProjectionSerializer.SerializeFull(document, identity, document.Revision, 1);
        using var parsed = JsonDocument.Parse(json);
        return parsed.RootElement.GetProperty("entities")
            .EnumerateArray()
            .Single(entity => entity.GetProperty("id").GetUInt64() == identity.ToNative[nodeId])
            .Clone();
    }

    private static JsonElement Component(JsonElement entity, string type)
        => entity.GetProperty("components")
            .EnumerateArray()
            .Single(component => component.GetProperty("type").GetString() == type)
            .GetProperty("data").Clone();

    private sealed class NativeSceneFixture : IDisposable
    {
        private readonly string _root;

        public NativeSceneFixture(
            string entities,
            string manifest = "{\"version\":1,\"assets\":[]}")
        {
            _root = Path.Combine(Path.GetTempPath(), "nova-native-roundtrip-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(_root);
            ScenePath = Path.Combine(_root, "Main.scene");
            ManifestPath = Path.Combine(_root, "manifest.json");
            File.WriteAllText(ScenePath,
                "{\"format\":\"engine.scene\",\"version\":2,\"entities\":" + entities + "}");
            File.WriteAllText(ManifestPath, manifest);
        }

        public string ScenePath { get; }
        public string ManifestPath { get; }

        public SceneDocument Load() => NativeSceneDocumentLoader.Load(ScenePath, ManifestPath);

        public void Dispose() => Directory.Delete(_root, recursive: true);
    }
}
