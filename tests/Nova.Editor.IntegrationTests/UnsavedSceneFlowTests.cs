using System.Globalization;
using System.Text;
using System.Text.Json;
using Nova.Editor.Services;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class UnsavedSceneFlowTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-unsaved-scene", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); }
        catch { /* best-effort: a fire-and-forget layout save may still hold the file */ }
    }

    [TestMethod]
    public async Task Cancel_scene_switch_preserves_the_current_session_and_dirty_state()
    {
        var workspace = CreateWorkspace();
        var confirmations = 0;
        var vm = CreateViewModel(workspace, UnsavedSceneDecision.Cancel, () => confirmations++);
        Dirty(workspace);
        var document = workspace.Document;
        var session = workspace.SessionId;
        var scene = workspace.SceneId;
        var selected = workspace.Selection.SelectedId;
        var history = workspace.History.UndoCount;

        var continued = await vm.OpenSceneAsync(new UiId("scene.arena"));

        Assert.IsFalse(continued);
        Assert.AreEqual(1, confirmations);
        Assert.AreSame(document, workspace.Document);
        Assert.AreEqual(session, workspace.SessionId);
        Assert.AreEqual(scene, workspace.SceneId);
        Assert.AreEqual(selected, workspace.Selection.SelectedId);
        Assert.AreEqual(history, workspace.History.UndoCount);
        Assert.IsTrue(workspace.HasUnsavedScene);
    }

    [TestMethod]
    public async Task Discard_scene_switch_continues_with_a_new_session()
    {
        var workspace = CreateWorkspace();
        var confirmations = 0;
        var vm = CreateViewModel(workspace, UnsavedSceneDecision.Discard, () => confirmations++);
        Dirty(workspace);
        var document = workspace.Document;
        var session = workspace.SessionId;

        var continued = await vm.OpenSceneAsync(new UiId("scene.arena"));

        Assert.IsTrue(continued);
        Assert.AreEqual(1, confirmations);
        Assert.AreEqual(new UiId("scene.arena"), workspace.SceneId);
        Assert.AreNotSame(document, workspace.Document);
        Assert.AreNotEqual(session, workspace.SessionId);
        Assert.AreEqual(0, workspace.History.UndoCount);
    }

    [TestMethod]
    public async Task Save_scene_switch_saves_before_creating_the_new_session()
    {
        using var fixture = CreateSaveFixture();
        var confirmations = 0;
        var vm = CreateViewModel(
            fixture.Workspace, UnsavedSceneDecision.Save, () => confirmations++);
        Dirty(fixture.Workspace);
        var document = fixture.Workspace.Document;

        var continued = await vm.OpenSceneAsync(new UiId("scene.arena"));

        Assert.IsTrue(continued);
        Assert.AreEqual(1, confirmations);
        Assert.AreEqual(1, fixture.Source.SaveCalls);
        Assert.IsTrue(File.Exists(fixture.Store.SidecarPath));
        Assert.AreEqual(new UiId("scene.arena"), fixture.Workspace.SceneId);
        Assert.AreNotSame(document, fixture.Workspace.Document);
    }

    [TestMethod]
    public async Task Failed_save_blocks_scene_switch_and_keeps_the_old_session()
    {
        using var fixture = CreateSaveFixture();
        fixture.Source.SaveSucceeds = false;
        var vm = CreateViewModel(fixture.Workspace, UnsavedSceneDecision.Save);
        Dirty(fixture.Workspace);
        var document = fixture.Workspace.Document;
        var session = fixture.Workspace.SessionId;

        var continued = await vm.OpenSceneAsync(new UiId("scene.arena"));

        Assert.IsFalse(continued);
        Assert.AreEqual(1, fixture.Source.SaveCalls);
        Assert.AreSame(document, fixture.Workspace.Document);
        Assert.AreEqual(session, fixture.Workspace.SessionId);
        Assert.AreEqual(new UiId("scene.main"), fixture.Workspace.SceneId);
        Assert.IsTrue(fixture.Workspace.HasUnsavedScene);
        StringAssert.Contains(vm.StatusText, "Scene save failed");
    }

    [TestMethod]
    public async Task Clean_scene_switch_does_not_request_confirmation()
    {
        var workspace = CreateWorkspace();
        var confirmations = 0;
        var vm = CreateViewModel(workspace, UnsavedSceneDecision.Cancel, () => confirmations++);
        Assert.IsFalse(workspace.HasUnsavedScene);

        var continued = await vm.OpenSceneAsync(new UiId("scene.arena"));

        Assert.IsTrue(continued);
        Assert.AreEqual(0, confirmations);
        Assert.AreEqual(new UiId("scene.arena"), workspace.SceneId);
    }

    [TestMethod]
    public async Task Cancel_close_preserves_the_project_and_dirty_state()
    {
        var workspace = CreateWorkspace();
        var confirmations = 0;
        var vm = CreateViewModel(workspace, UnsavedSceneDecision.Cancel, () => confirmations++);
        Dirty(workspace);
        var document = workspace.Document;
        var session = workspace.SessionId;

        var closed = await vm.CloseProjectAsync();

        Assert.IsFalse(closed);
        Assert.AreEqual(1, confirmations);
        Assert.IsTrue(workspace.IsOpen);
        Assert.AreSame(document, workspace.Document);
        Assert.AreEqual(session, workspace.SessionId);
        Assert.IsTrue(workspace.HasUnsavedScene);
        Assert.IsNotNull(vm.SelectedNode);
    }

    [TestMethod]
    public async Task Discard_close_closes_the_project_and_clears_the_projection()
    {
        var workspace = CreateWorkspace();
        var confirmations = 0;
        var vm = CreateViewModel(workspace, UnsavedSceneDecision.Discard, () => confirmations++);
        Dirty(workspace);

        var closed = await vm.CloseProjectAsync();

        Assert.IsTrue(closed);
        Assert.AreEqual(1, confirmations);
        Assert.IsFalse(workspace.IsOpen);
        Assert.IsNull(vm.SelectedNode);
        Assert.AreEqual(0, vm.Properties.Count);
        Assert.AreEqual(0, vm.Hierarchy.TotalCount);

        // Closing the project leaves no current scene to confirm when the host
        // window subsequently exits, even if the workspace retains its old flag.
        Assert.IsTrue(await vm.ConfirmUnsavedSceneAsync());
        Assert.AreEqual(1, confirmations);
    }

    [TestMethod]
    public async Task Save_close_saves_before_closing_the_project()
    {
        using var fixture = CreateSaveFixture();
        var vm = CreateViewModel(fixture.Workspace, UnsavedSceneDecision.Save);
        Dirty(fixture.Workspace);

        var closed = await vm.CloseProjectAsync();

        Assert.IsTrue(closed);
        Assert.AreEqual(1, fixture.Source.SaveCalls);
        Assert.IsFalse(fixture.Workspace.IsOpen);
        Assert.IsTrue(File.Exists(fixture.Store.SidecarPath));
    }

    [TestMethod]
    public async Task Failed_save_blocks_close_and_keeps_the_project_open()
    {
        using var fixture = CreateSaveFixture();
        fixture.Source.SaveSucceeds = false;
        var vm = CreateViewModel(fixture.Workspace, UnsavedSceneDecision.Save);
        Dirty(fixture.Workspace);
        var document = fixture.Workspace.Document;

        var closed = await vm.CloseProjectAsync();

        Assert.IsFalse(closed);
        Assert.AreEqual(1, fixture.Source.SaveCalls);
        Assert.IsTrue(fixture.Workspace.IsOpen);
        Assert.AreSame(document, fixture.Workspace.Document);
        Assert.IsTrue(fixture.Workspace.HasUnsavedScene);
        StringAssert.Contains(vm.StatusText, "Scene save failed");
    }

    [TestMethod]
    public async Task Close_waits_for_an_in_flight_save_before_rechecking_dirty_state()
    {
        using var fixture = CreateSaveFixture();
        var confirmations = 0;
        var vm = CreateViewModel(
            fixture.Workspace, UnsavedSceneDecision.Cancel, () => confirmations++);
        Dirty(fixture.Workspace);
        fixture.Source.BlockNextPump();
        var save = Task.Run(() => fixture.Workspace.SaveSceneAsync());
        try
        {
            await fixture.Source.PumpEntered.WaitAsync(TimeSpan.FromSeconds(5));
            Assert.IsTrue(fixture.Workspace.IsSavingScene);

            var close = vm.CloseProjectAsync();
            await Task.Delay(100);
            Assert.IsFalse(close.IsCompleted, "close must not race the active save");
            Assert.AreEqual(0, confirmations, "dirty state must be checked after the save");

            fixture.Source.ReleasePump();
            Assert.IsTrue((await save).Success);
            Assert.IsTrue(await close, "a successful save makes the close clean");
            Assert.AreEqual(0, confirmations);
            Assert.IsFalse(fixture.Workspace.IsOpen);
        }
        finally
        {
            fixture.Source.ReleasePump();
            await save;
        }
    }

    [TestMethod]
    public async Task Clean_close_still_waits_for_an_in_flight_save()
    {
        using var fixture = CreateSaveFixture();
        fixture.Workspace.RestoreSceneState(new ManagedSceneSnapshot(
            fixture.Workspace.Document, fixture.Workspace.Document.Revision,
            null, false, false, null, null));
        var confirmations = 0;
        var vm = CreateViewModel(
            fixture.Workspace, UnsavedSceneDecision.Cancel, () => confirmations++);
        Assert.IsFalse(fixture.Workspace.HasUnsavedScene);
        fixture.Source.BlockNextPump();
        var save = Task.Run(() => fixture.Workspace.SaveSceneAsync());
        try
        {
            await fixture.Source.PumpEntered.WaitAsync(TimeSpan.FromSeconds(5));
            var close = vm.CloseProjectAsync();
            await Task.Delay(100);
            Assert.IsFalse(close.IsCompleted, "a clean badge does not cancel an active save");

            fixture.Source.ReleasePump();
            Assert.IsTrue((await save).Success);
            Assert.IsTrue(await close);
            Assert.AreEqual(0, confirmations);
        }
        finally
        {
            fixture.Source.ReleasePump();
            await save;
        }
    }

    [TestMethod]
    public async Task Clean_close_does_not_request_confirmation()
    {
        var workspace = CreateWorkspace();
        var confirmations = 0;
        var vm = CreateViewModel(workspace, UnsavedSceneDecision.Cancel, () => confirmations++);
        Assert.IsFalse(workspace.HasUnsavedScene);

        var closed = await vm.CloseProjectAsync();

        Assert.IsTrue(closed);
        Assert.AreEqual(0, confirmations);
        Assert.IsFalse(workspace.IsOpen);
    }

    [TestMethod]
    public async Task Default_confirmation_cancels_dirty_scene_switch_and_close()
    {
        var workspace = CreateWorkspace();
        var vm = new EditorShellViewModel(workspace);
        Dirty(workspace);
        var document = workspace.Document;
        var session = workspace.SessionId;

        Assert.IsFalse(await vm.OpenSceneAsync(new UiId("scene.arena")));
        Assert.AreSame(document, workspace.Document);
        Assert.AreEqual(session, workspace.SessionId);
        Assert.AreEqual(new UiId("scene.main"), workspace.SceneId);

        Assert.IsFalse(await vm.CloseProjectAsync());
        Assert.IsTrue(workspace.IsOpen);
        Assert.AreSame(document, workspace.Document);
        Assert.IsTrue(workspace.HasUnsavedScene);
    }

    private EditorWorkspace CreateWorkspace()
        => EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));

    private SaveFixture CreateSaveFixture() => new(_root);

    private static EditorShellViewModel CreateViewModel(
        EditorWorkspace workspace,
        UnsavedSceneDecision decision,
        Action? onConfirmation = null)
        => new(workspace, () =>
        {
            onConfirmation?.Invoke();
            return Task.FromResult(decision);
        });

    private static void Dirty(EditorWorkspace workspace)
    {
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        var result = workspace.TryEditProperty(player.Id, "position.x", 9.5d);
        Assert.IsTrue(result.Success, result.Message);
        Assert.IsTrue(workspace.HasUnsavedScene);
    }

    private sealed class SaveFixture : IDisposable
    {
        public SaveFixture(string root)
        {
            Store = new ManagedSceneStore(root, "assets/gp01/Main.scene");
            Workspace = EditorWorkspace.CreateSample(Path.Combine(root, "layout.json"));
            Workspace.AttachSceneStore(Store);
            Workspace.RestoreSceneState(null);
            Source = new SaveFake(root);
            Workspace.ViewportFrameSource = Source;
        }

        public ManagedSceneStore Store { get; }
        public EditorWorkspace Workspace { get; }
        public SaveFake Source { get; }

        public void Dispose() => Workspace.ViewportFrameSource = null;
    }

    private sealed class SaveFake(string root) : IViewportFrameSource
    {
        private SceneProjectionState _state;
        private long _pendingRevision;
        private ulong _pendingGeneration;
        private uint _pendingEntityCount;
        private bool _pending;
        private int _revision;
        private readonly TaskCompletionSource _pumpEntered = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private readonly TaskCompletionSource _pumpReleased = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private int _blockNextPump;

        public bool IsAvailable => true;
        public Task PumpEntered => _pumpEntered.Task;
        public ISceneViewportCapabilities Capabilities => SceneViewportCapabilities.EngineHost;
        public string BackendName => "fake-save";
        public ulong LastFrameId => 0;
        public double LastFrameSeconds => 1d / 60d;
        public TransportState TransportState { get; private set; } = TransportState.Stopped;
        public string? TransportError => null;
        public bool SaveSucceeds { get; set; } = true;
        public int SaveCalls { get; private set; }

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

        public void BlockNextPump() => Interlocked.Exchange(ref _blockNextPump, 1);

        public void ReleasePump() => _pumpReleased.TrySetResult();

        public bool TryPump(double deltaSeconds)
        {
            if (!_pending) return true;
            if (Interlocked.Exchange(ref _blockNextPump, 0) == 1)
            {
                _pumpEntered.TrySetResult();
                _pumpReleased.Task.GetAwaiter().GetResult();
            }
            _pending = false;
            _state = new SceneProjectionState(
                _pendingRevision, _pendingGeneration, 1, _pendingEntityCount);
            return true;
        }

        public bool TrySaveProject(out string? error)
        {
            SaveCalls++;
            if (!SaveSucceeds)
            {
                error = "injected native save failure";
                return false;
            }

            WriteNativeRevision(root, ++_revision);
            error = null;
            return true;
        }

        public bool TryGetCameraSnapshot(out ViewportCameraSnapshot camera)
        {
            camera = default;
            return true;
        }

        public bool TrySetCameraSnapshot(ViewportCameraSnapshot camera) => true;
        public bool TryGetFlySpeed(out float unitsPerSecond) { unitsPerSecond = 5f; return true; }
        public bool SetFlySpeed(float unitsPerSecond) => true;
        public bool Play() { TransportState = TransportState.Playing; return true; }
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
        public void Dispose() { }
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
