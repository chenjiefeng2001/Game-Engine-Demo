using Nova.Editor.Services;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// ViewModel → backend wiring for the viewport chrome: toggles and camera edits
/// must reach <see cref="IViewportFrameSource"/> (the frozen ABI seam), not just
/// change local state.
/// </summary>
[TestClass]
public sealed class SceneViewportWiringTests
{
    [TestMethod]
    public void Initial_source_state_pushes_grid_and_overlays()
    {
        using var fixture = new Fixture();

        // The VM is created after the engine host; its defaults must reach the
        // native config instead of silently losing to the host defaults.
        Assert.AreEqual(1, fixture.Source.GridCalls);
        Assert.IsTrue(fixture.Source.LastGridVisible);
        Assert.AreEqual(1, fixture.Source.OverlayCalls);
        Assert.AreEqual(1, fixture.Source.LastOverlayMask);
        // v1.26: the initial render mode is pushed after the host is attached.
        Assert.AreEqual(1, fixture.Source.ViewModeCalls);
        Assert.AreEqual(SceneViewportRenderMode.Shaded, fixture.Source.LastViewMode);
    }

    [TestMethod]
    public void Render_mode_and_fly_speed_reach_the_frame_source()
    {
        using var fixture = new Fixture();

        fixture.Scene.RenderMode = "Wireframe";
        Assert.AreEqual(2, fixture.Source.ViewModeCalls);
        Assert.AreEqual(SceneViewportRenderMode.Wireframe, fixture.Source.LastViewMode);

        fixture.Scene.RenderMode = "Unlit";
        Assert.AreEqual(SceneViewportRenderMode.Unlit, fixture.Source.LastViewMode);

        // Fly speed is clamped to the ABI-accepted range at the source boundary.
        // One call is the initial seed (the fake cannot report a host value).
        fixture.Scene.FlySpeed = 2.5f;
        Assert.AreEqual(2, fixture.Source.FlySpeedCalls);
        Assert.AreEqual(2.5f, fixture.Source.LastFlySpeed, 1e-4f);

        fixture.Scene.FlySpeed = 1000f;
        Assert.AreEqual(100f, fixture.Source.LastFlySpeed, 1e-4f);
        Assert.AreEqual(100f, fixture.Scene.FlySpeed, 1e-4f);
        Assert.AreEqual(3, fixture.Source.FlySpeedCalls);
    }

    [TestMethod]
    public void Draw_calls_come_from_the_source_not_a_constant()
    {
        using var fixture = new Fixture();
        fixture.Source.DrawCalls = 42;

        fixture.Scene.UpdateMetrics(
            fixture.Source.LastFrameSeconds,
            fixture.Source.TryGetDrawCalls(out var calls) ? calls : null);

        Assert.AreEqual("42", fixture.Scene.DrawCallsText);
    }

    [TestMethod]
    public void Grid_and_overlay_toggles_dispatch_to_the_frame_source()
    {
        using var fixture = new Fixture();

        fixture.Scene.GridVisible = false;
        Assert.AreEqual(2, fixture.Source.GridCalls);
        Assert.IsFalse(fixture.Source.LastGridVisible);

        fixture.Scene.OverlayMask = 5;
        Assert.AreEqual(2, fixture.Source.OverlayCalls);
        Assert.AreEqual(5, fixture.Source.LastOverlayMask);

        fixture.Scene.ShowBoundsOverlay = true;
        Assert.AreEqual(7, fixture.Source.LastOverlayMask);
    }

