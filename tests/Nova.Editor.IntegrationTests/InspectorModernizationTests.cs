using Avalonia.Threading;
using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Core.Docking;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Regression gates for the modern Inspector: specialized row kinds, real
/// rename/lock/search behavior, grouped vectors, targeted asset assignment and
/// single-transaction component paste.
/// </summary>
[TestClass]
public sealed class InspectorModernizationTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-inspector-modern",
            Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { /* best effort */ }
    }

    [TestMethod]
    public void Schema_rows_map_to_specialized_editor_kinds()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);

        Assert.IsTrue(vm.Properties.Single(row => row.Key == "sprite.asset").IsAsset);
        Assert.IsTrue(vm.Properties.Single(row => row.Key == "sprite.layer").IsChoiceAndNotCustom);

        vm.AddComponent(SceneComponentTypes.Light);
        vm.AddComponent(SceneComponentTypes.Camera);
        vm.AddComponent(SceneComponentTypes.Collider);
        vm.AddComponent(SceneComponentTypes.RigidBody);
        Dispatcher.UIThread.RunJobs();

        Assert.IsTrue(vm.Properties.Single(row => row.Key == "light.intensity").IsSlider);
        Assert.IsTrue(vm.Properties.Single(row => row.Key == "light.color").IsColor);
        Assert.IsTrue(vm.Properties.Single(row => row.Key == "camera.zoom").IsSlider);
        Assert.IsTrue(vm.Properties.Single(row => row.Key == "camera.viewport").IsRect);
        Assert.IsFalse(vm.Properties.Single(row => row.Key == "camera.bounds").IsVisible);
        Assert.IsTrue(vm.Properties.Single(row => row.Key == "collider.category").IsBitMask);
        Assert.IsTrue(vm.Properties.Single(row => row.Key == "collider.mask").IsBitMask);
        Assert.IsTrue(vm.Properties.Single(row => row.Key == "rigidbody.linearDamping").IsSlider);
        Assert.IsTrue(vm.Properties.Single(row => row.Key == "rigidbody.angularDamping").IsSlider);
    }

    [TestMethod]
    public void Collider_half_extents_are_one_vector2_row()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);
        vm.AddComponent(SceneComponentTypes.Collider);
        Dispatcher.UIThread.RunJobs();

        var collider = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Collider);
        Assert.AreEqual(1, collider.Rows.OfType<Vector2RowViewModel>().Count());
        Assert.IsFalse(collider.Rows.OfType<PropertyRowViewModel>()
            .Any(row => row.Key is "collider.halfX" or "collider.halfY"));
    }

    [TestMethod]
    public void Camera_bounds_stays_in_the_schema_but_not_in_the_editor()
    {
        var workspace = CreateWorkspace();
        var camera = workspace.Document.Find(new UiId("entity.main-camera"))!;
        workspace.Selection.Select(camera.Id);
        using var vm = new EditorShellViewModel(workspace);

        Assert.IsNotNull(SceneNodeSchema.Find(camera, "camera.bounds"));
        var row = vm.Properties.Single(property => property.Key == "camera.bounds");
        Assert.IsFalse(row.IsVisible);
    }

    [TestMethod]
    public void Entity_rename_is_undoable_and_follows_the_authoring_lock()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);
        var edits = workspace.History.UndoCount;

        Assert.IsTrue(vm.RenameSelected("Hero"));
        Assert.AreEqual("Hero", player.Name);
        Assert.AreEqual(edits + 1, workspace.History.UndoCount);

        workspace.History.Undo();
        Assert.AreEqual("Player", player.Name);

        workspace.BeginShutdownAuthoring();
        Assert.IsFalse(vm.CanRenameSelection);
        Assert.IsFalse(vm.RenameSelected("Locked"));
        Assert.AreEqual("Player", player.Name);
    }

    [TestMethod]
    public void Selection_lock_pins_the_inspector_to_the_primary_entity()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);

        vm.IsSelectionLocked = true;
        workspace.Selection.Select(new UiId("entity.enemy"));
        Dispatcher.UIThread.RunJobs();

        Assert.AreEqual("Player", vm.InspectorTitle);
        Assert.AreEqual("Player", vm.SelectedNode!.Name);

        vm.IsSelectionLocked = false;
        Dispatcher.UIThread.RunJobs();
        Assert.AreEqual("Enemy", vm.InspectorTitle);
    }

    [TestMethod]
    public void Property_search_hides_non_matching_cards_and_rows()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);
        vm.AddComponent(SceneComponentTypes.Light);
        Dispatcher.UIThread.RunJobs();

        vm.InspectorSearchText = "intensity";
        var light = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Light);
        var transform = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Transform);
        Assert.IsTrue(light.IsVisible);
        Assert.IsTrue(light.Rows.OfType<PropertyRowViewModel>()
            .Single(row => row.Key == "light.intensity").IsVisible);
        Assert.IsFalse(transform.IsVisible);

        vm.InspectorSearchText = string.Empty;
        Assert.IsTrue(transform.IsVisible);
    }

    [TestMethod]
    public void Component_copy_and_paste_are_one_composite_undo()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);
        vm.AddComponent(SceneComponentTypes.Light);
        Dispatcher.UIThread.RunJobs();

        var light = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Light);
        light.CopyCommand.Execute(null);
        var intensity = light.Rows.OfType<PropertyRowViewModel>()
            .Single(row => row.Key == "light.intensity");
        intensity.NumberValue = 5d;
        Assert.AreEqual(5d, player.GetProperty("light.intensity"));

        var beforePaste = workspace.History.UndoCount;
        light.PasteCommand.Execute(null);

        Assert.AreEqual(1d, player.GetProperty("light.intensity"));
        Assert.AreEqual(beforePaste + 1, workspace.History.UndoCount);
    }

    [TestMethod]
    public void Component_popup_snapshot_closes_on_selection_lock_or_target_change()
    {
        var state = new InspectorPopupState();
        state.OpenComponent("entity.player", SceneComponentTypes.Transform);

        Assert.IsTrue(state.IsComponentOpen);
        Assert.IsFalse(state.ShouldCloseComponent(
            "entity.player", hasInspectorLock: false, canEditScene: true, targetStillExists: true));

        Assert.IsTrue(state.ShouldCloseComponent(
            "entity.enemy", hasInspectorLock: false, canEditScene: true, targetStillExists: true),
            "a selection change must invalidate the snapshot");
        Assert.IsTrue(state.ShouldCloseComponent(
            "entity.player", hasInspectorLock: true, canEditScene: true, targetStillExists: true),
            "an authoring lock must invalidate the snapshot");
        Assert.IsTrue(state.ShouldCloseComponent(
            "entity.player", hasInspectorLock: false, canEditScene: false, targetStillExists: true),
            "a read-only scene must invalidate the snapshot");
        Assert.IsTrue(state.ShouldCloseComponent(
            "entity.player", hasInspectorLock: false, canEditScene: true, targetStillExists: false),
            "removing the component must invalidate the snapshot");
    }

    [TestMethod]
    public void Opening_add_component_closes_the_component_menu_and_vice_versa()
    {
        var state = new InspectorPopupState();

        state.OpenComponent("entity.player", SceneComponentTypes.Light);
        state.OpenAddComponent("entity.player");

        Assert.IsFalse(state.IsComponentOpen);
        Assert.IsTrue(state.IsAddComponentOpen);
        Assert.AreEqual("entity.player", state.AddComponentEntityId);

        state.OpenComponent("entity.player", SceneComponentTypes.Light);

        Assert.IsTrue(state.IsComponentOpen);
        Assert.IsFalse(state.IsAddComponentOpen);
        Assert.IsNull(state.AddComponentEntityId);
    }

    [TestMethod]
    public void Add_component_popup_is_scoped_to_the_entity_that_opened_it()
    {
        var state = new InspectorPopupState();
        state.OpenAddComponent("entity.player");

        Assert.IsFalse(state.ShouldCloseAddComponent(
            "entity.player", hasInspectorLock: false, canEditScene: true));
        Assert.IsTrue(state.ShouldCloseAddComponent(
            "entity.enemy", hasInspectorLock: false, canEditScene: true));
        Assert.IsTrue(state.ShouldCloseAddComponent(
            "entity.player", hasInspectorLock: true, canEditScene: true));

        state.CloseAddComponent();

        Assert.IsFalse(state.IsAddComponentOpen);
        Assert.IsNull(state.AddComponentEntityId);
    }

    [TestMethod]
    public void Add_component_search_filters_the_registry_projection()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);

        vm.AddComponentSearchText = "mesh";

        Assert.IsTrue(vm.AddableComponents.Count > 0);
        Assert.IsTrue(vm.AddableComponents.All(entry =>
            entry.DisplayName.Contains("Mesh", StringComparison.OrdinalIgnoreCase)
            || entry.Category.Contains("Mesh", StringComparison.OrdinalIgnoreCase)));
    }

    [TestMethod]
    public void Add_component_button_stays_enabled_when_the_filter_has_no_matches()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);

        Assert.IsTrue(vm.CanAddComponent);
        vm.AddComponentSearchText = "no-such-component";

        Assert.IsFalse(vm.HasAddableComponents);
        Assert.IsTrue(vm.CanAddComponent);
    }

    [TestMethod]
    public void Component_paste_only_enables_the_matching_component_type()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        vm.AddComponent(SceneComponentTypes.Light);
        Dispatcher.UIThread.RunJobs();

        var light = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Light);
        var transform = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Transform);

        light.CopyCommand.Execute(null);

        Assert.IsTrue(light.PasteCommand.CanExecute(null));
        Assert.IsFalse(transform.PasteCommand.CanExecute(null));
        Assert.IsFalse(vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Sprite).PasteCommand.CanExecute(null));
    }

    [TestMethod]
    public void Transform_component_cannot_be_removed()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);

        var transform = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Transform);

        Assert.IsFalse(transform.CanRemove);
        Assert.IsFalse(transform.RemoveCommand.CanExecute(null));
    }

    [TestMethod]
    public void Tag_choice_is_a_real_undoable_property()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);

        Assert.IsTrue(vm.HasTag);
        Assert.IsNotNull(vm.TagRow);
        vm.TagRow!.ChoiceValue = "Player";

        Assert.AreEqual("Player", player.GetProperty("entity.tag"));
        workspace.History.Undo();
        Assert.AreEqual("Untagged", player.GetProperty("entity.tag"));
    }

    [TestMethod]
    public void Explicit_asset_assignment_targets_the_requested_property()
    {
        var assetRoot = Path.Combine(_root, "assets");
        Directory.CreateDirectory(Path.Combine(assetRoot, "sprites"));
        File.WriteAllText(Path.Combine(assetRoot, "sprites", "player.png"), "x");
        var workspace = CreateWorkspace();
        workspace.AssetRootPath = assetRoot;
        var player = workspace.Document.Find(new UiId("entity.player"))!;

        var result = workspace.AssignAssetToProperty(
            player.Id, "sprite.asset", "sprites/player.png");

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual("sprites/player.png", player.GetProperty("sprite.asset"));
        Assert.IsFalse(workspace.AssignAssetToProperty(
            player.Id, "sprite.asset", "../outside.png").Success);
        Assert.AreEqual("sprites/player.png", player.GetProperty("sprite.asset"));
    }

    [TestMethod]
    public void Slider_and_bitmask_values_use_the_shared_history()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);
        vm.AddComponent(SceneComponentTypes.Light);
        vm.AddComponent(SceneComponentTypes.Collider);
        Dispatcher.UIThread.RunJobs();

        var intensity = vm.Properties.Single(row => row.Key == "light.intensity");
        var before = workspace.History.UndoCount;
        intensity.NumberValue = 3d;
        Assert.AreEqual(before + 1, workspace.History.UndoCount);
        workspace.History.Undo();
        Assert.AreEqual(1d, player.GetProperty("light.intensity"));

        var mask = vm.Properties.Single(row => row.Key == "collider.mask");
        var beforeMask = workspace.History.UndoCount;
        mask.IntegerValue = 3;
        Assert.AreEqual(3d, player.GetProperty("collider.mask"));
        Assert.AreEqual(beforeMask + 1, workspace.History.UndoCount);
        workspace.History.Undo();
        Assert.AreEqual(65535d, player.GetProperty("collider.mask"));
    }

    [TestMethod]
    public void Authoring_lock_rejects_targeted_asset_and_component_paste_writes()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        workspace.BeginShutdownAuthoring();
        using var vm = new EditorShellViewModel(workspace);

        Assert.IsFalse(vm.CanEditScene);
        Assert.IsFalse(workspace.AssignAssetToProperty(
            player.Id, "sprite.asset", "sprites/player.png").Success);
        Assert.IsFalse(workspace.ApplyComponentValues(
            player.Id,
            SceneComponentTypes.Sprite,
            new Dictionary<string, object?> { ["sprite.asset"] = "sprites/player.png" }).Success);
    }

    [TestMethod]
    public void Default_layout_keeps_assets_beside_console_not_with_inspector()
    {
        var groups = DockTree.CreateDefault()
            .EnumerateNodes()
            .OfType<DockTabGroupNode>()
            .ToArray();

        var assets = groups.Single(group => group.Panels.Contains(DockPanelIds.Assets));
        Assert.IsTrue(assets.Panels.Contains(DockPanelIds.Console));
        var inspector = groups.Single(group => group.Panels.Contains(DockPanelIds.Inspector));
        Assert.IsFalse(inspector.Panels.Contains(DockPanelIds.Assets));
    }

    private EditorWorkspace CreateWorkspace()
        => EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
}
