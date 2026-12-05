using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Threading;
using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Core.Localization;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Regression gates for Inspector projection changes: vector error bubbling,
/// conditional schema fields, multi-selection presentation and native-only
/// component visibility.
/// </summary>
[TestClass]
public sealed class InspectorRuntimeFixTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-inspector-runtime-fix",
            Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { /* best effort */ }
    }

    [TestMethod]
    public void Vector3_row_surfaces_axis_commit_errors()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);

        var position = vm.Components
            .Single(component => component.ComponentType == SceneComponentTypes.Transform)
            .Rows.OfType<Vector3RowViewModel>()
            .First();
        var xRow = vm.Properties.Single(row => row.Key == "position.x");
        var changes = new List<string?>();
        position.PropertyChanged += (_, e) => changes.Add(e.PropertyName);

        // Replace the document so the captured row is stale and the next commit
        // takes the error path without mutating the new scene.
        Assert.IsTrue(workspace.OpenScene(new UiId("scene.arena")).Success);
        Dispatcher.UIThread.RunJobs();
        xRow.NumberValue = 42d;

        Assert.IsTrue(xRow.HasError);
        Assert.IsTrue(position.HasError, "the vector row must aggregate axis errors");
        CollectionAssert.Contains(changes, nameof(Vector3RowViewModel.HasError));
    }

    [TestMethod]
    public void Conditional_light_and_collider_rows_follow_the_choice()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        vm.AddComponent(SceneComponentTypes.Light);
        Dispatcher.UIThread.RunJobs();
        Assert.IsTrue(vm.Components.Any(component =>
            component.ComponentType == SceneComponentTypes.Light));

        var lightType = vm.Properties.Single(row => row.Key == "light.type");
        var lightRadius = vm.Properties.Single(row => row.Key == "light.radius");
        Assert.IsFalse(lightRadius.IsVisible);
        lightType.ChoiceValue = "Point";
        Dispatcher.UIThread.RunJobs();
        Assert.IsTrue(lightRadius.IsVisible);

        Assert.IsTrue(workspace.TryAddComponent(
            new UiId("entity.player"), SceneComponentTypes.Collider).Success);
        Dispatcher.UIThread.RunJobs();
        var shape = vm.Properties.Single(row => row.Key == "collider.shape");
        var halfX = vm.Properties.Single(row => row.Key == "collider.halfX");
        var radius = vm.Properties.Single(row => row.Key == "collider.radius");
        Assert.IsTrue(halfX.IsVisible);
        Assert.IsFalse(radius.IsVisible);
        shape.ChoiceValue = "Circle";
        Dispatcher.UIThread.RunJobs();
        Assert.IsFalse(halfX.IsVisible);
        Assert.IsTrue(radius.IsVisible);
    }

    [TestMethod]
    public void Multi_selection_summary_is_exposed_by_the_panel()
    {
        var workspace = CreateWorkspace();
        using var vm = new EditorShellViewModel(workspace);
        using var view = new InspectorPanelView(vm);
        var panel = view.FindControl<TextBlock>("InspectorMultiSelectionText");

        Assert.IsNotNull(panel);

        workspace.Selection.SetSelection(
            [new UiId("entity.player"), new UiId("entity.enemy")],
            new UiId("entity.player"));
        Dispatcher.UIThread.RunJobs();

        Assert.IsTrue(vm.HasMultipleSelection);
        Assert.AreEqual("Player", panel!.Text);
        var header = view.FindControl<TextBlock>("InspectorHeaderText");
        Assert.IsNotNull(header);
        Assert.AreEqual(
            NovaStrings.Format("inspector.selection.multiple", 2),
            header!.Text);

        var hint = view.FindControl<TextBlock>("InspectorMultiSelectionHint");
        Assert.IsNotNull(hint);
        Assert.AreEqual(NovaStrings.Get("inspector.selection.multiple.hint"), hint!.Text);
    }

    [TestMethod]
    public void Empty_inspector_shows_guidance_until_a_node_is_selected()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Clear();
        using var vm = new EditorShellViewModel(workspace);
        using var view = new InspectorPanelView(vm);
        var empty = view.FindControl<Border>("InspectorEmptyState");

        Assert.IsNotNull(empty);
        Assert.IsTrue(vm.HasNoSelection);

        workspace.Selection.Select(new UiId("entity.player"));
        Dispatcher.UIThread.RunJobs();

        Assert.IsFalse(vm.HasNoSelection);
    }

    [TestMethod]
    public void Native_only_components_are_reported_in_the_inspector()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        using var document = JsonDocument.Parse("{}");
        player.SetNativeComponent("CustomNative", document.RootElement.Clone());
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);
        using var view = new InspectorPanelView(vm);

        Assert.IsTrue(vm.HasNativeOnlyComponents);
        StringAssert.Contains(vm.NativeComponentSummary, "CustomNative");
        var hint = view.FindControl<TextBlock>("InspectorNativeComponentsHint");
        Assert.IsNotNull(hint);
        Assert.AreEqual(NovaStrings.Get("inspector.native-components.hint"), hint!.Text);
    }

    [TestMethod]
    public void Component_expansion_survives_a_selection_rebuild()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        var transform = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Transform);

        transform.IsExpanded = false;
        workspace.Selection.Select(new UiId("entity.enemy"));
        Dispatcher.UIThread.RunJobs();
        workspace.Selection.Select(new UiId("entity.player"));
        Dispatcher.UIThread.RunJobs();

        var restored = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Transform);
        Assert.IsFalse(restored.IsExpanded);
    }

    [TestMethod]
    public void Zero_component_nodes_use_the_schema_fallback_cards()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);

        foreach (var component in player.Components.ToArray())
            player.DetachComponent(component);
        workspace.Document.MarkChanged();
        Dispatcher.UIThread.RunJobs();

        Assert.AreEqual(0, player.Components.Count);
        Assert.AreEqual(
            SceneNodeSchema.DefaultComponentsFor("Entity").Count,
            vm.Components.Count);
        var transform = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Transform);
        Assert.IsFalse(transform.CanRemove);
        Assert.IsFalse(transform.CanReset,
            "schema-preview cards must not expose an action the workspace rejects");
    }

    [TestMethod]
    public void Camera_viewport_and_bounds_validate_the_native_string_contract()
    {
        var workspace = CreateWorkspace();
        var cameraId = new UiId("entity.main-camera");
        var camera = workspace.Document.Find(cameraId)!;
        var viewport = SceneNodeSchema.Find(camera, "camera.viewport")!;
        var bounds = SceneNodeSchema.Find(camera, "camera.bounds")!;

        Assert.IsTrue(workspace.TryEditProperty(cameraId, "camera.viewport",
            "10 20 640 480").Success);
        var badViewport = workspace.TryEditProperty(cameraId, "camera.viewport",
            "10 20 0 480");
        Assert.IsFalse(badViewport.Success);
        Assert.AreEqual(
            NovaStrings.Format("inspector.viewport.invalid", viewport.Label),
            badViewport.Message);

        Assert.IsTrue(workspace.TryEditProperty(cameraId, "camera.bounds", "").Success);
        Assert.IsTrue(workspace.TryEditProperty(cameraId, "camera.bounds", "   ").Success);
        Assert.AreEqual(string.Empty, camera.GetProperty("camera.bounds"));
        Assert.IsTrue(workspace.TryEditProperty(cameraId, "camera.bounds",
            "-1 -1 1 1").Success);
        var badBounds = workspace.TryEditProperty(cameraId, "camera.bounds", "2 2 1 4");
        Assert.IsFalse(badBounds.Success);
        Assert.AreEqual(
            NovaStrings.Format("inspector.bounds.invalid", bounds.Label),
            badBounds.Message);
    }

    [TestMethod]
    public void Light_color_row_exposes_a_swatch_and_rejects_invalid_hex()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.key-light"));
        using var vm = new EditorShellViewModel(workspace);
        var row = vm.Properties.Single(property => property.Key == "light.color");

        Assert.IsTrue(row.IsColor);
        Assert.IsNotNull(row.ColorBrush);
        Assert.IsTrue(row.CommitText("#00FF00"));
        var brush = (SolidColorBrush)row.ColorBrush!;
        Assert.AreEqual(Color.Parse("#00FF00"), brush.Color);

        // Native order is #RRGGBBAA: the preview uses the RGB bytes and ignores
        // the alpha byte, matching SceneProjectionSerializer.ColorRgb.
        Assert.IsTrue(row.CommitText("#112233FF"));
        Assert.AreEqual(
            Color.FromRgb(0x11, 0x22, 0x33),
            ((SolidColorBrush)row.ColorBrush!).Color);

        Assert.IsFalse(row.CommitText("not-a-color"));
        Assert.IsTrue(row.HasError);
        Assert.AreEqual("#112233FF", row.TextValue);
        Assert.AreEqual(
            Color.FromRgb(0x11, 0x22, 0x33),
            ((SolidColorBrush)row.ColorBrush!).Color);
    }

    [TestMethod]
    public void Component_card_reset_and_remove_route_through_the_workspace()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);
        var transform = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Transform);

        var beforeReset = workspace.History.UndoCount;
        transform.Reset();
        Assert.AreEqual(beforeReset + 1, workspace.History.UndoCount);

        vm.AddComponent(SceneComponentTypes.Collider);
        Dispatcher.UIThread.RunJobs();
        var collider = vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.Collider);
        var beforeRemove = workspace.History.UndoCount;
        Assert.IsTrue(collider.RemoveCommand.CanExecute(null));

        collider.RemoveCommand.Execute(null);

        Assert.IsFalse(player.HasComponent(SceneComponentTypes.Collider));
        Assert.AreEqual(beforeRemove + 1, workspace.History.UndoCount);
    }

    [TestMethod]
    public void Add_component_command_publishes_a_shell_request()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        var requested = 0;
        vm.AddComponentRequested += () => requested++;

        Assert.IsTrue(vm.AddComponentCommand.CanExecute(null));
        vm.AddComponentCommand.Execute(null);

        Assert.AreEqual(1, requested);
    }

    [TestMethod]
    public void Prefab_banner_buttons_dispatch_to_the_workspace()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(_root, "layout.json"),
            prefabRoot: Path.Combine(_root, "prefabs"));
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "position.x", 5.5d).Success);
        using var vm = new EditorShellViewModel(workspace);
        using var view = new InspectorPanelView(vm);

        var apply = view.FindControl<Button>("ApplyPrefabButton");
        Assert.IsNotNull(apply);
        apply!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));

        Assert.AreEqual(0, vm.PrefabOverrideCount);
        Assert.IsTrue(workspace.Document.Find(player.Id)!.IsPrefabInstance);

        var unpack = view.FindControl<Button>("UnpackPrefabButton");
        Assert.IsNotNull(unpack);
        unpack!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));

        Assert.IsFalse(workspace.Document.Find(player.Id)!.IsPrefabInstance);
    }

    [TestMethod]
    public void Component_registry_fields_match_the_schema_keys()
    {
        foreach (var component in ComponentRegistry.BuiltIn.Where(c => c.Fields.Count > 0))
        {
            var schemaKeys = SceneNodeSchema.DefinitionsFor(component.TypeId)
                .Select(property => property.Key)
                .ToHashSet(StringComparer.Ordinal);
            foreach (var field in component.Fields)
            {
                Assert.IsTrue(schemaKeys.Contains(field.Key),
                    $"{component.TypeId}.{field.Key} is not in the property schema");
            }
        }
    }

    private EditorWorkspace CreateWorkspace()
        => EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
}