    [TestMethod]
    public void Camera_edits_round_trip_through_the_source()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 8f, 0f, 0f, 10f);

        fixture.Scene.FieldOfView = 95;
        Assert.AreEqual(1, fixture.Source.SetCameraCalls);
        Assert.AreEqual(95f, fixture.Source.Camera.FieldOfView, 1e-3);

        fixture.Scene.Orthographic = true;
        Assert.AreEqual(ViewportCameraState.ProjectionOrthographic, fixture.Source.Camera.Projection);
        Assert.AreEqual("Orthographic", fixture.Scene.ProjectionLabel);

        // The clamp is part of the contract, not the caller's job.
        fixture.Scene.FieldOfView = 500;
        Assert.AreEqual(120f, fixture.Source.Camera.FieldOfView, 1e-3);
    }

    [TestMethod]
    public void Camera_axis_presets_write_orientation_and_projection()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 8f, 0f, 0f, 10f);

        fixture.Scene.SetCameraAxis(0);
        Assert.AreEqual(ViewportCameraState.ProjectionOrthographic,
            fixture.Source.Camera.Projection);
        Assert.AreEqual(0f, fixture.Source.Camera.Yaw, 1e-3f);

        fixture.Scene.SetCameraAxis(2);
        Assert.AreEqual(90f, fixture.Source.Camera.Yaw, 1e-3f);
        Assert.AreEqual("Axis view: Z", fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Region_pick_contract_is_inert_offline_and_live_on_engine_host()
    {
        var offline = new OfflineFrameSource();
        IViewportFrameSource offlineSource = offline;
        Assert.IsFalse(offlineSource.Capabilities.SupportsRegionPick);
        Assert.IsFalse(offlineSource.RequestRegionPick(0, 0, 10, 10));
        Assert.AreEqual(ViewportRegionPickOutcome.Pending,
            offlineSource.TryFetchRegionPick().Outcome);

        var live = new FakeFrameSource(SceneViewportCapabilities.EngineHost);
        Assert.IsTrue(live.Capabilities.SupportsRegionPick);
        Assert.IsTrue(live.RequestRegionPick(1, 2, 30, 40));
        CollectionAssert.AreEqual(new float[] { 1, 2, 30, 40 }, live.LastRegion);
    }

    [TestMethod]
    public void Region_pick_result_exposes_entities_and_frame_id_to_the_seam()
    {
        using var fixture = new Fixture();
        fixture.Source.RegionResult = new(
            ViewportRegionPickOutcome.Completed, 77, new ulong[] { 11, 12 });

        var result = fixture.Source.TryFetchRegionPick();

        Assert.AreEqual(ViewportRegionPickOutcome.Completed, result.Outcome);
        Assert.AreEqual(77UL, result.FrameId);
        CollectionAssert.AreEqual(new ulong[] { 11, 12 }, result.EntityIds);
        Assert.IsTrue(fixture.Source.Capabilities.SupportsRegionPick);
    }

    [TestMethod]
    public void Picture_in_picture_toggle_reaches_the_frame_source()
    {
        using var fixture = new Fixture();

        fixture.Scene.ShowPictureInPicture = true;

        Assert.IsTrue(fixture.Source.GameViewEnabled);
        Assert.AreEqual(480, fixture.Source.GameViewWidth);
        Assert.AreEqual(270, fixture.Source.GameViewHeight);

        fixture.Scene.ShowPictureInPicture = false;
        Assert.IsFalse(fixture.Source.GameViewEnabled);
    }

    [TestMethod]
    public void Tool_switch_is_real_when_the_backend_supports_a_gizmo()
    {
        using var fixture = new Fixture(gizmo: true);

        fixture.Scene.SetTool(SceneViewportTool.Move);
        Assert.AreEqual(SceneViewportTool.Move, fixture.Scene.Tool);
        Assert.IsTrue(fixture.Scene.IsMoveTool);
        Assert.IsFalse(fixture.Scene.IsSelectTool);

        fixture.Scene.SetTool(SceneViewportTool.Scale);
        Assert.AreEqual(SceneViewportTool.Scale, fixture.Scene.Tool);
    }

    [TestMethod]
    public void Tool_switch_is_clamped_when_the_gizmo_op_is_missing()
    {
        using var fixture = new Fixture(gizmo: false);

        fixture.Scene.SetTool(SceneViewportTool.Rotate);

        Assert.AreEqual(SceneViewportTool.Select, fixture.Scene.Tool);
        Assert.IsTrue(fixture.Scene.IsSelectTool);
    }

    private sealed class Fixture : IDisposable
    {
        public Fixture(bool gizmo = true)
        {
            var path = Path.Combine(
                Path.GetTempPath(), $"nova-viewport-wiring-{Guid.NewGuid():N}.json");
            Workspace = EditorWorkspace.CreateSample(path);
            Source = new FakeFrameSource(
                SceneViewportCapabilities.EngineHost with { SupportsGizmoState = gizmo });
            Workspace.ViewportFrameSource = Source;
            ViewModel = new EditorShellViewModel(Workspace);
            Scene = ViewModel.Scene;
        }

        public EditorWorkspace Workspace { get; }
        public FakeFrameSource Source { get; }
        public EditorShellViewModel ViewModel { get; }
        public SceneViewportViewModel Scene { get; }

        public void Dispose()
        {
            ViewModel.Hierarchy.Dispose();
            Source.Dispose();
        }
    }

    private sealed class OfflineFrameSource : IViewportFrameSource
    {
        public bool IsAvailable => false;
        public ISceneViewportCapabilities Capabilities => SceneViewportCapabilities.Offline;
        public string BackendName => "offline";
        public ulong LastFrameId => 0;
        public double LastFrameSeconds => 0;
        public bool TryPump(double deltaSeconds) => false;
        public bool TryFetchFrame(out ViewportFrame? frame) { frame = null; return false; }
        public bool TryResize(int width, int height) => false;
        public bool SetGrid(bool visible, float cellSize, float opacity) => false;
        public bool SetOverlays(int mask) => false;
        public bool TryGetCamera(out ViewportCameraState camera) { camera = default; return false; }
        public bool TrySetCamera(ViewportCameraState camera) => false;
        public void CameraPointerDelta(float dx, float dy) { }
        public void CameraWheel(float delta) { }
        public void CameraHover(float x, float y, bool inside) { }
        public void CameraKey(char key, bool down) { }
        public void CameraArrow(int direction, bool down) { }
        public void ReleaseCameraInput() { }
    }

    private sealed class FakeFrameSource(ISceneViewportCapabilities capabilities)
        : IViewportFrameSource, IDisposable
    {
        public bool IsAvailable => true;
        public ISceneViewportCapabilities Capabilities => capabilities;
        public string BackendName => "fake";
        public ulong LastFrameId => 0;
        public double LastFrameSeconds => 1d / 60d;

        public int GridCalls { get; private set; }
        public bool LastGridVisible { get; private set; }
        public int OverlayCalls { get; private set; }
        public int LastOverlayMask { get; private set; }
        public int SetCameraCalls { get; private set; }
        public ViewportCameraState Camera { get; set; }
        public int ViewModeCalls { get; private set; }
        public int LastViewMode { get; private set; }
        public int FlySpeedCalls { get; private set; }
        public float LastFlySpeed { get; private set; }
        public int DrawCalls { get; set; }
        public bool GameViewEnabled { get; private set; }
        public int GameViewWidth { get; private set; }
        public int GameViewHeight { get; private set; }
        public float[]? LastRegion { get; private set; }
        public int RegionRequests { get; private set; }
        public ViewportRegionPickResult RegionResult { get; set; } = new(
            ViewportRegionPickOutcome.Pending, 0, Array.Empty<ulong>());

        public bool RequestRegionPick(float x0, float y0, float x1, float y1)
        {
            RegionRequests++;
            LastRegion = new[] { x0, y0, x1, y1 };
            return true;
        }

        public ViewportRegionPickResult TryFetchRegionPick() => RegionResult;

        private bool _flySpeedKnown;

        public bool TryPump(double deltaSeconds) => false;
        public bool TryFetchFrame(out ViewportFrame? frame) { frame = null; return false; }
        public bool TryResize(int width, int height) => true;
        public bool SetGrid(bool visible, float cellSize, float opacity)
        {
            GridCalls++;
            LastGridVisible = visible;
            return true;
        }

        public bool SetOverlays(int mask)
        {
            OverlayCalls++;
            LastOverlayMask = mask;
            return true;
        }

        public bool TryGetCamera(out ViewportCameraState camera) { camera = Camera; return true; }
        public bool TrySetCamera(ViewportCameraState camera) { SetCameraCalls++; Camera = camera; return true; }

        public bool SetViewMode(int viewMode)
        {
            ViewModeCalls++;
            LastViewMode = viewMode;
            return true;
        }

        public bool SetFlySpeed(float unitsPerSecond)
        {
            FlySpeedCalls++;
            LastFlySpeed = unitsPerSecond;
            _flySpeedKnown = true;
            return true;
        }

        public bool TryGetFlySpeed(out float unitsPerSecond)
        {
            unitsPerSecond = LastFlySpeed;
            return _flySpeedKnown;
        }

        public bool TryGetDrawCalls(out int drawCalls)
        {
            drawCalls = DrawCalls;
            return true;
        }

        public bool SetGameView(bool enabled, int width, int height)
        {
            GameViewEnabled = enabled;
            GameViewWidth = width;
            GameViewHeight = height;
            return true;
        }

        public bool TryFetchGameViewFrame(out ViewportFrame? frame)
        {
            frame = null;
            return false;
        }
        public void CameraPointerDelta(float dx, float dy) { }
        public void CameraWheel(float delta) { }
        public void CameraHover(float x, float y, bool inside) { }
        public void CameraKey(char key, bool down) { }
        public void CameraArrow(int direction, bool down) { }
        public void ReleaseCameraInput() { }
        public void Dispose() { }
    }
}
