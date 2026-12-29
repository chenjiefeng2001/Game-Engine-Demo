using Nova.Editor.Services;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.Editor.Views.Viewport;
using Nova.UI;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;
using System.Numerics;
using System.Text.Json;
using Avalonia.Input;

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
        Assert.AreEqual(25, fixture.Source.LastOverlayMask);
        // v1.26: the initial render mode is pushed after the host is attached.
        Assert.AreEqual(1, fixture.Source.ViewModeCalls);
        Assert.AreEqual(SceneViewportRenderMode.Shaded, fixture.Source.LastViewMode);
    }

    [TestMethod]
    public void Gizmo_state_follows_space_orientation_and_scale()
    {
        using var fixture = new Fixture();

        Assert.AreEqual(1, fixture.Source.GizmoCalls);
        Assert.AreEqual((int)SceneViewportTool.Select, fixture.Source.LastGizmoTool);
        Assert.IsFalse(fixture.Source.LastGizmoLocal);
        Assert.IsFalse(fixture.Source.LastGizmoView);

        fixture.Scene.Tool = SceneViewportTool.Move;
        Assert.AreEqual((int)SceneViewportTool.Move, fixture.Source.LastGizmoTool);
        Assert.IsFalse(fixture.Source.LastGizmoLocal);

        fixture.Scene.Space = SceneViewportSpace.Local;
        Assert.IsTrue(fixture.Source.LastGizmoLocal);
        Assert.IsFalse(fixture.Source.LastGizmoView);

        fixture.Scene.Space = SceneViewportSpace.View;
        Assert.IsFalse(fixture.Source.LastGizmoLocal,
            "view orientation is not local space");
        Assert.IsTrue(fixture.Source.LastGizmoView,
            "view orientation follows the camera basis");

        fixture.Scene.Space = SceneViewportSpace.World;
        fixture.Scene.Tool = SceneViewportTool.Scale;
        Assert.IsTrue(
            fixture.Source.LastGizmoLocal,
            "scale always uses the primary's local axes");
        Assert.IsFalse(fixture.Source.LastGizmoView,
            "scale ignores view orientation");

        fixture.Scene.Tool = SceneViewportTool.Rotate;
        Assert.IsFalse(fixture.Source.LastGizmoLocal);
        Assert.IsFalse(fixture.Source.LastGizmoView);
    }

    [TestMethod]
    public void Extension_tool_can_drive_the_native_gizmo_and_run_callback()
    {
        using var fixture = new Fixture();
        var activations = 0;
        var customRotate = new ViewportToolDescriptor(
            "acme.rotate", "Custom Rotate", "Rotate with callback",
            Key.F6, KeyModifiers.None,
            transform: SceneViewportTool.Rotate,
            activate: _ => activations++);

        Assert.IsTrue(fixture.Scene.RegisterTool(customRotate));
        Assert.IsFalse(customRotate.IsBuiltIn);
        Assert.IsTrue(fixture.Scene.ExtensionTools.Any(
            tool => tool.Id == "acme.rotate"));
        Assert.IsTrue(fixture.Scene.ActivateTool("acme.rotate"));
        Assert.AreEqual(SceneViewportTool.Rotate, fixture.Scene.Tool);
        Assert.AreEqual((int)SceneViewportTool.Rotate,
            fixture.Source.LastGizmoTool);
        Assert.AreEqual(1, activations);

        Assert.IsTrue(fixture.Scene.TryActivateToolByShortcut(
            Key.F6, KeyModifiers.None));
        Assert.AreEqual(2, activations);

        var aliasMove = new ViewportToolDescriptor(
            "acme.move", "Alias Move", transform: SceneViewportTool.Move);
        Assert.IsTrue(fixture.Scene.RegisterTool(aliasMove));
        Assert.IsTrue(fixture.Scene.UnregisterTool("acme.rotate"));
        Assert.AreEqual(1, fixture.Scene.ExtensionTools.Count);
        Assert.AreEqual("acme.move", fixture.Scene.ExtensionTools[0].Id);
        Assert.IsTrue(fixture.Scene.ActivateTool("acme.move"));
        Assert.AreEqual(SceneViewportTool.Move, fixture.Scene.Tool);
        Assert.AreEqual((int)SceneViewportTool.Move,
            fixture.Source.LastGizmoTool);
    }

    [TestMethod]
    public void Extension_tool_custom_gizmo_shape_and_pointer_drag_route_to_source()
    {
        using var fixture = new Fixture(customGizmo: true);
        var pointerPhases = new List<ViewportToolPointerPhase>();
        var pivot = Vector3.Zero;
        var custom = new ViewportToolDescriptor(
            "acme.box", "Box Tool",
            shortcut: Key.F7, shortcutModifiers: KeyModifiers.None,
            gizmo: _ => new ViewportToolGizmoShape(
                new[]
                {
                    new ViewportToolGizmoSegment(
                        Vector3.Zero, new Vector3(1f, 0f, 0f),
                        new Vector4(1f, 0f, 0f, 1f), 7),
                },
                Pivot: pivot, ActiveSegmentId: 7),
            pointer: (vm, ev) =>
            {
                pointerPhases.Add(ev.Phase);
                if (ev.Phase == ViewportToolPointerPhase.Move)
                {
                    pivot = new Vector3(ev.Position.X, ev.Position.Y, 0f);
                    vm.RefreshCustomGizmo();
                }
            });

        Assert.IsTrue(fixture.Scene.RegisterTool(custom));
        Assert.IsTrue(fixture.Scene.ActivateTool("acme.box"));
        Assert.IsFalse(custom.IsBuiltIn);
        Assert.IsNotNull(fixture.Source.LastCustomGizmo,
            "activating a custom gizmo tool must publish op-128 payload");
        using (var doc = JsonDocument.Parse(fixture.Source.LastCustomGizmo!))
        {
            Assert.AreEqual(7,
                doc.RootElement.GetProperty("activeId").GetInt32());
            var segment = doc.RootElement.GetProperty("segments")[0];
            Assert.AreEqual(1f,
                segment.GetProperty("to")[0].GetSingle(), 1e-6f);
        }

        var identity = new float[16];
        identity[0] = identity[5] = identity[10] = identity[15] = 1f;
        Assert.IsTrue(fixture.Scene.TryHandleCustomToolPointer(
            ViewportToolPointerPhase.Press, new Vector2(10f, 20f),
            640f, 360f, identity, KeyModifiers.None));
        Assert.IsTrue(fixture.Scene.TryHandleCustomToolPointer(
            ViewportToolPointerPhase.Move, new Vector2(25f, 35f),
            640f, 360f, identity, KeyModifiers.Shift));
        CollectionAssert.AreEqual(
            new[]
            {
                ViewportToolPointerPhase.Press,
                ViewportToolPointerPhase.Move,
            },
            pointerPhases);
        using (var moved = JsonDocument.Parse(
            fixture.Source.LastCustomGizmo!))
        {
            var movedPivot = moved.RootElement.GetProperty("pivot");
            Assert.AreEqual(25f, movedPivot[0].GetSingle(), 1e-6f);
            Assert.AreEqual(35f, movedPivot[1].GetSingle(), 1e-6f);
        }
        Assert.IsTrue(fixture.Scene.TryHandleCustomToolPointer(
            ViewportToolPointerPhase.Release, new Vector2(25f, 35f),
            640f, 360f, identity, KeyModifiers.None));
        Assert.AreEqual(3, pointerPhases.Count);

        // Built-in activation clears the custom native gizmo and pointer route.
        Assert.IsTrue(fixture.Scene.ActivateTool("viewport.tool.move"));
        Assert.IsNull(fixture.Source.LastCustomGizmo);
        Assert.IsFalse(fixture.Scene.TryHandleCustomToolPointer(
            ViewportToolPointerPhase.Press, Vector2.Zero,
            640f, 360f, identity, KeyModifiers.None));
    }

    [TestMethod]
    public void Pivot_mode_marks_the_primary_pivot_for_native_drawing()
    {
        using var fixture = new Fixture();
        Assert.IsFalse(fixture.Source.LastGizmoPrimaryPivot,
            "median is the default and averages all selected objects");

        fixture.Scene.PivotMode = SceneViewportPivotMode.Active;
        Assert.IsTrue(fixture.Source.LastGizmoPrimaryPivot);

        fixture.Scene.PivotMode = SceneViewportPivotMode.Individual;
        Assert.IsTrue(fixture.Source.LastGizmoPrimaryPivot);

        fixture.Scene.PivotMode = SceneViewportPivotMode.Median;
        Assert.IsFalse(fixture.Source.LastGizmoPrimaryPivot);
    }

    [TestMethod]
    public void Align_view_to_selected_camera_writes_the_camera_snapshot()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 5f, 0f, 0f, 10f);
        var camera = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.main-camera"))!;
        fixture.Workspace.Selection.Select(camera.Id);

        Assert.IsTrue(fixture.Scene.AlignViewToSelectedCamera());
        var snapshot = fixture.Source.LastCameraSnapshot!.Value;
        Assert.AreEqual(0f, snapshot.FocusX, 1e-4f);
        Assert.AreEqual(0f, snapshot.FocusY, 1e-4f);
        Assert.AreEqual(0f, snapshot.FocusZ, 1e-4f,
            "camera at z=-10 looking +Z focuses the origin at distance 10");
        Assert.AreEqual(90f, snapshot.Yaw, 1e-4f);
        Assert.AreEqual(0f, snapshot.Pitch, 1e-4f);
        Assert.AreEqual(60f, snapshot.FieldOfView, 1e-4f);
        Assert.AreEqual(90f, fixture.Scene.CameraYaw, 1e-4f);
    }

    [TestMethod]
    public void Camera_view_toggle_enters_and_restores_the_previous_snapshot()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 5f, 30f, 10f, 12f);
        Assert.IsTrue(fixture.Source.TrySetCameraSnapshot(new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionPerspective,
            1f, 2f, 3f, 30f, 10f, 12f, 60f, 5f, 0.1f, 1000f)));
        var camera = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.main-camera"))!;
        fixture.Workspace.Selection.Select(camera.Id);

        Assert.IsTrue(fixture.Scene.ToggleCameraView());
        Assert.IsTrue(fixture.Scene.CameraViewActive);
        Assert.AreEqual(16d / 9d, fixture.Scene.CameraViewAspect, 1e-9);
        Assert.AreEqual(90f, fixture.Source.LastCameraSnapshot!.Value.Yaw, 1e-4f);

        Assert.IsTrue(fixture.Scene.ToggleCameraView());
        Assert.IsFalse(fixture.Scene.CameraViewActive);
        var restored = fixture.Source.LastCameraSnapshot!.Value;
        Assert.AreEqual(30f, restored.Yaw, 1e-4f);
        Assert.AreEqual(1f, restored.FocusX, 1e-4f);
    }

    [TestMethod]
    public void Navigation_leaves_camera_view_without_undoing_the_move()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 5f, 30f, 10f, 12f);
        var camera = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.main-camera"))!;
        fixture.Workspace.Selection.Select(camera.Id);

        Assert.IsTrue(fixture.Scene.AlignViewToSelectedCamera());
        Assert.IsTrue(fixture.Scene.CameraViewActive);

        Assert.IsTrue(fixture.Scene.OrbitCamera(15f, 0f));
        Assert.IsFalse(fixture.Scene.CameraViewActive);
        Assert.AreEqual(105f, fixture.Source.Camera.Yaw, 1e-4f);
    }

    [TestMethod]
    public void Quad_view_exits_camera_view()
    {
        using var fixture = new Fixture(quadLayout: true);
        var camera = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.main-camera"))!;
        fixture.Workspace.Selection.Select(camera.Id);

        Assert.IsTrue(fixture.Scene.AlignViewToSelectedCamera());
        Assert.IsTrue(fixture.Scene.CameraViewActive);

        fixture.Scene.QuadView = true;
        Assert.IsFalse(fixture.Scene.CameraViewActive);
    }

    [TestMethod]
    public void Camera_view_uses_the_camera_viewport_aspect()
    {
        using var fixture = new Fixture();
        var camera = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.main-camera"))!;
        camera.SetProperty("camera.viewport", "0 0 1000 1000");
        fixture.Workspace.Selection.Select(camera.Id);

        Assert.IsTrue(fixture.Scene.AlignViewToSelectedCamera());
        Assert.AreEqual(1d, fixture.Scene.CameraViewAspect, 1e-9);
    }

    [TestMethod]
    public void Align_view_without_a_camera_reports_the_reason()
    {
        using var fixture = new Fixture();
        var player = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.player"))!;
        fixture.Workspace.Selection.Select(player.Id);

        Assert.IsFalse(fixture.Scene.AlignViewToSelectedCamera());
        StringAssert.Contains(fixture.Scene.DeltaText, "Camera");
    }

    [TestMethod]
    public void Gimbal_orientation_sends_an_explicit_basis()
    {
        using var fixture = new Fixture();
        var player = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.player"))!;
        player.SetProperty("rotation.y", 90d);
        fixture.Workspace.Selection.Select(player.Id);
        fixture.Scene.Tool = SceneViewportTool.Move;
        fixture.Scene.Space = SceneViewportSpace.Gimbal;

        Assert.IsNotNull(fixture.Source.LastGizmoBasis);
        Assert.AreEqual(-1f, fixture.Source.LastGizmoBasis!.Value.X.Z, 1e-4f);

        fixture.Scene.Space = SceneViewportSpace.World;
        Assert.IsNull(fixture.Source.LastGizmoBasis);
    }

    [TestMethod]
    public void Grid_plane_reaches_the_frame_source()
    {
        using var fixture = new Fixture();
        fixture.Scene.GridPlane = SceneViewportGridPlane.XY;
        Assert.AreEqual(1, fixture.Source.LastGridPlane);

        fixture.Scene.GridPlane = SceneViewportGridPlane.YZ;
        Assert.AreEqual(2, fixture.Source.LastGridPlane);
    }

    [TestMethod]
    public void Grid_cell_size_and_opacity_reach_the_frame_source_with_clamping()
    {
        using var fixture = new Fixture();
        fixture.Scene.GridCellSize = 2.5;
        fixture.Scene.GridOpacity = 0.25;
        Assert.AreEqual(2.5f, fixture.Source.LastGridCellSize, 1e-4f);
        Assert.AreEqual(0.25f, fixture.Source.LastGridOpacity, 1e-4f);

        fixture.Scene.GridCellSize = 5000;
        fixture.Scene.GridOpacity = -3;
        Assert.AreEqual(1000f, fixture.Source.LastGridCellSize, 1e-4f,
            "the bridge clamps the base cell size to its own 1000f ceiling");
        Assert.AreEqual(0f, fixture.Source.LastGridOpacity, 1e-4f);

        fixture.Scene.GridPlane = SceneViewportGridPlane.XY;
        Assert.AreEqual(1000f, fixture.Source.LastGridCellSize, 1e-4f,
            "changing the plane must keep the chosen cell density");
        Assert.AreEqual(1, fixture.Source.LastGridPlane);
    }

    [TestMethod]
    public void Camera_bookmarks_capture_and_restore_the_snapshot()
    {
        using var fixture = new Fixture();
        var saved = new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionPerspective,
            1f, 2f, 3f, 45f, 10f, 12f, 70f, 5f, 0.1f, 1000f);
        fixture.Source.TrySetCameraSnapshot(saved);

        Assert.IsTrue(fixture.Scene.SaveCameraBookmark());
        Assert.AreEqual(1, fixture.Scene.CameraBookmarks.Count);
        Assert.AreEqual("View 1", fixture.Scene.SelectedCameraBookmark!.Name);
        Assert.AreEqual(saved, fixture.Scene.SelectedCameraBookmark.Snapshot);

        fixture.Source.TrySetCameraSnapshot(saved with { FocusX = 99f, Yaw = 0f });
        Assert.IsTrue(fixture.Scene.ApplySelectedCameraBookmark());
        Assert.AreEqual(saved, fixture.Source.LastCameraSnapshot);

        Assert.IsTrue(fixture.Scene.DeleteSelectedCameraBookmark());
        Assert.AreEqual(0, fixture.Scene.CameraBookmarks.Count);
        Assert.IsNull(fixture.Scene.SelectedCameraBookmark);
    }

    [TestMethod]
    public void Smooth_view_defers_the_camera_until_the_transition_advances()
    {
        using var fixture = new Fixture();
        fixture.Scene.SmoothView = true;
        var start = new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionPerspective,
            0f, 0f, 0f, 0f, 0f, 10f, 60f, 5f, 0.1f, 1000f);
        fixture.Source.TrySetCameraSnapshot(start);
        var player = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.player"))!;
        fixture.Workspace.Selection.Select(player.Id);

        Assert.IsTrue(fixture.Scene.FocusSelected());
        Assert.IsTrue(fixture.Scene.IsCameraTransitionActive);
        Assert.AreEqual(start, fixture.Source.LastCameraSnapshot);

        fixture.Scene.AdvanceCameraTransition(1.0);
        Assert.IsFalse(fixture.Scene.IsCameraTransitionActive);
        Assert.AreNotEqual(
            start.FocusX, fixture.Source.LastCameraSnapshot!.Value.FocusX);
    }

    [TestMethod]
    public void Normal_orientation_sends_the_picked_surface_basis()
    {
        using var fixture = new Fixture();
        fixture.Scene.Tool = SceneViewportTool.Move;
        fixture.Scene.SetSurfaceNormal(Vector3.UnitZ);
        fixture.Scene.Space = SceneViewportSpace.Normal;

        Assert.IsNotNull(fixture.Source.LastGizmoBasis);
        Assert.AreEqual(1f, fixture.Source.LastGizmoBasis!.Value.Z.Z, 1e-4f);

        fixture.Scene.Space = SceneViewportSpace.World;
        Assert.IsNull(fixture.Source.LastGizmoBasis);
    }

    [TestMethod]
    public void Camera_roll_round_trips_through_the_source()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 5f, 0f, 0f, 10f,
            Roll: 30f);
        fixture.Scene.RefreshCameraSnapshot();
        Assert.AreEqual(30f, fixture.Scene.CameraRoll, 1e-4f);

        fixture.Scene.CameraRoll = 15f;
        Assert.AreEqual(15f, fixture.Source.Camera.Roll, 1e-4f);
    }

    [TestMethod]
    public void Viewport_tools_and_view_ops_are_registered_in_the_shared_router()
    {
        using var fixture = new Fixture();

        Assert.IsTrue(fixture.Workspace.Router.Execute(
            NovaCommandIds.ViewportMoveTool).Success);
        Assert.AreEqual(SceneViewportTool.Move, fixture.Scene.Tool);

        Assert.IsTrue(fixture.Workspace.Router.Execute(
            NovaCommandIds.ViewportRotateTool).Success);
        Assert.AreEqual(SceneViewportTool.Rotate, fixture.Scene.Tool);

        Assert.IsTrue(fixture.Workspace.Router.Execute(
            NovaCommandIds.ViewportScaleTool).Success);
        Assert.AreEqual(SceneViewportTool.Scale, fixture.Scene.Tool);

        Assert.IsTrue(fixture.Workspace.Router.Execute(
            NovaCommandIds.ViewportSelectTool).Success);
        Assert.AreEqual(SceneViewportTool.Select, fixture.Scene.Tool);

        Assert.IsTrue(fixture.Workspace.Router.Execute(
            NovaCommandIds.ViewportCycleSpace).Success);
        Assert.AreEqual(SceneViewportSpace.Local, fixture.Scene.Space);

        Assert.IsTrue(fixture.Workspace.Router.Execute(
            NovaCommandIds.ViewportToggleProjection).Success);
        Assert.IsTrue(fixture.Scene.Orthographic);

        Assert.IsTrue(fixture.Workspace.Router.Execute(
            NovaCommandIds.ViewportToggleMeasure).Success);
        Assert.IsTrue(fixture.Scene.MeasureActive);

        Assert.IsTrue(fixture.Workspace.Router.Execute(
            NovaCommandIds.ViewportFrameAll).Success);
    }

    [TestMethod]
    public void Viewport_tool_commands_are_gated_by_capabilities()
    {
        using var fixture = new Fixture(gizmo: false);

        Assert.IsTrue(fixture.Workspace.Router.CanExecute(
            NovaCommandIds.ViewportSelectTool),
            "select is always available");
        Assert.IsFalse(fixture.Workspace.Router.CanExecute(
            NovaCommandIds.ViewportMoveTool),
            "tool commands must not pretend a gizmo exists");
        Assert.IsFalse(fixture.Workspace.Router.Execute(
            NovaCommandIds.ViewportMoveTool).Success);
        Assert.AreEqual(SceneViewportTool.Select, fixture.Scene.Tool);
    }

    [TestMethod]
    public void Tripod_roll_gesture_wraps_roll_and_leaves_yaw_pitch_untouched()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 8f, 15f, 10f, 10f,
            Roll: 170f);

        Assert.IsTrue(fixture.Scene.RollCamera(30f));
        Assert.AreEqual(-160f, fixture.Source.Camera.Roll, 1e-3f,
            "roll wraps to the same [-180, 180] range as the native camera");
        Assert.AreEqual(15f, fixture.Source.Camera.Yaw, 1e-3f);
        Assert.AreEqual(10f, fixture.Source.Camera.Pitch, 1e-3f);

        Assert.IsTrue(fixture.Scene.RollCamera(-10f));
        Assert.AreEqual(-170f, fixture.Source.Camera.Roll, 1e-3f);

        Assert.IsFalse(fixture.Scene.RollCamera(float.NaN),
            "non-finite roll deltas are ignored");
    }

    [TestMethod]
    public void Local_view_isolates_the_selection_and_restores_on_exit()
    {
        using var fixture = new Fixture();
        Assert.IsFalse(fixture.Scene.LocalView);
        Assert.IsFalse(fixture.Workspace.SceneProjection!.IsIsolating);

        fixture.Workspace.Selection.Clear();
        fixture.Scene.LocalView = true;
        Assert.IsFalse(fixture.Scene.LocalView,
            "Local View needs a selection to isolate");
        Assert.IsFalse(fixture.Workspace.SceneProjection.IsIsolating);

        var player = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.player"))!;
        fixture.Workspace.Selection.Select(player.Id);
        fixture.Scene.LocalView = true;
        Assert.IsTrue(fixture.Scene.LocalView);
        Assert.IsTrue(fixture.Workspace.SceneProjection.IsIsolating);

        fixture.Scene.LocalView = false;
        Assert.IsFalse(fixture.Scene.LocalView);
        Assert.IsFalse(fixture.Workspace.SceneProjection.IsIsolating);
    }

    [TestMethod]
    public void Cursor_pivot_sends_the_explicit_cursor_to_the_backend()
    {
        using var fixture = new Fixture();
        fixture.Scene.PivotMode = SceneViewportPivotMode.Cursor;
        fixture.Scene.CursorX = 1.5;
        fixture.Scene.CursorY = -2.0;
        fixture.Scene.CursorZ = 3.25;

        Assert.IsFalse(fixture.Source.LastGizmoPrimaryPivot,
            "cursor pivot must not fall back to the primary selection");
        Assert.IsTrue(fixture.Source.LastGizmoCursorPivot);
        Assert.AreEqual(
            new Vector3(1.5f, -2f, 3.25f),
            fixture.Source.LastGizmoCursor!.Value);

        fixture.Scene.ResetCursor();
        Assert.AreEqual(Vector3.Zero, fixture.Source.LastGizmoCursor!.Value);

        fixture.Scene.PivotMode = SceneViewportPivotMode.Median;
        Assert.IsFalse(fixture.Source.LastGizmoCursorPivot);
    }

    [TestMethod]
    public void Bounds_pivot_sends_the_selection_aabb_center_to_the_backend()
    {
        using var fixture = new Fixture();
        var player = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.player"))!;
        var enemy = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.enemy"))!;
        fixture.Workspace.Selection.SetSelection(
            new[] { player.Id, enemy.Id }, player.Id);

        fixture.Scene.PivotMode = SceneViewportPivotMode.Bounds;
        Assert.IsTrue(fixture.Source.LastGizmoCursorPivot);
        Assert.IsFalse(fixture.Source.LastGizmoPrimaryPivot);
        // Sprite half extents: player (2.5, 0) and enemy (-3, 1) union to
        // [-3.5..3, -0.5..1.5], whose center is (-0.25, 0.5, 0).
        Assert.AreEqual(new Vector3(-0.25f, 0.5f, 0f),
            fixture.Source.LastGizmoCursor!.Value);

        fixture.Scene.PivotMode = SceneViewportPivotMode.Cursor;
        Assert.AreEqual(fixture.Scene.CursorPosition,
            fixture.Source.LastGizmoCursor!.Value);
    }

    [TestMethod]
    public void Bounds_pivot_refreshes_when_the_selection_changes()
    {
        using var fixture = new Fixture();
        var player = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.player"))!;
        var enemy = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.enemy"))!;

        fixture.Workspace.Selection.SetSelection(
            new[] { player.Id }, player.Id);
        fixture.Scene.PivotMode = SceneViewportPivotMode.Bounds;
        Assert.AreEqual(new Vector3(2.5f, 0f, 0f),
            fixture.Source.LastGizmoCursor!.Value);

        fixture.Workspace.Selection.SetSelection(
            new[] { enemy.Id }, enemy.Id);
        Assert.AreEqual(new Vector3(-3f, 1f, 0f),
            fixture.Source.LastGizmoCursor!.Value,
            "a selection change must refresh the AABB center");
    }

    [TestMethod]
    public void Enclose_selection_is_exposed_to_the_view()
    {
        using var fixture = new Fixture();
        Assert.IsFalse(fixture.Scene.EncloseSelection);
        fixture.Scene.EncloseSelection = true;
        Assert.IsTrue(fixture.Scene.EncloseSelection);
    }

    [TestMethod]
    public void Snap_mode_and_steps_are_exposed_and_clamped()
    {
        using var fixture = new Fixture();
        Assert.AreEqual(SceneViewportSnapMode.Absolute, fixture.Scene.SnapMode);

        fixture.Scene.SnapMode = SceneViewportSnapMode.Incremental;
        Assert.AreEqual("Incremental", fixture.Scene.SnapModeLabel);

        // Face snapping uses the native face-center target and is offered in
        // the snap-mode list rather than being a hidden enum value.
        CollectionAssert.Contains(
            fixture.Scene.SnapModes.ToArray(),
            SceneViewportSnapMode.Face);
        fixture.Scene.SnapMode = SceneViewportSnapMode.Face;
        Assert.AreEqual("Face center", fixture.Scene.SnapModeLabel);

        fixture.Scene.RotationSnapDegrees = 500f;
        Assert.AreEqual(90f, fixture.Scene.RotationSnapDegrees, 1e-4f);
        fixture.Scene.ScaleSnapStep = -1f;
        Assert.AreEqual(0.01f, fixture.Scene.ScaleSnapStep, 1e-4f);
    }

    [TestMethod]
    public void Viewport_enum_display_names_are_localized_for_every_mode()
    {
        var expectedSnap = new Dictionary<SceneViewportSnapMode, string>
        {
            [SceneViewportSnapMode.Absolute] = "Absolute",
            [SceneViewportSnapMode.Incremental] = "Incremental",
            [SceneViewportSnapMode.Surface] = "Surface",
            [SceneViewportSnapMode.Vertex] = "Vertex",
            [SceneViewportSnapMode.Edge] = "Edge",
            [SceneViewportSnapMode.Face] = "Face center",
        };

        foreach (var pair in expectedSnap)
        {
            Assert.AreEqual(pair.Value,
                SceneViewportViewModel.SnapModeDisplayName(pair.Key));
            Assert.AreEqual(pair.Value,
                ViewportEnumLabelConverter.Instance.Convert(
                    pair.Key, typeof(string), null,
                    System.Globalization.CultureInfo.InvariantCulture));
        }

        var expectedPivot = new Dictionary<SceneViewportPivotMode, string>
        {
            [SceneViewportPivotMode.Median] = "Median",
            [SceneViewportPivotMode.Active] = "Active",
            [SceneViewportPivotMode.Individual] = "Individual",
            [SceneViewportPivotMode.Bounds] = "Bounding box center",
            [SceneViewportPivotMode.Cursor] = "3D Cursor",
        };

        foreach (var pair in expectedPivot)
        {
            Assert.AreEqual(pair.Value,
                SceneViewportViewModel.PivotModeDisplayName(pair.Key));
            Assert.AreEqual(pair.Value,
                ViewportEnumLabelConverter.Instance.Convert(
                    pair.Key, typeof(string), null,
                    System.Globalization.CultureInfo.InvariantCulture));
        }

        Assert.IsNull(ViewportEnumLabelConverter.Instance.Convert(
            null, typeof(string), null,
            System.Globalization.CultureInfo.InvariantCulture),
            "non-enum items fall back to no text");
    }

    [TestMethod]
    public void Snap_preferences_persist_and_restore_across_restart()
    {
        using var fixture = new Fixture();
        fixture.Scene.SnapEnabled = true;
        fixture.Scene.SnapMode = SceneViewportSnapMode.Face;
        fixture.Scene.SnapStep = 2f;
        fixture.Scene.RotationSnapDegrees = 45f;
        fixture.Scene.ScaleSnapStep = 0.25f;

        var stored = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(stored, "changing snap preferences writes the layout");
        Assert.IsTrue(stored!.SnapEnabled);
        Assert.AreEqual(5, stored.SnapMode);
        Assert.AreEqual(2f, stored.SnapStep!.Value, 1e-4f);
        Assert.AreEqual(45f, stored.RotationSnapDegrees!.Value, 1e-4f);
        Assert.AreEqual(0.25f, stored.ScaleSnapStep!.Value, 1e-4f);

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.IsTrue(restored.SnapEnabled);
        Assert.AreEqual(SceneViewportSnapMode.Face, restored.SnapMode);
        Assert.AreEqual(2f, restored.SnapStep, 1e-4f);
        Assert.AreEqual(45f, restored.RotationSnapDegrees, 1e-4f);
        Assert.AreEqual(0.25f, restored.ScaleSnapStep, 1e-4f);

        // Turning snap back off and resetting the steps to their defaults
        // collapses the block so the layout stays free of empty state.
        restored.SnapEnabled = false;
        restored.SnapMode = SceneViewportSnapMode.Absolute;
        restored.SnapStep = 0.25f;
        restored.RotationSnapDegrees = 15f;
        restored.ScaleSnapStep = 0.1f;
        Assert.IsNull(fixture.Workspace.Layout.Viewport?.SnapEnabled);
        Assert.IsNull(fixture.Workspace.Layout.Viewport?.SnapMode);
        Assert.IsNull(fixture.Workspace.Layout.Viewport?.SnapStep);
    }

    [TestMethod]
    public void Orthographic_size_round_trips_through_the_camera_source()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionOrthographic, 60f, 5f, 0f, 0f, 10f);

        fixture.Scene.OrthographicSize = 12.5f;

        Assert.AreEqual(1, fixture.Source.SetCameraCalls);
        Assert.AreEqual(12.5f, fixture.Source.Camera.OrthographicSize, 1e-4f);

        fixture.Scene.OrthographicSize = 1000f;
        Assert.AreEqual(500f, fixture.Source.Camera.OrthographicSize, 1e-4f);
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

        fixture.Scene.RenderMode = "X-Ray";
        Assert.AreEqual(SceneViewportRenderMode.XRay, fixture.Source.LastViewMode);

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

        fixture.Scene.ShowNormalOverlay = true;
        Assert.AreEqual(71, fixture.Source.LastOverlayMask,
            "normals are bit 6, separate from the selection-hide bit 5");
    }

    [TestMethod]
    public void Focus_selected_writes_the_node_position_into_a_camera_snapshot()
    {
        using var fixture = new Fixture();
        var player = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.player"))!;
        fixture.Workspace.Selection.Select(player.Id);

        Assert.IsTrue(fixture.Scene.FocusSelected());
        Assert.IsNotNull(fixture.Source.LastCameraSnapshot);
        var snapshot = fixture.Source.LastCameraSnapshot!.Value;
        Assert.AreEqual(
            (float)Convert.ToDouble(player.GetProperty("position.x")),
            snapshot.FocusX, 1e-4f);
        Assert.AreEqual(
            (float)Convert.ToDouble(player.GetProperty("position.y")),
            snapshot.FocusY, 1e-4f);
        Assert.AreEqual(
            (float)Convert.ToDouble(player.GetProperty("position.z")),
            snapshot.FocusZ, 1e-4f);
    }

    [TestMethod]
    public void Frame_selected_uses_the_selection_bounds_not_a_fixed_distance()
    {
        using var fixture = new Fixture();
        var player = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.player"))!;
        player.SetProperty("scale.x", 100d);
        player.SetProperty("scale.y", 100d);
        player.SetProperty("scale.z", 100d);
        fixture.Workspace.Selection.Select(player.Id);

        Assert.IsTrue(fixture.Scene.FocusSelected());
        var snapshot = fixture.Source.LastCameraSnapshot!.Value;
        Assert.AreEqual(
            (float)Convert.ToDouble(player.GetProperty("position.x")),
            snapshot.FocusX, 1e-4f,
            "the single selection still focuses its own origin");
        Assert.IsTrue(snapshot.Distance > 40f,
            "the distance must follow the 100-unit bounds, not the fixed 8");
    }

    [TestMethod]
    public void Empty_space_create_places_the_entity_at_the_surface_hit()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = new ViewportPickDetail(
            0, 0, 2f, 3f, 4f, 0f, 1f, 0f, 0f, Valid: true);
        var before = fixture.Workspace.Document.Root.Children.Count;

        Assert.IsTrue(fixture.Scene.PlaceEntityAt(10d, 20d, renderScale: 1d));

        Assert.AreEqual(before + 1,
            fixture.Workspace.Document.Root.Children.Count);
        var created = fixture.Workspace.Document.Find(
            fixture.Workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(2d, Convert.ToDouble(created.GetProperty("position.x")));
        Assert.AreEqual(3d, Convert.ToDouble(created.GetProperty("position.y")));
        Assert.AreEqual(4d, Convert.ToDouble(created.GetProperty("position.z")));
    }

    [TestMethod]
    public void Asset_drop_places_the_asset_entity_at_the_surface_hit()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = new ViewportPickDetail(
            0, 0, 2f, 3f, 4f, 0f, 1f, 0f, 0f, Valid: true);
        var before = fixture.Workspace.Document.Root.Children.Count;

        Assert.IsTrue(fixture.Scene.PlaceAssetAt(
            "meshes/box.glb", 10d, 20d, renderScale: 1d));

        Assert.AreEqual(before + 1,
            fixture.Workspace.Document.Root.Children.Count);
        var created = fixture.Workspace.Document.Find(
            fixture.Workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual("meshes/box.glb",
            created.GetProperty("mesh.asset"));
        Assert.IsFalse(created.HasProperty("sprite.asset"));
        Assert.AreEqual(2d, Convert.ToDouble(created.GetProperty("position.x")));
        Assert.AreEqual(3d, Convert.ToDouble(created.GetProperty("position.y")));
        Assert.AreEqual(4d, Convert.ToDouble(created.GetProperty("position.z")));

        // The drop is a single undo entry: it removes the asset entity whole.
        fixture.Workspace.History.Undo();
        Assert.AreEqual(before,
            fixture.Workspace.Document.Root.Children.Count);
    }

    [TestMethod]
    public void Material_drop_assigns_the_override_on_the_mesh_under_the_pointer()
    {
        using var fixture = new Fixture();
        var meshNode = AddMeshEntity(fixture);
        fixture.Source.PickDetail = new ViewportPickDetail(
            0, NativeIdFor(fixture, meshNode.Id), 2f, 3f, 4f,
            0f, 1f, 0f, 0f, Valid: true);

        var before = fixture.Workspace.Document.Root.Children.Count;
        const string material = "materials/steel.material";
        Assert.IsTrue(fixture.Scene.CanDropAssetAt(material, 10d, 20d, 1d));
        Assert.IsTrue(fixture.Scene.DropAssetAt(material, 10d, 20d, 1d));

        Assert.AreEqual(material, meshNode.GetProperty("mesh.material"));
        Assert.AreEqual(before,
            fixture.Workspace.Document.Root.Children.Count,
            "a Material override must not create a standalone entity");
        Assert.AreEqual(
            NovaStrings.Format("viewport.drop.material-assigned",
                "steel.material", meshNode.Name),
            fixture.Scene.DeltaText);

        // The assignment is the same single undo entry as the Hierarchy drop.
        fixture.Workspace.History.Undo();
        Assert.AreEqual(string.Empty, meshNode.GetProperty("mesh.material"));
    }

    [TestMethod]
    public void Material_drop_rejects_targets_without_a_mesh_component()
    {
        using var fixture = new Fixture();
        var sprite = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.player"))!;
        fixture.Source.PickDetail = new ViewportPickDetail(
            0, NativeIdFor(fixture, sprite.Id), 1f, 2f, 3f,
            0f, 1f, 0f, 0f, Valid: true);

        Assert.IsFalse(fixture.Scene.CanDropAssetAt(
            "materials/steel.material", 10d, 20d, 1d));
        Assert.IsFalse(fixture.Scene.DropAssetAt(
            "materials/steel.material", 10d, 20d, 1d));
        Assert.AreEqual(
            NovaStrings.Get("viewport.drop.material-needs-mesh"),
            fixture.Scene.DeltaText);
        Assert.IsNull(sprite.GetProperty("mesh.material"));
    }

    [TestMethod]
    public void Material_drop_on_empty_space_reports_a_mesh_target()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = null;

        Assert.IsFalse(fixture.Scene.CanDropAssetAt(
            "materials/steel.material", 10d, 20d, 1d));
        Assert.IsFalse(fixture.Scene.DropAssetAt(
            "materials/steel.material", 10d, 20d, 1d));
        Assert.AreEqual(
            NovaStrings.Get("viewport.drop.material-needs-mesh"),
            fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Non_material_drop_still_creates_an_entity()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = new ViewportPickDetail(
            0, 0, 2f, 3f, 4f, 0f, 1f, 0f, 0f, Valid: true);
        var before = fixture.Workspace.Document.Root.Children.Count;

        Assert.IsTrue(fixture.Scene.DropAssetAt(
            "meshes/box.glb", 10d, 20d, 1d));

        Assert.AreEqual(before + 1,
            fixture.Workspace.Document.Root.Children.Count);
    }

    private static SceneNode AddMeshEntity(Fixture fixture)
    {
        var result = fixture.Workspace.AddEntityFromAsset(
            "meshes/box.glb",
            parentId: fixture.Workspace.Document.Root.Id);
        Assert.IsTrue(result.Success, result.Message);
        return fixture.Workspace.Document.Find(
            fixture.Workspace.Document.Root.Children[^1].Id)!;
    }

    private static ulong NativeIdFor(Fixture fixture, Nova.UI.UiId id)
    {
        var projection = fixture.Workspace.SceneProjection!;
        projection.Identity.Rebuild(fixture.Workspace.Document);
        Assert.IsTrue(projection.TryGetNativeId(id, out var nativeId));
        return nativeId;
    }

    [TestMethod]
    public void Empty_space_create_honors_the_active_snap_mode()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = new ViewportPickDetail(
            0, 0, 2.2f, 3.2f, 4.2f, 0f, 1f, 0f, 0f, Valid: true);
        fixture.Source.SnapDetail = new ViewportSnapDetail(
            0, 0, 2.2f, 3.2f, 4.2f, 0f, 1f, 0f,
            7f, 8f, 9f,
            1f, 0f, 0f, 2f, 0f, 0f,
            0.5f, 0.5f, 0.5f,
            1f, 0, Valid: true);
        fixture.Scene.SnapEnabled = true;
        fixture.Scene.SnapMode = SceneViewportSnapMode.Absolute;
        fixture.Scene.SnapStep = 0.5f;

        Assert.IsTrue(fixture.Scene.PlaceEntityAt(10d, 20d, renderScale: 1d));
        var absolute = fixture.Workspace.Document.Find(
            fixture.Workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(2d, Convert.ToDouble(absolute.GetProperty("position.x")));
        Assert.AreEqual(3d, Convert.ToDouble(absolute.GetProperty("position.y")));
        Assert.AreEqual(4d, Convert.ToDouble(absolute.GetProperty("position.z")));

        fixture.Scene.SnapMode = SceneViewportSnapMode.Vertex;
        Assert.IsTrue(fixture.Scene.PlaceEntityAt(10d, 20d, renderScale: 1d));
        var vertex = fixture.Workspace.Document.Find(
            fixture.Workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(7d, Convert.ToDouble(vertex.GetProperty("position.x")));
        Assert.AreEqual(8d, Convert.ToDouble(vertex.GetProperty("position.y")));
        Assert.AreEqual(9d, Convert.ToDouble(vertex.GetProperty("position.z")));
    }

    [TestMethod]
    public void Empty_space_create_falls_back_to_the_3d_cursor_without_a_hit()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = null;
        fixture.Scene.CursorX = 5d;
        fixture.Scene.CursorY = 6d;
        fixture.Scene.CursorZ = 7d;

        Assert.IsTrue(fixture.Scene.PlaceEntityAt(1d, 2d, renderScale: 1d));

        var created = fixture.Workspace.Document.Find(
            fixture.Workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(5d, Convert.ToDouble(created.GetProperty("position.x")));
        Assert.AreEqual(6d, Convert.ToDouble(created.GetProperty("position.y")));
        Assert.AreEqual(7d, Convert.ToDouble(created.GetProperty("position.z")));
        Assert.AreEqual(
            NovaStrings.Get("viewport.place.cursor-fallback"),
            fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Preview_placement_matches_the_snapped_drop_point()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = new ViewportPickDetail(
            0, 0, 2.2f, 3.2f, 4.2f, 0f, 1f, 0f, 0f, Valid: true);
        fixture.Source.SnapDetail = new ViewportSnapDetail(
            0, 0, 2.2f, 3.2f, 4.2f, 0f, 1f, 0f,
            7f, 8f, 9f,
            1f, 0f, 0f, 2f, 0f, 0f,
            0.5f, 0.5f, 0.5f,
            1f, 0, Valid: true);
        fixture.Scene.SnapEnabled = true;
        fixture.Scene.SnapMode = SceneViewportSnapMode.Vertex;

        Assert.IsTrue(fixture.Scene.TryResolvePreviewPlacement(
            10d, 20d, renderScale: 1d, out var position, out _));

        Assert.AreEqual(7f, position.X, 1e-4f);
        Assert.AreEqual(8f, position.Y, 1e-4f);
        Assert.AreEqual(9f, position.Z, 1e-4f);
    }

    [TestMethod]
    public void Preview_placement_reports_the_3d_cursor_fallback()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = null;
        fixture.Scene.CursorX = 5d;
        fixture.Scene.CursorY = 6d;
        fixture.Scene.CursorZ = 7d;

        Assert.IsFalse(fixture.Scene.TryResolvePreviewPlacement(
            10d, 20d, renderScale: 1d, out var position, out _));

        Assert.AreEqual(5f, position.X, 1e-4f);
        Assert.AreEqual(6f, position.Y, 1e-4f);
        Assert.AreEqual(7f, position.Z, 1e-4f);
    }

    [TestMethod]
    public void Set_cursor_at_a_surface_hit_moves_the_authored_cursor_without_undo()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = new ViewportPickDetail(
            0, 0, 2f, 3f, 4f, 0f, 1f, 0f, 0f, Valid: true);
        var undoBefore = fixture.Workspace.History.UndoCount;

        Assert.IsTrue(fixture.Scene.SetCursorAt(10d, 20d, renderScale: 1d));

        Assert.AreEqual(2d, fixture.Scene.CursorX);
        Assert.AreEqual(3d, fixture.Scene.CursorY);
        Assert.AreEqual(4d, fixture.Scene.CursorZ);
        Assert.AreEqual(undoBefore, fixture.Workspace.History.UndoCount);
        Assert.AreEqual(
            NovaStrings.Format("viewport.cursor.set", 2d, 3d, 4d),
            fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Set_cursor_reports_a_no_hit_instead_of_inventing_depth()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = null;
        fixture.Scene.CursorX = 5d;
        fixture.Scene.CursorY = 6d;
        fixture.Scene.CursorZ = 7d;

        Assert.IsFalse(fixture.Scene.SetCursorAt(1d, 2d, renderScale: 1d));
        Assert.AreEqual(5d, fixture.Scene.CursorX);
        Assert.AreEqual(6d, fixture.Scene.CursorY);
        Assert.AreEqual(7d, fixture.Scene.CursorZ);
        Assert.AreEqual(
            NovaStrings.Get("viewport.cursor.no-hit"),
            fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Cursor_round_trips_through_the_workspace_viewport_state()
    {
        using var fixture = new Fixture();
        var state = new ViewportWorkspaceState
        {
            CursorX = 1.5f,
            CursorY = 2.5f,
            CursorZ = 3.5f,
        };

        fixture.Scene.ApplyWorkspaceViewportState(state);
        Assert.AreEqual(1.5d, fixture.Scene.CursorX, 1e-6);
        Assert.AreEqual(2.5d, fixture.Scene.CursorY, 1e-6);
        Assert.AreEqual(3.5d, fixture.Scene.CursorZ, 1e-6);

        fixture.Scene.CursorX = 4.5d;
        fixture.Scene.CursorY = 5.5d;
        fixture.Scene.CursorZ = 6.5d;
        fixture.Scene.PersistViewportState();

        var persisted = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(persisted);
        Assert.AreEqual(4.5f, persisted!.CursorX!.Value, 1e-4f);
        Assert.AreEqual(5.5f, persisted.CursorY!.Value, 1e-4f);
        Assert.AreEqual(6.5f, persisted.CursorZ!.Value, 1e-4f);

        var captured = fixture.Scene.CaptureWorkspaceViewportState();
        Assert.AreEqual(4.5f, captured!.CursorX!.Value, 1e-4f);
        Assert.AreEqual(5.5f, captured.CursorY!.Value, 1e-4f);
        Assert.AreEqual(6.5f, captured.CursorZ!.Value, 1e-4f);
    }

    [TestMethod]
    public void Cursor_to_selected_moves_the_cursor_to_the_selection_center()
    {
        using var fixture = new Fixture();
        var player = fixture.Workspace.Document.Find(new UiId("entity.player"))!;
        player.SetProperty("position.x", 1.5d);
        player.SetProperty("position.y", 2.5d);
        player.SetProperty("position.z", 3.5d);
        fixture.Workspace.Selection.Select(player.Id);
        var undoBefore = fixture.Workspace.History.UndoCount;

        Assert.IsTrue(fixture.Scene.SnapCursorToSelection());

        Assert.AreEqual(1.5d, fixture.Scene.CursorX, 1e-6);
        Assert.AreEqual(2.5d, fixture.Scene.CursorY, 1e-6);
        Assert.AreEqual(3.5d, fixture.Scene.CursorZ, 1e-6);
        Assert.AreEqual(undoBefore, fixture.Workspace.History.UndoCount);
        Assert.AreEqual(
            NovaStrings.Get("viewport.cursor.to-selected.done"),
            fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Cursor_to_selected_requires_a_selection()
    {
        using var fixture = new Fixture();
        fixture.Workspace.Selection.Clear();
        fixture.Scene.CursorX = 5d;
        fixture.Scene.CursorY = 6d;
        fixture.Scene.CursorZ = 7d;

        Assert.IsFalse(fixture.Scene.SnapCursorToSelection());
        Assert.AreEqual(5d, fixture.Scene.CursorX);
        Assert.AreEqual(6d, fixture.Scene.CursorY);
        Assert.AreEqual(7d, fixture.Scene.CursorZ);
        Assert.AreEqual(
            NovaStrings.Get("viewport.cursor.to-selected.requires-selection"),
            fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Cursor_to_selected_command_is_gated_by_selection()
    {
        using var fixture = new Fixture();
        fixture.Workspace.Selection.Select(
            new UiId("entity.player"));
        Assert.IsTrue(fixture.Workspace.Execute(
            NovaCommandIds.ViewportCursorToSelected).Success);

        fixture.Workspace.Selection.Clear();
        Assert.IsFalse(fixture.Workspace.Execute(
            NovaCommandIds.ViewportCursorToSelected).Success);
    }

    [TestMethod]
    public void Cursor_to_active_uses_the_primary_entity_origin()
    {
        using var fixture = new Fixture();
        var player = fixture.Workspace.Document.Find(new UiId("entity.player"))!;
        var enemy = fixture.Workspace.Document.Find(new UiId("entity.enemy"))!;
        fixture.Workspace.Selection.SetSelection(
            new[] { player.Id, enemy.Id }, enemy.Id);
        var undoBefore = fixture.Workspace.History.UndoCount;

        Assert.IsTrue(fixture.Scene.SnapCursorToActive());

        Assert.AreEqual(-3d, fixture.Scene.CursorX, 1e-6);
        Assert.AreEqual(1d, fixture.Scene.CursorY, 1e-6);
        Assert.AreEqual(0d, fixture.Scene.CursorZ, 1e-6);
        Assert.AreEqual(undoBefore, fixture.Workspace.History.UndoCount);
        Assert.AreEqual(
            NovaStrings.Get("viewport.cursor.to-active.done"),
            fixture.Scene.DeltaText);

        // The bounds-center command still targets the group center, so the two
        // cursor placements are genuinely different on a multi-selection.
        Assert.IsTrue(fixture.Scene.SnapCursorToSelection());
        Assert.AreNotEqual(-3d, fixture.Scene.CursorX);
    }

    [TestMethod]
    public void Cursor_to_active_requires_a_selection()
    {
        using var fixture = new Fixture();
        fixture.Workspace.Selection.Clear();
        fixture.Scene.CursorX = 5d;
        fixture.Scene.CursorY = 6d;
        fixture.Scene.CursorZ = 7d;

        Assert.IsFalse(fixture.Scene.SnapCursorToActive());
        Assert.AreEqual(5d, fixture.Scene.CursorX);
        Assert.AreEqual(6d, fixture.Scene.CursorY);
        Assert.AreEqual(7d, fixture.Scene.CursorZ);
        Assert.AreEqual(
            NovaStrings.Get("viewport.cursor.to-active.requires-selection"),
            fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Cursor_to_active_command_is_gated_by_selection()
    {
        using var fixture = new Fixture();
        fixture.Workspace.Selection.Select(new UiId("entity.player"));
        Assert.IsTrue(fixture.Workspace.Execute(
            NovaCommandIds.ViewportCursorToActive).Success);

        fixture.Workspace.Selection.Clear();
        Assert.IsFalse(fixture.Workspace.Execute(
            NovaCommandIds.ViewportCursorToActive).Success);
    }

    [TestMethod]
    public void Cursor_to_median_uses_the_mean_of_the_world_origins()
    {
        using var fixture = new Fixture();
        var player = fixture.Workspace.Document.Find(new UiId("entity.player"))!;
        var enemy = fixture.Workspace.Document.Find(new UiId("entity.enemy"))!;
        var light = fixture.Workspace.Document.Find(new UiId("entity.key-light"))!;
        player.SetProperty("position.x", 0d);
        player.SetProperty("position.y", 0d);
        player.SetProperty("position.z", 0d);
        enemy.SetProperty("position.x", 4d);
        enemy.SetProperty("position.y", 2d);
        enemy.SetProperty("position.z", 6d);
        light.SetProperty("position.x", 10d);
        light.SetProperty("position.y", 0d);
        light.SetProperty("position.z", 0d);
        fixture.Workspace.Selection.SetSelection(
            new[] { player.Id, enemy.Id, light.Id }, player.Id);
        var undoBefore = fixture.Workspace.History.UndoCount;

        Assert.IsTrue(fixture.Scene.SnapCursorToMedianOrigins());

        // Mean of origins: x = (0 + 4 + 10) / 3, y = (0 + 2 + 0) / 3, z = 2.
        // A component-wise statistic, the AABB center and the active origin
        // (the player at 0,0,0) would all land elsewhere.
        Assert.AreEqual(14d / 3d, fixture.Scene.CursorX, 1e-6);
        Assert.AreEqual(2d / 3d, fixture.Scene.CursorY, 1e-6);
        Assert.AreEqual(2d, fixture.Scene.CursorZ, 1e-6);
        Assert.AreEqual(undoBefore, fixture.Workspace.History.UndoCount);
        Assert.AreEqual(
            NovaStrings.Get("viewport.cursor.to-median.done"),
            fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Cursor_to_median_requires_a_selection()
    {
        using var fixture = new Fixture();
        fixture.Workspace.Selection.Clear();
        fixture.Scene.CursorX = 5d;
        fixture.Scene.CursorY = 6d;
        fixture.Scene.CursorZ = 7d;

        Assert.IsFalse(fixture.Scene.SnapCursorToMedianOrigins());
        Assert.AreEqual(5d, fixture.Scene.CursorX);
        Assert.AreEqual(6d, fixture.Scene.CursorY);
        Assert.AreEqual(7d, fixture.Scene.CursorZ);
        Assert.AreEqual(
            NovaStrings.Get("viewport.cursor.to-median.requires-selection"),
            fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Cursor_to_median_command_is_gated_by_selection()
    {
        using var fixture = new Fixture();
        fixture.Workspace.Selection.Select(new UiId("entity.player"));
        Assert.IsTrue(fixture.Workspace.Execute(
            NovaCommandIds.ViewportCursorToMedian).Success);

        fixture.Workspace.Selection.Clear();
        Assert.IsFalse(fixture.Workspace.Execute(
            NovaCommandIds.ViewportCursorToMedian).Success);
    }

    [TestMethod]
    public void Cursor_to_grid_rounds_each_axis_to_the_grid_cell()
    {
        using var fixture = new Fixture();
        fixture.Scene.GridCellSize = 0.5d;
        fixture.Scene.CursorX = 1.2d;
        fixture.Scene.CursorY = -2.7d;
        fixture.Scene.CursorZ = 0.4d;
        var undoBefore = fixture.Workspace.History.UndoCount;

        Assert.IsTrue(fixture.Scene.SnapCursorToGrid());

        Assert.AreEqual(1d, fixture.Scene.CursorX, 1e-6);
        Assert.AreEqual(-2.5d, fixture.Scene.CursorY, 1e-6);
        Assert.AreEqual(0.5d, fixture.Scene.CursorZ, 1e-6);
        Assert.AreEqual(undoBefore, fixture.Workspace.History.UndoCount);
        Assert.AreEqual(
            NovaStrings.Get("viewport.cursor.to-grid.done"),
            fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Cursor_to_grid_command_snaps_the_authored_cursor()
    {
        using var fixture = new Fixture();
        fixture.Scene.GridCellSize = 1d;
        fixture.Scene.CursorX = 1.9d;
        fixture.Scene.CursorY = -0.6d;
        fixture.Scene.CursorZ = 2.2d;

        Assert.IsTrue(fixture.Workspace.Execute(
            NovaCommandIds.ViewportCursorToGrid).Success);

        Assert.AreEqual(2d, fixture.Scene.CursorX, 1e-6);
        Assert.AreEqual(-1d, fixture.Scene.CursorY, 1e-6);
        Assert.AreEqual(2d, fixture.Scene.CursorZ, 1e-6);
    }

    [TestMethod]
    public void Selection_commands_route_select_all_invert_and_none()
    {
        using var fixture = new Fixture();
        fixture.Workspace.Selection.Clear();

        Assert.IsTrue(fixture.Workspace.Execute(
            NovaCommandIds.ViewportSelectAll).Success);
        Assert.IsTrue(fixture.Workspace.Selection.SelectedIds.Count > 0);

        Assert.IsTrue(fixture.Workspace.Execute(
            NovaCommandIds.ViewportInvertSelection).Success);
        Assert.AreEqual(0, fixture.Workspace.Selection.SelectedIds.Count,
            "inverting a full selection must deselect every visible row");

        Assert.IsTrue(fixture.Workspace.Execute(
            NovaCommandIds.ViewportSelectAll).Success);
        Assert.IsTrue(fixture.Workspace.Selection.SelectedIds.Count > 0);

        Assert.IsTrue(fixture.Workspace.Execute(
            NovaCommandIds.ViewportSelectNone).Success);
        Assert.AreEqual(0, fixture.Workspace.Selection.SelectedIds.Count);
    }

    [TestMethod]
    public void Cursor_to_world_origin_command_resets_the_authored_cursor()
    {
        using var fixture = new Fixture();
        fixture.Scene.CursorX = 5d;
        fixture.Scene.CursorY = 6d;
        fixture.Scene.CursorZ = 7d;
        var undoBefore = fixture.Workspace.History.UndoCount;

        Assert.IsTrue(fixture.Workspace.Execute(
            NovaCommandIds.ViewportCursorToWorldOrigin).Success);

        Assert.AreEqual(0d, fixture.Scene.CursorX);
        Assert.AreEqual(0d, fixture.Scene.CursorY);
        Assert.AreEqual(0d, fixture.Scene.CursorZ);
        Assert.AreEqual(undoBefore, fixture.Workspace.History.UndoCount);
    }

    [TestMethod]
    public void Asset_drop_honors_the_active_snap_mode()
    {
        using var fixture = new Fixture();
        fixture.Source.PickDetail = new ViewportPickDetail(
            0, 0, 2.2f, 3.2f, 4.2f, 0f, 1f, 0f, 0f, Valid: true);
        fixture.Source.SnapDetail = new ViewportSnapDetail(
            0, 0, 2.2f, 3.2f, 4.2f, 0f, 1f, 0f,
            7f, 8f, 9f,
            1f, 0f, 0f, 2f, 0f, 0f,
            0.5f, 0.5f, 0.5f,
            1f, 0, Valid: true);
        fixture.Scene.SnapEnabled = true;
        fixture.Scene.SnapMode = SceneViewportSnapMode.Vertex;

        Assert.IsTrue(fixture.Scene.PlaceAssetAt(
            "meshes/box.glb", 10d, 20d, renderScale: 1d));

        var created = fixture.Workspace.Document.Find(
            fixture.Workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(7d, Convert.ToDouble(created.GetProperty("position.x")));
        Assert.AreEqual(8d, Convert.ToDouble(created.GetProperty("position.y")));
        Assert.AreEqual(9d, Convert.ToDouble(created.GetProperty("position.z")));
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
    public void Camera_axis_presets_support_the_opposite_side()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 8f, 0f, 0f, 10f);

        fixture.Scene.SetCameraAxis(0, negative: true);
        Assert.AreEqual(180f, fixture.Source.Camera.Yaw, 1e-3f);
        Assert.AreEqual(0f, fixture.Source.Camera.Pitch, 1e-3f);
        Assert.AreEqual("Opposite axis view: X", fixture.Scene.DeltaText);

        fixture.Scene.SetCameraAxis(2, negative: true);
        Assert.AreEqual(-90f, fixture.Source.Camera.Yaw, 1e-3f);
        Assert.AreEqual(0f, fixture.Source.Camera.Pitch, 1e-3f);

        fixture.Scene.SetCameraAxis(1, negative: true);
        Assert.AreEqual(0f, fixture.Source.Camera.Yaw, 1e-3f);
        Assert.AreEqual(89.9f, fixture.Source.Camera.Pitch, 1e-3f);
    }

    [TestMethod]
    public void Numpad_orbit_steps_clamp_pitch_and_wrap_yaw()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 8f, 0f, 0f, 10f);

        Assert.IsTrue(fixture.Scene.OrbitCamera(0f, 120f));
        Assert.AreEqual(89f, fixture.Source.Camera.Pitch, 1e-3f);

        Assert.IsTrue(fixture.Scene.OrbitCamera(200f, 0f));
        Assert.AreEqual(-160f, fixture.Source.Camera.Yaw, 1e-3f);

        Assert.IsTrue(fixture.Scene.OrbitCamera(-15f, -15f));
        Assert.AreEqual(-175f, fixture.Source.Camera.Yaw, 1e-3f);
        Assert.AreEqual(74f, fixture.Source.Camera.Pitch, 1e-3f);
    }

    [TestMethod]
    public void Numpad_five_toggles_the_projection_and_reports_it()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 8f, 0f, 0f, 10f);

        Assert.IsTrue(fixture.Scene.ToggleProjection());
        Assert.AreEqual(ViewportCameraState.ProjectionOrthographic,
            fixture.Source.Camera.Projection);
        Assert.AreEqual("Orthographic", fixture.Scene.DeltaText);

        Assert.IsTrue(fixture.Scene.ToggleProjection());
        Assert.AreEqual(ViewportCameraState.ProjectionPerspective,
            fixture.Source.Camera.Projection);
        Assert.AreEqual("Perspective", fixture.Scene.DeltaText);
    }

    [TestMethod]
    public void Auto_perspective_returns_to_perspective_when_keyboard_orbit_leaves_an_axis_view()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 8f, 0f, 0f, 10f);

        Assert.IsFalse(fixture.Scene.AutoPerspective);
        fixture.Scene.AutoPerspective = true;
        fixture.Scene.SetCameraAxis(0);
        Assert.IsTrue(fixture.Scene.Orthographic);

        Assert.IsTrue(fixture.Scene.OrbitCamera(0f, -15f));
        Assert.AreEqual(ViewportCameraState.ProjectionPerspective,
            fixture.Source.Camera.Projection);
        Assert.IsFalse(fixture.Scene.Orthographic);
    }

    [TestMethod]
    public void Auto_perspective_off_keeps_an_orthographic_orbit_orthographic()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 8f, 0f, 0f, 10f);

        fixture.Scene.SetCameraAxis(0);
        Assert.IsTrue(fixture.Scene.OrbitCamera(0f, -15f));
        Assert.AreEqual(ViewportCameraState.ProjectionOrthographic,
            fixture.Source.Camera.Projection);
        Assert.IsTrue(fixture.Scene.Orthographic);
    }

    [TestMethod]
    public void Auto_perspective_returns_to_orthographic_when_a_step_lands_on_an_axis_view()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 8f, 0f, -15f, 10f);
        fixture.Scene.AutoPerspective = true;

        Assert.IsTrue(fixture.Scene.OrbitCamera(0f, 15f));
        Assert.AreEqual(ViewportCameraState.ProjectionOrthographic,
            fixture.Source.Camera.Projection);
        Assert.IsTrue(fixture.Scene.Orthographic);
    }

    [TestMethod]
    public void Auto_perspective_detects_a_native_mouse_orbit_while_polling()
    {
        using var fixture = new Fixture();
        var camera = new ViewportCameraState(
            ViewportCameraState.ProjectionOrthographic, 60f, 8f, 30f, 20f, 10f);
        fixture.Source.Camera = camera;
        fixture.Scene.RefreshCameraSnapshot();
        fixture.Scene.AutoPerspective = true;

        // A camera that merely sits in an off-axis orthographic orientation is
        // not an orbit: polling it again must not change the projection.
        var writes = fixture.Source.SetCameraCalls;
        fixture.Scene.RefreshCameraSnapshot();
        Assert.AreEqual(ViewportCameraState.ProjectionOrthographic,
            fixture.Source.Camera.Projection);
        Assert.AreEqual(writes, fixture.Source.SetCameraCalls);

        // Mouse orbit is native-owned, so a yaw change observed while polling
        // is the signal that auto perspective has to act on.
        fixture.Source.Camera = camera with { Yaw = 45f };
        fixture.Scene.RefreshCameraSnapshot();

        Assert.AreEqual(ViewportCameraState.ProjectionPerspective,
            fixture.Source.Camera.Projection);
        Assert.IsFalse(fixture.Scene.Orthographic);
        Assert.AreEqual(writes + 1, fixture.Source.SetCameraCalls);
    }

    [TestMethod]
    public void Quad_view_seeds_standard_panes_and_routes_edits_to_the_active_slot()
    {
        using var fixture = new Fixture(quadLayout: true);
        fixture.Source.TrySetCameraSnapshot(new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionPerspective,
            0f, 0f, 0f, 0f, 0f, 10f, 60f, 5f, 0.1f, 1000f));
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 5f, 0f, 0f, 10f);

        Assert.IsTrue(fixture.Scene.SupportsViewportLayout);
        Assert.IsFalse(fixture.Scene.QuadView);
        Assert.AreEqual(1, fixture.Scene.ActiveViewportSlot);

        fixture.Scene.QuadView = true;
        Assert.IsTrue(fixture.Scene.QuadView);
        Assert.IsTrue(fixture.Source.LastQuadLayout);
        Assert.AreEqual(1, fixture.Source.LastActiveSlot);

        // Seed panes 2..4 read as Top / Front / Right, matching Numpad 7/1/3.
        Assert.IsTrue(fixture.Source.SlotCameras.TryGetValue(2, out var top));
        Assert.AreEqual(0f, top.Yaw, 1e-2f);
        Assert.AreEqual(-89.9f, top.Pitch, 1e-2f);
        Assert.IsTrue(fixture.Source.SlotCameras.TryGetValue(3, out var front));
        Assert.AreEqual(0f, front.Yaw, 1e-2f);
        Assert.AreEqual(0f, front.Pitch, 1e-2f);
        Assert.IsTrue(fixture.Source.SlotCameras.TryGetValue(4, out var right));
        Assert.AreEqual(90f, right.Yaw, 1e-2f);

        fixture.Scene.ActiveViewportSlot = 2;
        Assert.AreEqual(2, fixture.Source.LastActiveSlot);

        var liveWrites = fixture.Source.SetCameraCalls;
        fixture.Scene.FieldOfView = 95;
        Assert.IsTrue(fixture.Source.SlotCameras.TryGetValue(2, out var slot2));
        Assert.AreEqual(95f, slot2.FieldOfView, 1e-3f);
        Assert.AreEqual(liveWrites, fixture.Source.SetCameraCalls,
            "slot-2 edits must not touch the live camera");

        fixture.Scene.Orthographic = true;
        Assert.AreEqual(ViewportCameraState.ProjectionOrthographic,
            fixture.Source.SlotCameras[2].Projection);

        fixture.Scene.ActiveViewportSlot = 1;
        fixture.Scene.FieldOfView = 90;
        Assert.AreEqual(90f, fixture.Source.Camera.FieldOfView, 1e-3f);
        Assert.IsTrue(fixture.Source.SetCameraCalls > liveWrites,
            "slot-1 edits go through the live camera path");

        fixture.Scene.QuadView = false;
        Assert.IsFalse(fixture.Scene.QuadView);
        Assert.IsFalse(fixture.Source.LastQuadLayout);
    }

    [TestMethod]
    public void Focus_selected_in_quad_view_frames_the_active_pane_camera()
    {
        using var fixture = new Fixture(quadLayout: true);
        fixture.Source.TrySetCameraSnapshot(new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionPerspective,
            0f, 0f, 0f, 0f, 0f, 10f, 60f, 5f, 0.1f, 1000f));
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective, 60f, 5f, 0f, 0f, 10f);
        fixture.Scene.QuadView = true;
        fixture.Scene.ActiveViewportSlot = 2;

        var player = fixture.Workspace.Document.Find(
            new Nova.UI.UiId("entity.player"))!;
        fixture.Workspace.Selection.Select(player.Id);

        var liveWrites = fixture.Source.SetCameraCalls;
        Assert.IsTrue(fixture.Scene.FocusSelected());
        Assert.IsTrue(fixture.Source.SlotCameras.TryGetValue(2, out var slot2),
            "focus must have written slot 2");
        Assert.AreEqual(
            (float)Convert.ToDouble(player.GetProperty("position.x")),
            slot2.FocusX, 1e-4f);
        Assert.AreEqual(
            (float)Convert.ToDouble(player.GetProperty("position.y")),
            slot2.FocusY, 1e-4f);
        Assert.AreEqual(
            (float)Convert.ToDouble(player.GetProperty("position.z")),
            slot2.FocusZ, 1e-4f);
        Assert.AreEqual(liveWrites, fixture.Source.SetCameraCalls,
            "quad focus frames the active pane, not the live camera");
    }

    [TestMethod]
    public void Selection_payload_keeps_the_primary_entity_first()
    {
        using var fixture = new Fixture();
        var projection = fixture.Workspace.SceneProjection!;
        Assert.IsNotNull(projection);
        var nodes = fixture.Workspace.Document.AllNodes()
            .Where(node => !ReferenceEquals(node, fixture.Workspace.Document.Root))
            .Take(2)
            .ToArray();
        Assert.AreEqual(2, nodes.Length);

        fixture.Workspace.Selection.SetSelection(
            new[] { nodes[0].Id, nodes[1].Id }, nodes[1].Id);

        Assert.IsTrue(projection.TryGetNativeId(nodes[1].Id, out var primaryNative));
        Assert.IsTrue(projection.TryGetNativeId(nodes[0].Id, out var secondaryNative));
        CollectionAssert.AreEqual(
            new[] { primaryNative, secondaryNative },
            fixture.Source.LastSelection);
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

    [TestMethod]
    public void Normal_source_switches_between_face_and_vertex()
    {
        using var fixture = new Fixture();
        fixture.Scene.Tool = SceneViewportTool.Move;
        fixture.Scene.SetSurfaceNormal(Vector3.UnitZ);
        fixture.Scene.SetVertexNormal(Vector3.UnitX);
        fixture.Scene.Space = SceneViewportSpace.Normal;

        Assert.AreEqual(1f, fixture.Source.LastGizmoBasis!.Value.Z.Z, 1e-4f,
            "Face is the default normal source");

        fixture.Scene.NormalSource = SceneViewportNormalSource.Vertex;
        Assert.AreEqual(1f, fixture.Source.LastGizmoBasis!.Value.Z.X, 1e-4f,
            "Vertex source sends the nearest vertex normal");

        fixture.Scene.SetVertexNormal(null);
        Assert.AreEqual(1f, fixture.Source.LastGizmoBasis!.Value.Z.Z, 1e-4f,
            "a missing vertex normal falls back to the face normal");
    }

    [TestMethod]
    public void Selection_shape_and_through_selection_are_exposed()
    {
        using var fixture = new Fixture();

        Assert.AreEqual(
            SceneViewportSelectionShape.Box, fixture.Scene.SelectionShape);
        fixture.Scene.SelectionShape = SceneViewportSelectionShape.Lasso;
        Assert.AreEqual(
            SceneViewportSelectionShape.Lasso, fixture.Scene.SelectionShape);
        fixture.Scene.SelectionShape = SceneViewportSelectionShape.Circle;
        Assert.AreEqual(
            SceneViewportSelectionShape.Circle, fixture.Scene.SelectionShape);

        Assert.IsFalse(fixture.Scene.SelectThrough);
        fixture.Scene.SelectThrough = true;
        Assert.IsTrue(fixture.Scene.SelectThrough);
    }

    [TestMethod]
    public void Render_modes_only_offer_engine_supported_values()
    {
        CollectionAssert.AreEqual(
            new[]
            {
                "Shaded", "Rendered", "Wireframe", "Unlit", "X-Ray", "Cavity",
                "Normals", "Depth", "Albedo", "Roughness", "Metallic",
                "Specular", "Ambient Occlusion", "Lighting Only",
            },
            SceneViewportRenderMode.Names.ToArray());

        Assert.AreEqual(
            SceneViewportRenderMode.XRay,
            SceneViewportRenderMode.ToViewMode("X-Ray"));
        Assert.AreEqual(
            "X-Ray",
            SceneViewportRenderMode.ToName(SceneViewportRenderMode.XRay));
        Assert.AreEqual(
            SceneViewportRenderMode.Cavity,
            SceneViewportRenderMode.ToViewMode("Cavity"));
        Assert.AreEqual(
            "Cavity",
            SceneViewportRenderMode.ToName(SceneViewportRenderMode.Cavity));
        Assert.AreEqual(
            SceneViewportRenderMode.Specular,
            SceneViewportRenderMode.ToViewMode("Specular"));
        Assert.AreEqual(
            SceneViewportRenderMode.Roughness,
            SceneViewportRenderMode.ToViewMode("Roughness"));
        Assert.AreEqual(
            "Roughness",
            SceneViewportRenderMode.ToName(SceneViewportRenderMode.Roughness));
        Assert.AreEqual(
            SceneViewportRenderMode.Metallic,
            SceneViewportRenderMode.ToViewMode("Metallic"));
        Assert.AreEqual(
            "Metallic",
            SceneViewportRenderMode.ToName(SceneViewportRenderMode.Metallic));
        Assert.AreEqual(
            SceneViewportRenderMode.AmbientOcclusion,
            SceneViewportRenderMode.ToViewMode("Ambient Occlusion"));
        Assert.AreEqual(
            "Ambient Occlusion",
            SceneViewportRenderMode.ToName(
                SceneViewportRenderMode.AmbientOcclusion));
        Assert.AreEqual(
            SceneViewportRenderMode.Normals,
            SceneViewportRenderMode.ToViewMode("Normals"));
        Assert.AreEqual(
            SceneViewportRenderMode.LightingOnly,
            SceneViewportRenderMode.ToViewMode("Lighting Only"));
        Assert.AreEqual(
            "Normals",
            SceneViewportRenderMode.ToName(SceneViewportRenderMode.Normals));
        Assert.AreEqual(
            "Lighting Only",
            SceneViewportRenderMode.ToName(
                SceneViewportRenderMode.LightingOnly));
        Assert.AreEqual(
            SceneViewportRenderMode.Shaded,
            SceneViewportRenderMode.ToViewMode("Material Preview"),
            "unsupported modes must not reach the native boundary");
    }

    [TestMethod]
    public void Viewport_bookmarks_and_ruler_segment_survive_a_new_view_model()
    {
        using var fixture = new Fixture();
        var snapshot = new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionPerspective,
            1f, 2f, 3f, 10f, -15f, 9f, 55f, 4f, 0.05f, 500f, 0.25f);
        Assert.IsTrue(fixture.Source.TrySetCameraSnapshot(snapshot));
        Assert.IsTrue(fixture.Scene.SaveCameraBookmark());

        fixture.Scene.MeasureActive = true;
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(new Vector3(1f, 2f, 3f)));
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(new Vector3(4f, 6f, 3f)));

        var stored = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(stored);
        Assert.AreEqual(1, stored!.Bookmarks!.Count);
        Assert.AreEqual(snapshot, stored.Bookmarks[0].Snapshot);
        Assert.AreEqual(
            new ViewportMeasurePoint(1f, 2f, 3f), stored.MeasureStart);
        Assert.AreEqual(
            new ViewportMeasurePoint(4f, 6f, 3f), stored.MeasureEnd);

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.AreEqual(1, restored.CameraBookmarks.Count);
        Assert.AreEqual(
            stored.Bookmarks[0].Name, restored.CameraBookmarks[0].Name);
        Assert.AreEqual(
            stored.Bookmarks[0].Snapshot, restored.CameraBookmarks[0].Snapshot);
        Assert.IsTrue(restored.MeasureVisible,
            "a completed ruler segment stays visible after restore");
        Assert.AreEqual(5d, restored.MeasureDistance!.Value, 1e-4);
        Assert.IsTrue(restored.HasMeasureDelta,
            "the axis readout restores from the stored endpoints");
        Assert.AreEqual(new Vector3(3f, 4f, 0f),
            restored.MeasureDelta!.Value);
        Assert.AreEqual("X 3  Y 4  Z 0", restored.MeasureDeltaText);
    }

    [TestMethod]
    public void Viewport_keeps_multiple_ruler_segments_across_a_restore()
    {
        using var fixture = new Fixture();
        fixture.Scene.MeasureActive = true;
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(new Vector3(0f, 0f, 0f)));
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(new Vector3(3f, 4f, 0f)));
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(new Vector3(10f, 0f, 0f)));
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(new Vector3(10f, 0f, 5f)));

        Assert.AreEqual(2, fixture.Scene.CompletedMeasurements.Count);
        var stored = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(stored);
        Assert.IsNotNull(stored!.Measurements);
        Assert.AreEqual(2, stored.Measurements!.Count);
        Assert.AreEqual(5d, stored.Measurements[0].Length, 1e-4);
        Assert.AreEqual(
            new ViewportMeasureSegment(
                new ViewportMeasurePoint(10f, 0f, 0f),
                new ViewportMeasurePoint(10f, 0f, 5f)),
            stored.Measurements[1]);
        Assert.AreEqual(
            stored.Measurements[1].Start,
            stored.MeasureStart,
            "the legacy single-pair alias mirrors the last segment");

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.AreEqual(2, restored.CompletedMeasurements.Count);
        Assert.AreEqual(5d, restored.MeasureDistance!.Value, 1e-4);
        Assert.IsTrue(restored.MeasureVisible,
            "completed ruler segments stay visible after restore");
    }

    [TestMethod]
    public void Viewport_restores_a_completed_angle_annotation()
    {
        using var fixture = new Fixture();
        fixture.Scene.MeasureActive = true;
        fixture.Scene.MeasureMode = SceneViewportMeasureMode.Angle;
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(new Vector3(1f, 0f, 0f)));
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(Vector3.Zero));
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(new Vector3(0f, 0f, 1f)));

        Assert.AreEqual(1, fixture.Scene.CompletedMeasurements.Count);
        var stored = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(stored?.Measurements);
        Assert.IsTrue(stored!.Measurements![0].IsAngle);
        Assert.AreEqual(
            new ViewportMeasurePoint(0f, 0f, 0f),
            stored.Measurements[0].Vertex);

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.AreEqual(1, restored.CompletedMeasurements.Count);
        Assert.IsTrue(restored.CompletedMeasurements[0].IsAngle);
        Assert.AreEqual(90d,
            restored.CompletedMeasurements[0].AngleDegrees, 1e-4d);
        Assert.AreEqual(new Vector3(0f, 0f, 0f),
            restored.MeasureVertexWorld!.Value,
            "the restored anchor keeps the angle vertex");
        // The session-only mode starts at Distance after a restart, but the
        // restored picks are an angle: the readout must follow the real
        // geometry and must not invent a distance between the ray ends.
        Assert.AreEqual(SceneViewportMeasureMode.Distance,
            restored.MeasureMode);
        Assert.AreEqual(90d, restored.MeasureAngle!.Value, 1e-4d);
        Assert.IsTrue(restored.HasMeasureAngle);
        Assert.AreNotEqual(string.Empty, restored.MeasureAngleText);
        Assert.IsNull(restored.MeasureDistance);
        Assert.IsNull(restored.MeasureDelta);
        Assert.IsFalse(restored.HasMeasureDelta);
        Assert.AreEqual(string.Empty, restored.MeasureDeltaText);
    }

    [TestMethod]
    public void Clearing_ruler_annotations_removes_them_from_the_layout()
    {
        using var fixture = new Fixture();
        fixture.Scene.MeasureActive = true;
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(new Vector3(0f, 0f, 0f)));
        Assert.IsTrue(fixture.Scene.AddMeasurePoint(new Vector3(3f, 4f, 0f)));
        Assert.AreEqual(1, fixture.Scene.CompletedMeasurements.Count);
        Assert.IsNotNull(fixture.Workspace.Layout.Viewport?.Measurements);

        fixture.Scene.ClearMeasure();

        Assert.AreEqual(0, fixture.Scene.CompletedMeasurements.Count);
        Assert.IsFalse(fixture.Scene.HasMeasureAnnotations);
        Assert.IsNull(fixture.Workspace.Layout.Viewport?.Measurements,
            "cleared annotations leave nothing behind in the layout");

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.AreEqual(0, restored.CompletedMeasurements.Count);
        Assert.IsFalse(restored.MeasureVisible);
        Assert.IsNull(restored.MeasureDistance);
    }

    [TestMethod]
    public void Ruler_keeps_only_the_newest_64_annotations_like_the_layout()
    {
        using var fixture = new Fixture();
        fixture.Scene.MeasureActive = true;
        for (var i = 0; i <= SceneViewportViewModel.MaxCompletedMeasurements; i++)
        {
            Assert.IsTrue(fixture.Scene.AddMeasurePoint(
                new Vector3(i, 0f, 0f)));
            Assert.IsTrue(fixture.Scene.AddMeasurePoint(
                new Vector3(i, 1f, 0f)));
        }

        Assert.AreEqual(
            SceneViewportViewModel.MaxCompletedMeasurements,
            fixture.Scene.CompletedMeasurements.Count);
        Assert.AreEqual(
            new Vector3(1f, 0f, 0f),
            fixture.Scene.CompletedMeasurements[0].Start.ToVector(),
            "the oldest segment is dropped in the live list");

        var stored = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(stored?.Measurements);
        Assert.AreEqual(
            SceneViewportViewModel.MaxCompletedMeasurements,
            stored!.Measurements!.Count);
        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.AreEqual(
            SceneViewportViewModel.MaxCompletedMeasurements,
            restored.CompletedMeasurements.Count);
    }

    [TestMethod]
    public void Turntable_orbit_is_default_and_trackball_tumbles_a_pitched_view()
    {
        using var fixture = new Fixture();
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective,
            60f, 5f, 0f, -60f, 10f, 0f);
        fixture.Scene.RefreshCameraSnapshot();

        Assert.IsTrue(fixture.Scene.TurntableOrbit,
            "turntable is the default orbit style");
        Assert.IsTrue(fixture.Scene.OrbitCamera(5f, 0f));
        Assert.AreEqual(5f, fixture.Source.Camera.Yaw, 1e-3f);
        Assert.AreEqual(0f, fixture.Source.Camera.Roll, 1e-3f,
            "turntable yaw leaves roll untouched");

        fixture.Scene.TurntableOrbit = false;
        fixture.Source.Camera = new ViewportCameraState(
            ViewportCameraState.ProjectionPerspective,
            60f, 5f, 0f, -60f, 10f, 0f);
        Assert.IsTrue(fixture.Scene.OrbitCamera(5f, 0f));
        Assert.AreNotEqual(0f, fixture.Source.Camera.Roll, 1e-3f,
            "trackball rotates around screen axes, so a pitched horizontal " +
            "drag introduces roll");
    }

    [TestMethod]
    public void Turntable_preference_survives_a_new_view_model()
    {
        using var fixture = new Fixture();
        fixture.Scene.TurntableOrbit = false;

        var stored = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(stored);
        Assert.IsFalse(stored!.TurntableOrbit);

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.IsFalse(restored.TurntableOrbit);
    }

    [TestMethod]
    public void Viewport_display_preferences_survive_a_new_view_model()
    {
        using var fixture = new Fixture();
        fixture.Scene.GridVisible = false;
        fixture.Scene.GridCellSize = 4;
        fixture.Scene.GridOpacity = 0.2;
        fixture.Scene.GridPlane = SceneViewportGridPlane.YZ;
        fixture.Scene.ShowNormalOverlay = true;
        fixture.Scene.ShowNavigationHints = false;
        fixture.Scene.RenderMode = "Cavity";

        var stored = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(stored);
        Assert.IsFalse(stored!.GridVisible);
        Assert.AreEqual(4f, stored.GridCellSize!.Value, 1e-4f);
        Assert.AreEqual(0.2f, stored.GridOpacity!.Value, 1e-4f);
        Assert.AreEqual(2, stored.GridPlane);
        Assert.AreEqual(89, stored.OverlayMask,
            "default origin/camera/light bits plus vertex normals");
        Assert.AreEqual("Cavity", stored.RenderMode);
        Assert.IsFalse(stored.ShowNavigationHints);

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.IsFalse(restored.GridVisible);
        Assert.AreEqual(4f, restored.GridCellSize, 1e-4);
        Assert.AreEqual(0.2, restored.GridOpacity, 1e-4);
        Assert.AreEqual(SceneViewportGridPlane.YZ, restored.GridPlane);
        Assert.IsTrue(restored.ShowNormalOverlay);
        Assert.IsFalse(restored.ShowNavigationHints);
        Assert.AreEqual("Cavity", restored.RenderMode);

        Assert.IsFalse(fixture.Source.LastGridVisible,
            "a restored hidden grid must reach the frame source, not just bind");
        Assert.AreEqual(4f, fixture.Source.LastGridCellSize, 1e-4f);
        Assert.AreEqual(0.2f, fixture.Source.LastGridOpacity, 1e-4f);
        Assert.AreEqual(2, fixture.Source.LastGridPlane);
        Assert.AreEqual(89, fixture.Source.LastOverlayMask);
        Assert.AreEqual(SceneViewportRenderMode.Cavity,
            fixture.Source.LastViewMode);
    }

    [TestMethod]
    public void Ssao_preference_survives_a_new_view_model_and_reaches_the_source()
    {
        using var fixture = new Fixture(ssao: true);
        fixture.Scene.SsaoEnabled = true;
        fixture.Scene.SsaoStrength = 0.4f;

        var stored = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(stored);
        Assert.IsTrue(stored!.SsaoEnabled);
        Assert.AreEqual(0.4f, stored.SsaoStrength!.Value, 1e-4f);

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.IsTrue(restored.SsaoEnabled);
        Assert.AreEqual(0.4, restored.SsaoStrength, 1e-4);

        Assert.IsTrue(fixture.Source.LastSsaoEnabled,
            "a restored AO toggle must reach the frame source, not just bind");
        Assert.AreEqual(0.4f, fixture.Source.LastSsaoStrength, 1e-4f);
    }

    [TestMethod]
    public void Ssao_toggle_and_strength_reach_the_source_when_supported()
    {
        using var legacy = new Fixture();
        Assert.IsFalse(legacy.Scene.SupportsSSAO);
        legacy.Scene.SsaoEnabled = true;
        legacy.Scene.SsaoStrength = 0.4f;
        Assert.AreEqual(0, legacy.Source.SsaoCalls,
            "a pre-v1.42 host must never receive op 93");

        using var modern = new Fixture(ssao: true);
        Assert.IsTrue(modern.Scene.SupportsSSAO);
        modern.Scene.SsaoEnabled = true;
        Assert.AreEqual(2, modern.Source.SsaoCalls,
            "SyncSourceState seeds the disabled default, then the toggle");
        Assert.IsTrue(modern.Source.LastSsaoEnabled);
        Assert.AreEqual(1f, modern.Source.LastSsaoStrength, 1e-4f);

        modern.Scene.SsaoStrength = 0.35f;
        Assert.AreEqual(0.35f, modern.Source.LastSsaoStrength, 1e-4f);

        // Out-of-range strength clamps inside the view model before dispatch.
        modern.Scene.SsaoStrength = 2f;
        Assert.AreEqual(1f, modern.Scene.SsaoStrength, 1e-4f);

        modern.Scene.SsaoEnabled = false;
        Assert.IsFalse(modern.Source.LastSsaoEnabled);
    }

    [TestMethod]
    public void Ibl_toggle_is_gated_and_adopts_the_native_state()
    {
        using var legacy = new Fixture();
        Assert.IsFalse(legacy.Scene.SupportsIBL);
        legacy.Scene.IblEnabled = false;
        Assert.AreEqual(0, legacy.Source.EnvironmentSetCalls,
            "a pre-v1.44 host must never receive op 96");

        using var modern = new Fixture(ibl: true);
        Assert.IsTrue(modern.Scene.SupportsIBL);

        // Native is authoritative: adopting an active bake must not be
        // overwritten by the view model's default toggle state.
        modern.Source.EnvironmentState = new ViewportEnvironmentState(
            true, true, true, "assets/environment/studio.hdr");
        modern.Scene.RefreshEnvironmentState();
        Assert.IsTrue(modern.Scene.IblEnabled);
        Assert.AreEqual(NovaStrings.Get("viewport.lighting.ibl.active"),
            modern.Scene.IblStatus);
        Assert.AreEqual("assets/environment/studio.hdr",
            modern.Scene.IblSourcePath);

        modern.Scene.IblEnabled = false;
        Assert.AreEqual(1, modern.Source.EnvironmentSetCalls);
        Assert.IsFalse(modern.Source.LastEnvironmentEnabled);
        Assert.AreEqual(NovaStrings.Get("viewport.lighting.ibl.disabled"),
            modern.Scene.IblStatus);
    }

    [TestMethod]
    public void Shadow_toggle_is_gated_and_adopts_the_native_state()
    {
        using var legacy = new Fixture();
        Assert.IsFalse(legacy.Scene.SupportsShadow);
        legacy.Scene.ShadowEnabled = true;
        Assert.AreEqual(0, legacy.Source.ShadowSetCalls,
            "a pre-v1.53 host must never receive op 109");

        using var modern = new Fixture(shadow: true);
        Assert.IsTrue(modern.Scene.SupportsShadow);

        // Native is authoritative: adopting an enabled+valid mapper must
        // not be overwritten by the view model's default toggle state.
        modern.Source.ShadowStateEnabled = true;
        modern.Scene.RefreshShadowState();
        Assert.IsTrue(modern.Scene.ShadowEnabled);
        Assert.AreEqual(NovaStrings.Get("viewport.lighting.shadow.casting"),
            modern.Scene.ShadowStatus);

        modern.Scene.ShadowEnabled = false;
        Assert.AreEqual(1, modern.Source.ShadowSetCalls);
        Assert.IsFalse(modern.Source.LastShadowEnabled);
        Assert.AreEqual(NovaStrings.Get("viewport.lighting.shadow.disabled"),
            modern.Scene.ShadowStatus);

        // Enabled but no valid mapper reports the honest unavailable line.
        modern.Source.ShadowStateValid = false;
        modern.Source.ShadowStateEnabled = true;
        modern.Scene.RefreshShadowState();
        Assert.AreEqual(
            NovaStrings.Get("viewport.lighting.shadow.unavailable"),
            modern.Scene.ShadowStatus);
    }

    [TestMethod]
    public void Rendered_mode_and_exposure_are_gated_by_capability()
    {
        using var legacy = new Fixture();
        Assert.IsFalse(legacy.Scene.SupportsRenderedView);
        legacy.Scene.RenderMode = "Rendered";
        Assert.AreEqual("Shaded", legacy.Scene.RenderMode,
            "a pre-v1.57 host cannot produce the filmic mode");
        legacy.Scene.RenderExposure = 2.0f;
        Assert.AreEqual(0, legacy.Source.RenderExposureSetCalls,
            "a pre-v1.57 host must never receive op 116");

        using var modern = new Fixture(renderedView: true);
        Assert.IsTrue(modern.Scene.SupportsRenderedView);
        modern.Scene.RenderMode = "Rendered";
        Assert.AreEqual("Rendered", modern.Scene.RenderMode);
        Assert.AreEqual(1.0f, modern.Scene.RenderExposure, 1e-4f);
        modern.Scene.RenderExposure = 2.5f;
        Assert.AreEqual(1, modern.Source.RenderExposureSetCalls);
        Assert.AreEqual(2.5f, modern.Source.LastRenderExposure, 1e-4f);
        // Values clamp into the host contract range before dispatch.
        modern.Scene.RenderExposure = 100f;
        Assert.AreEqual(16f, modern.Scene.RenderExposure, 1e-4f);
        Assert.AreEqual(16f, modern.Source.LastRenderExposure, 1e-4f);
    }

    [TestMethod]
    public void Multi_selection_inspector_edits_all_nodes_as_one_transaction()
    {
        using var fixture = new Fixture();
        var document = fixture.Workspace.Document;
        var nodes = document.AllNodes()
            .Where(node => !ReferenceEquals(node, document.Root))
            .Take(2)
            .ToArray();
        Assert.AreEqual(2, nodes.Length);
        var (first, second) = (nodes[0], nodes[1]);

        // Diverge the values so the shared row must report mixed.
        Assert.IsTrue(fixture.Workspace.TryEditProperty(
            first.Id, "position.x", 1.0d).Success);
        Assert.IsTrue(fixture.Workspace.TryEditProperty(
            second.Id, "position.x", 2.0d).Success);
        var undoBefore = fixture.Workspace.History.UndoCount;

        fixture.Workspace.Selection.SetSelection(
            new[] { first.Id, second.Id }, first.Id);

        var row = fixture.ViewModel.Properties
            .OfType<PropertyRowViewModel>()
            .First(candidate => candidate.Key == "position.x");
        Assert.IsTrue(row.IsMixed, "differing values must read as mixed");
        Assert.IsTrue(row.Label.EndsWith(" *", StringComparison.Ordinal));

        row.NumberValue = 9.0d;

        Assert.AreEqual(9.0d, first.GetProperty("position.x"));
        Assert.AreEqual(9.0d, second.GetProperty("position.x"));
        Assert.AreEqual(undoBefore + 1, fixture.Workspace.History.UndoCount,
            "the batch edit must be one composite undo entry");
        Assert.IsFalse(row.IsMixed);

        fixture.Workspace.History.Undo();
        Assert.AreEqual(1.0d, first.GetProperty("position.x"));
        Assert.AreEqual(2.0d, second.GetProperty("position.x"));
    }

    [TestMethod]
    public void Animation_scrub_toggle_is_gated_and_adopts_native_state()
    {
        using var legacy = new Fixture();
        Assert.IsFalse(legacy.Scene.SupportsAnimationScrub);
        legacy.Scene.AnimationScrubEnabled = true;
        Assert.AreEqual(0, legacy.Source.ScrubSetCalls,
            "a pre-v1.56 host must never receive op 114");

        using var modern = new Fixture(animScrub: true);
        Assert.IsTrue(modern.Scene.SupportsAnimationScrub);

        modern.Source.ScrubStateEnabled = true;
        modern.Source.ScrubStateTime = 1.25f;
        modern.Scene.RefreshAnimationScrubState();
        Assert.IsTrue(modern.Scene.AnimationScrubEnabled);
        Assert.AreEqual(1.25f, modern.Scene.AnimationScrubTime, 1e-4f);
        Assert.AreEqual(2.5f, modern.Scene.AnimationScrubDuration, 1e-4f);
        Assert.AreEqual(2.5f, modern.Scene.AnimationScrubSliderMaximum, 1e-4f);

        modern.Scene.AnimationScrubTime = 0.5f;
        Assert.AreEqual(1, modern.Source.ScrubSetCalls);
        Assert.AreEqual(0.5f, modern.Source.LastScrubTime, 1e-4f);

        modern.Scene.AnimationScrubEnabled = false;
        Assert.IsFalse(modern.Source.LastScrubEnabled);
    }

    [TestMethod]
    public void Animation_transport_gates_adopts_and_restarts()
    {
        using var legacy = new Fixture(animScrub: true);
        Assert.IsFalse(legacy.Scene.SupportsAnimationTransport);
        legacy.Scene.AnimationTransportPlaying = true;
        Assert.AreEqual(0, legacy.Source.TransportSetCalls,
            "a pre-v1.58 host must never receive op 117");

        using var modern = new Fixture(animScrub: true, animTransport: true);
        Assert.IsTrue(modern.Scene.SupportsAnimationTransport);

        modern.Scene.AnimationTransportPlaying = true;
        Assert.AreEqual(1, modern.Source.TransportSetCalls);
        Assert.IsTrue(modern.Source.LastTransportPlaying);
        Assert.IsTrue(modern.Scene.AnimationTransportPlaying);
        Assert.IsTrue(modern.Scene.AnimationScrubEnabled,
            "native play enables the scrub lock; the VM adopts it");

        modern.Scene.AnimationTransportLoop = true;
        Assert.IsTrue(modern.Source.LastTransportLoop);

        // Speed is driven through op 117 and adopted back verbatim.
        modern.Scene.AnimationTransportSpeed = 2.0f;
        Assert.AreEqual(2.0f, modern.Source.LastTransportSpeed, 1e-4f);
        modern.Scene.AnimationTransportSpeed = 100f;
        Assert.AreEqual(10.0f, modern.Source.LastTransportSpeed, 1e-4f,
            "local edits clamp to the host (0, 10] contract");
        modern.Source.TransportStateSpeed = 3.0f;
        modern.Scene.RefreshAnimationTransportState();
        Assert.AreEqual(3.0f, modern.Scene.AnimationTransportSpeed, 1e-4f);

        // Host-advanced time is adopted on refresh (slider follows play).
        modern.Source.ScrubStateTime = 1.75f;
        modern.Scene.RefreshAnimationTransportState();
        Assert.AreEqual(1.75f, modern.Scene.AnimationScrubTime, 1e-4f);

        // Restart seeks to zero and plays.
        Assert.IsTrue(modern.Scene.RestartAnimationTransport());
        Assert.AreEqual(0f, modern.Source.LastScrubTime, 1e-4f);
        Assert.IsTrue(modern.Source.LastTransportPlaying);

        // Turning the scrub lock off pauses the transport natively;
        // the VM adopts playing=false through the refresh chain.
        modern.Scene.AnimationScrubEnabled = false;
        Assert.IsFalse(modern.Scene.AnimationTransportPlaying);
    }

    [TestMethod]
    public void Animation_clips_gate_refresh_on_selection_and_activate()
    {
        using var legacy = new Fixture(animScrub: true, animTransport: true);
        legacy.Source.ClipStateList = new[]
        {
            new AnimationClipInfo("Walk", 1f),
            new AnimationClipInfo("Run", 2f),
        };
        legacy.Source.ClipStateActive = 0;
        var legacyNode = legacy.Workspace.Document.Root.Children.First();
        NativeIdFor(legacy, legacyNode.Id);
        legacy.Workspace.Selection.Select(legacyNode.Id);
        Assert.IsFalse(legacy.Scene.HasAnimationClips,
            "a pre-v1.59 host must never expose clip choices");
        legacy.Scene.AnimationClipActiveIndex = 1;
        Assert.AreEqual(0, legacy.Source.ClipSetCalls);

        using var modern = new Fixture(animScrub: true, animTransport: true,
            clipSelection: true);
        modern.Source.ClipStateList = new[]
        {
            new AnimationClipInfo("Walk", 1f),
            new AnimationClipInfo("Run", 2f),
        };
        modern.Source.ClipStateActive = 0;
        var node = modern.Workspace.Document.Root.Children.First();
        var expectedId = NativeIdFor(modern, node.Id);

        modern.Workspace.Selection.Select(null);
        modern.Workspace.Selection.Select(node.Id);
        Assert.IsTrue(modern.Scene.HasAnimationClips);
        Assert.AreEqual(2, modern.Scene.AnimationClips.Count);
        Assert.AreEqual("Walk", modern.Scene.AnimationClips[0].Name);
        Assert.AreEqual(0, modern.Scene.AnimationClipActiveIndex);

        modern.Scene.AnimationClipActiveIndex = 1;
        Assert.AreEqual(1, modern.Source.ClipSetCalls);
        Assert.AreEqual(expectedId, modern.Source.LastClipEntityId);
        Assert.AreEqual(1, modern.Source.LastClipIndex);
        Assert.AreEqual(1, modern.Scene.AnimationClipActiveIndex);

        modern.Workspace.Selection.Select(null);
        Assert.IsFalse(modern.Scene.HasAnimationClips);
    }

    [TestMethod]
    public void Mesh_element_picking_finds_edge_and_face()
    {
        var identity = new float[]
        {
            1f, 0f, 0f, 0f, 0f, 1f, 0f, 0f,
            0f, 0f, 1f, 0f, 0f, 0f, 0f, 1f,
        };
        var verts = new[]
        {
            new Vector3(0f, 0f, 0f), new Vector3(1f, 0f, 0f),
            new Vector3(1f, 1f, 0f), new Vector3(0f, 1f, 0f),
        };
        var indices = new[] { 0, 1, 2, 0, 2, 3 };

        // Identity VP maps world [0,1] to screen [50,100]: tri0 covers
        // (50,50),(100,50),(100,0); point (85,35) is inside it.
        Assert.IsTrue(TransformGizmoMath.TryFindNearestFace(verts, indices,
            identity, 100f, 100f, new Vector2(85f, 35f), 24f, out var face));
        Assert.AreEqual(0, face);

        // Shared diagonal (0,2) midpoint projects to (75,25).
        Assert.IsTrue(TransformGizmoMath.TryFindNearestEdge(verts, indices,
            identity, 100f, 100f, new Vector2(77f, 27f), 24f, out var edge));
        Assert.AreEqual((0, 2), edge);

        // Screen ray through (75,25) with identity VP hits z=0 at
        // world (0.5, 0.5, 0) (NDC x=0.5, y=0.5).
        Assert.IsTrue(TransformGizmoMath.TryScreenRay(identity,
            new Vector2(75f, 25f), 100f, 100f, out var origin,
            out var direction));
        Assert.IsTrue(TransformGizmoMath.TryIntersectRayPlane(origin,
            direction, Vector3.Zero, new Vector3(0f, 0f, 1f), out var hit));
        Assert.AreEqual(new Vector3(0.5f, 0.5f, 0f), hit);
    }

    [TestMethod]
    public void Mesh_rect_pick_finds_projected_points()
    {
        var identity = new float[]
        {
            1f, 0f, 0f, 0f, 0f, 1f, 0f, 0f,
            0f, 0f, 1f, 0f, 0f, 0f, 0f, 1f,
        };
        // Identity VP over 100x100: (0,0)->(50,50), (1,1)->(100,0),
        // (-1,-1)->(0,100).
        var points = new[]
        {
            new Vector3(0f, 0f, 0f), new Vector3(1f, 1f, 0f),
            new Vector3(-1f, -1f, 0f),
        };
        var hits = new List<int>();
        Assert.IsTrue(TransformGizmoMath.TryFindPointsInRect(identity,
            points, 100f, 100f, new Vector2(40f, 40f), new Vector2(60f, 60f),
            hits));
        CollectionAssert.AreEqual(new[] { 0 }, hits);
        // Reversed corners normalize.
        Assert.IsTrue(TransformGizmoMath.TryFindPointsInRect(identity,
            points, 100f, 100f, new Vector2(110f, 110f),
            new Vector2(-10f, -10f), hits));
        CollectionAssert.AreEqual(new[] { 0, 1, 2 }, hits);
        Assert.IsFalse(TransformGizmoMath.TryFindPointsInRect(identity,
            points, 100f, 100f, new Vector2(200f, 200f),
            new Vector2(210f, 210f), hits));
        Assert.AreEqual(0, hits.Count);
    }

    [TestMethod]
    public void Mesh_circle_pick_finds_projected_points()
    {
        var identity = new float[]
        {
            1f, 0f, 0f, 0f, 0f, 1f, 0f, 0f,
            0f, 0f, 1f, 0f, 0f, 0f, 0f, 1f,
        };
        // (50,50), (100,0), (0,100) under identity VP 100x100.
        var points = new[]
        {
            new Vector3(0f, 0f, 0f), new Vector3(1f, 1f, 0f),
            new Vector3(-1f, -1f, 0f),
        };
        var hits = new List<int>();
        Assert.IsTrue(TransformGizmoMath.TryFindPointsInCircle(identity,
            points, 100f, 100f, new Vector2(50f, 50f), 10f, hits));
        CollectionAssert.AreEqual(new[] { 0 }, hits);
        Assert.IsTrue(TransformGizmoMath.TryFindPointsInCircle(identity,
            points, 100f, 100f, new Vector2(60f, 40f), 20f, hits));
        CollectionAssert.AreEqual(new[] { 0 }, hits);
        Assert.IsFalse(TransformGizmoMath.TryFindPointsInCircle(identity,
            points, 100f, 100f, new Vector2(0f, 0f), 5f, hits));
    }

    [TestMethod]
    public void Mesh_axis_drag_math_constrains_to_axis()
    {
        var identity = new float[]
        {
            1f, 0f, 0f, 0f, 0f, 1f, 0f, 0f,
            0f, 0f, 1f, 0f, 0f, 0f, 0f, 1f,
        };

        // Ray-line closest parameter: a downward ray at x=2,z=5 meets
        // the X axis line at parameter 2; a ray parallel to X refuses.
        Assert.IsTrue(TransformGizmoMath.TryRayLineParameter(
            new Vector3(2f, 5f, 5f), new Vector3(0f, -1f, 0f),
            Vector3.Zero, new Vector3(1f, 0f, 0f), out var parameter));
        Assert.AreEqual(2f, parameter, 1e-4f);
        Assert.IsFalse(TransformGizmoMath.TryRayLineParameter(
            new Vector3(0f, 5f, 5f), new Vector3(1f, 0f, 0f),
            Vector3.Zero, new Vector3(1f, 0f, 0f), out _));

        // Identity VP: centroid (0,0,0) projects to (50,50); the X axis
        // segment runs (0,50)-(100,50), so (75,52) is on X at along=+0.5.
        Assert.IsTrue(TransformGizmoMath.TryFindNearestAxis(identity,
            new Vector2(75f, 52f), 100f, 100f, Vector3.Zero, 1f, 10f,
            out var axis, out var along));
        Assert.AreEqual(new Vector3(1f, 0f, 0f), axis);
        Assert.AreEqual(0.5f, along, 1e-3f);

        // Far from every axis: (95,95) is 45px from both the X (y=50)
        // and Y (x=50) segments and ~63px from the Z point at center.
        Assert.IsFalse(TransformGizmoMath.TryFindNearestAxis(identity,
            new Vector2(95f, 95f), 100f, 100f, Vector3.Zero, 1f, 10f,
            out _, out _));
    }

    [TestMethod]
    public void Mesh_topology_delete_and_extrude_mirror_native()
    {
        var positions = new[]
        {
            new Vector3(0f, 0f, 0f), new Vector3(1f, 0f, 0f),
            new Vector3(1f, 1f, 0f), new Vector3(0f, 1f, 0f),
        };
        var indices = new List<int> { 0, 1, 2, 0, 2, 3 };

        CollectionAssert.AreEqual(new[] { 0, 1, 2 },
            MeshTopology.DeleteFaces(indices, new HashSet<int> { 1 }));

        var afterDelete = MeshTopology.DeleteVertices(indices, 4,
            new HashSet<int> { 1 }, out var remap);
        CollectionAssert.AreEqual(new[] { 0, 1, 2 }, afterDelete);
        CollectionAssert.AreEqual(new[] { 0, -1, 1, 2 }, remap);
        Assert.AreEqual(3, MeshTopology.CompactPositions(positions,
            new HashSet<int> { 1 }, remap).Count);

        var extruded = new List<int>(indices);
        var appended = MeshTopology.ExtrudeFaces(positions, extruded,
            new[] { 0 }, new Vector3(0f, 0f, 2f));
        Assert.AreEqual(3, appended.Count);
        Assert.AreEqual(new Vector3(0f, 0f, 2f), appended[0]);
        Assert.AreEqual(6 + 3 + 18, extruded.Count);
        CollectionAssert.AreEqual(new[] { 4, 5, 6 },
            extruded.Skip(6).Take(3).ToArray());
        CollectionAssert.AreEqual(new[] { 0, 1, 5, 0, 5, 4 },
            extruded.Skip(9).Take(6).ToArray());
    }

    [TestMethod]
    public void Mesh_topology_split_edges_midpoint_and_offsets()
    {
        var verts = new List<MeshVertexData>
        {
            new(new Vector3(0f, 0f, 0f), new Vector3(0f, 0f, 1f),
                new Vector2(0f, 0f)),
            new(new Vector3(1f, 0f, 0f), new Vector3(0f, 0f, 1f),
                new Vector2(1f, 0f)),
            new(new Vector3(1f, 1f, 0f), new Vector3(0f, 0f, 1f),
                new Vector2(1f, 1f)),
            new(new Vector3(0f, 1f, 0f), new Vector3(0f, 0f, 1f),
                new Vector2(0f, 1f)),
        };
        var indices = new List<int> { 0, 1, 2, 0, 2, 3 };
        var offsets = new Dictionary<int, Vector3>
        {
            [0] = new Vector3(10f, 0f, 0f),
            [2] = new Vector3(0f, 10f, 0f),
        };
        var appended = MeshTopology.SplitEdges(verts, indices,
            new HashSet<(int, int)> { (0, 2) }, offsets,
            out var appendedOffsets);
        Assert.AreEqual(1, appended.Count);
        Assert.AreEqual(new Vector3(0.5f, 0.5f, 0f), appended[0].Position);
        Assert.AreEqual(new Vector2(0.5f, 0.5f), appended[0].Uv);
        // final midpoint = ((0+10 + 1+0)/2, (0+0 + 1+10)/2) = (5.5, 5.5)
        Assert.AreEqual(new Vector3(5f, 5f, 0f), appendedOffsets[4]);
        CollectionAssert.AreEqual(
            new[] { 2, 4, 1, 4, 0, 1, 0, 4, 3, 4, 2, 3 }, indices);
    }

    [TestMethod]
    public void Mesh_topology_expand_selection_rings()
    {
        var indices = new List<int> { 0, 1, 2, 0, 2, 3 };
        Assert.IsTrue(MeshTopology.ExpandVertices(indices,
            new HashSet<int> { 0 }).SetEquals(new[] { 0, 1, 2, 3 }));
        Assert.IsTrue(MeshTopology.ExpandFaces(indices,
            new HashSet<int> { 0 }).SetEquals(new[] { 0, 1 }));
        Assert.IsTrue(MeshTopology.ExpandEdges(indices,
            new HashSet<(int, int)> { (0, 1) })
            .SetEquals(new[] { (0, 1), (1, 2), (0, 2) }));
        Assert.IsTrue(MeshTopology.ExpandVertices(indices,
            new HashSet<int> { 1 }).SetEquals(new[] { 0, 1, 2 }));
    }

    [TestMethod]
    public void Mesh_topology_connected_components()
    {
        // Two disjoint quads (0-3 and 4-7).
        var indices = new List<int> { 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7 };
        Assert.IsTrue(MeshTopology.ConnectedVertices(indices,
            new HashSet<int> { 2 }).SetEquals(new[] { 0, 1, 2, 3 }));
        Assert.IsTrue(MeshTopology.ConnectedFaces(indices,
            new HashSet<int> { 1 }).SetEquals(new[] { 0, 1 }));
        Assert.IsTrue(MeshTopology.ConnectedEdges(indices,
            new HashSet<(int, int)> { (0, 1) })
            .SetEquals(new[] { (0, 1), (1, 2), (0, 2), (2, 3), (0, 3) }));
        Assert.AreEqual(0, MeshTopology.ConnectedVertices(indices,
            new HashSet<int>()).Count);
    }

    [TestMethod]
    public void Mesh_topology_edge_loop_walks_the_strip()
    {
        // 3x3 grid (index = y*3+x), quads split (a,b,c),(a,c,d).
        var indices = new List<int>
        {
            0, 1, 4, 0, 4, 3,
            1, 2, 5, 1, 5, 4,
            3, 4, 7, 3, 7, 6,
            4, 5, 8, 4, 8, 7,
        };
        var loop = MeshTopology.FindEdgeLoop(indices, (3, 4));
        CollectionAssert.AreEqual(
            new[] { (6, 7), (3, 7), (3, 4), (0, 4), (0, 1) }, loop);
        // Unknown seed edge passes through alone.
        CollectionAssert.AreEqual(new[] { (10, 20) },
            MeshTopology.FindEdgeLoop(indices, (20, 10)));
    }

    [TestMethod]
    public void Mesh_edit_history_undo_redo_round_trip()
    {
        var history = new MeshEditHistory<string>(capacity: 2);
        Assert.IsFalse(history.CanUndo);
        Assert.IsFalse(history.TryPopUndo(out _, "s0"));

        history.Record("s0");
        history.Record("s1");
        history.Record("s2"); // capacity 2: s0 dropped
        Assert.AreEqual(2, history.UndoCount);

        Assert.IsTrue(history.TryPopUndo(out var undoTarget, "s3"));
        Assert.AreEqual("s2", undoTarget);
        Assert.IsTrue(history.CanRedo);

        Assert.IsTrue(history.TryPopRedo(out var redoTarget, "s2"));
        Assert.AreEqual("s3", redoTarget);
        Assert.IsFalse(history.CanRedo);

        // A fresh record clears redo.
        Assert.IsTrue(history.TryPopUndo(out _, "s3"));
        Assert.IsTrue(history.CanRedo);
        history.Record("fresh");
        Assert.IsFalse(history.CanRedo);

        history.Clear();
        Assert.IsFalse(history.CanUndo);
        Assert.IsFalse(history.CanRedo);
    }

    [TestMethod]
    public void Mesh_edit_pick_reports_unavailable_without_mesh_data()
    {
        using var fixture = new Fixture();
        var node = fixture.Workspace.Document.Root.Children.First();
        var identity = new float[]
        {
            1f, 0f, 0f, 0f, 0f, 1f, 0f, 0f,
            0f, 0f, 1f, 0f, 0f, 0f, 0f, 1f,
        };
        fixture.Scene.MeshEditEnabled = true;
        Assert.IsFalse(fixture.Scene.PickMeshElementAt(node!,
            new Vector2(50f, 50f), identity, 100f, 100f, false));
        Assert.IsFalse(fixture.Scene.HasMeshEditSelection);
        fixture.Scene.MeshEditEnabled = false;
        Assert.AreEqual(string.Empty, fixture.Scene.MeshEditStatus);
    }

    [TestMethod]
    public void Animation_timeline_panel_is_registered_on_demand()
    {
        using var fixture = new Fixture();
        var factory = new Nova.Editor.Views.Docking.EditorDockPanelFactory(
            fixture.ViewModel);
        Assert.AreEqual("editor.animation-timeline",
            Nova.UI.Core.Docking.DockPanelIds.AnimationTimeline.ToString());
        Assert.IsTrue(factory.CanCreate(
            Nova.UI.Core.Docking.DockPanelIds.AnimationTimeline));
    }

    [TestMethod]
    public void Vertex_inspect_toggle_gates_and_reports_unavailable_honestly()
    {
        using var fixture = new Fixture();
        var node = fixture.Workspace.Document.Root.Children.FirstOrDefault();
        Assert.IsNotNull(node);
        var identity = new float[]
        {
            1f, 0f, 0f, 0f, 0f, 1f, 0f, 0f,
            0f, 0f, 1f, 0f, 0f, 0f, 0f, 1f,
        };

        // Disabled by default: inspection is a no-op with no status.
        Assert.IsFalse(fixture.Scene.VertexInspectEnabled);
        Assert.IsFalse(fixture.Scene.InspectVertexAt(
            node!, new Vector2(50f, 50f), identity, 100f, 100f));
        Assert.IsFalse(fixture.Scene.HasVertexInspectStatus);
        Assert.IsFalse(fixture.Scene.HasInspectedVertex);

        // Enabled on a node without inspectable mesh data: honest
        // unavailable status, never a fabricated vertex.
        fixture.Scene.VertexInspectEnabled = true;
        Assert.IsFalse(fixture.Scene.InspectVertexAt(
            node!, new Vector2(50f, 50f), identity, 100f, 100f));
        Assert.AreEqual(
            NovaStrings.Get("viewport.vertexinspect.unavailable"),
            fixture.Scene.VertexInspectStatus);
        Assert.IsFalse(fixture.Scene.HasInspectedVertex);

        // Disabling clears readout and selection state.
        fixture.Scene.VertexInspectEnabled = false;
        Assert.AreEqual(string.Empty, fixture.Scene.VertexInspectStatus);
        Assert.IsFalse(fixture.Scene.HasInspectedVertex);
    }

    [TestMethod]
    public void Ibl_source_apply_is_gated_and_adopts_the_rebaked_state()
    {
        using var legacy = new Fixture(ibl: true);
        Assert.IsFalse(legacy.Scene.SupportsIBLSource);
        legacy.Source.EnvironmentState = new ViewportEnvironmentState(
            true, true, true, "assets/environment/studio.hdr");
        legacy.Scene.RefreshEnvironmentState();
        Assert.AreEqual("assets/environment/studio.hdr",
            legacy.Scene.IblSourceDraft);
        legacy.Scene.IblSourceDraft = "assets/environment/other.hdr";
        Assert.IsFalse(legacy.Scene.CanSetIblSource);
        Assert.IsFalse(legacy.Scene.ApplyIblSource());
        Assert.AreEqual(0, legacy.Source.EnvironmentSourceCalls,
            "a pre-v1.48 host must never receive op 99");

        using var modern = new Fixture(ibl: true, iblSource: true);
        modern.Source.EnvironmentState = new ViewportEnvironmentState(
            true, true, true, "assets/environment/studio.hdr");
        modern.Scene.RefreshEnvironmentState();
        Assert.IsTrue(modern.Scene.SupportsIBLSource);
        Assert.AreEqual("assets/environment/studio.hdr",
            modern.Scene.IblSourceDraft);
        Assert.IsFalse(modern.Scene.CanSetIblSource,
            "an unchanged draft cannot re-apply the same source");

        modern.Scene.IblSourceDraft = "assets/environment/other.hdr";
        Assert.IsTrue(modern.Scene.CanSetIblSource);
        Assert.IsTrue(modern.Scene.ApplyIblSource());
        Assert.AreEqual(1, modern.Source.EnvironmentSourceCalls);
        Assert.AreEqual("assets/environment/other.hdr",
            modern.Source.LastEnvironmentSource);
        Assert.AreEqual("assets/environment/other.hdr",
            modern.Scene.IblSourcePath);
        Assert.IsFalse(modern.Scene.CanSetIblSource,
            "the draft now matches the rebaked source");
    }

    [TestMethod]
    public void Material_preview_is_capability_gated_and_flips_gl_rows()
    {
        using var legacy = new Fixture();
        Assert.IsFalse(legacy.Scene.SupportsMaterialPreview);
        Assert.IsFalse(legacy.Scene.TryRenderMaterialPreview(
            "assets/red.material.json", out var legacyPreview));
        Assert.IsNull(legacyPreview);
        Assert.AreEqual(0, legacy.Source.MaterialPreviewCalls,
            "a pre-v1.49 host must never receive op 100");

        using var modern = new Fixture(materialPreview: true);
        Assert.IsTrue(modern.Scene.SupportsMaterialPreview);
        Assert.IsTrue(modern.Scene.TryRenderMaterialPreview(
            "assets/red.material.json", out var preview));
        Assert.IsNotNull(preview);
        Assert.AreEqual(2, preview!.Width);
        Assert.AreEqual(2, preview.Height);
        Assert.AreEqual(1, modern.Source.MaterialPreviewCalls);
        Assert.AreEqual("assets/red.material.json",
            modern.Source.LastMaterialPreviewPath);

        // GL rows arrive bottom-up (bottom red, top green); flipping must
        // put the green top row first for top-down presentation.
        var flipped = SceneViewportViewModel.FlipRowsRgba(
            preview.Width, preview.Height, preview.Rgba);
        CollectionAssert.AreEqual(
            new byte[]
            {
                0, 255, 0, 255, 0, 255, 0, 255,
                255, 0, 0, 255, 255, 0, 0, 255,
            },
            flipped);
        Assert.AreEqual(0,
            SceneViewportViewModel.FlipRowsRgba(0, 2, preview.Rgba).Length,
            "undersized payloads flip to nothing instead of guessing");
    }

    [TestMethod]
    public void Bake_light_probe_is_capability_and_component_gated()
    {
        using var legacy = new Fixture();
        var probe = legacy.Workspace.Document.Find(new UiId("entity.player"))!;
        probe.AttachComponent(SceneComponentTypes.LightProbe);
        Assert.IsFalse(legacy.Scene.SupportsLightProbes);
        Assert.IsFalse(legacy.Scene.BakeLightProbe(probe));
        Assert.AreEqual(0, legacy.Source.BakeLightProbeCalls,
            "a pre-v1.50 host must never receive op 101");

        using var modern = new Fixture(lightProbes: true);
        var modernProbe =
            modern.Workspace.Document.Find(new UiId("entity.player"))!;
        modernProbe.AttachComponent(SceneComponentTypes.LightProbe);
        Assert.IsTrue(modern.Scene.SupportsLightProbes);
        Assert.IsTrue(modern.Scene.BakeLightProbe(modernProbe));
        Assert.AreEqual(1, modern.Source.BakeLightProbeCalls);
        Assert.AreNotEqual(0ul, modern.Source.LastBakedSceneId);

        var plain = modern.Workspace.Document.Find(new UiId("entity.enemy"))!;
        Assert.IsFalse(modern.Scene.BakeLightProbe(plain),
            "a node without the LightProbe component never bakes");
        Assert.AreEqual(1, modern.Source.BakeLightProbeCalls);
    }

    [TestMethod]
    public void Bake_navmesh_is_capability_gated_and_adopts_the_count()
    {
        using var legacy = new Fixture();
        Assert.IsFalse(legacy.Scene.SupportsNavMesh);
        Assert.IsFalse(legacy.Scene.BakeNavMesh());
        Assert.AreEqual(0, legacy.Source.BakeNavMeshCalls,
            "a pre-v1.51 host must never receive op 103");

        using var modern = new Fixture(navMesh: true);
        Assert.IsTrue(modern.Scene.SupportsNavMesh);
        Assert.AreEqual(NovaStrings.Get("viewport.navmesh.not-baked"),
            modern.Scene.NavMeshStatusText);
        modern.Scene.NavMeshCellSize = 0.25f;
        Assert.IsTrue(modern.Scene.BakeNavMesh());
        Assert.AreEqual(1, modern.Source.BakeNavMeshCalls);
        Assert.AreEqual(0.25f, modern.Source.LastNavCellSize, 1e-6f);
        Assert.AreEqual(NovaStrings.Format("viewport.navmesh.baked", 42u),
            modern.Scene.NavMeshStatusText);

        modern.Scene.ShowNavMeshOverlay = true;
        Assert.IsTrue(modern.Scene.ShowNavMeshOverlay);
    }

    [TestMethod]
    public void Editor_script_applies_recorded_ops_as_one_transaction()
    {
        using var legacy = new Fixture();
        var legacyRoot = Path.Combine(
            Path.GetTempPath(), $"nova-script-{Guid.NewGuid():N}");
        Directory.CreateDirectory(Path.Combine(legacyRoot, "scripts"));
        File.WriteAllText(Path.Combine(legacyRoot, "scripts", "test.lua"),
            "editor_log(\"x\")\n");
        legacy.Workspace.AssetCatalog = new AssetCatalog(legacyRoot);
        legacy.Workspace.AssetCatalog.Rebuild();
        Assert.IsFalse(legacy.Scene.SupportsEditorScripts);
        Assert.IsFalse(legacy.Scene.RunEditorScript("scripts/test.lua"));
        Assert.AreEqual(0, legacy.Source.ExecuteEditorScriptCalls,
            "a pre-v1.52 host must never receive op 107");

        using var fixture = new Fixture(editorScripts: true);
        var root = Path.Combine(
            Path.GetTempPath(), $"nova-script-{Guid.NewGuid():N}");
        Directory.CreateDirectory(Path.Combine(root, "scripts"));
        File.WriteAllText(Path.Combine(root, "scripts", "test.lua"),
            "editor_log(\"x\")\n");
        fixture.Workspace.AssetCatalog = new AssetCatalog(root);
        fixture.Workspace.AssetCatalog.Rebuild();
        Assert.IsNotNull(
            fixture.Workspace.AssetCatalog.FindByRelativePath("scripts/test.lua"),
            "catalog root: " + root);
        fixture.Source.EditorScriptJson =
            "{\"ok\":true,\"ops\":[" +
            "{\"op\":\"select\",\"name\":\"Enemy\"}," +
            "{\"op\":\"setPosition\",\"name\":\"Enemy\",\"x\":9,\"y\":8,\"z\":7}," +
            "{\"op\":\"log\",\"message\":\"done\"}]}";
        var undoBefore = fixture.Workspace.History.UndoCount;

        Assert.IsTrue(fixture.Scene.RunEditorScript("scripts/test.lua"));
        Assert.AreEqual(1, fixture.Source.ExecuteEditorScriptCalls);
        Assert.AreEqual("entity.enemy",
            fixture.Workspace.Selection.SelectedId!.Value.Value);
        var enemy = fixture.Workspace.Document.Find(new UiId("entity.enemy"))!;
        Assert.AreEqual(9d, enemy.GetProperty("position.x"));
        Assert.AreEqual(8d, enemy.GetProperty("position.y"));
        Assert.AreEqual(undoBefore + 1, fixture.Workspace.History.UndoCount,
            "all transform ops join one composite undo entry");
        StringAssert.Contains(fixture.Scene.DeltaText, "done");

        fixture.Source.EditorScriptJson =
            "{\"ok\":true,\"ops\":[" +
            "{\"op\":\"setPosition\",\"name\":\"Ghost\",\"x\":1,\"y\":1,\"z\":1}]}";
        var undoBeforeAbort = fixture.Workspace.History.UndoCount;
        Assert.IsFalse(fixture.Scene.RunEditorScript("scripts/test.lua"));
        Assert.AreEqual(undoBeforeAbort, fixture.Workspace.History.UndoCount,
            "an unknown target aborts the script before anything applies");
        Assert.AreEqual(9d, enemy.GetProperty("position.x"));

        // The snapshot seed carries current world positions for branching.
        StringAssert.Contains(fixture.Source.LastSnapshotChunk, "Enemy");

        fixture.Source.EditorScriptJson =
            "{\"ok\":true,\"ops\":[" +
            "{\"op\":\"createEntity\",\"name\":\"Scripted\"}," +
            "{\"op\":\"setPosition\",\"name\":\"Scripted\",\"x\":5,\"y\":5,\"z\":5}," +
            "{\"op\":\"deleteEntity\",\"name\":\"Player\"}," +
            "{\"op\":\"log\",\"message\":\"structural done\"}]}";
        Assert.IsTrue(fixture.Scene.RunEditorScript("scripts/test.lua"));
        var scripted = fixture.Workspace.Document.Root.Descendants()
            .Single(node => node.Name == "Scripted");
        Assert.AreEqual(5d, scripted.GetProperty("position.x"));
        Assert.IsNull(fixture.Workspace.Document.Find(new UiId("entity.player")));
        StringAssert.Contains(fixture.Scene.DeltaText, "structural done");
        Assert.IsTrue(fixture.Scene.HasScriptLogEntries);
        Assert.IsTrue(fixture.Scene.ScriptLogEntries
            .Any(entry => entry.Message == "structural done"));
        fixture.Scene.ClearScriptLog();
        Assert.IsFalse(fixture.Scene.HasScriptLogEntries);
        Assert.IsTrue(fixture.Scene.HasNoScriptLogEntries);
    }

    [TestMethod]
    public void Editor_script_runner_rejects_wasm_assets_without_native_execution()
    {
        var (fixture, root) = CreateEditorScriptFixture();
        try
        {
            File.WriteAllBytes(Path.Combine(root, "scripts", "agent.wasm"),
                [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);
            fixture.Workspace.AssetCatalog = new AssetCatalog(root);
            fixture.Workspace.AssetCatalog.Rebuild();
            Assert.IsNotNull(fixture.Workspace.AssetCatalog
                .FindByRelativePath("scripts/agent.wasm"));
            var callsBefore = fixture.Source.ExecuteEditorScriptCalls;

            Assert.IsFalse(fixture.Scene.RunEditorScript("scripts/agent.wasm"));
            Assert.AreEqual(callsBefore, fixture.Source.ExecuteEditorScriptCalls,
                "WASM must never reach the native Lua editor-script op");
            Assert.AreEqual(NovaStrings.Get("viewport.script.unsupported"),
                fixture.Scene.DeltaText);
        }
        finally
        {
            try { Directory.Delete(root, recursive: true); } catch { }
        }
    }

    [TestMethod]
    public void Editor_script_logs_native_profile_line_when_present()
    {
        var (fixture, root) = CreateEditorScriptFixture();
        try
        {
            fixture.Source.EditorScriptJson =
                "{\"ok\":true,\"ops\":[],\"profile\":{" +
                "\"elapsedMicros\":1234,\"instructions\":5000," +
                "\"memoryPeakBytes\":4096,\"allocatedBytes\":8192}}";
            Assert.IsTrue(fixture.Scene.RunEditorScript("scripts/test.lua"));
            Assert.IsTrue(fixture.Scene.ScriptLogEntries.Any(entry =>
                entry.Message.Contains("Script profile", StringComparison.Ordinal) &&
                entry.Message.Contains("1234", StringComparison.Ordinal) &&
                entry.Message.Contains("5000", StringComparison.Ordinal) &&
                entry.Message.Contains("8192", StringComparison.Ordinal)));
        }
        finally
        {
            try { Directory.Delete(root, recursive: true); } catch { }
        }
    }

    private static (Fixture Fixture, string Root) CreateEditorScriptFixture()
    {
        var fixture = new Fixture(editorScripts: true);
        var root = Path.Combine(
            Path.GetTempPath(), $"nova-script-{Guid.NewGuid():N}");
        Directory.CreateDirectory(Path.Combine(root, "scripts"));
        File.WriteAllText(Path.Combine(root, "scripts", "test.lua"),
            "editor_log(\"x\")\n");
        fixture.Workspace.AssetCatalog = new AssetCatalog(root);
        fixture.Workspace.AssetCatalog.Rebuild();
        return (fixture, root);
    }

    [TestMethod]
    public void Editor_script_select_then_move_selected_uses_script_selection()
    {
        var (fixture, root) = CreateEditorScriptFixture();
        try
        {
            var player = fixture.Workspace.Document.Find(new UiId("entity.player"))!;
            var enemy = fixture.Workspace.Document.Find(new UiId("entity.enemy"))!;
            var playerX = Convert.ToDouble(player.GetProperty("position.x"));
            var enemyX = Convert.ToDouble(enemy.GetProperty("position.x"));
            var expected = TransformGizmoMath.TranslateWorld(
                enemy, new Vector3(1, 2, 3));
            fixture.Source.EditorScriptJson =
                "{\"ok\":true,\"ops\":[" +
                "{\"op\":\"select\",\"name\":\"Enemy\"}," +
                "{\"op\":\"moveSelected\",\"dx\":1,\"dy\":2,\"dz\":3}]}";

            Assert.IsTrue(fixture.Scene.RunEditorScript("scripts/test.lua"));
            Assert.AreEqual("entity.enemy",
                fixture.Workspace.Selection.SelectedId!.Value.Value);
            Assert.AreEqual(playerX,
                Convert.ToDouble(player.GetProperty("position.x")), 1e-9,
                "moveSelected must not move the pre-script primary selection");
            Assert.AreEqual(expected[0],
                Convert.ToDouble(enemy.GetProperty("position.x")), 1e-6);
            Assert.AreEqual(expected[1],
                Convert.ToDouble(enemy.GetProperty("position.y")), 1e-6);
            Assert.AreNotEqual(enemyX,
                Convert.ToDouble(enemy.GetProperty("position.x")));
        }
        finally
        {
            fixture.Dispose();
            try { Directory.Delete(root, recursive: true); } catch { }
        }
    }

    [TestMethod]
    public void Editor_script_rejects_late_failure_without_partial_mutation()
    {
        var (fixture, root) = CreateEditorScriptFixture();
        try
        {
            var document = fixture.Workspace.Document;
            var nodeCount = document.AllNodes().Count();
            var undoBefore = fixture.Workspace.History.UndoCount;
            var selectionBefore = fixture.Workspace.Selection.SelectedId;
            fixture.Source.EditorScriptJson =
                "{\"ok\":true,\"ops\":[" +
                "{\"op\":\"createEntity\",\"name\":\"Scratch\"}," +
                "{\"op\":\"setPosition\",\"name\":\"Scratch\",\"x\":1,\"y\":2,\"z\":3}," +
                "{\"op\":\"setPosition\",\"name\":\"Scratch\",\"y\":2,\"z\":3}," +
                "{\"op\":\"log\",\"message\":\"never\"}]}";

            Assert.IsFalse(fixture.Scene.RunEditorScript("scripts/test.lua"));
            Assert.AreEqual(nodeCount, document.AllNodes().Count());
            Assert.IsFalse(document.Root.Descendants().Any(n => n.Name == "Scratch"));
            Assert.AreEqual(undoBefore, fixture.Workspace.History.UndoCount);
            Assert.AreEqual(selectionBefore, fixture.Workspace.Selection.SelectedId);
            Assert.IsFalse(fixture.Scene.HasScriptLogEntries);
        }
        finally
        {
            fixture.Dispose();
            try { Directory.Delete(root, recursive: true); } catch { }
        }
    }

    [TestMethod]
    public void Editor_script_structural_and_transform_ops_undo_as_one_entry()
    {
        var (fixture, root) = CreateEditorScriptFixture();
        try
        {
            var document = fixture.Workspace.Document;
            var undoBefore = fixture.Workspace.History.UndoCount;
            fixture.Source.EditorScriptJson =
                "{\"ok\":true,\"ops\":[" +
                "{\"op\":\"createEntity\",\"name\":\"Scripted\"}," +
                "{\"op\":\"setPosition\",\"name\":\"Scripted\",\"x\":5,\"y\":5,\"z\":5}," +
                "{\"op\":\"deleteEntity\",\"name\":\"Player\"}," +
                "{\"op\":\"log\",\"message\":\"structural done\"}]}";

            Assert.IsTrue(fixture.Scene.RunEditorScript("scripts/test.lua"));
            Assert.AreEqual(undoBefore + 1, fixture.Workspace.History.UndoCount,
                "structural and transform operations must share one history entry");
            var scripted = document.Root.Descendants().Single(n => n.Name == "Scripted");
            Assert.AreEqual(5d, scripted.GetProperty("position.x"));
            Assert.IsNull(document.Find(new UiId("entity.player")));

            fixture.Workspace.History.Undo();
            Assert.IsNotNull(document.Find(new UiId("entity.player")));
            Assert.IsFalse(document.Root.Descendants().Any(n => n.Name == "Scripted"));
            fixture.Workspace.History.Redo();
            Assert.IsNull(document.Find(new UiId("entity.player")));
            Assert.IsNotNull(document.Root.Descendants().Single(n => n.Name == "Scripted"));
        }
        finally
        {
            fixture.Dispose();
            try { Directory.Delete(root, recursive: true); } catch { }
        }
    }

    [TestMethod]
    public void Editor_script_snapshot_uses_lua_safe_string_escapes()
    {
        var (fixture, root) = CreateEditorScriptFixture();
        try
        {
            var node = SceneNodeSchema.CreateNode(
                new UiId("entity.cjk"), "Enemy \"中文\"\\line", "Entity");
            fixture.Workspace.Document.AddNode(fixture.Workspace.Document.Root, node);
            fixture.Source.EditorScriptJson = "{\"ok\":true,\"ops\":[]}";

            Assert.IsTrue(fixture.Scene.RunEditorScript("scripts/test.lua"));
            var snapshot = fixture.Source.LastSnapshotChunk;
            Assert.IsNotNull(snapshot);
            StringAssert.Contains(snapshot, "中文");
            Assert.IsFalse(snapshot.Contains("\\u4E2D", StringComparison.OrdinalIgnoreCase),
                "non-ASCII node names must not become JSON \\uXXXX escapes");
            StringAssert.Contains(snapshot, "[\"Enemy \\\"中文\\\"\\\\line\"]={");
        }
        finally
        {
            fixture.Dispose();
            try { Directory.Delete(root, recursive: true); } catch { }
        }
    }

    [TestMethod]
    public void Editor_script_snapshot_keeps_duplicate_names_deterministic()
    {
        var (fixture, root) = CreateEditorScriptFixture();
        try
        {
            var first = SceneNodeSchema.CreateNode(
                new UiId("entity.dup1"), "Dup", "Entity");
            first.SetProperty("position.x", 1d);
            var second = SceneNodeSchema.CreateNode(
                new UiId("entity.dup2"), "Dup", "Entity");
            second.SetProperty("position.x", 9d);
            fixture.Workspace.Document.AddNode(
                fixture.Workspace.Document.Root, first);
            fixture.Workspace.Document.AddNode(
                fixture.Workspace.Document.Root, second);
            fixture.Source.EditorScriptJson = "{\"ok\":true,\"ops\":[]}";

            Assert.IsTrue(fixture.Scene.RunEditorScript("scripts/test.lua"));
            var snapshot = fixture.Source.LastSnapshotChunk;
            Assert.IsNotNull(snapshot);
            const string key = "[\"Dup\"]={";
            var firstIndex = snapshot.IndexOf(key, StringComparison.Ordinal);
            var secondIndex = snapshot.IndexOf(
                key, firstIndex + key.Length, StringComparison.Ordinal);
            Assert.IsTrue(firstIndex >= 0 && secondIndex > firstIndex,
                "duplicate names stay deterministic in declaration order");
            StringAssert.Contains(snapshot[firstIndex..secondIndex], "x=1");
            StringAssert.Contains(snapshot[secondIndex..], "x=9");
        }
        finally
        {
            fixture.Dispose();
            try { Directory.Delete(root, recursive: true); } catch { }
        }
    }

    [TestMethod]
    public void Skeleton_overlay_is_gated_by_the_v145_capability()
    {
        using var legacy = new Fixture();
        Assert.IsFalse(legacy.Scene.SupportsSkeletonOverlays,
            "a pre-v1.45 host ignores overlay bit 11");

        using var modern = new Fixture(skeletonOverlays: true);
        Assert.IsTrue(modern.Scene.SupportsSkeletonOverlays);
        Assert.IsFalse(modern.Scene.ShowSkeletonOverlay);

        modern.Scene.ShowSkeletonOverlay = true;
        Assert.AreEqual(2048, modern.Scene.OverlayMask & 2048);
        Assert.AreEqual(2048, modern.Source.LastOverlayMask & 2048,
            "the skeleton bit must reach the native overlay mask");

        modern.Scene.ShowSkeletonOverlay = false;
        Assert.AreEqual(0, modern.Scene.OverlayMask & 2048);
        Assert.AreEqual(0, modern.Source.LastOverlayMask & 2048);
    }

    [TestMethod]
    public void Weight_overlay_is_gated_by_the_v146_capability()
    {
        using var legacy = new Fixture(skeletonOverlays: true);
        Assert.IsFalse(legacy.Scene.SupportsWeightOverlays,
            "a pre-v1.46 host ignores overlay bit 12");

        using var modern = new Fixture(
            skeletonOverlays: true, weightOverlays: true);
        Assert.IsTrue(modern.Scene.SupportsWeightOverlays);
        Assert.IsFalse(modern.Scene.ShowWeightOverlay);

        modern.Scene.ShowWeightOverlay = true;
        Assert.AreEqual(4096, modern.Scene.OverlayMask & 4096);
        Assert.AreEqual(4096, modern.Source.LastOverlayMask & 4096,
            "the weight bit must reach the native overlay mask");

        modern.Scene.ShowWeightOverlay = false;
        Assert.AreEqual(0, modern.Scene.OverlayMask & 4096);
        Assert.AreEqual(0, modern.Source.LastOverlayMask & 4096);
    }

    [TestMethod]
    public void Weight_bone_filter_is_gated_by_the_v147_capability()
    {
        // v1.46 host: the weights toggle still works, but there is no picker and
        // no op-98 traffic.
        using var legacy = new Fixture(
            skeletonOverlays: true, weightOverlays: true);
        Assert.IsFalse(legacy.Scene.SupportsWeightBoneFilter);
        Assert.AreEqual(0, legacy.Scene.WeightBoneChoices.Count);
        legacy.Scene.ShowWeightOverlay = true;
        legacy.Scene.SelectedWeightBone = "Hips";
        Assert.AreEqual(0, legacy.Source.WeightBoneCalls,
            "a v1.46 host must never receive op 98");

        using var modern = new Fixture(
            skeletonOverlays: true, weightOverlays: true,
            weightBoneFilter: true);
        modern.Source.SkinningBones = ["Hips", "Spine"];
        Assert.IsTrue(modern.Scene.SupportsWeightBoneFilter);
        modern.Scene.ShowWeightOverlay = true;
        modern.Scene.RefreshWeightBoneChoices();
        CollectionAssert.AreEqual(
            new[] { modern.Scene.WeightBoneChoices[0], "Hips", "Spine" },
            modern.Scene.WeightBoneChoices.ToArray());

        var baseline = modern.Source.WeightBoneCalls;
        modern.Scene.SelectedWeightBone = "Spine";
        Assert.AreEqual("Spine", modern.Source.LastWeightBone,
            "the chosen bone reaches op 98");
        Assert.AreEqual(baseline + 1, modern.Source.WeightBoneCalls);

        modern.Scene.SelectedWeightBone =
            modern.Scene.WeightBoneChoices[0];
        Assert.IsNull(modern.Source.LastWeightBone,
            "the first entry restores the max-influence view");
        Assert.AreEqual(baseline + 2, modern.Source.WeightBoneCalls);

        // A scene swap that no longer owns the selected bone must fall back
        // rather than keep filtering by a missing name.
        modern.Scene.SelectedWeightBone = "Hips";
        modern.Source.SkinningBones = ["Spine"];
        modern.Scene.RefreshWeightBoneChoices();
        Assert.IsNull(modern.Source.LastWeightBone);
    }

    [TestMethod]
    public void Overlay_style_reaches_the_source_when_the_host_supports_it()
    {
        using var fixture = new Fixture(
            overlayStyle: true, overlayLineWidth: true);

        Assert.IsTrue(fixture.Scene.SupportsOverlayStyle);
        Assert.AreEqual(1, fixture.Source.OverlayStyleCalls);
        Assert.AreEqual(ViewportOverlayStyle.Default,
            fixture.Source.LastOverlayStyle);

        fixture.Scene.OverlayOpacity = 0.4f;
        Assert.AreEqual(0.4f, fixture.Source.LastOverlayStyle.Opacity, 1e-4f);
        Assert.AreEqual(25, fixture.Source.LastOverlayMask,
            "the style travels with the current overlay mask");

        fixture.Scene.OverlayTint = "Warm";
        Assert.AreEqual(1f, fixture.Source.LastOverlayStyle.TintR, 1e-4f);
        Assert.AreEqual(0.78f, fixture.Source.LastOverlayStyle.TintG, 1e-4f);
        Assert.AreEqual(0.55f, fixture.Source.LastOverlayStyle.TintB, 1e-4f);

        fixture.Scene.OverlayMarkerScale = 2f;
        Assert.AreEqual(2f, fixture.Source.LastOverlayStyle.MarkerScale, 1e-4f);

        fixture.Scene.OverlayLineWidth = 2.5f;
        Assert.AreEqual(2.5f, fixture.Source.LastOverlayStyle.LineWidth, 1e-4f);

        // Out-of-range values clamp before leaving the view model.
        fixture.Scene.OverlayOpacity = 3f;
        Assert.AreEqual(1f, fixture.Source.LastOverlayStyle.Opacity, 1e-4f);
        fixture.Scene.OverlayMarkerScale = 0f;
        Assert.AreEqual(ViewportOverlayStyle.MinMarkerScale,
            fixture.Source.LastOverlayStyle.MarkerScale, 1e-4f);
        fixture.Scene.OverlayLineWidth = 0f;
        Assert.AreEqual(ViewportOverlayStyle.MinLineWidth,
            fixture.Source.LastOverlayStyle.LineWidth, 1e-4f);

        // Unknown tint names fall back to neutral instead of reaching native.
        fixture.Scene.OverlayTint = "Missing";
        Assert.AreEqual(ViewportOverlayStyle.DefaultTintName,
            fixture.Scene.OverlayTint);
        Assert.AreEqual(1f, fixture.Source.LastOverlayStyle.TintR, 1e-4f);
    }

    [TestMethod]
    public void Overlay_line_width_is_gated_by_capability_and_clamped()
    {
        using var legacy = new Fixture(overlayStyle: true);
        Assert.IsFalse(legacy.Scene.SupportsOverlayLineWidth);
        legacy.Scene.OverlayLineWidth = 3f;
        Assert.AreEqual(ViewportOverlayStyle.DefaultLineWidth,
            legacy.Source.LastOverlayStyle.LineWidth, 1e-4f,
            "a v1.38 host must keep the five-float style payload");

        using var modern = new Fixture(
            overlayStyle: true, overlayLineWidth: true);
        Assert.IsTrue(modern.Scene.SupportsOverlayLineWidth);
        modern.Scene.OverlayLineWidth = 2.5f;
        Assert.AreEqual(2.5f, modern.Source.LastOverlayStyle.LineWidth, 1e-4f);
        modern.Scene.OverlayLineWidth = 9f;
        Assert.AreEqual(ViewportOverlayStyle.MaxLineWidth,
            modern.Source.LastOverlayStyle.LineWidth, 1e-4f);
    }

    [TestMethod]
    public void Overlay_style_persists_and_restores()
    {
        using var fixture = new Fixture(
            overlayStyle: true, overlayLineWidth: true);
        fixture.Scene.OverlayOpacity = 0.35f;
        fixture.Scene.OverlayTint = "Cool";
        fixture.Scene.OverlayMarkerScale = 1.5f;
        fixture.Scene.OverlayLineWidth = 3f;

        var stored = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(stored);
        Assert.AreEqual(0.35f, stored!.OverlayOpacity!.Value, 1e-4f);
        Assert.AreEqual("Cool", stored.OverlayTint);
        Assert.AreEqual(1.5f, stored.OverlayMarkerScale!.Value, 1e-4f);
        Assert.AreEqual(3f, stored.OverlayLineWidth!.Value, 1e-4f);

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.AreEqual(0.35f, restored.OverlayOpacity, 1e-4f);
        Assert.AreEqual("Cool", restored.OverlayTint);
        Assert.AreEqual(1.5f, restored.OverlayMarkerScale, 1e-4f);
        Assert.AreEqual(3f, restored.OverlayLineWidth, 1e-4f);
        Assert.AreEqual(0.35f, fixture.Source.LastOverlayStyle.Opacity, 1e-4f);
        Assert.AreEqual(0.55f, fixture.Source.LastOverlayStyle.TintR, 1e-4f);
    }


    [TestMethod]
    public void Returning_display_preferences_to_defaults_clears_the_block()
    {
        using var fixture = new Fixture();
        fixture.Scene.GridCellSize = 4;
        Assert.IsNotNull(fixture.Workspace.Layout.Viewport);

        fixture.Scene.GridCellSize = 1;
        Assert.IsNull(fixture.Workspace.Layout.Viewport,
            "defaults collapse to no persisted viewport block");
    }

    [TestMethod]
    public void Quad_presentation_survives_a_new_view_model()
    {
        using var fixture = new Fixture(quadLayout: true);
        Assert.IsTrue(fixture.Source.TrySetCameraSnapshot(
            new ViewportCameraSnapshot(
                ViewportCameraState.ProjectionPerspective,
                0f, 0f, 0f, 0f, 0f, 10f, 60f, 5f, 0.1f, 1000f)));
        fixture.Scene.QuadView = true;
        var slot2 = new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionPerspective,
            1f, 2f, 3f, 35f, -20f, 12f, 66f, 5f, 0.1f, 1000f, 0.3f);
        Assert.IsTrue(fixture.Source.TrySetViewportCameraSnapshot(2, slot2));
        fixture.Scene.ActiveViewportSlot = 3;
        fixture.Scene.QuadSplitX = 0.3;
        fixture.Scene.QuadSplitY = 0.7;

        var stored = fixture.Workspace.Layout.Viewport;
        Assert.IsNotNull(stored);
        Assert.IsTrue(stored!.QuadView);
        Assert.AreEqual(3, stored.ActiveViewportSlot);
        Assert.AreEqual(0.3f, stored.QuadSplitX!.Value, 1e-4f);
        Assert.AreEqual(0.7f, stored.QuadSplitY!.Value, 1e-4f);
        Assert.AreEqual(3, stored.SlotCameras!.Count);
        Assert.AreEqual(2, stored.SlotCameras[0].Slot);
        Assert.AreEqual(slot2, stored.SlotCameras[0].Snapshot);

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.IsTrue(restored.QuadView);
        Assert.AreEqual(3, restored.ActiveViewportSlot);
        Assert.AreEqual(0.3, restored.QuadSplitX, 1e-4);
        Assert.AreEqual(0.7, restored.QuadSplitY, 1e-4);

        Assert.IsTrue(fixture.Source.LastQuadLayout,
            "restoring quad view must reach the frame source");
        Assert.AreEqual(3, fixture.Source.LastActiveSlot);
        Assert.AreEqual(0.3f, fixture.Source.LastSplitX, 1e-4f);
        Assert.AreEqual(0.7f, fixture.Source.LastSplitY, 1e-4f);
        Assert.IsTrue(fixture.Source.SlotCameras.TryGetValue(2, out var pane2));
        Assert.AreEqual(slot2, pane2,
            "persisted pane cameras must win over the Top/Front/Right seed");
    }

    [TestMethod]
    public void Returning_quad_presentation_to_defaults_clears_the_block()
    {
        using var fixture = new Fixture(quadLayout: true);
        fixture.Scene.QuadView = true;
        Assert.IsNotNull(fixture.Workspace.Layout.Viewport);

        fixture.Scene.QuadView = false;
        Assert.IsNull(fixture.Workspace.Layout.Viewport,
            "single layout with default splits stores nothing");
    }

    [TestMethod]
    public void Quad_preference_is_ignored_when_the_host_lacks_layout_support()
    {
        using var fixture = new Fixture();
        fixture.Workspace.UpdateViewportState(new ViewportWorkspaceState
        {
            QuadView = true,
            ActiveViewportSlot = 2,
            QuadSplitX = 0.4f,
            QuadSplitY = 0.6f,
        });

        using var restored = new SceneViewportViewModel(fixture.Workspace);
        Assert.IsFalse(restored.QuadView,
            "a v1.33 host must not enter a quad layout it cannot render");
        Assert.IsFalse(fixture.Source.LastQuadLayout);
        Assert.AreEqual(0, fixture.Source.SplitCalls,
            "split exports are absent too, so nothing is sent");
    }

    [TestMethod]
    public void Navigation_hints_follow_canvas_focus_and_the_user_preference()
    {
        using var fixture = new Fixture();

        Assert.IsFalse(fixture.Scene.NavigationHintsVisible,
            "no keyboard focus yet");

        fixture.Scene.SetNavigationHintsFocused(true);
        Assert.IsTrue(fixture.Scene.NavigationHintsVisible);

        fixture.Scene.ShowNavigationHints = false;
        Assert.IsFalse(fixture.Scene.NavigationHintsVisible);

        fixture.Scene.ShowNavigationHints = true;
        Assert.IsTrue(fixture.Scene.NavigationHintsVisible);

        fixture.Scene.SetNavigationHintsFocused(false);
        Assert.IsFalse(fixture.Scene.NavigationHintsVisible);
    }

    [TestMethod]
    public void Navigation_hints_stay_hidden_when_the_host_has_no_camera_state()
    {
        var path = Path.Combine(
            Path.GetTempPath(), $"nova-viewport-hints-{Guid.NewGuid():N}.json");
        var workspace = EditorWorkspace.CreateSample(path);
        workspace.ViewportFrameSource = new OfflineFrameSource();
        using var scene = new SceneViewportViewModel(workspace);

        scene.SetNavigationHintsFocused(true);

        Assert.IsFalse(scene.NavigationHintsVisible,
            "the offline host cannot honor numpad camera keys");
    }

    [TestMethod]
    public void Tag_filter_hides_entities_with_other_tags_and_composes_with_local_view()
    {
        using var fixture = new Fixture();
        var document = fixture.Workspace.Document;
        document.Find(new UiId("entity.player"))!.SetProperty("entity.tag", "Player");
        document.Find(new UiId("entity.enemy"))!.SetProperty("entity.tag", "Enemy");
        document.Find(new UiId("entity.arena"))!.SetProperty("entity.tag", "Environment");
        document.MarkChanged();

        fixture.Scene.RefreshTagFilterOptions();
        Assert.AreEqual(5, fixture.Scene.TagFilterOptions.Count,
            "the all-tags entry plus Player, Enemy, Environment and Untagged");

        fixture.Scene.TagFilter = "Player";
        Assert.IsTrue(fixture.Workspace.SceneProjection!.IsIsolating);
        var visible = SpriteVisibility(fixture.Source);
        Assert.IsTrue(visible["Player"]);
        Assert.IsFalse(visible["Enemy"]);
        Assert.IsFalse(visible["Arena"]);

        // Local View composes as an intersection, so selecting the tagged
        // player keeps it visible without resurrecting the other tags.
        fixture.Workspace.Selection.Clear();
        var player = document.Find(new UiId("entity.player"))!;
        fixture.Workspace.Selection.Select(player.Id);
        fixture.Scene.LocalView = true;
        visible = SpriteVisibility(fixture.Source);
        Assert.IsTrue(visible["Player"]);
        Assert.IsFalse(visible["Enemy"]);

        // Leaving Local View keeps the tag filter in force instead of
        // restoring the whole scene.
        fixture.Scene.LocalView = false;
        visible = SpriteVisibility(fixture.Source);
        Assert.IsTrue(visible["Player"]);
        Assert.IsFalse(visible["Enemy"]);

        fixture.Scene.TagFilter = null;
        Assert.IsFalse(fixture.Workspace.SceneProjection.IsIsolating);
        visible = SpriteVisibility(fixture.Source);
        Assert.IsTrue(visible["Player"]);
        Assert.IsTrue(visible["Enemy"]);
        Assert.IsTrue(visible["Arena"]);
    }

    [TestMethod]
    public void Tag_filter_keeps_children_of_a_tagged_collection_root_visible()
    {
        using var fixture = new Fixture();
        var document = fixture.Workspace.Document;
        var arena = document.Find(new UiId("entity.arena"))!;
        arena.SetProperty("entity.tag", "Environment");

        // A child keeps its own default tag. Tagging the parent collection
        // must still show the whole subtree instead of flattening it away.
        var child = Nova.Editor.Services.Model.SceneNodeSchema.CreateNode(
            new UiId("entity.arena.child"), "Arena Child", "Entity");
        child.SetProperty("sprite.asset", "sprites/arena-child.png");
        document.AddNode(arena, child);

        var enemyChild = Nova.Editor.Services.Model.SceneNodeSchema.CreateNode(
            new UiId("entity.enemy.child"), "Enemy Child", "Entity");
        enemyChild.SetProperty("sprite.asset", "sprites/enemy-child.png");
        document.AddNode(document.Find(new UiId("entity.enemy"))!, enemyChild);
        document.MarkChanged();

        fixture.Scene.RefreshTagFilterOptions();
        fixture.Scene.TagFilter = "Environment";

        var visible = SpriteVisibility(fixture.Source);
        Assert.IsTrue(visible["Arena"], "the tagged root stays visible");
        Assert.IsTrue(visible["Arena Child"],
            "a descendant of the tagged root stays visible even with a different tag");
        Assert.IsFalse(visible["Enemy Child"],
            "children of other roots remain filtered out");

        fixture.Scene.TagFilter = null;
        visible = SpriteVisibility(fixture.Source);
        Assert.IsTrue(visible["Arena Child"]);
        Assert.IsTrue(visible["Enemy Child"]);
    }

    [TestMethod]
    public void Tag_filter_options_clear_when_the_last_entity_loses_the_tag()
    {
        using var fixture = new Fixture();
        var document = fixture.Workspace.Document;
        var enemy = document.Find(new UiId("entity.enemy"))!;
        enemy.SetProperty("entity.tag", "Enemy");
        document.MarkChanged();

        fixture.Scene.RefreshTagFilterOptions();
        fixture.Scene.SelectedTagFilterOption =
            fixture.Scene.TagFilterOptions.Single(option => option.Tag == "Enemy");
        Assert.AreEqual("Enemy", fixture.Scene.TagFilter);
        Assert.IsTrue(fixture.Workspace.SceneProjection!.IsIsolating);

        enemy.SetProperty("entity.tag", "Untagged");
        document.MarkChanged();
        fixture.Scene.RefreshTagFilterOptions();

        Assert.IsNull(fixture.Scene.TagFilter,
            "the dropdown must not keep a tag that no entity carries");
        Assert.IsFalse(fixture.Workspace.SceneProjection.IsIsolating);
        Assert.IsNull(fixture.Scene.SelectedTagFilterOption!.Tag);
        Assert.IsTrue(SpriteVisibility(fixture.Source)["Enemy"],
            "falling back to all tags restores the hidden entity");
    }

    private static Dictionary<string, bool> SpriteVisibility(FakeFrameSource source)
    {
        using var parsed = JsonDocument.Parse(source.LastProjection!);
        var result = new Dictionary<string, bool>(StringComparer.Ordinal);
        foreach (var entity in parsed.RootElement
            .GetProperty("entities").EnumerateArray())
        {
            if (!entity.TryGetProperty("spriteVisible", out var visible))
                continue;
            result[entity.GetProperty("name").GetString()!] =
                visible.GetBoolean();
        }
        return result;
    }

    private sealed class Fixture : IDisposable
    {
        public Fixture(bool gizmo = true, bool quadLayout = false,
            bool overlayStyle = false,
            bool overlayLineWidth = false,
            bool ssao = false,
            bool ibl = false,
            bool skeletonOverlays = false,
            bool weightOverlays = false,
            bool weightBoneFilter = false,
            bool iblSource = false,
            bool materialPreview = false,
            bool lightProbes = false,
            bool navMesh = false,
            bool editorScripts = false,
            bool shadow = false,
            bool animScrub = false,
            bool renderedView = false,
            bool animTransport = false,
            bool clipSelection = false,
            bool customGizmo = false)
        {
            var path = Path.Combine(
                Path.GetTempPath(), $"nova-viewport-wiring-{Guid.NewGuid():N}.json");
            Workspace = EditorWorkspace.CreateSample(path);
            var baseProfile = quadLayout
                ? SceneViewportCapabilities.EngineHostQuad
                : SceneViewportCapabilities.EngineHost;
            var profile = baseProfile with
            {
                SupportsGizmoState = gizmo,
                SupportsOverlayStyle = overlayStyle,
                SupportsOverlayLineWidth = overlayLineWidth,
                SupportsSSAO = ssao,
                SupportsIBL = ibl,
                SupportsSkeletonOverlays = skeletonOverlays,
                SupportsWeightOverlays = weightOverlays,
                SupportsWeightBoneFilter = weightBoneFilter,
                SupportsIBLSource = iblSource,
                SupportsMaterialPreview = materialPreview,
                SupportsLightProbes = lightProbes,
                SupportsNavMesh = navMesh,
                SupportsEditorScripts = editorScripts,
                SupportsShadow = shadow,
                SupportsAnimationScrub = animScrub,
                SupportsRenderedView = renderedView,
                SupportsAnimationTransport = animTransport,
                SupportsAnimationClipSelection = clipSelection,
                SupportsCustomGizmo = customGizmo,
            };
            Source = new FakeFrameSource(profile);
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
        public float LastGridCellSize { get; private set; }
        public float LastGridOpacity { get; private set; }
        public int LastGridPlane { get; private set; }
        public int OverlayCalls { get; private set; }
        public int LastOverlayMask { get; private set; }
        public int OverlayStyleCalls { get; private set; }
        public ViewportOverlayStyle LastOverlayStyle { get; private set; }
        public int WeightBoneCalls { get; private set; }
        public string? LastWeightBone { get; private set; }
        public int CustomGizmoCalls { get; private set; }
        public string? LastCustomGizmo { get; private set; }

        public void SetCustomGizmo(string? payload)
        {
            CustomGizmoCalls++;
            LastCustomGizmo = payload;
        }
        public string[] SkinningBones { get; set; } = Array.Empty<string>();

        public bool SetWeightBone(string? boneName)
        {
            WeightBoneCalls++;
            LastWeightBone = boneName;
            return true;
        }

        public bool TryGetSkinningBones(out string[] bones)
        {
            bones = SkinningBones;
            return true;
        }
        public int SetCameraCalls { get; private set; }
        public ViewportCameraState Camera { get; set; }

        public void SetGizmoState(int tool, bool localAxes)
            => SetGizmoState(tool, localAxes, viewAxes: false);

        public void SetGizmoState(int tool, bool localAxes, bool viewAxes)
            => SetGizmoState(tool, localAxes, viewAxes, primaryPivot: false);

        public void SetGizmoState(int tool, bool localAxes, bool viewAxes,
            bool primaryPivot)
            => SetGizmoState(
                tool, localAxes, viewAxes, primaryPivot, cursorPivot: false);

        public void SetGizmoState(int tool, bool localAxes, bool viewAxes,
            bool primaryPivot, bool cursorPivot)
        {
            GizmoCalls++;
            LastGizmoTool = tool;
            LastGizmoLocal = localAxes;
            LastGizmoView = viewAxes;
            LastGizmoPrimaryPivot = primaryPivot;
            LastGizmoCursorPivot = cursorPivot;
        }

        public void SetGizmoCursor(Vector3 position)
            => LastGizmoCursor = position;

        public void SetGizmoBasis(GizmoBasis? basis)
            => LastGizmoBasis = basis;

        public ViewportCameraSnapshot? LastCameraSnapshot { get; private set; }
        public int ViewModeCalls { get; private set; }
        public int LastViewMode { get; private set; }
        public int SsaoCalls { get; private set; }
        public bool LastSsaoEnabled { get; private set; }
        public float LastSsaoStrength { get; private set; }
        public int GizmoCalls { get; private set; }
        public int LastGizmoTool { get; private set; }
        public bool LastGizmoLocal { get; private set; }
        public bool LastGizmoView { get; private set; }
        public bool LastGizmoPrimaryPivot { get; private set; }
        public bool LastGizmoCursorPivot { get; private set; }
        public Vector3? LastGizmoCursor { get; private set; }
        public GizmoBasis? LastGizmoBasis { get; private set; }
        public int FlySpeedCalls { get; private set; }
        public float LastFlySpeed { get; private set; }
        public int DrawCalls { get; set; }
        public bool GameViewEnabled { get; private set; }
        public int GameViewWidth { get; private set; }
        public int GameViewHeight { get; private set; }
        public float[]? LastRegion { get; private set; }
        public int RegionRequests { get; private set; }
        public ulong[] LastSelection { get; private set; } = Array.Empty<ulong>();

        public void SetSelection(IReadOnlyList<ulong> sceneEntityIds)
            => LastSelection = sceneEntityIds.ToArray();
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
            => SetGrid(visible, cellSize, opacity, plane: 0);

        public bool SetGrid(bool visible, float cellSize, float opacity, int plane)
        {
            GridCalls++;
            LastGridVisible = visible;
            LastGridCellSize = cellSize;
            LastGridOpacity = opacity;
            LastGridPlane = plane;
            return true;
        }

        public string? LastProjection { get; private set; }

        public bool ApplySceneProjection(string projectionJson)
        {
            LastProjection = projectionJson;
            return true;
        }

        public bool SetOverlays(int mask)
        {
            OverlayCalls++;
            LastOverlayMask = mask;
            return true;
        }

        public bool SetOverlays(int mask, ViewportOverlayStyle style)
        {
            OverlayCalls++;
            OverlayStyleCalls++;
            LastOverlayMask = mask;
            LastOverlayStyle = style;
            return true;
        }

        public bool TryGetCamera(out ViewportCameraState camera) { camera = Camera; return true; }
        public bool TrySetCamera(ViewportCameraState camera) { SetCameraCalls++; Camera = camera; return true; }

        public bool TryGetCameraSnapshot(out ViewportCameraSnapshot camera)
        {
            if (LastCameraSnapshot is { } snapshot)
            {
                camera = snapshot;
                return true;
            }
            camera = default;
            return false;
        }
        public bool TrySetCameraSnapshot(ViewportCameraSnapshot camera)
        {
            LastCameraSnapshot = camera;
            Camera = new ViewportCameraState(
                camera.Projection, camera.FieldOfView, camera.OrthographicSize,
                camera.Yaw, camera.Pitch, camera.Distance);
            return true;
        }

        public int LayoutCalls { get; private set; }
        public bool LastQuadLayout { get; private set; }
        public int LastActiveSlot { get; private set; } = 1;
        public Dictionary<int, ViewportCameraSnapshot> SlotCameras { get; } = new();

        public bool TryGetViewportCameraSnapshot(
            int slot, out ViewportCameraSnapshot camera)
            => SlotCameras.TryGetValue(slot, out camera);

        public bool TrySetViewportCameraSnapshot(
            int slot, ViewportCameraSnapshot camera)
        {
            SlotCameras[slot] = camera;
            return true;
        }

        public bool TrySetViewportLayout(bool quad, int activeSlot)
        {
            LayoutCalls++;
            LastQuadLayout = quad;
            LastActiveSlot = activeSlot;
            return true;
        }

        public bool TryGetViewportLayout(out bool quad, out int activeSlot)
        {
            quad = LastQuadLayout;
            activeSlot = LastActiveSlot;
            return true;
        }

        public int SplitCalls { get; private set; }
        public float LastSplitX { get; private set; } = 0.5f;
        public float LastSplitY { get; private set; } = 0.5f;

        public bool TrySetViewportSplit(float splitX, float splitY)
        {
            SplitCalls++;
            LastSplitX = splitX;
            LastSplitY = splitY;
            return true;
        }

        public bool TryGetViewportSplit(out float splitX, out float splitY)
        {
            splitX = LastSplitX;
            splitY = LastSplitY;
            return true;
        }

        public ViewportPickDetail? PickDetail { get; set; }

        public bool TryGetViewportPickDetail(
            float x, float y, out ViewportPickDetail detail)
        {
            detail = PickDetail ?? default;
            return PickDetail is { Valid: true };
        }

        public ViewportSnapDetail? SnapDetail { get; set; }

        public bool TryGetViewportSnapDetail(
            float x, float y, out ViewportSnapDetail detail)
        {
            detail = SnapDetail ?? default;
            return SnapDetail is { Valid: true };
        }

        public bool SetViewMode(int viewMode)
        {
            ViewModeCalls++;
            LastViewMode = viewMode;
            return true;
        }

        public bool SetSSAO(bool enabled, float strength)
        {
            SsaoCalls++;
            LastSsaoEnabled = enabled;
            LastSsaoStrength = strength;
            return true;
        }

        public ViewportEnvironmentState EnvironmentState { get; set; } =
            new(false, true, false, string.Empty);

        public int EnvironmentSetCalls { get; private set; }
        public bool LastEnvironmentEnabled { get; private set; }

        public bool SetEnvironmentEnabled(bool enabled)
        {
            EnvironmentSetCalls++;
            LastEnvironmentEnabled = enabled;
            EnvironmentState = EnvironmentState with
            {
                Enabled = enabled,
                Active = enabled && EnvironmentState.Baked,
            };
            return true;
        }

        public bool TryGetEnvironmentState(out ViewportEnvironmentState state)
        {
            state = EnvironmentState;
            return true;
        }

        public bool ShadowStateEnabled { get; set; }
        public bool ShadowStateValid { get; set; } = true;
        public uint ShadowMapSize { get; set; } = 2048;

        public int ShadowSetCalls { get; private set; }
        public bool LastShadowEnabled { get; private set; }

        public bool SetShadowEnabled(bool enabled)
        {
            ShadowSetCalls++;
            LastShadowEnabled = enabled;
            ShadowStateEnabled = enabled;
            return true;
        }

        public bool ScrubStateEnabled { get; set; }
        public float ScrubStateTime { get; set; }
        public float ScrubStateDuration { get; set; } = 2.5f;

        public int ScrubSetCalls { get; private set; }
        public bool LastScrubEnabled { get; private set; }
        public float LastScrubTime { get; private set; }

        public bool TransportStatePlaying { get; set; }
        public bool TransportStateLoop { get; set; }
        public int TransportSetCalls { get; private set; }
        public bool LastTransportPlaying { get; private set; }
        public bool LastTransportLoop { get; private set; }
        public float TransportStateSpeed { get; set; } = 1f;
        public float LastTransportSpeed { get; private set; } = 1f;

        public AnimationClipInfo[] ClipStateList { get; set; } =
            Array.Empty<AnimationClipInfo>();
        public int ClipStateActive { get; set; } = -1;
        public int ClipSetCalls { get; private set; }
        public ulong LastClipEntityId { get; private set; }
        public int LastClipIndex { get; private set; } = -1;

        public int RenderExposureSetCalls { get; private set; }
        public float LastRenderExposure { get; private set; } = 1.0f;

        public bool SetRenderExposure(float exposure)
        {
            RenderExposureSetCalls++;
            LastRenderExposure = exposure;
            return true;
        }

        public bool SetAnimationScrub(bool enabled, float timeSeconds)
        {
            ScrubSetCalls++;
            LastScrubEnabled = enabled;
            LastScrubTime = timeSeconds;
            ScrubStateEnabled = enabled;
            ScrubStateTime = timeSeconds;
            if (!enabled)
                TransportStatePlaying = false; // native: scrub-off pauses
            return true;
        }

        public bool SetAnimationTransport(bool playing, bool loop, float speed)
        {
            TransportSetCalls++;
            LastTransportPlaying = playing;
            LastTransportLoop = loop;
            TransportStatePlaying = playing;
            TransportStateLoop = loop;
            LastTransportSpeed = speed;
            TransportStateSpeed = speed;
            if (playing)
                ScrubStateEnabled = true; // native: play enables scrub lock
            return true;
        }

        public bool TryGetAnimationTransportState(out bool playing,
            out bool loop, out float speed, out float timeSeconds,
            out float durationSeconds)
        {
            playing = TransportStatePlaying;
            loop = TransportStateLoop;
            speed = TransportStateSpeed;
            timeSeconds = ScrubStateTime;
            durationSeconds = ScrubStateDuration;
            return true;
        }

        public bool TryGetAnimationScrubState(out bool enabled,
            out float timeSeconds, out float durationSeconds)
        {
            enabled = ScrubStateEnabled;
            timeSeconds = ScrubStateTime;
            durationSeconds = ScrubStateDuration;
            return true;
        }

        public bool TryGetAnimationClips(ulong entityId,
            out IReadOnlyList<AnimationClipInfo> clips, out int activeIndex)
        {
            clips = ClipStateList;
            activeIndex = ClipStateActive;
            return true;
        }

        public bool SetAnimationClip(ulong entityId, int clipIndex)
        {
            ClipSetCalls++;
            LastClipEntityId = entityId;
            LastClipIndex = clipIndex;
            if (clipIndex < 0 || clipIndex >= ClipStateList.Length)
                return false;
            ClipStateActive = clipIndex;
            return true;
        }

        public bool TryGetShadowState(out bool enabled, out bool valid,
            out uint mapSize)
        {
            enabled = ShadowStateEnabled;
            valid = ShadowStateValid;
            mapSize = ShadowMapSize;
            return true;
        }

        public int EnvironmentSourceCalls { get; private set; }
        public string? LastEnvironmentSource { get; private set; }

        public bool SetEnvironmentSource(string path)
        {
            EnvironmentSourceCalls++;
            LastEnvironmentSource = path;
            EnvironmentState = EnvironmentState with
            {
                SourcePath = path,
                Baked = true,
                Active = EnvironmentState.Enabled,
            };
            return true;
        }

        public int MaterialPreviewCalls { get; private set; }
        public string? LastMaterialPreviewPath { get; private set; }

        public bool TryRenderMaterialPreview(string materialPath,
            out int width, out int height, out byte[] rgba,
            float yawDegrees = 0f)
        {
            MaterialPreviewCalls++;
            LastMaterialPreviewPath = materialPath;
            width = 2;
            height = 2;
            // Bottom-up GL rows: bottom row red, top row green.
            rgba =
            [
                255, 0, 0, 255, 255, 0, 0, 255,
                0, 255, 0, 255, 0, 255, 0, 255,
            ];
            return true;
        }

        public int BakeLightProbeCalls { get; private set; }
        public ulong LastBakedSceneId { get; private set; }

        public bool BakeLightProbe(ulong sceneEntityId)
        {
            BakeLightProbeCalls++;
            LastBakedSceneId = sceneEntityId;
            return true;
        }

        public bool TryGetLightProbeState(ulong sceneEntityId, out bool baked,
            out bool enabled, out float range)
        {
            baked = true;
            enabled = true;
            range = 2.5f;
            return true;
        }

        public int BakeNavMeshCalls { get; private set; }
        private bool _navBaked;

        public float LastNavCellSize { get; private set; }

        public bool BakeNavMesh(float cellSize = 0.5f, float agentRadius = 0.35f,
            float agentHeight = 1.8f)
        {
            BakeNavMeshCalls++;
            LastNavCellSize = cellSize;
            _navBaked = true;
            return true;
        }

        public bool TryGetNavMeshState(out bool built, out uint walkableCells)
        {
            built = _navBaked;
            walkableCells = _navBaked ? 42u : 0u;
            return true;
        }

        public int ExecuteEditorScriptCalls { get; private set; }
        public string? LastExecutedScriptPath { get; private set; }
        public string EditorScriptJson { get; set; } = "{\"ok\":true,\"ops\":[]}";

        public bool ExecuteEditorScript(string absolutePath,
            string? selectedName = null, Vector3? selectedPosition = null,
            string? snapshotChunk = null)
        {
            ExecuteEditorScriptCalls++;
            LastExecutedScriptPath = absolutePath;
            LastScriptSeedName = selectedName;
            LastSnapshotChunk = snapshotChunk;
            return true;
        }

        public string? LastScriptSeedName { get; private set; }
        public string? LastSnapshotChunk { get; private set; }

        public bool TryGetEditorScriptResult(out string json)
        {
            json = EditorScriptJson;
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
