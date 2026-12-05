using System.Text.Json;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.Editor.Services.Viewport;
using Nova.UI;
using Nova.UI.Core.Commands;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class ActiveSelfTests
{
    [TestMethod]
    public void ActiveSelf_defaults_true_and_is_the_first_node_schema_field()
    {
        var node = new SceneNode(new UiId("entity.plain"), "Plain", "Entity");
        var created = SceneNodeSchema.CreateNode(new UiId("entity.created"), "Created", "Entity");

        Assert.IsTrue(node.ActiveSelf);
        Assert.IsTrue(created.ActiveSelf);
        Assert.IsFalse(node.Properties.ContainsKey(SceneNode.ActiveSelfPropertyKey));
        Assert.IsFalse(node.HasProperty(SceneNode.ActiveSelfPropertyKey));
        Assert.AreEqual(true, node.GetProperty(SceneNode.ActiveSelfPropertyKey));

        var definitions = SceneNodeSchema.ForNode(created);
        Assert.AreEqual(SceneNode.ActiveSelfPropertyKey, definitions[0].Key);
        Assert.AreEqual(PropertyEditorKind.Boolean, definitions[0].Kind);
        Assert.AreEqual(true, definitions[0].DefaultValue);
        Assert.IsFalse(SceneNodeSchema.DefinitionsFor(SceneComponentTypes.Transform)
            .Any(property => property.Key == SceneNode.ActiveSelfPropertyKey));
        Assert.IsFalse(SceneNodeSchema.DefinitionsFor(SceneComponentTypes.Sprite)
            .Any(property => property.Key == SceneNode.ActiveSelfPropertyKey));
    }

    [TestMethod]
    public void ActiveSelf_toggle_is_undoable_without_using_the_property_dictionary()
    {
        var root = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Scene", "Scene");
        var node = SceneNodeSchema.CreateNode(new UiId("entity.active"), "Active", "Entity");
        root.AddChild(node);
        var document = new SceneDocument(root);
        var history = new CommandHistory(contextId: document.ContextId);
        var published = new List<object?>();

        var disable = new EditPropertyCommand(
            document, node, SceneNode.ActiveSelfPropertyKey, false,
            (_, _, value) => published.Add(value));

        Assert.IsTrue(disable.CanExecute());
        Assert.AreEqual(true, disable.OldValue);
        Assert.AreEqual(false, disable.NewValue);
        history.Execute(disable);
        Assert.IsFalse(node.ActiveSelf);
        Assert.IsFalse(node.Properties.ContainsKey(SceneNode.ActiveSelfPropertyKey));
        Assert.AreEqual(false, node.GetProperty(SceneNode.ActiveSelfPropertyKey));
        Assert.IsTrue(disable.CanUndo());

        history.Undo();
        Assert.IsTrue(node.ActiveSelf);
        Assert.IsFalse(node.Properties.ContainsKey(SceneNode.ActiveSelfPropertyKey));

        history.Redo();
        Assert.IsFalse(node.ActiveSelf);
        CollectionAssert.AreEqual(new object?[] { false, true, false }, published);

        var unchanged = new EditPropertyCommand(
            document, node, SceneNode.ActiveSelfPropertyKey, false);
        var invalid = new EditPropertyCommand(
            document, node, SceneNode.ActiveSelfPropertyKey, "false");
        Assert.IsFalse(unchanged.CanExecute());
        Assert.IsFalse(invalid.CanExecute());

        var stale = new EditPropertyCommand(
            document, node, SceneNode.ActiveSelfPropertyKey, true);
        document.RemoveNode(node);
        Assert.IsFalse(stale.CanExecute());
        Assert.IsFalse(stale.CanUndo());
    }

    [TestMethod]
    public void Managed_serialization_preserves_active_self_and_defaults_legacy_nodes_to_true()
    {
        var root = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Scene", "Scene");
        var node = SceneNodeSchema.CreateNode(new UiId("entity.hidden"), "Hidden", "Entity");
        node.ActiveSelf = false;
        root.AddChild(node);
        var document = new SceneDocument(root);

        var json = EditorSceneSerializer.Serialize(document);
        using var parsed = JsonDocument.Parse(json);
        var entity = parsed.RootElement.GetProperty("root").GetProperty("children")[0];
        Assert.IsFalse(entity.GetProperty("activeSelf").GetBoolean());
        Assert.IsFalse(entity.GetProperty("properties")
            .TryGetProperty(SceneNode.ActiveSelfPropertyKey, out _));

        var restored = EditorSceneSerializer.Deserialize(json).Find(node.Id)!;
        Assert.IsFalse(restored.ActiveSelf);
        Assert.IsFalse(restored.Properties.ContainsKey(SceneNode.ActiveSelfPropertyKey));

        const string legacy = "{\"format\":1,\"root\":{\"id\":\"scene.root\","
            + "\"name\":\"Scene\",\"type\":\"Scene\",\"children\":["
            + "{\"id\":\"entity.legacy\",\"name\":\"Legacy\",\"type\":\"Entity\"}]}}";
        Assert.IsTrue(EditorSceneSerializer.Deserialize(legacy)
            .Find(new UiId("entity.legacy"))!.ActiveSelf);

        const string invalid = "{\"format\":1,\"root\":{\"id\":\"scene.root\","
            + "\"name\":\"Scene\",\"type\":\"Scene\",\"activeSelf\":\"false\"}}";
        Assert.ThrowsException<InvalidDataException>(() => EditorSceneSerializer.Deserialize(invalid));
    }

    [TestMethod]
    public void Subtree_clone_preserves_each_nodes_local_active_self()
    {
        var source = SceneNodeSchema.CreateNode(new UiId("entity.source"), "Source", "Entity");
        source.ActiveSelf = false;
        var child = SceneNodeSchema.CreateNode(new UiId("entity.child"), "Child", "Entity");
        child.ActiveSelf = true;
        source.AddChild(child);

        var clone = SceneNodeCloner.CloneWithNewIds(source);

        Assert.AreNotEqual(source.Id, clone.Id);
        Assert.IsFalse(clone.ActiveSelf);
        Assert.IsTrue(clone.Children.Single().ActiveSelf);
        Assert.AreNotEqual(child.Id, clone.Children.Single().Id);
    }

    [TestMethod]
    public void Prefab_clone_revert_apply_and_reload_preserve_active_self()
    {
        var root = Path.Combine(Path.GetTempPath(), "nova-active-self-prefab-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            var catalog = new PrefabCatalog(root);
            var source = SceneNodeSchema.CreateNode(new UiId("entity.source"), "Source", "Entity");
            source.ActiveSelf = false;
            var asset = catalog.Create(source, "Inactive Source");
            Assert.IsFalse(asset.Template.ActiveSelf);

            var instance = catalog.Instantiate(asset);
            Assert.IsFalse(instance.ActiveSelf);

            instance.ActiveSelf = true;
            instance.SetPrefabOverride("property:" + SceneNode.ActiveSelfPropertyKey, true);
            catalog.RevertOverrides(instance, asset);
            Assert.IsFalse(instance.ActiveSelf);
            Assert.AreEqual(0, instance.PrefabOverrideCount);

            instance.ActiveSelf = true;
            instance.SetPrefabOverride("property:" + SceneNode.ActiveSelfPropertyKey, true);
            catalog.ApplyOverrides(instance, asset);
            Assert.IsTrue(asset.Template.ActiveSelf);
            Assert.IsTrue(catalog.Instantiate(asset).ActiveSelf);

            var reopened = new PrefabCatalog(root);
            reopened.Rebuild();
            var reloaded = reopened.Find(asset.Id);
            Assert.IsNotNull(reloaded);
            Assert.IsTrue(reloaded!.Template.ActiveSelf);
            Assert.IsTrue(reopened.Instantiate(reloaded).ActiveSelf);
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    [TestMethod]
    public void Prefab_state_undo_restores_active_self_for_instance_and_template()
    {
        var root = Path.Combine(Path.GetTempPath(), "nova-active-self-state-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            var catalog = new PrefabCatalog(root);
            var source = SceneNodeSchema.CreateNode(new UiId("entity.source"), "Source", "Entity");
            source.ActiveSelf = false;
            var asset = catalog.Create(source, "Inactive Source");
            var instance = catalog.Instantiate(asset);
            var sceneRoot = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Scene", "Scene");
            sceneRoot.AddChild(instance);
            var document = new SceneDocument(sceneRoot);

            var toggle = new EditPropertyCommand(
                document, instance, SceneNode.ActiveSelfPropertyKey, true);
            toggle.Execute();
            Assert.IsTrue(instance.ActiveSelf);
            Assert.AreEqual(true, instance.PrefabOverrides["property:" + SceneNode.ActiveSelfPropertyKey]);

            var apply = new PrefabStateCommand(
                document, instance, asset, catalog, PrefabStateAction.Apply);
            apply.Execute();
            Assert.IsTrue(asset.Template.ActiveSelf);
            Assert.IsTrue(instance.ActiveSelf);
            Assert.AreEqual(0, instance.PrefabOverrideCount);

            apply.Undo();
            Assert.IsFalse(asset.Template.ActiveSelf);
            Assert.IsTrue(instance.ActiveSelf);
            Assert.AreEqual(true, instance.PrefabOverrides["property:" + SceneNode.ActiveSelfPropertyKey]);
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    [TestMethod]
    public void Projection_and_native_import_roundtrip_active_and_inactive_entities()
    {
        var document = SampleSceneFactory.Create();
        var player = document.Find(new UiId("entity.player"))!;
        var enemy = document.Find(new UiId("entity.enemy"))!;
        player.ActiveSelf = true;
        enemy.ActiveSelf = false;

        var identity = new SceneProjectionIdentity();
        var projection = SceneProjectionSerializer.SerializeFull(
            document, identity, document.Revision, 1);
        using var parsed = JsonDocument.Parse(projection);
        var entities = parsed.RootElement.GetProperty("entities");
        Assert.IsTrue(entities.EnumerateArray()
            .Single(entity => entity.GetProperty("name").GetString() == "Player")
            .GetProperty("activeSelf").GetBoolean());
        Assert.IsFalse(entities.EnumerateArray()
            .Single(entity => entity.GetProperty("name").GetString() == "Enemy")
            .GetProperty("activeSelf").GetBoolean());

        var root = Path.Combine(Path.GetTempPath(), "nova-active-self-import-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            var scenePath = Path.Combine(root, "Main.scene");
            var manifestPath = Path.Combine(root, "manifest.json");
            File.WriteAllText(manifestPath, "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(scenePath, JsonSerializer.Serialize(new
            {
                format = "engine.scene",
                version = 2,
                entities = entities.Clone(),
            }));

            var imported = NativeSceneDocumentLoader.Load(scenePath, manifestPath);
            Assert.IsTrue(imported.AllNodes()
                .Single(node => node.Name == "Player").ActiveSelf);
            Assert.IsFalse(imported.AllNodes()
                .Single(node => node.Name == "Enemy").ActiveSelf);
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    [TestMethod]
    public void Native_import_defaults_missing_active_self_and_rejects_non_boolean_values()
    {
        var root = Path.Combine(Path.GetTempPath(), "nova-active-self-import-validation-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            var scenePath = Path.Combine(root, "Main.scene");
            var manifestPath = Path.Combine(root, "manifest.json");
            File.WriteAllText(manifestPath, "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(scenePath,
                "{\"format\":\"engine.scene\",\"version\":2,\"entities\":["
                + "{\"id\":1,\"name\":\"Legacy\",\"components\":[]}]}");
            Assert.IsTrue(NativeSceneDocumentLoader.Load(scenePath, manifestPath)
                .Find(new UiId("native.0000000000000001"))!.ActiveSelf);

            File.WriteAllText(scenePath,
                "{\"format\":\"engine.scene\",\"version\":2,\"entities\":["
                + "{\"id\":1,\"name\":\"Invalid\",\"activeSelf\":0,\"components\":[]}]}");
            Assert.ThrowsException<InvalidDataException>(() =>
                NativeSceneDocumentLoader.Load(scenePath, manifestPath));
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }
}
