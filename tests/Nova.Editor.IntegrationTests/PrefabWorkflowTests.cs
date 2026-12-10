using Nova.Editor.Services;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.Editor.Views.ViewModels;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// EC-03 managed prefab workflow: source creation, instantiation, override
/// tracking, apply/revert, unpack, undo and serializer roundtrip.
/// </summary>
[TestClass]
public sealed class PrefabWorkflowTests
{
    private string _assetRoot = null!;
    private string _prefabRoot = null!;

    [TestInitialize]
    public void Setup()
    {
        _assetRoot = Path.Combine(
            Path.GetTempPath(), "nova-assets", Guid.NewGuid().ToString("N"));
        _prefabRoot = Path.Combine(_assetRoot, "prefabs");
        Directory.CreateDirectory(_prefabRoot);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_assetRoot, recursive: true); } catch { /* best effort */ }
    }

    private EditorWorkspace CreateWorkspace()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-prefab-layout-{Guid.NewGuid():N}.json"),
            prefabRoot: _prefabRoot);
        var catalog = new AssetCatalog(_assetRoot);
        workspace.AssetCatalog = catalog;
        catalog.Rebuild();
        return workspace;
    }

    [TestMethod]
    public void Create_prefab_writes_a_source_and_links_the_selected_subtree()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;

        var result = workspace.CreatePrefab(player.Id, "Player");

        Assert.IsTrue(result.Success, result.Message);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.AreEqual("Player", asset.Name);
        Assert.IsTrue(File.Exists(asset.FullPath));
        Assert.AreEqual(asset.Id, player.PrefabSourceId);
        Assert.IsTrue(player.IsPrefabRoot);
        Assert.AreEqual("root", player.PrefabLocalId);
        Assert.AreEqual(player.Name, asset.Template.Name);
        Assert.AreEqual(player.Components.Count, asset.Template.Components.Count);
        Assert.AreEqual(1, workspace.Prefabs.Prefabs.Count);
    }

    [TestMethod]
    public void Nested_prefab_sources_keep_their_relative_path_and_place()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        var nestedDir = Path.Combine(_prefabRoot, "characters");
        Directory.CreateDirectory(nestedDir);
        var nested = Path.Combine(nestedDir, "Player.prefab");
        File.Move(asset.FullPath, nested);
        workspace.Prefabs.Rebuild();
        workspace.AssetCatalog!.Rebuild();

        var reloaded = workspace.Prefabs.Find(asset.Id)!;
        Assert.AreEqual("characters/Player.prefab", reloaded.RelativePath);
        Assert.AreEqual(nested, reloaded.FullPath);
        Assert.IsTrue(workspace.CanInstantiatePrefabAsset(
            "prefabs/characters/Player.prefab"));
    }

    [TestMethod]
    public void Prefab_asset_path_instantiates_at_the_requested_surface_point()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        workspace.AssetCatalog!.Rebuild();

        const string relative = "prefabs/Player.prefab";
        Assert.IsTrue(workspace.CanInstantiatePrefabAsset(relative));
        Assert.IsTrue(workspace.CanPlaceAsset(relative));
        var before = workspace.Document.Root.Children.Count;

        var result = workspace.InstantiatePrefabFromAsset(
            relative,
            parentId: workspace.Document.Root.Id,
            position: new System.Numerics.Vector3(2f, 3f, 4f),
            rotation: new System.Numerics.Vector3(0f, 90f, 0f));

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual(before + 1, workspace.Document.Root.Children.Count);
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.IsTrue(instance.IsPrefabRoot);
        Assert.AreEqual(2d, Convert.ToDouble(instance.GetProperty("position.x")));
        Assert.AreEqual(3d, Convert.ToDouble(instance.GetProperty("position.y")));
        Assert.AreEqual(4d, Convert.ToDouble(instance.GetProperty("position.z")));
        Assert.AreEqual(90d, Convert.ToDouble(instance.GetProperty("rotation.y")));

        workspace.History.Undo();
        Assert.IsNull(workspace.Document.Find(instance.Id));
    }

    [TestMethod]
    public void Viewport_place_asset_routes_a_prefab_to_the_prefab_catalog()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        workspace.AssetCatalog!.Rebuild();
        using var scene = new SceneViewportViewModel(workspace);
        scene.CursorX = 5d;
        scene.CursorY = 6d;
        scene.CursorZ = 7d;
        var before = workspace.Document.Root.Children.Count;

        Assert.IsTrue(scene.PlaceAssetAt("prefabs/Player.prefab", 1d, 2d, 1d));

        Assert.AreEqual(before + 1, workspace.Document.Root.Children.Count);
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.IsTrue(instance.IsPrefabRoot);
        Assert.AreEqual(5d, Convert.ToDouble(instance.GetProperty("position.x")));
        Assert.AreEqual(6d, Convert.ToDouble(instance.GetProperty("position.y")));
        Assert.AreEqual(7d, Convert.ToDouble(instance.GetProperty("position.z")));
    }

    [TestMethod]
    public void Prefab_asset_path_rejects_a_path_that_does_not_name_a_loaded_source()
    {
        var workspace = CreateWorkspace();
        var before = workspace.History.UndoCount;
        var roots = workspace.Document.Root.Children.Count;

        var result = workspace.InstantiatePrefabFromAsset(
            "prefabs/Missing.prefab");

        Assert.IsFalse(result.Success);
        Assert.AreEqual(before, workspace.History.UndoCount);
        Assert.AreEqual(roots, workspace.Document.Root.Children.Count);
    }

    [TestMethod]
    public void Instantiate_creates_new_ids_and_undo_redo_keeps_instance_identity()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        var before = workspace.Document.AllNodes().Count();

        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);

        Assert.AreEqual(before + 1, workspace.Document.AllNodes().Count());
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.AreNotEqual(player.Id, instance.Id);
        Assert.AreEqual(asset.Id, instance.PrefabSourceId);
        Assert.IsTrue(instance.IsPrefabRoot);
        Assert.AreEqual("root", instance.PrefabLocalId);
        var instanceId = instance.Id;

        workspace.History.Undo();
        Assert.AreEqual(before, workspace.Document.AllNodes().Count());

        workspace.History.Redo();
        Assert.AreEqual(before + 1, workspace.Document.AllNodes().Count());
        Assert.IsNotNull(workspace.Document.Find(instanceId));
    }

    [TestMethod]
    public void Property_edit_records_an_override_and_apply_pushes_it_to_the_template()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;

        var edit = workspace.TryEditProperty(instance.Id, "position.x", 9.5d);

        Assert.IsTrue(edit.Success, edit.Message);
        Assert.AreEqual(9.5d, instance.GetProperty("position.x"));
        Assert.AreEqual(1, instance.PrefabOverrideCount);
        Assert.IsTrue(instance.PrefabOverrides.ContainsKey("property:position.x"));
        Assert.AreNotEqual(9.5d, asset.Template.GetProperty("position.x"));

        var applied = workspace.ApplyPrefabOverrides(instance.Id);

        Assert.IsTrue(applied.Success, applied.Message);
        Assert.AreEqual(9.5d, asset.Template.GetProperty("position.x"));
        Assert.AreEqual(0, instance.PrefabOverrideCount);
        Assert.AreEqual(9.5d, workspace.Prefabs.Find(asset.Id)!.Template.GetProperty("position.x"));

        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var second = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(9.5d, second.GetProperty("position.x"));
    }

    [TestMethod]
    public void Revert_restores_template_state_and_clears_overrides()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        var original = (double)player.GetProperty("position.x")!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.IsTrue(workspace.TryEditProperty(instance.Id, "position.x", 7d).Success);
        Assert.AreEqual(1, instance.PrefabOverrideCount);

        var reverted = workspace.RevertPrefabOverrides(instance.Id);

        Assert.IsTrue(reverted.Success, reverted.Message);
        Assert.AreEqual(original, instance.GetProperty("position.x"));
        Assert.AreEqual(0, instance.PrefabOverrideCount);
    }

    [TestMethod]
    public void Unpack_removes_prefab_identity_from_the_whole_subtree()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;

        var unpacked = workspace.UnpackPrefab(instance.Id);

        Assert.IsTrue(unpacked.Success, unpacked.Message);
        Assert.IsNull(instance.PrefabSourceId);
        Assert.IsFalse(instance.IsPrefabRoot);
        Assert.AreEqual(0, instance.PrefabOverrideCount);
        Assert.IsFalse(workspace.UnpackPrefab(instance.Id).Success);
    }

    [TestMethod]
    public void Scene_roundtrip_preserves_prefab_identity_and_overrides()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.IsTrue(workspace.TryEditProperty(instance.Id, "position.x", 4.25d).Success);

        var json = EditorSceneSerializer.Serialize(workspace.Document);
        var restored = EditorSceneSerializer.Deserialize(json);
        var restoredInstance = restored.Find(instance.Id)!;

        Assert.AreEqual(asset.Id, restoredInstance.PrefabSourceId);
        Assert.IsTrue(restoredInstance.IsPrefabRoot);
        Assert.AreEqual("root", restoredInstance.PrefabLocalId);
        Assert.AreEqual(4.25d, restoredInstance.GetProperty("position.x"));
        Assert.AreEqual(1, restoredInstance.PrefabOverrideCount);
        Assert.IsTrue(restoredInstance.PrefabOverrides.ContainsKey("property:position.x"));
    }

    [TestMethod]
    public void Create_prefab_undo_removes_the_file_and_restores_source_metadata()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        var file = asset.FullPath;
        Assert.IsTrue(File.Exists(file));

        workspace.History.Undo();

        Assert.IsFalse(File.Exists(file));
        Assert.AreEqual(0, workspace.Prefabs.Prefabs.Count);
        Assert.IsNull(player.PrefabSourceId);
        Assert.IsFalse(player.IsPrefabRoot);
        Assert.IsNull(player.PrefabLocalId);

        workspace.History.Redo();

        Assert.AreEqual(1, workspace.Prefabs.Prefabs.Count);
        Assert.AreEqual(asset.Id, player.PrefabSourceId);
        Assert.IsTrue(File.Exists(file));
    }

    [TestMethod]
    public void Hierarchy_and_inspector_project_the_prefab_workflow()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        var shell = new Nova.Editor.Views.ViewModels.EditorShellViewModel(workspace);
        var hierarchy = shell.Hierarchy;
        Assert.IsTrue(hierarchy.CanCreatePrefab);

        hierarchy.PrefabName = "Player";
        hierarchy.CreatePrefabFromSelection();

        Assert.AreEqual(1, hierarchy.Prefabs.Count);
        Assert.AreEqual("Player", hierarchy.Prefabs[0].Name);
        Assert.IsFalse(hierarchy.CanCreatePrefab);

        hierarchy.InstantiatePrefab(hierarchy.Prefabs[0]);

        Assert.IsTrue(shell.IsPrefabInstance);
        Assert.AreEqual(0, shell.PrefabOverrideCount);
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.IsTrue(workspace.TryEditProperty(instance.Id, "position.x", 5.5d).Success);
        shell.RefreshInspectorValues();
        Assert.AreEqual(1, shell.PrefabOverrideCount);

        shell.ApplyPrefab();
        Assert.AreEqual(0, shell.PrefabOverrideCount);

        shell.UnpackPrefab();
        Assert.IsFalse(
            shell.IsPrefabInstance,
            $"label={shell.PrefabLabel}; status={shell.StatusText}; selected={shell.SelectedNode?.Id.Value}; "
            + $"source={shell.SelectedNode?.Node.PrefabSourceId}");
    }

    [TestMethod]
    public void Apply_and_revert_and_unpack_are_undoable_transactions()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        var original = (double)player.GetProperty("position.x")!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;

        Assert.IsTrue(workspace.TryEditProperty(instance.Id, "position.x", 8d).Success);
        Assert.IsTrue(workspace.ApplyPrefabOverrides(instance.Id).Success);
        Assert.AreEqual(8d, asset.Template.GetProperty("position.x"));

        workspace.History.Undo();
        Assert.AreEqual(original, asset.Template.GetProperty("position.x"));
        Assert.AreEqual(8d, instance.GetProperty("position.x"));
        Assert.AreEqual(1, instance.PrefabOverrideCount);

        workspace.History.Redo();
        Assert.AreEqual(8d, asset.Template.GetProperty("position.x"));
        Assert.AreEqual(0, instance.PrefabOverrideCount);

        Assert.IsTrue(workspace.TryEditProperty(instance.Id, "position.x", 9d).Success);
        Assert.IsTrue(workspace.RevertPrefabOverrides(instance.Id).Success);
        Assert.AreEqual(8d, instance.GetProperty("position.x"));
        Assert.AreEqual(0, instance.PrefabOverrideCount);

        workspace.History.Undo();
        Assert.AreEqual(9d, instance.GetProperty("position.x"));
        Assert.AreEqual(1, instance.PrefabOverrideCount);

        Assert.IsTrue(workspace.UnpackPrefab(instance.Id).Success);
        Assert.IsNull(instance.PrefabSourceId);
        workspace.History.Undo();
        Assert.AreEqual(asset.Id, instance.PrefabSourceId);
        Assert.IsTrue(instance.IsPrefabRoot);
    }

    [TestMethod]
    public void Duplicate_preserves_prefab_metadata_and_is_undoable()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.IsTrue(workspace.TryEditProperty(instance.Id, "position.x", 6d).Success);
        var before = workspace.Document.AllNodes().Count();

        Assert.IsTrue(workspace.DuplicateNode(instance.Id).Success);

        Assert.AreEqual(before + 1, workspace.Document.AllNodes().Count());
        var copy = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.AreNotEqual(instance.Id, copy.Id);
        Assert.AreEqual(asset.Id, copy.PrefabSourceId);
        Assert.IsTrue(copy.IsPrefabRoot);
        Assert.AreEqual(6d, copy.GetProperty("position.x"));
        Assert.AreEqual(1, copy.PrefabOverrideCount);

        workspace.History.Undo();
        Assert.AreEqual(before, workspace.Document.AllNodes().Count());
    }

    [TestMethod]
    public void External_prefab_revision_change_is_reported_and_apply_reconciles_it()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var instance = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.IsFalse(workspace.HasPrefabRevisionConflict(instance));

        asset.Template.SetProperty("position.x", 123d);
        Assert.IsTrue(workspace.Prefabs.Save(asset));
        Assert.IsTrue(workspace.HasPrefabRevisionConflict(instance));

        Assert.IsTrue(workspace.ApplyPrefabOverrides(instance.Id).Success);
        Assert.IsFalse(workspace.HasPrefabRevisionConflict(instance));
    }

    [TestMethod]
    public void Bulk_revert_resolves_every_stale_instance_in_one_undo_entry()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        var originalX = player.GetProperty("position.x");
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var second = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var third = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;

        Assert.AreEqual(0, workspace.PrefabConflicts().Count);

        // A source-side revision change makes the source instance and every
        // clone stale; bulk reconciliation must see all of them.
        asset.Template.SetProperty("position.x", 12d);
        Assert.IsTrue(workspace.Prefabs.Save(asset));
        Assert.AreEqual(3, workspace.PrefabConflicts().Count);

        var selected = workspace.SelectNextPrefabConflict();
        Assert.IsTrue(selected.Success);
        Assert.IsTrue(workspace.PrefabConflicts().Any(
            conflict => conflict.NodeId == workspace.Selection.SelectedId));

        var revert = workspace.RevertAllPrefabConflicts();
        Assert.IsTrue(revert.Success, revert.Message);
        Assert.AreEqual(0, workspace.PrefabConflicts().Count);
        Assert.AreEqual(12d, player.GetProperty("position.x"));
        Assert.AreEqual(12d, second.GetProperty("position.x"));
        Assert.AreEqual(12d, third.GetProperty("position.x"));

        workspace.History.Undo();
        Assert.AreEqual(3, workspace.PrefabConflicts().Count);
        Assert.AreEqual(originalX, player.GetProperty("position.x"));
    }

    [TestMethod]
    public void Apply_pushes_added_and_removed_children_into_the_template()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        var originalChildren = asset.Template.Children.Count;

        workspace.Selection.Select(player.Id);
        Assert.IsTrue(workspace.AddEntity("sprites/child.png").Success);
        var child = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(player.Id, child.Parent!.Id);

        Assert.IsTrue(workspace.ApplyPrefabOverrides(player.Id).Success);
        Assert.AreEqual(originalChildren + 1, asset.Template.Children.Count);
        Assert.IsNotNull(child.PrefabLocalId);
        Assert.IsTrue(asset.Template.Children.Any(
            templateChild => templateChild.PrefabLocalId == child.PrefabLocalId));

        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        var clone = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(originalChildren + 1, clone.Children.Count);

        Assert.IsTrue(workspace.DeleteNode(child.Id).Success);
        Assert.IsTrue(workspace.ApplyPrefabOverrides(player.Id).Success);
        Assert.AreEqual(originalChildren, asset.Template.Children.Count);

        workspace.History.Undo();
        Assert.AreEqual(originalChildren + 1, asset.Template.Children.Count);
    }

    [TestMethod]
    public void Hierarchy_flyout_reports_and_reverts_stale_instances()
    {
        var workspace = CreateWorkspace();
        var shell = new EditorShellViewModel(workspace);
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);
        Assert.IsTrue(workspace.InstantiatePrefab(asset.Id).Success);

        asset.Template.SetProperty("position.x", 4d);
        Assert.IsTrue(workspace.Prefabs.Save(asset));
        shell.Hierarchy.RefreshPrefabs();

        Assert.AreEqual(3, shell.Hierarchy.PrefabConflictCount);
        Assert.IsTrue(shell.Hierarchy.HasPrefabConflicts);
        Assert.AreEqual("3 stale instance(s)", shell.Hierarchy.PrefabConflictSummary);

        shell.Hierarchy.RevertAllPrefabConflicts();

        Assert.AreEqual(0, shell.Hierarchy.PrefabConflictCount);
        Assert.IsFalse(shell.Hierarchy.HasPrefabConflicts);
        Assert.AreEqual("3 stale instance(s) reverted", shell.StatusText);
        shell.Hierarchy.Dispose();
    }

    [TestMethod]
    public void Deleting_the_source_is_reported_as_missing()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        var asset = workspace.Prefabs.Prefabs.Single();
        Assert.IsTrue(File.Exists(asset.FullPath));

        File.Delete(asset.FullPath);
        workspace.AttachPrefabRoot(_prefabRoot);

        Assert.AreEqual(0, workspace.Prefabs.Prefabs.Count);
        Assert.IsFalse(workspace.InstantiatePrefab(asset.Id).Success);
        Assert.IsFalse(workspace.ApplyPrefabOverrides(player.Id).Success);
    }
}
