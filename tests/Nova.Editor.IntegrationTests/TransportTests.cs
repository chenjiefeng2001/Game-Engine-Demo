using Nova.Editor.Services;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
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

    private sealed class FakeTransportSource : IViewportFrameSource
    {
        public bool IsAvailable => true;
        public ISceneViewportCapabilities Capabilities => SceneViewportCapabilities.EngineHost;
        public string BackendName => "fake-transport";
        public ulong LastFrameId => 0;
        public double LastFrameSeconds => 0;
        public TransportState TransportState { get; private set; } = TransportState.Stopped;
        public string? TransportError => null;
        public int Steps { get; private set; }

        public bool TryPump(double deltaSeconds) => TransportState == TransportState.Playing;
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
            if (TransportState == TransportState.Paused)
                return Resume();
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
