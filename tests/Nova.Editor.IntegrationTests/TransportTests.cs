using System.Text.Json;
using Avalonia.Controls;
using Nova.Editor.Services;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// EC-04 managed transport state machine. The native adapter uses the existing
/// EngineHost Play/Stop exports; this test pins the command/state contract with
/// a fake frame source so it stays deterministic in CI.
/// </summary>
[TestClass]
public sealed class TransportTests
{
    [TestMethod]
    public void Toolbar_commands_follow_the_stopped_playing_paused_stopped_machine()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-transport-{Guid.NewGuid():N}.json"));
        var fake = new FakeTransportSource();
        workspace.ViewportFrameSource = fake;
        var shell = new EditorShellViewModel(workspace);

        Assert.IsTrue(shell.CanPlay);
        Assert.IsFalse(shell.CanPause);
        Assert.IsFalse(shell.CanStep);
        Assert.IsFalse(shell.CanStop);

        shell.PlayCommand.Execute(null);
        Assert.AreEqual(TransportState.Playing, fake.TransportState);
        Assert.IsTrue(shell.CanPause);
        Assert.IsFalse(shell.CanPlay);
        Assert.IsTrue(shell.CanStop);

        shell.PauseCommand.Execute(null);
        Assert.AreEqual(TransportState.Paused, fake.TransportState);
        Assert.IsTrue(shell.CanStep);
        Assert.IsTrue(shell.CanPlay);
        Assert.IsFalse(shell.CanPause);

        shell.StepCommand.Execute(null);
        Assert.AreEqual(1, fake.Steps);
        Assert.AreEqual(TransportState.Paused, fake.TransportState);

        shell.PlayCommand.Execute(null);
        Assert.AreEqual(TransportState.Playing, fake.TransportState);

