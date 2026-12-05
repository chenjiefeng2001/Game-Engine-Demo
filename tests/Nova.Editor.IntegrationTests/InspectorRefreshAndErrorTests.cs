using System.Globalization;
using System.Text;
using System.Text.Json;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Threading;
using Nova.Editor.Services;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class InspectorRefreshAndErrorTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-inspector-refresh", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { /* best effort */ }
    }

    [TestMethod]
    public void External_property_edit_refreshes_the_existing_inspector_row()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        var row = vm.Properties.Single(property => property.Key == "position.x");
        var componentCount = vm.Components.Count;

        var result = workspace.TryEditProperty(new UiId("entity.player"), "position.x", 8.25d);

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreSame(row, vm.Properties.Single(property => property.Key == "position.x"));
        Assert.AreEqual(8.25d, row.NumberValue);
        Assert.AreEqual(componentCount, vm.Components.Count);
    }

    [TestMethod]
    public void Composite_command_and_undo_refresh_every_changed_row()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);
        var composite = new CompositeCommand("Move player", workspace.Document.ContextId,
        [
            new EditPropertyCommand(workspace.Document, player, "position.x", 4.5d),
            new EditPropertyCommand(workspace.Document, player, "position.y", -3.25d),
        ]);

        workspace.History.Execute(composite);

        Assert.AreEqual(4.5d, vm.Properties.Single(row => row.Key == "position.x").NumberValue);
        Assert.AreEqual(-3.25d, vm.Properties.Single(row => row.Key == "position.y").NumberValue);
        Assert.AreEqual(1, workspace.History.UndoCount);

        workspace.History.Undo();

        Assert.AreEqual(2.5d, vm.Properties.Single(row => row.Key == "position.x").NumberValue);
        Assert.AreEqual(0d, vm.Properties.Single(row => row.Key == "position.y").NumberValue);
    }

    [TestMethod]
    public void MoveAsset_refreshes_the_selected_asset_row_on_execute_undo_and_redo()
    {
        WriteFile("sprites/player.png");
        var catalog = new AssetCatalog(_root);
        catalog.Rebuild();
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        var row = vm.Properties.Single(property => property.Key == "sprite.asset");

        var moved = workspace.MoveAsset(catalog, "sprites/player.png", "moved/player.png");

        Assert.IsTrue(moved.Success, moved.Message);
        Assert.AreEqual("moved/player.png", row.TextValue);

        workspace.History.Undo();
        Assert.AreEqual("sprites/player.png", row.TextValue);

        workspace.History.Redo();
        Assert.AreEqual("moved/player.png", row.TextValue);
    }

    [TestMethod]
    public void Rename_and_undo_renew_the_header_snapshot()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        var titles = new List<string?>();
        vm.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName == nameof(vm.InspectorTitle))
                titles.Add(vm.InspectorTitle);
        };

        var renamed = workspace.RenameNode(new UiId("entity.player"), "Hero");

        Assert.IsTrue(renamed.Success, renamed.Message);
        Assert.AreEqual("Hero", vm.SelectedNode!.Name);
        Assert.AreEqual("Hero", vm.InspectorTitle);
        CollectionAssert.Contains(titles, "Hero");

        workspace.History.Undo();

        Assert.AreEqual("Player", vm.SelectedNode!.Name);
        Assert.AreEqual("Player", vm.InspectorTitle);
        CollectionAssert.Contains(titles, "Player");
    }

    [TestMethod]
    public void Prefab_count_and_summary_are_notified_on_refresh_and_apply()
    {
        var prefabRoot = Path.Combine(_root, "prefabs");
        var workspace = CreateWorkspace(prefabRoot);
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        Assert.IsTrue(workspace.CreatePrefab(player.Id, "Player").Success);
        using var vm = new EditorShellViewModel(workspace);
        var changes = new List<string?>();
        vm.PropertyChanged += (_, e) => changes.Add(e.PropertyName);

        Assert.IsTrue(workspace.TryEditProperty(player.Id, "position.x", 5.5d).Success);

        Assert.AreEqual(1, vm.PrefabOverrideCount);
        Assert.AreEqual(NovaStrings.Format("prefab.overrides", 1), vm.PrefabOverrideSummary);
        CollectionAssert.Contains(changes, nameof(vm.PrefabOverrideCount));
        CollectionAssert.Contains(changes, nameof(vm.PrefabOverrideSummary));

        changes.Clear();
        vm.RefreshInspectorValues();
        CollectionAssert.Contains(changes, nameof(vm.PrefabOverrideCount));
        CollectionAssert.Contains(changes, nameof(vm.PrefabOverrideSummary));

        Assert.IsTrue(workspace.ApplyPrefabOverrides(player.Id).Success);
        Assert.AreEqual(0, vm.PrefabOverrideCount);
        Assert.AreEqual(NovaStrings.Format("prefab.overrides", 0), vm.PrefabOverrideSummary);
    }

    [TestMethod]
    public void No_selection_clears_all_inspector_state_and_notifies_derived_properties()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        Assert.IsTrue(vm.Properties.Count > 0);
        Assert.IsTrue(vm.Components.Count > 0);
        Assert.IsTrue(vm.AddableComponents.Count > 0);
        var changes = new List<string?>();
        vm.PropertyChanged += (_, e) => changes.Add(e.PropertyName);

        workspace.Selection.Clear();

        Assert.IsNull(vm.SelectedNode);
        Assert.AreEqual(0, vm.Properties.Count);
        Assert.AreEqual(0, vm.Components.Count);
        Assert.AreEqual(0, vm.AddableComponents.Count);
        Assert.IsNull(vm.ActiveRow);
        Assert.IsNull(vm.LayerRow);
        Assert.IsFalse(vm.HasEntityHeader);
        Assert.IsFalse(vm.HasLayer);
        Assert.IsFalse(vm.HasAddableComponents);
        Assert.IsFalse(vm.IsPrefabInstance);
        Assert.AreEqual(string.Empty, vm.PrefabLabel);
        Assert.AreEqual(0, vm.PrefabOverrideCount);
        Assert.IsFalse(vm.HasPrefabConflict);
        CollectionAssert.Contains(changes, nameof(vm.SelectedNode));
        CollectionAssert.Contains(changes, nameof(vm.ActiveRow));
        CollectionAssert.Contains(changes, nameof(vm.LayerRow));
        CollectionAssert.Contains(changes, nameof(vm.HasEntityHeader));
        CollectionAssert.Contains(changes, nameof(vm.HasLayer));
        CollectionAssert.Contains(changes, nameof(vm.HasAddableComponents));
        CollectionAssert.Contains(changes, nameof(vm.IsPrefabInstance));
        CollectionAssert.Contains(changes, nameof(vm.PrefabLabel));
        CollectionAssert.Contains(changes, nameof(vm.PrefabOverrideCount));
        CollectionAssert.Contains(changes, nameof(vm.PrefabOverrideSummary));
        CollectionAssert.Contains(changes, nameof(vm.HasPrefabConflict));
        CollectionAssert.Contains(changes, nameof(vm.PrefabConflictText));
    }

    [TestMethod]
    public void External_delete_uses_topology_event_without_dirtying_the_document()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        using var vm = new EditorShellViewModel(workspace);
        var revision = workspace.Document.Revision;
        var dirty = workspace.HasUnsavedScene;
        Assert.IsTrue(vm.Components.Count > 0);
        Assert.IsTrue(vm.AddableComponents.Count > 0);

        workspace.Document.RemoveNode(player);
        Dispatcher.UIThread.RunJobs();

        Assert.IsNull(workspace.Selection.SelectedId);
        Assert.IsNull(vm.SelectedNode);
        Assert.AreEqual(0, vm.Properties.Count);
        Assert.AreEqual(0, vm.Components.Count);
        Assert.AreEqual(0, vm.AddableComponents.Count);
        Assert.IsFalse(vm.HasEntityHeader);
        Assert.IsFalse(vm.HasLayer);
        Assert.IsFalse(vm.HasAddableComponents);
        Assert.IsFalse(vm.IsPrefabInstance);
        Assert.AreEqual(revision, workspace.Document.Revision);
        Assert.AreEqual(dirty, workspace.HasUnsavedScene);
    }

    [TestMethod]
    public void Close_clears_all_inspector_collections_and_selected_node_reference()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        Assert.IsTrue(vm.Properties.Count > 0);
        Assert.IsTrue(vm.Components.Count > 0);
        Assert.IsTrue(vm.AddableComponents.Count > 0);

        Assert.IsTrue(workspace.CloseProject(saveLayout: false).Success);

        Assert.IsNull(vm.SelectedNode);
        Assert.AreEqual(0, vm.Properties.Count);
        Assert.AreEqual(0, vm.Components.Count);
        Assert.AreEqual(0, vm.AddableComponents.Count);
        Assert.IsNull(vm.ActiveRow);
        Assert.IsNull(vm.LayerRow);
        Assert.IsFalse(vm.HasEntityHeader);
        Assert.IsFalse(vm.HasLayer);
        Assert.IsFalse(vm.HasAddableComponents);
        Assert.IsFalse(vm.IsPrefabInstance);
        Assert.AreEqual(0, vm.PrefabOverrideCount);
        Assert.IsFalse(vm.HasPrefabConflict);
    }

    [TestMethod]
    public void Session_switch_replaces_document_subscriptions_and_ignores_the_old_document()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        var oldDocument = workspace.Document;
        Assert.IsTrue(workspace.OpenScene(new UiId("scene.arena")).Success);
        var row = vm.Properties.Single(property => property.Key == "sprite.asset");
        row.TextValue = "sprites/draft.png";

        oldDocument.MarkChanged();
        oldDocument.RemoveNode(oldDocument.Find(new UiId("entity.player"))!);
        Dispatcher.UIThread.RunJobs();

        Assert.AreSame(row, vm.Properties.Single(property => property.Key == "sprite.asset"));
        Assert.AreEqual("sprites/draft.png", row.TextValue);

        var selected = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.IsTrue(workspace.TryEditProperty(selected.Id, "position.x", 6.75d).Success);
        Assert.AreEqual(6.75d, vm.Properties.Single(property => property.Key == "position.x").NumberValue);
    }

    [TestMethod]
    public void Queued_topology_refresh_from_an_old_session_cannot_hide_a_new_delete()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        workspace.Document.RemoveNode(workspace.Document.Find(new UiId("entity.player"))!);

        Assert.IsTrue(workspace.OpenScene(new UiId("scene.arena")).Success);
        var selected = workspace.Document.Find(workspace.Selection.SelectedId!.Value)!;
        workspace.Document.RemoveNode(selected);
        Dispatcher.UIThread.RunJobs();

        Assert.IsNull(vm.SelectedNode);
        Assert.IsNull(workspace.Selection.SelectedId);
        Assert.AreEqual(0, vm.Properties.Count);
        Assert.AreEqual(0, vm.Components.Count);
        Assert.AreEqual(0, vm.AddableComponents.Count);
    }

    [TestMethod]
    public void Background_document_change_refreshes_inspector_after_dispatcher_jobs()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        var row = vm.Properties.Single(property => property.Key == "position.x");

        var result = Task.Run(() => workspace.TryEditProperty(
            new UiId("entity.player"), "position.x", 7.5d)).GetAwaiter().GetResult();

        Assert.IsTrue(result.Success, result.Message);
        Dispatcher.UIThread.RunJobs();
        Assert.AreEqual(7.5d, row.NumberValue);
    }

    [TestMethod]
    public void Active_self_header_is_localized_and_follows_the_scene_edit_lock()
    {
        var workspace = CreateWorkspace();
        var source = new TestViewportSource(_root);
        workspace.ViewportFrameSource = source;
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        using var inspector = new InspectorPanelView(vm);
        var toggle = Require<CheckBox>(inspector.FindControl<CheckBox>("InspectorActiveToggle"));
        var player = workspace.Document.Find(new UiId("entity.player"))!;

        Assert.AreEqual("entity.activeSelf", vm.ActiveRow!.Key);
        Assert.AreEqual("nova.inspector.active-self", AutomationProperties.GetAutomationId(toggle));
        Assert.AreEqual(NovaStrings.Get("inspector.entity.active-self"),
            AutomationProperties.GetName(toggle));
        Assert.AreEqual(NovaStrings.Get("inspector.entity.active-self.tip"), ToolTip.GetTip(toggle));
        Assert.IsTrue(toggle.IsEnabled);
        Assert.AreEqual(true, toggle.IsChecked);

        vm.ActiveRow.BoolValue = false;
        Assert.IsFalse(player.ActiveSelf);
        Assert.AreEqual(false, toggle.IsChecked);

        source.RejectPlay = true;
        vm.PlayCommand.Execute(null);
        Assert.IsTrue(vm.HasError);
        Assert.AreEqual("transport.play", workspace.LastErrorCode);

        source.RejectPlay = false;
        vm.PlayCommand.Execute(null);
        Assert.IsFalse(vm.HasError, "a successful Play clears a transport.play error");
        Assert.IsFalse(vm.CanEditScene);
        Assert.IsFalse(toggle.IsEnabled);

        vm.StopCommand.Execute(null);
        Assert.IsTrue(vm.CanEditScene);
        Assert.IsTrue(toggle.IsEnabled);

        workspace.ReportError("project.load", "startup failure");
        vm.PlayCommand.Execute(null);
        Assert.IsTrue(vm.HasError, "Play must not clear an unrelated project.load error");
        Assert.AreEqual("startup failure", vm.ErrorMessage);
        vm.StopCommand.Execute(null);
        Assert.IsTrue(vm.DismissErrorCommand.CanExecute(null));
        vm.DismissErrorCommand.Execute(null);

        workspace.ReportError("scene.projection", "projection failure");
        vm.PlayCommand.Execute(null);
        Assert.IsFalse(vm.HasError, "successful projection synchronization resolves scene.projection");
        vm.StopCommand.Execute(null);
        workspace.ViewportFrameSource = null;
    }

    [TestMethod]
    public void Error_banner_seeds_startup_errors_and_exposes_accessible_dismiss()
    {
        var workspace = CreateWorkspace();
        workspace.ReportError("project.load", "Project load failed: invalid scene");
        using var vm = new EditorShellViewModel(workspace);
        using var shell = new EditorShellView(vm);
        var banner = Require<Border>(shell.FindControl<Border>("ShellErrorBanner"));
        var text = Require<TextBlock>(shell.FindControl<TextBlock>("ShellErrorText"));
        var dismiss = Require<Button>(shell.FindControl<Button>("DismissErrorButton"));

        Assert.IsTrue(vm.HasError);
        Assert.AreEqual("Project load failed: invalid scene", vm.ErrorMessage);
        Assert.IsTrue(banner.IsVisible);
        Assert.AreEqual(NovaStrings.Format("editor.error.detail", vm.ErrorMessage), text.Text);
        Assert.AreEqual("nova.editor.error.banner", AutomationProperties.GetAutomationId(banner));
        Assert.AreEqual("nova.editor.error.text", AutomationProperties.GetAutomationId(text));
        Assert.AreEqual(AutomationLiveSetting.Polite, AutomationProperties.GetLiveSetting(text));
        Assert.AreEqual(NovaStrings.Format("editor.error.detail", vm.ErrorMessage),
            AutomationProperties.GetName(text));
        Assert.AreEqual("nova.editor.error.dismiss", AutomationProperties.GetAutomationId(dismiss));
        Assert.AreEqual(NovaStrings.Get("editor.error.dismiss"), AutomationProperties.GetName(dismiss));
        Assert.IsTrue(dismiss.IsEnabled);
        Assert.IsTrue(dismiss.IsTabStop);

        workspace.ReportError("editor.command", "Second failure");
        Assert.AreEqual(NovaStrings.Format("editor.error.detail", "Second failure"), text.Text);
        Assert.AreEqual(NovaStrings.Format("editor.error.detail", "Second failure"),
            AutomationProperties.GetName(text));

        Assert.IsTrue(dismiss.Command!.CanExecute(null));
        dismiss.Command.Execute(null);

        Assert.IsNull(workspace.LastError);
        Assert.IsFalse(vm.HasError);
        Assert.AreEqual(string.Empty, vm.ErrorMessage);
        Assert.IsFalse(banner.IsVisible);
    }

    [TestMethod]
    public void Successful_command_and_property_edit_clear_errors_but_failed_save_reports_one()
    {
        var workspace = CreateWorkspace();
        using var vm = new EditorShellViewModel(workspace);

        workspace.ReportError("editor.command", "validation error");
        vm.ToggleThemeCommand.Execute(null);
        Assert.IsFalse(vm.HasError);

        workspace.ReportError("editor.command", "validation error");
        Assert.IsTrue(workspace.TryEditProperty(new UiId("entity.player"), "position.x", 4d).Success);
        Assert.IsFalse(vm.HasError);

        workspace.ReportError("project.load", "startup failure");
        vm.ToggleThemeCommand.Execute(null);
        Assert.IsTrue(vm.HasError, "ordinary success must preserve project.load errors");

        workspace.ReportError("scene.save", "old save error");
        var save = vm.SaveSceneAsync().GetAwaiter().GetResult();
        Assert.IsFalse(save.Success);
        Assert.IsTrue(vm.HasError);
        StringAssert.Contains(vm.ErrorMessage, "save rejected");
        StringAssert.Contains(vm.StatusText, "Scene save failed");
    }

    [TestMethod]
    public async Task Successful_scene_open_preserves_an_unrelated_project_load_error()
    {
        var workspace = CreateWorkspace();
        workspace.ReportError("project.load", "startup failure");
        using var vm = new EditorShellViewModel(workspace);

        Assert.IsTrue(await vm.OpenSceneAsync(new UiId("scene.arena")));

        Assert.AreEqual("project.load", workspace.LastErrorCode);
        Assert.AreEqual("startup failure", vm.ErrorMessage);
        Assert.IsTrue(vm.HasError);
    }

    [TestMethod]
    public async Task Lifecycle_failures_use_the_unified_banner_and_success_clears_them()
    {
        var workspace = CreateWorkspace();
        using var vm = new EditorShellViewModel(
            workspace, static () => Task.FromResult(UnsavedSceneDecision.Discard));

        var missing = await vm.OpenSceneAsync(new UiId("scene.missing"));
        Assert.IsFalse(missing);
        Assert.AreEqual("scene.lifecycle", workspace.LastErrorCode);
        Assert.IsTrue(vm.HasError);
        StringAssert.Contains(vm.ErrorMessage, "scene.missing");

        Assert.IsTrue(await vm.OpenSceneAsync(new UiId("scene.arena")));
        Assert.IsFalse(vm.HasError, "a successful scene open resolves scene.lifecycle");

        var source = new TestViewportSource(_root);
        workspace.ViewportFrameSource = source;
        source.Play();
        Assert.IsTrue(workspace.IsRuntimeActive);
        var blockedClose = await vm.CloseProjectAsync();
        Assert.IsFalse(blockedClose);
        Assert.AreEqual("scene.lifecycle", workspace.LastErrorCode,
            $"status={vm.StatusText}; error={vm.ErrorMessage}; open={workspace.IsOpen}");
        Assert.IsTrue(vm.HasError);
        StringAssert.Contains(vm.ErrorMessage, "Runtime is active");

        source.StopTransport();
        Assert.IsTrue(await vm.CloseProjectAsync());
        Assert.IsFalse(vm.HasError, "a successful close resolves scene.lifecycle");
        workspace.ViewportFrameSource = null;
    }

    [TestMethod]
    public async Task Successful_scene_save_clears_the_error_banner_state()
    {
        var workspace = CreateWorkspace();
        var store = new ManagedSceneStore(_root, "assets/gp01/Main.scene");
        workspace.AttachSceneStore(store);
        workspace.RestoreSceneState(null);
        var source = new TestViewportSource(_root);
        workspace.ViewportFrameSource = source;
        using var vm = new EditorShellViewModel(workspace);
        workspace.ReportError("scene.save", "old save error");

        var result = await vm.SaveSceneAsync();

        Assert.IsTrue(result.Success, result.Error);
        Assert.IsFalse(vm.HasError);
        Assert.IsNull(workspace.LastError);

        workspace.ReportError("scene.projection", "projection failure");
        var second = await vm.SaveSceneAsync();
        Assert.IsTrue(second.Success, second.Error);
        Assert.IsFalse(vm.HasError, "successful save synchronization resolves scene.projection");

        workspace.ReportError("project.load", "startup failure");
        var third = await vm.SaveSceneAsync();
        Assert.IsTrue(third.Success, third.Error);
        Assert.IsTrue(vm.HasError, "scene save success must preserve project.load errors");
        Assert.AreEqual("startup failure", vm.ErrorMessage);
        workspace.ViewportFrameSource = null;
    }

    [TestMethod]
    public void Dispose_unsubscribes_document_and_error_events()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        var vm = new EditorShellViewModel(workspace);
        var row = vm.Properties.Single(property => property.Key == "position.x");
        workspace.ReportError("test.error", "before dispose");
        Assert.IsTrue(vm.HasError);

        vm.Dispose();
        workspace.ReportError("test.error", "after dispose");
        Assert.IsTrue(workspace.TryEditProperty(new UiId("entity.player"), "position.x", 9d).Success);
        Dispatcher.UIThread.RunJobs();

        Assert.AreEqual("before dispose", vm.ErrorMessage);
        Assert.AreEqual(2.5d, row.NumberValue);
        vm.Dispose();
    }

    [TestMethod]
    public void Shell_dispose_releases_the_view_model_subscriptions()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Select(new UiId("entity.player"));
        using var vm = new EditorShellViewModel(workspace);
        using var shell = new EditorShellView(vm);
        var row = vm.Properties.Single(property => property.Key == "position.x");
        workspace.ReportError("project.load", "before shell dispose");

        shell.Dispose();
        workspace.ReportError("project.load", "after shell dispose");
        Assert.IsTrue(workspace.TryEditProperty(new UiId("entity.player"), "position.x", 9d).Success);
        Dispatcher.UIThread.RunJobs();

        Assert.AreEqual("before shell dispose", vm.ErrorMessage);
        Assert.AreEqual(2.5d, row.NumberValue);
    }

    private EditorWorkspace CreateWorkspace(string? prefabRoot = null)
        => EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"), prefabRoot: prefabRoot);

    private void WriteFile(string relativePath)
    {
        var path = Path.Combine(_root, relativePath.Replace('/', Path.DirectorySeparatorChar));
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, "x");
    }

    private static T Require<T>(object? value) where T : class
    {
        Assert.IsNotNull(value);
        Assert.IsInstanceOfType(value, typeof(T));
        return (T)value;
    }

    private sealed class TestViewportSource(string root) : IViewportFrameSource
    {
        private SceneProjectionState _state;
        private long _pendingRevision;
        private ulong _pendingGeneration;
        private uint _pendingEntityCount;
        private bool _pending;
        private int _revision;

        public bool IsAvailable => true;
        public ISceneViewportCapabilities Capabilities => SceneViewportCapabilities.EngineHost;
        public string BackendName => "test-viewport";
        public ulong LastFrameId => 0;
        public double LastFrameSeconds => 1d / 60d;
        public TransportState TransportState { get; private set; } = TransportState.Stopped;
        public string? TransportError { get; private set; }
        public bool RejectPlay { get; set; }

        public bool ApplySceneProjection(string projectionJson)
        {
            using var json = JsonDocument.Parse(projectionJson);
            var projection = json.RootElement;
            _pendingRevision = projection.GetProperty("targetRevision").GetInt64();
            _pendingGeneration = projection.GetProperty("projectionGeneration").GetUInt64();
            if (projection.GetProperty("mode").GetString() == "full")
            {
                _pendingEntityCount = (uint)projection.GetProperty("entities").GetArrayLength();
            }
            else
            {
                foreach (var deleted in projection.GetProperty("deletedIds").EnumerateArray())
                    _pendingEntityCount = Math.Max(0, _pendingEntityCount - 1);
                _pendingEntityCount += (uint)projection.GetProperty("upserts").GetArrayLength();
            }
            _pending = true;
            return true;
        }

        public bool TryGetSceneProjectionState(out SceneProjectionState state)
        {
            state = _pending ? default : _state;
            return !_pending;
        }

        public bool TryPump(double deltaSeconds)
        {
            if (!_pending) return true;
            _pending = false;
            _state = new SceneProjectionState(
                _pendingRevision, _pendingGeneration, 1, _pendingEntityCount);
            return true;
        }

        public bool TrySaveProject(out string? error)
        {
            WriteNativeRevision(root, ++_revision);
            error = null;
            return true;
        }

        public bool Play()
        {
            if (RejectPlay)
            {
                TransportError = "native play rejected";
                return false;
            }
            TransportError = null;
            TransportState = TransportState.Playing;
            return true;
        }

        public bool Pause() => TransportState != TransportState.Playing;
        public bool Resume() { TransportState = TransportState.Playing; return true; }
        public bool Step(float deltaSeconds) => TransportState == TransportState.Paused;
        public bool StopTransport() { TransportState = TransportState.Stopped; return true; }
        public bool TryFetchFrame(out ViewportFrame? frame) { frame = null; return false; }
        public bool TryResize(int width, int height) => true;
        public bool SetGrid(bool visible, float cellSize, float opacity) => true;
        public bool SetOverlays(int mask) => true;
        public bool TryGetCamera(out ViewportCameraState camera) { camera = default; return false; }
        public bool TrySetCamera(ViewportCameraState camera) => true;
        public void CameraPointerDelta(float dx, float dy) { }
        public void CameraWheel(float delta) { }
        public void CameraHover(float x, float y, bool inside) { }
        public void CameraKey(char key, bool down) { }
        public void CameraArrow(int direction, bool down) { }
        public void ReleaseCameraInput() { }
    }

    private static void WriteNativeRevision(string root, long revision)
    {
        var manifest = Encoding.UTF8.GetBytes("{\"version\":1,\"assets\":[]}");
        var scene = Encoding.UTF8.GetBytes("{\"format\":\"engine.scene\",\"version\":2,\"entities\":[]}");
        var directory = Path.Combine(root, ".engine-content", "revisions", revision.ToString(CultureInfo.InvariantCulture));
        Directory.CreateDirectory(directory);
        File.WriteAllBytes(Path.Combine(directory, "manifest.json"), manifest);
        File.WriteAllBytes(Path.Combine(directory, "scene.scene"), scene);
        var current = JsonSerializer.Serialize(new
        {
            format = 1,
            revision,
            manifest = $"revisions/{revision}/manifest.json",
            scene = $"revisions/{revision}/scene.scene",
            manifestHash = Hash(manifest),
            sceneHash = Hash(scene),
        });
        File.WriteAllText(Path.Combine(root, ".engine-content", "current"), current);
    }

    private static string Hash(byte[] bytes)
    {
        ulong hash = 1469598103934665603ul;
        foreach (var value in bytes)
        {
            hash ^= value;
            hash *= 1099511628211ul;
        }
        return hash.ToString("x16", CultureInfo.InvariantCulture);
    }
}
