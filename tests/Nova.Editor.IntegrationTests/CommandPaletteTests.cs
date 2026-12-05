using Avalonia.Threading;
using Nova.Editor.Services;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class CommandPaletteTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-command-palette", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { /* best effort */ }
    }

    [TestMethod]
    public void Palette_projects_the_router_and_disabled_entries_cannot_run()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        using var vm = new EditorShellViewModel(workspace);

        Assert.IsTrue(vm.CommandPalette.Entries.Count >= 14);
        var undo = vm.CommandPalette.Entries.Single(entry => entry.Id == NovaCommandIds.Undo);
        Assert.AreEqual("Undo", undo.Label);
        Assert.AreEqual("Ctrl+Z", undo.Gesture);
        Assert.IsFalse(undo.IsEnabled, "fresh history has nothing to undo");

        vm.CommandPalette.SelectedEntry = undo;
        Assert.IsFalse(vm.CommandPalette.ExecuteSelectedCommand.CanExecute(null));
        Assert.AreEqual(0, workspace.History.UndoCount);
    }

    [TestMethod]
    public void Palette_filters_by_label_and_executes_through_the_router()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        using var vm = new EditorShellViewModel(workspace);

        vm.CommandPalette.SearchText = "add entity";
        Assert.AreEqual(1, vm.CommandPalette.Entries.Count);
        var add = vm.CommandPalette.Entries[0];
        Assert.AreEqual(NovaCommandIds.AddNode, add.Id);

        vm.CommandPalette.Execute(add);

        Assert.AreEqual(1, workspace.History.UndoCount);
        Assert.IsFalse(vm.CommandPalette.IsOpen);
    }

    [TestMethod]
    public void Palette_open_close_and_navigation_are_keyboard_driven()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        using var vm = new EditorShellViewModel(workspace);

        vm.CommandPalette.Open();
        Assert.IsTrue(vm.CommandPalette.IsOpen);
        Assert.AreEqual(string.Empty, vm.CommandPalette.SearchText);
        var first = vm.CommandPalette.SelectedEntry;
        vm.CommandPalette.SelectNext();
        Assert.AreNotEqual(first, vm.CommandPalette.SelectedEntry);
        vm.CommandPalette.SelectPrevious();
        Assert.AreEqual(first, vm.CommandPalette.SelectedEntry);
        vm.CommandPalette.Close();
        Assert.IsFalse(vm.CommandPalette.IsOpen);
    }

    [TestMethod]
    public void Diagnostics_is_reachable_through_the_router()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        using var vm = new EditorShellViewModel(workspace);

        Assert.IsTrue(workspace.Router.CanExecute(NovaCommandIds.ShowDiagnostics));
        var paletteEntry = vm.CommandPalette.Entries.Single(
            entry => entry.Id == NovaCommandIds.ShowDiagnostics);
        Assert.IsTrue(paletteEntry.IsEnabled);
    }

    [TestMethod]
    public void A_routed_authoring_command_publishes_a_scene_projection()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var source = new RecordingProjectionSource();
        workspace.ViewportFrameSource = source;
        using var vm = new EditorShellViewModel(workspace);

        var result = workspace.Router.Execute(NovaCommandIds.AddNode);
        Assert.IsTrue(result.Success, result.Message);

        Assert.AreEqual(1, workspace.History.UndoCount);
        Assert.IsTrue(source.Patches.Count > 0, "the command must reach the native projection seam");
        Assert.IsTrue(source.Patches.All(patch => patch.Length > 0));

        var undone = workspace.Router.Execute(NovaCommandIds.Undo);
        Assert.IsTrue(undone.Success, undone.Message);
        Assert.AreEqual(0, workspace.History.UndoCount);
    }

    private sealed class RecordingProjectionSource : IViewportFrameSource
    {
        public List<string> Patches { get; } = [];
        public bool IsAvailable => true;
        public Nova.UI.Core.Viewport.ISceneViewportCapabilities Capabilities
            => Nova.UI.Core.Viewport.SceneViewportCapabilities.EngineHost;
        public string BackendName => "fake-projection";
        public ulong LastFrameId => 0;
        public double LastFrameSeconds => 1d / 60d;
        public bool ApplySceneProjection(string json)
        {
            Patches.Add(json);
            return true;
        }

        public bool TryPump(double deltaSeconds) => true;
        public bool TryFetchFrame(out Nova.UI.Core.Viewport.ViewportFrame? frame)
        {
            frame = null;
            return false;
        }
        public bool TryResize(int width, int height) => true;
        public bool SetGrid(bool visible, float cellSize, float opacity) => true;
        public bool SetOverlays(int mask) => true;
        public bool TryGetCamera(out Nova.UI.Core.Viewport.ViewportCameraState camera)
        {
            camera = default;
            return false;
        }
        public bool TrySetCamera(Nova.UI.Core.Viewport.ViewportCameraState camera) => true;
        public void SetSelection(IReadOnlyList<ulong> sceneEntityIds) { }
        public void CameraPointerDelta(float dx, float dy) { }
        public void CameraWheel(float delta) { }
        public void CameraHover(float x, float y, bool inside) { }
        public void CameraKey(char key, bool down) { }
        public void CameraArrow(int direction, bool down) { }
        public void ReleaseCameraInput() { }
        public void Dispose() { }
    }
}