        shell.StopCommand.Execute(null);
        Assert.AreEqual(TransportState.Stopped, fake.TransportState);
        Assert.IsTrue(shell.CanPlay);
        Assert.IsFalse(shell.CanStop);
    }

    [TestMethod]
    public void Game_debug_menu_follows_transport_and_closes_on_stop()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-game-debug-{Guid.NewGuid():N}.json"));
        var fake = new FakeTransportSource();
        workspace.ViewportFrameSource = fake;
        var shell = new EditorShellViewModel(workspace);
        var scene = shell.Scene;

        Assert.IsFalse(scene.CanOpenGameDebugMenu);
        Assert.IsFalse(shell.CanToggleGameDebug);
        Assert.IsFalse(scene.CanStop);
        Assert.IsFalse(scene.CanResume);
        scene.GameDebugMenuOpen = true;
        Assert.IsFalse(scene.GameDebugMenuOpen,
            "a stopped runtime without Game View must not open the debug menu");

        shell.PlayCommand.Execute(null);
        Assert.IsTrue(scene.CanOpenGameDebugMenu);
        Assert.IsTrue(shell.CanToggleGameDebug);
        Assert.IsTrue(scene.CanStop);
        Assert.IsFalse(scene.CanResume);
        Assert.AreEqual(NovaStrings.Get("transport.playing"), scene.TransportLabel);
        scene.GameDebugMenuOpen = true;
        Assert.IsTrue(scene.GameDebugMenuOpen);

        shell.PauseCommand.Execute(null);
        Assert.IsTrue(scene.IsPaused);
        Assert.AreEqual(NovaStrings.Get("transport.paused"), scene.TransportLabel);
        Assert.IsTrue(scene.CanResume);
        Assert.IsTrue(scene.CanStep);
        Assert.IsFalse(scene.CanPause);
        Assert.IsTrue(scene.GameDebugMenuOpen, "pausing keeps the debug menu available");

        shell.StepCommand.Execute(null);
        Assert.AreEqual(1, fake.Steps);

        shell.StopCommand.Execute(null);
        Assert.IsFalse(scene.GameDebugMenuOpen, "stopping closes the debug menu");
        Assert.IsFalse(scene.CanOpenGameDebugMenu);
        Assert.IsFalse(shell.CanToggleGameDebug);
        Assert.IsFalse(scene.CanStop);
        Assert.AreEqual(NovaStrings.Get("transport.stopped"), scene.TransportLabel);
    }

    [TestMethod]
    public void Game_debug_button_appears_with_the_running_transport()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-game-debug-ui-{Guid.NewGuid():N}.json"));
        var fake = new FakeTransportSource();
        workspace.ViewportFrameSource = fake;
        using var shell = new EditorShellViewModel(workspace);
        using var view = new ScenePanelView(shell);

        var button = view.FindControl<Button>("GameDebugButton");
        Assert.IsNotNull(button, "the game debug entry point must be part of the viewport chrome");
        Assert.IsFalse(button!.IsVisible);

        shell.PlayCommand.Execute(null);
        Assert.IsTrue(button.IsVisible, "starting the runtime reveals the debug menu");

        shell.StopCommand.Execute(null);
        Assert.IsFalse(button.IsVisible, "stopping the runtime hides the debug menu");
    }

    [TestMethod]
    public void Game_debug_menu_is_available_for_picture_in_picture_without_play()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-game-debug-pip-{Guid.NewGuid():N}.json"));
        var fake = new FakeTransportSource();
        workspace.ViewportFrameSource = fake;
        var shell = new EditorShellViewModel(workspace);
        var scene = shell.Scene;

        Assert.IsFalse(scene.CanOpenGameDebugMenu);

        scene.ShowPictureInPicture = true;
        Assert.IsTrue(scene.CanOpenGameDebugMenu);
        scene.GameDebugMenuOpen = true;
        Assert.IsTrue(scene.GameDebugMenuOpen);

        scene.ShowPictureInPicture = false;
        Assert.IsFalse(scene.CanOpenGameDebugMenu);
        Assert.IsFalse(scene.GameDebugMenuOpen);
    }

    [TestMethod]
    public void Offline_source_keeps_transport_unavailable()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-transport-off-{Guid.NewGuid():N}.json"));
        var shell = new EditorShellViewModel(workspace);

        Assert.IsFalse(shell.CanPlay);
        Assert.IsFalse(shell.CanPause);
        Assert.IsFalse(shell.CanStep);
        Assert.IsFalse(shell.CanStop);
        Assert.IsFalse(shell.Workspace.Capabilities.Supports(
            Nova.UI.Core.Capabilities.EditorFeatureIds.TransportPlay));
    }

    [TestMethod]
    public void Runtime_active_locks_managed_authoring_until_stop()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-transport-lock-{Guid.NewGuid():N}.json"));
        var fake = new FakeTransportSource();
        workspace.ViewportFrameSource = fake;
        var shell = new EditorShellViewModel(workspace);
        var player = workspace.Document.Find(new Nova.UI.UiId("entity.player"))!;

        Assert.IsTrue(shell.CanEditScene);
        Assert.IsFalse(shell.IsRuntimeActive);

        shell.PlayCommand.Execute(null);
        Assert.IsTrue(shell.IsRuntimeActive);
        Assert.IsFalse(shell.CanEditScene);

        var before = player.GetProperty("position.x");
        var edit = workspace.TryEditProperty(player.Id, "position.x", 9d);
        Assert.IsFalse(edit.Success);
        StringAssert.Contains(edit.Message!, "Runtime is active");
        Assert.AreEqual(before, player.GetProperty("position.x"));

        Assert.IsFalse(workspace.TryAddComponent(player.Id, "Camera").Success);
        Assert.IsFalse(workspace.AddEntity().Success);
        Assert.IsFalse(workspace.DeleteNode(player.Id).Success);

        shell.StopCommand.Execute(null);
        Assert.IsTrue(shell.CanEditScene);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "position.x", 9d).Success);
    }

    [TestMethod]
    public void Runtime_authoring_gate_cannot_be_bypassed_through_history()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-transport-history-{Guid.NewGuid():N}.json"));
        var fake = new FakeTransportSource();
        workspace.ViewportFrameSource = fake;
        var shell = new EditorShellViewModel(workspace);
        var player = workspace.Document.Find(new Nova.UI.UiId("entity.player"))!;
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "position.x", 4d).Success);
        workspace.History.Undo();

        shell.PlayCommand.Execute(null);
        var direct = new EditPropertyCommand(workspace.Document, player, "position.x", 9d);
        Assert.ThrowsException<InvalidOperationException>(() => workspace.History.Execute(direct));
        Assert.ThrowsException<InvalidOperationException>(() => workspace.History.Undo());
        Assert.ThrowsException<InvalidOperationException>(() => workspace.History.Redo());
        Assert.AreEqual(2.5d, player.GetProperty("position.x"));
    }

    [TestMethod]
    public void Play_is_blocked_until_native_projection_is_acknowledged()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-transport-projection-{Guid.NewGuid():N}.json"));
        var fake = new FakeTransportSource { FailProjection = true };
        workspace.ViewportFrameSource = fake;
        var shell = new EditorShellViewModel(workspace);

        shell.PlayCommand.Execute(null);

        Assert.AreEqual(TransportState.Stopped, fake.TransportState);
        Assert.AreEqual(0, fake.PlayCalls);
        StringAssert.Contains(workspace.LastError!, "projection");
        StringAssert.Contains(shell.Scene.TransportError!, "Play blocked");

        fake.FailProjection = false;
        shell.PlayCommand.Execute(null);
        Assert.AreEqual(TransportState.Playing, fake.TransportState);
        Assert.AreEqual(1, fake.PlayCalls);
        Assert.IsNull(workspace.LastError);
    }

    [TestMethod]
    public void Native_play_rejection_is_surfaced_without_entering_runtime()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-transport-reject-{Guid.NewGuid():N}.json"));
        var fake = new FakeTransportSource { RejectPlay = true };
        workspace.ViewportFrameSource = fake;
        var shell = new EditorShellViewModel(workspace);

        shell.PlayCommand.Execute(null);

        Assert.AreEqual(TransportState.Stopped, fake.TransportState);
        Assert.AreEqual(1, fake.PlayCalls);
        StringAssert.Contains(workspace.LastError!, "native play rejected");
        Assert.IsFalse(shell.IsRuntimeActive);
    }

    private sealed class FakeTransportSource : IViewportFrameSource
    {
        public bool IsAvailable => true;
        public ISceneViewportCapabilities Capabilities => SceneViewportCapabilities.EngineHost;
        public string BackendName => "fake-transport";
        public ulong LastFrameId => 0;
        public double LastFrameSeconds => 0;
        public TransportState TransportState { get; private set; } = TransportState.Stopped;
        public string? TransportError { get; private set; }
        public int Steps { get; private set; }
        public int PlayCalls { get; private set; }
        public bool FailProjection { get; set; }
        public bool RejectPlay { get; set; }
        private bool _projectionPending;
        private SceneProjectionState _projectionState;

        public bool TryPump(double deltaSeconds)
        {
            if (_projectionPending)
            {
                _projectionPending = false;
                return true;
            }
            return TransportState == TransportState.Playing;
        }

        public bool ApplySceneProjection(string projectionJson)
        {
            if (FailProjection) return false;
            using var json = JsonDocument.Parse(projectionJson);
            var root = json.RootElement;
            var mode = root.GetProperty("mode").GetString()!;
            var count = mode == "full"
                ? (uint)root.GetProperty("entities").GetArrayLength()
                : _projectionState.EntityCount;
            _projectionState = new SceneProjectionState(
                root.GetProperty("targetRevision").GetInt64(),
                root.GetProperty("projectionGeneration").GetUInt64(),
                1, count);
            _projectionPending = true;
            return true;
        }

        public bool TryGetSceneProjectionState(out SceneProjectionState state)
        {
            if (_projectionPending)
            {
                state = default;
                return false;
            }
            state = _projectionState;
            return true;
        }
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

        public bool Play()
        {
            PlayCalls++;
            if (RejectPlay)
            {
                TransportError = "native play rejected";
                return false;
            }
            if (TransportState == TransportState.Paused)
                return Resume();
            TransportError = null;
            TransportState = TransportState.Playing;
            return true;
        }

        public bool Pause()
        {
            if (TransportState != TransportState.Playing)
                return false;
            TransportState = TransportState.Paused;
            return true;
        }

        public bool Resume()
        {
            if (TransportState != TransportState.Paused)
                return false;
            TransportState = TransportState.Playing;
            return true;
        }

        public bool Step(float deltaSeconds)
        {
            if (TransportState != TransportState.Paused)
                return false;
            Steps++;
            return true;
        }

        public bool StopTransport()
        {
            TransportState = TransportState.Stopped;
            return true;
        }
    }
}
