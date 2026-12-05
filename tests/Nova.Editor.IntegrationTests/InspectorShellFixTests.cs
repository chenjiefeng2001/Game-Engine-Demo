using Avalonia.Threading;
using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Core.Localization;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class InspectorShellFixTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-inspector-shell-fix", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { /* best effort */ }
    }

    [TestMethod]
    public void Transform_inspector_exposes_all_three_rotation_axes()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);

        var transform = vm.Components.Single(component => component.ComponentType == SceneComponentTypes.Transform);
        var vectors = transform.Rows.OfType<Vector3RowViewModel>().ToArray();
        Assert.AreEqual(3, vectors.Length);

        var rotation = vectors.Single(vector =>
            vector.Label == NovaStrings.Get("inspector.transform.rotation"));
        rotation.X = 15d;
        rotation.Y = -8d;
        rotation.Z = 30d;

        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.AreEqual(15d, player.GetProperty("rotation.x"));
        Assert.AreEqual(-8d, player.GetProperty("rotation.y"));
        Assert.AreEqual(30d, player.GetProperty("rotation.z"));
    }

    [TestMethod]
    public void Add_component_is_disabled_without_a_valid_entity_selection()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Clear();
        using var vm = new EditorShellViewModel(workspace);

        Assert.IsFalse(vm.CanAddComponent);
        Assert.AreEqual(NovaStrings.Get("inspector.no-selection"), vm.ComponentEditingReason);

        workspace.Selection.Select(workspace.Document.Root.Id);
        Dispatcher.UIThread.RunJobs();

        Assert.IsFalse(vm.CanAddComponent);
        Assert.AreEqual(NovaStrings.Get("inspector.add-component.root"), vm.ComponentEditingReason);
    }

    [TestMethod]
    public void Selection_summary_tracks_the_full_workspace_selection()
    {
        var workspace = CreateWorkspace();
        using var vm = new EditorShellViewModel(workspace);
        var player = new UiId("entity.player");
        var enemy = new UiId("entity.enemy");

        workspace.Selection.SetSelection([player, enemy], player);
        Dispatcher.UIThread.RunJobs();

        Assert.AreEqual(2, vm.SelectedCount);
        Assert.IsTrue(vm.HasMultipleSelection);
        Assert.AreEqual(NovaStrings.Format("inspector.selection.multiple", 2), vm.SelectionSummary);
    }

    [TestMethod]
    public void Direct_component_topology_change_rebuilds_the_inspector()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        var before = vm.Components.Count;

        var player = workspace.Document.Find(new UiId("entity.player"))!;
        player.AttachComponent(SceneComponentTypes.Collider);
        SceneNodeSchema.ApplyDefaults(player, SceneComponentTypes.Collider);
        workspace.Document.MarkChanged();
        Dispatcher.UIThread.RunJobs();

        Assert.IsTrue(vm.Components.Count > before);
        Assert.IsTrue(vm.Components.Any(component =>
            component.ComponentType == SceneComponentTypes.Collider));
    }

    [TestMethod]
    public void Inspector_lock_reason_is_published_for_shutdown_authoring_lock()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        Assert.IsFalse(vm.HasInspectorLock);

        workspace.BeginShutdownAuthoring();

        Assert.IsFalse(vm.CanEditScene);
        Assert.IsTrue(vm.HasInspectorLock);
        StringAssert.Contains(vm.InspectorLockReason, NovaStrings.Get("transport.edit-lock.shutdown"));
    }

    [TestMethod]
    public void A_row_from_a_previous_session_refuses_a_deferred_commit()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        var staleRow = vm.Properties.Single(row => row.Key == "position.x");
        var oldNode = workspace.Document.Find(new UiId("entity.player"))!;

        Assert.IsTrue(workspace.OpenScene(new UiId("scene.arena")).Success);
        Dispatcher.UIThread.RunJobs();

        Assert.IsFalse(staleRow.CanCommitToCurrentWorkspace);
        var historyBefore = workspace.History.UndoCount;
        staleRow.NumberValue = 42d;

        Assert.IsTrue(staleRow.HasError);
        StringAssert.Contains(staleRow.Error!, "selection changed");
        Assert.AreEqual(historyBefore, workspace.History.UndoCount);
        Assert.AreEqual(2.5d, oldNode.GetProperty("position.x"));
    }

    [TestMethod]
    public void Closed_workspace_reports_no_project_in_inspector_title()
    {
        var workspace = CreateWorkspace();
        using var vm = new EditorShellViewModel(workspace);

        Assert.IsTrue(workspace.CloseProject(saveLayout: false).Success);
        Dispatcher.UIThread.RunJobs();

        Assert.AreEqual(NovaStrings.Get("inspector.no-project"), vm.InspectorTitle);
        Assert.AreEqual(string.Empty, vm.InspectorSubtitle);
    }

    private EditorWorkspace CreateWorkspace()
        => EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
}
