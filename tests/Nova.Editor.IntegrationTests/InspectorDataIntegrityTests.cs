using System.Text.Json;
using Nova.Editor.Services;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class InspectorDataIntegrityTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-inspector-integrity", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { /* best effort */ }
    }

    [TestMethod]
    public void Production_load_close_reopen_uses_a_new_context_and_rejects_old_commands()
    {
        var source = SampleSceneFactory.Create();
        var workspace = EditorWorkspace.CreateFromDocument(
            source, layoutPath: Path.Combine(_root, "layout.json"));
        var oldDocument = workspace.Document;
        var oldContext = oldDocument.ContextId;
        var player = oldDocument.Find(new UiId("entity.player"))!;
        var stale = new EditPropertyCommand(oldDocument, player, "position.x", 99d);

        Assert.IsTrue(workspace.CloseProject(saveLayout: false).Success);
        Assert.ThrowsException<InvalidOperationException>(() => workspace.History.Execute(stale));

        var reopened = workspace.OpenProject(workspace.Project, workspace.SceneId);
        Assert.IsTrue(reopened.Success, reopened.Message);
        Assert.AreNotSame(oldDocument, workspace.Document);
        Assert.AreNotEqual(oldContext, workspace.Document.ContextId);
        Assert.AreEqual(workspace.Document.ContextId, workspace.SessionId);
        Assert.ThrowsException<InvalidOperationException>(() => workspace.History.Execute(stale));
        Assert.AreEqual(2.5d, player.GetProperty("position.x"));
    }

    [TestMethod]
    public void Prefab_revision_is_non_negative_and_survives_native_projection_envelope()
    {
        var prefabRoot = Path.Combine(_root, "prefabs");
        Directory.CreateDirectory(prefabRoot);
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"), prefabRoot: prefabRoot);
        var player = workspace.Document.Find(new UiId("entity.player"))!;

        var created = workspace.CreatePrefab(player.Id, "Player");
        Assert.IsTrue(created.Success, created.Message);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(asset.Revision >= 0);

        var json = SceneProjectionSerializer.SerializeFull(
            workspace.Document, new SceneProjectionIdentity(), workspace.Document.Revision, 1);
        using var parsed = JsonDocument.Parse(json);
        var metadata = parsed.RootElement.GetProperty("entities").EnumerateArray()
            .Single(entity => entity.GetProperty("name").GetString() == "Player")
            .GetProperty("prefabInstance");
        Assert.IsTrue(metadata.GetProperty("sourceRevision").GetInt64() >= 0);
        Assert.AreEqual(asset.Revision, metadata.GetProperty("sourceRevision").GetInt64());
    }

    [TestMethod]
    public void Component_remove_add_cleans_ghost_property_overrides_and_projection_filters_them()
    {
        var prefabRoot = Path.Combine(_root, "prefabs");
        Directory.CreateDirectory(prefabRoot);
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"), prefabRoot: prefabRoot);
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);

        Assert.IsTrue(workspace.TryAddComponent(player.Id, SceneComponentTypes.Collider).Success);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "collider.radius", 2d).Success);
        Assert.IsTrue(player.PrefabOverrides.ContainsKey("property:collider.radius"));

        Assert.IsTrue(workspace.TryRemoveComponent(player.Id, SceneComponentTypes.Collider).Success);
        Assert.IsFalse(player.PrefabOverrides.ContainsKey("property:collider.radius"));
        Assert.IsTrue(workspace.TryAddComponent(player.Id, SceneComponentTypes.Collider).Success);
        Assert.AreEqual(0.5d, player.GetProperty("collider.radius"));
        Assert.IsFalse(player.PrefabOverrides.ContainsKey("property:collider.radius"));

        // Simulate a stale override from an older sidecar. Projection must not
        // emit it after the owning component has been removed.
        player.SetPrefabOverride("property:collider.radius", 9d);
        player.DetachComponent(SceneComponentTypes.Collider);
        var json = SceneProjectionSerializer.SerializeFull(
            workspace.Document, new SceneProjectionIdentity(), workspace.Document.Revision, 1);
        using var parsed = JsonDocument.Parse(json);
        var metadata = parsed.RootElement.GetProperty("entities").EnumerateArray()
            .Single(entity => entity.GetProperty("name").GetString() == "Player")
            .GetProperty("prefabInstance");
        Assert.IsFalse(metadata.GetProperty("overrides").EnumerateArray().Any(record =>
            record.GetProperty("component").GetString() == "Collider" &&
            record.GetProperty("field").GetString() == "radius"));
    }

    [TestMethod]
    public void Prefab_create_io_failure_rolls_back_source_and_history()
    {
        var blocked = Path.Combine(_root, "blocked-prefab-root");
        File.WriteAllText(blocked, "not a directory");
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"), prefabRoot: blocked);
        var player = workspace.Document.Find(new UiId("entity.player"))!;

        var result = workspace.CreatePrefab(player.Id, "Player");

        Assert.IsFalse(result.Success);
        Assert.IsNull(player.PrefabSourceId);
        Assert.IsFalse(player.IsPrefabRoot);
        Assert.AreEqual(0, workspace.History.UndoCount);
        Assert.AreEqual(0, workspace.Prefabs.Prefabs.Count);
    }

    [TestMethod]
    public void Prefab_apply_io_failure_keeps_template_instance_and_overrides_unchanged()
    {
        var prefabRoot = Path.Combine(_root, "prefabs");
        Directory.CreateDirectory(prefabRoot);
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"), prefabRoot: prefabRoot);
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "position.x", 9d).Success);
        var historyBefore = workspace.History.UndoCount;
        var templateBefore = EditorSceneSerializer.SerializeNode(asset.Template);

        Directory.Delete(prefabRoot, recursive: true);
        File.WriteAllText(prefabRoot, "not a directory");

        var result = workspace.ApplyPrefabOverrides(player.Id);

        Assert.IsFalse(result.Success);
        Assert.AreEqual(historyBefore, workspace.History.UndoCount);
        Assert.AreEqual(9d, player.GetProperty("position.x"));
        Assert.AreEqual(1, player.PrefabOverrideCount);
        Assert.AreEqual(templateBefore, EditorSceneSerializer.SerializeNode(asset.Template));
    }

    [TestMethod]
    public void Assign_sprite_validates_first_and_commits_one_atomic_history_entry()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var camera = workspace.Document.Find(new UiId("entity.main-camera"))!;

        var invalid = workspace.AssignSpriteAsset(camera.Id, new string('x', 513));
        Assert.IsFalse(invalid.Success);
        Assert.IsFalse(camera.HasComponent(SceneComponentTypes.Sprite));
        Assert.AreEqual(0, workspace.History.UndoCount);

        var assigned = workspace.AssignSpriteAsset(camera.Id, "sprites\\camera.png");
        Assert.IsTrue(assigned.Success, assigned.Message);
        Assert.IsTrue(camera.HasComponent(SceneComponentTypes.Sprite));
        Assert.AreEqual("sprites/camera.png", camera.GetProperty("sprite.asset"));
        Assert.AreEqual(1, workspace.History.UndoCount);

        workspace.History.Undo();
        Assert.IsFalse(camera.HasComponent(SceneComponentTypes.Sprite));
        Assert.IsFalse(camera.HasProperty("sprite.asset"));
        workspace.History.Redo();
        Assert.IsTrue(camera.HasComponent(SceneComponentTypes.Sprite));
        Assert.AreEqual("sprites/camera.png", camera.GetProperty("sprite.asset"));
    }

    [TestMethod]
    public void Add_entity_rejects_invalid_asset_path_without_creating_a_node()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var count = workspace.Document.AllNodes().Count();

        var result = workspace.AddEntity("../escape.png");

        Assert.IsFalse(result.Success);
        Assert.AreEqual(count, workspace.Document.AllNodes().Count());
        Assert.AreEqual(0, workspace.History.UndoCount);
    }

    [TestMethod]
    public void Composite_command_compensates_completed_children_when_a_child_throws()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        var before = player.GetProperty("position.x");
        var composite = new CompositeCommand("probe", workspace.Document.ContextId,
        [
            new EditPropertyCommand(workspace.Document, player, "position.x", 8d),
            new ThrowingCommand(workspace.Document.ContextId),
        ]);

        Assert.ThrowsException<InvalidOperationException>(() => workspace.History.Execute(composite));
        Assert.AreEqual(before, player.GetProperty("position.x"));
        Assert.AreEqual(0, workspace.History.UndoCount);
    }

    [TestMethod]
    public void Add_node_prechecks_the_whole_subtree_before_mutating_the_document()
    {
        var root = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Scene", "Scene");
        var existing = new SceneNode(new UiId("entity.existing"), "Existing", "Entity");
        root.AddChild(existing);
        var document = new SceneDocument(root);
        var subtree = new SceneNode(new UiId("entity.new"), "New", "Entity");
        subtree.AddChild(new SceneNode(new UiId("entity.existing"), "Duplicate", "Entity"));

        Assert.ThrowsException<InvalidOperationException>(() => document.AddNode(root, subtree));
        Assert.AreEqual(1, root.Children.Count);
        Assert.IsNull(subtree.Parent);
        Assert.IsNull(document.Find(new UiId("entity.new")));
        Assert.AreSame(existing, document.Find(new UiId("entity.existing")));
    }

    [TestMethod]
    public void Collection_copy_operations_are_atomic_and_parent_cycles_are_rejected()
    {
        var root = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Scene", "Scene");
        var child = new SceneNode(new UiId("entity.child"), "Child", "Entity");
        root.AddChild(child);
        root.SetPrefabOverride("property:position.x", 3d);

        root.SetComponents(root.Components);
        root.CopyPrefabOverridesFrom(root.PrefabOverrides);
        Assert.AreEqual(3d, root.PrefabOverrides["property:position.x"]);
        Assert.ThrowsException<InvalidOperationException>(() => child.AddChild(root));

        var before = root.Components.ToArray();
        Assert.ThrowsException<ArgumentException>(() => root.SetComponents([SceneComponentTypes.Camera, ""]));
        CollectionAssert.AreEqual(before, root.Components.ToArray());
    }

    [TestMethod]
    public void Light_multiplicity_matches_the_single_component_model()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.TryAddComponent(player.Id, SceneComponentTypes.Light).Success);
        var history = workspace.History.UndoCount;

        var second = workspace.TryAddComponent(player.Id, SceneComponentTypes.Light);

        Assert.IsFalse(second.Success);
        Assert.AreEqual(history, workspace.History.UndoCount);
        Assert.AreEqual(1, player.Components.Count(component => component == SceneComponentTypes.Light));
    }

    [TestMethod]
    public void Managed_load_fills_missing_schema_defaults_without_overwriting_authored_values()
    {
        const string json = """
            {"format":1,"root":{"id":"scene.root","name":"Scene","type":"Scene","children":[
              {"id":"entity.legacy","name":"Legacy","type":"Entity",
               "components":["Transform"],"properties":{"position.x":7}}]}}
            """;
        var document = EditorSceneSerializer.Deserialize(json);
        var node = document.Find(new UiId("entity.legacy"))!;
        Assert.AreEqual(7d, node.GetProperty("position.x"));
        Assert.AreEqual(0d, node.GetProperty("rotation.x"));
        Assert.AreEqual(1d, node.GetProperty("scale.x"));
    }

    [TestMethod]
    public void Shutdown_authoring_lock_blocks_edits_and_history_after_confirmation()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "position.x", 4d).Success);
        var revision = workspace.Document.Revision;
        var undoCount = workspace.History.UndoCount;

        workspace.BeginShutdownAuthoring();

        Assert.IsFalse(workspace.CanEditScene);
        Assert.IsFalse(workspace.TryEditProperty(player.Id, "position.x", 9d).Success);
        Assert.IsFalse(workspace.TryAddComponent(player.Id, SceneComponentTypes.Light).Success);
        Assert.ThrowsException<InvalidOperationException>(() => workspace.History.Undo());
        Assert.AreEqual(revision, workspace.Document.Revision);
        Assert.AreEqual(4d, player.GetProperty("position.x"));
        Assert.AreEqual(undoCount, workspace.History.UndoCount);
    }

    [TestMethod]
    public void Clean_sidecar_rebase_starts_with_a_clean_dirty_baseline()
    {
        var document = EditorSceneSerializer.Deserialize(
            EditorSceneSerializer.Serialize(SampleSceneFactory.Create()));
        var workspace = EditorWorkspace.CreateFromDocument(
            document, layoutPath: Path.Combine(_root, "layout.json"));

        workspace.RestoreSceneState(new ManagedSceneSnapshot(
            document, 99, null, false, false, null, null));

        Assert.IsFalse(workspace.HasUnsavedScene);
    }

    private sealed class ThrowingCommand(Guid contextId) : IUndoableCommand
    {
        public UiId Id => new("test.throw");
        public string Label => "Throw";
        public Guid ContextId { get; } = contextId;
        public bool CanExecute() => true;
        public void Execute() => throw new InvalidOperationException("boom");
        public void Undo() { }
    }
}
