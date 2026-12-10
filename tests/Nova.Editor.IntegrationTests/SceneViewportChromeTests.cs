using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Nova.Editor.Services;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.Editor.Views.Viewport;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;
using System.Numerics;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Floating viewport chrome: three capsules, capability gating and the
/// responsive fold that keeps the right capsule from overlapping the tools.
/// </summary>
[TestClass]
public sealed class SceneViewportChromeTests
{
    [TestMethod]
    public void Panel_exposes_the_tool_capsule_with_automation_names()
    {
        using var fixture = new Fixture();
        using var view = new ScenePanelView(fixture.ViewModel);

        var select = Require<Button>(view.FindControl<Button>("SelectToolButton"));
        var move = Require<Button>(view.FindControl<Button>("MoveToolButton"));
        var rotate = Require<Button>(view.FindControl<Button>("RotateToolButton"));
        var scale = Require<Button>(view.FindControl<Button>("ScaleToolButton"));

        Assert.AreEqual("Select (Q)", AutomationProperties.GetName(select));
        Assert.AreEqual("Move (W)", AutomationProperties.GetName(move));
        Assert.AreEqual("Rotate (E)", AutomationProperties.GetName(rotate));
        Assert.AreEqual("Scale (R)", AutomationProperties.GetName(scale));

        Assert.IsTrue(select.Classes.Contains("active"), "the default tool is Select");
    }

    [TestMethod]
    public void Transform_tools_stay_disabled_when_the_abi_has_no_gizmo_op()
    {
        using var fixture = new Fixture();
        using var view = new ScenePanelView(fixture.ViewModel);
        var scene = fixture.ViewModel.Scene;

        // The fixture has no engine host: SupportsGizmoState is false.
        Assert.IsFalse(scene.Capabilities.SupportsGizmoState);

        Assert.IsTrue(Require<Button>(view.FindControl<Button>("SelectToolButton")).IsEnabled);
        Assert.IsFalse(Require<Button>(view.FindControl<Button>("MoveToolButton")).IsEnabled);
        Assert.IsFalse(Require<Button>(view.FindControl<Button>("RotateToolButton")).IsEnabled);
        Assert.IsFalse(Require<Button>(view.FindControl<Button>("ScaleToolButton")).IsEnabled);
        Assert.IsFalse(Require<Button>(view.FindControl<Button>("SnapButton")).IsEnabled);
        Assert.IsFalse(Require<Button>(view.FindControl<Button>("CameraOptionsButton")).IsEnabled);

        // A shortcut cannot fake a mode the backend cannot render.
        scene.SetTool(SceneViewportTool.Rotate);
        Assert.AreEqual(SceneViewportTool.Select, scene.Tool);
        Assert.AreEqual("Select", scene.ToolLabel);
        Assert.IsTrue(Require<Button>(view.FindControl<Button>("SelectToolButton")).Classes.Contains("active"));
    }

    [TestMethod]
    public void Capability_gating_disables_actions_the_abi_does_not_expose()
    {
        using var fixture = new Fixture();
        using var view = new ScenePanelView(fixture.ViewModel);
        var scene = fixture.ViewModel.Scene;

        // The fixture has no engine attached → offline capabilities.
        Assert.IsFalse(scene.IsLive);
        Assert.IsFalse(scene.Capabilities.SupportsGizmoState);
        Assert.IsFalse(scene.Capabilities.SupportsRenderModes);
        Assert.IsFalse(scene.Capabilities.SupportsDrawCallStats);
        Assert.IsFalse(scene.SupportsViewMode);

        var space = Require<Button>(view.FindControl<Button>("SpaceButton"));
        Assert.IsFalse(space.IsEnabled, "no gizmo-space op on EngineHost");

        var drawCalls = Require<TextBlock>(view.FindControl<TextBlock>("ViewportDrawCallText"));
        Assert.IsFalse(drawCalls.IsVisible, "never fake a draw-call number");
    }

    [TestMethod]
    public void Game_debug_button_is_hidden_until_a_runtime_is_active()
    {
        using var fixture = new Fixture();
        using var view = new ScenePanelView(fixture.ViewModel);

        var debug = Require<Button>(view.FindControl<Button>("GameDebugButton"));
        Assert.IsFalse(debug.IsVisible,
            "the game debug menu must not appear without a live runtime or Game View");
    }

    [TestMethod]
    public void Responsive_layout_folds_the_secondary_capsule_into_overflow()
    {
        using var fixture = new Fixture();
        using var view = new ScenePanelView(fixture.ViewModel);
        var scene = fixture.ViewModel.Scene;

        scene.SetWidth(900d);
        Assert.IsFalse(scene.Layout.Compact);
        Assert.IsTrue(Require<Button>(view.FindControl<Button>("CameraOptionsButton")).IsVisible);
        Assert.IsTrue(Require<Border>(view.FindControl<Border>("AxisCapsule")).IsVisible);
        Assert.IsFalse(Require<Button>(view.FindControl<Button>("OverflowButton")).IsVisible);

        scene.SetWidth(360d);
        Assert.IsTrue(scene.Layout.Compact);
        Assert.IsFalse(Require<Button>(view.FindControl<Button>("CameraOptionsButton")).IsVisible,
            "camera folds into overflow");
        Assert.IsFalse(Require<Border>(view.FindControl<Border>("AxisCapsule")).IsVisible,
            "axis indicator folds into overflow");
        Assert.IsTrue(Require<Button>(view.FindControl<Button>("OverflowButton")).IsVisible);
        Assert.IsFalse(scene.Layout.ShowSnapPreset);
    }

    [TestMethod]
    public void Overlay_toggles_round_trip_through_the_bitmask()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        scene.OverlayMask = 1;

        scene.ShowBoundsOverlay = true;
        Assert.AreEqual(3, scene.OverlayMask);
        Assert.IsTrue(scene.ShowOriginOverlay);
        Assert.IsTrue(scene.ShowBoundsOverlay);

        scene.ShowOriginOverlay = false;
        Assert.AreEqual(2, scene.OverlayMask);
        Assert.IsFalse(scene.ShowOriginOverlay);

        scene.ShowColliderOverlay = true;
        Assert.AreEqual(6, scene.OverlayMask);

        scene.ShowCameraFrustumOverlay = true;
        Assert.AreEqual(14, scene.OverlayMask);
        scene.ShowLightOverlay = true;
        Assert.AreEqual(30, scene.OverlayMask);
        scene.ShowCameraFrustumOverlay = false;
        scene.ShowLightOverlay = false;
        Assert.AreEqual(6, scene.OverlayMask);

        scene.ShowSelectionOverlay = false;
        Assert.AreEqual(38, scene.OverlayMask);
        scene.ShowSelectionOverlay = true;
        Assert.AreEqual(6, scene.OverlayMask);

        scene.ShowRelationshipOverlay = true;
        Assert.AreEqual(134, scene.OverlayMask);
        Assert.IsTrue(scene.ShowRelationshipOverlay);
        scene.ShowRelationshipOverlay = false;
        Assert.AreEqual(6, scene.OverlayMask);
        Assert.IsFalse(scene.ShowRelationshipOverlay);

        scene.ShowEmptyOverlay = true;
        Assert.AreEqual(262, scene.OverlayMask);
        Assert.IsTrue(scene.ShowEmptyOverlay);
        scene.ShowEmptyOverlay = false;
        Assert.AreEqual(6, scene.OverlayMask);
        Assert.IsFalse(scene.ShowEmptyOverlay);

        scene.ShowTangentOverlay = true;
        Assert.AreEqual(518, scene.OverlayMask);
        Assert.IsTrue(scene.ShowTangentOverlay);
        scene.ShowTangentOverlay = false;
        Assert.AreEqual(6, scene.OverlayMask);
        Assert.IsFalse(scene.ShowTangentOverlay);

        scene.ShowUvSeamOverlay = true;
        Assert.AreEqual(1030, scene.OverlayMask);
        Assert.IsTrue(scene.ShowUvSeamOverlay);
        scene.ShowUvSeamOverlay = false;
        Assert.AreEqual(6, scene.OverlayMask);
        Assert.IsFalse(scene.ShowUvSeamOverlay);
    }

    [TestMethod]
    public void Measure_mode_collects_two_world_points_and_reports_distance()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;

        Assert.IsFalse(scene.MeasureActive);
        Assert.IsFalse(scene.AddMeasurePoint(new Vector3(1f, 2f, 3f)));
        Assert.IsFalse(scene.MeasureHasStart);

        scene.ToggleMeasure();
        Assert.IsTrue(scene.MeasureActive);
        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(0f, 0f, 0f)));
        Assert.IsTrue(scene.MeasureHasStart);
        Assert.IsFalse(scene.MeasureHasEnd);
        Assert.IsNull(scene.MeasureDistance);

        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(3f, 4f, 0f)));
        Assert.IsTrue(scene.MeasureHasEnd);
        Assert.AreEqual(5d, scene.MeasureDistance!.Value, 1e-6d);
        Assert.IsTrue(scene.HasMeasureDelta);
        Assert.AreEqual(new Vector3(3f, 4f, 0f),
            scene.MeasureDelta!.Value);
        Assert.AreEqual("X 3  Y 4  Z 0", scene.MeasureDeltaText,
            "the per-axis readout is derived from the real endpoints");

        // A third point starts a fresh measurement instead of leaving the
        // completed segment frozen.
        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(10f, 0f, 0f)));
        Assert.IsTrue(scene.MeasureHasStart);
        Assert.IsFalse(scene.MeasureHasEnd);
        Assert.IsNull(scene.MeasureDistance);
        Assert.IsFalse(scene.HasMeasureDelta);
        Assert.AreEqual(string.Empty, scene.MeasureDeltaText);

        scene.ExitMeasure();
        Assert.IsFalse(scene.MeasureActive);
        Assert.IsFalse(scene.MeasureHasStart);
        Assert.IsFalse(scene.MeasureHasEnd);
    }

    [TestMethod]
    public void Angle_measure_uses_three_picks_and_reports_degrees()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        scene.ToggleMeasure();
        scene.MeasureMode = SceneViewportMeasureMode.Angle;

        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(1f, 0f, 0f)));
        Assert.IsTrue(scene.MeasureHasStart);
        Assert.IsFalse(scene.MeasureHasVertex);
        Assert.IsNull(scene.MeasureAngle);
        Assert.IsNull(scene.MeasureDistance,
            "angle mode never reports a distance between the ray ends");

        Assert.IsTrue(scene.AddMeasurePoint(Vector3.Zero));
        Assert.IsTrue(scene.MeasureHasVertex);
        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(0f, 0f, 1f)));
        Assert.IsTrue(scene.MeasureHasEnd);

        Assert.AreEqual(90d, scene.MeasureAngle!.Value, 1e-4d);
        Assert.IsTrue(scene.HasMeasureAngle);
        Assert.AreNotEqual(string.Empty, scene.MeasureAngleText);
        Assert.IsNull(scene.MeasureDistance);
        Assert.IsFalse(scene.HasMeasureDelta);
        Assert.AreEqual(1, scene.CompletedMeasurements.Count);

        var segment = scene.CompletedMeasurements[0];
        Assert.IsTrue(segment.IsAngle);
        Assert.AreEqual(90d, segment.AngleDegrees, 1e-4d);
        Assert.AreEqual(new Vector3(0f, 0f, 0f), segment.Vertex!.Value.ToVector());
    }

    [TestMethod]
    public void Angle_measure_remove_last_walks_back_the_third_pick_then_the_vertex()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        scene.ToggleMeasure();
        scene.MeasureMode = SceneViewportMeasureMode.Angle;

        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(1f, 0f, 0f)));
        Assert.IsTrue(scene.AddMeasurePoint(Vector3.Zero));
        Assert.IsTrue(scene.RemoveLastMeasure());
        Assert.IsTrue(scene.MeasureHasStart);
        Assert.IsFalse(scene.MeasureHasVertex,
            "remove drops the vertex before the first pick");
        Assert.IsTrue(scene.RemoveLastMeasure());
        Assert.IsFalse(scene.MeasureHasStart);
        Assert.IsFalse(scene.HasMeasureAnnotations);
    }

    [TestMethod]
    public void Completed_annotations_can_be_removed_individually()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        scene.ToggleMeasure();

        // Three unit-length distances along X: 0-1, 2-3, 4-5.
        foreach (var x in new[] { 0f, 1f, 2f, 3f, 4f, 5f })
            Assert.IsTrue(scene.AddMeasurePoint(new Vector3(x, 0f, 0f)));

        Assert.AreEqual(3, scene.CompletedMeasurements.Count);
        Assert.IsTrue(scene.HasCompletedMeasurements);
        var newest = scene.CompletedMeasurements[2];

        Assert.IsTrue(scene.RemoveMeasure(scene.CompletedMeasurements[1]),
            "the row resolved from the list is removed by reference");
        Assert.AreEqual(2, scene.CompletedMeasurements.Count);
        Assert.AreEqual(0f, scene.CompletedMeasurements[0].Start.X, 1e-4f);
        Assert.AreEqual(4f, scene.CompletedMeasurements[1].Start.X, 1e-4f,
            "removing the middle row keeps the remaining order");

        Assert.IsTrue(scene.RemoveMeasure(newest));
        Assert.AreEqual(1, scene.CompletedMeasurements.Count);
        Assert.AreEqual(0f, scene.CompletedMeasurements[0].Start.X, 1e-4f,
            "removing the newest row keeps the older annotation");
        Assert.IsTrue(scene.MeasureHasEnd,
            "the pending readout re-anchors to the surviving annotation");
        Assert.AreEqual(1d, scene.MeasureDistance!.Value, 1e-6d);

        Assert.IsTrue(scene.RemoveMeasureAt(0));
        Assert.AreEqual(0, scene.CompletedMeasurements.Count);
        Assert.IsFalse(scene.HasCompletedMeasurements);
        Assert.IsFalse(scene.HasMeasureAnnotations);
        Assert.IsFalse(scene.MeasureHasEnd);

        Assert.IsFalse(scene.RemoveMeasureAt(0),
            "out-of-range removal is a no-op");
        Assert.IsFalse(scene.RemoveMeasureAt(-1));
    }

    [TestMethod]
    public void Removing_a_completed_annotation_keeps_a_half_picked_segment()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        scene.ToggleMeasure();
        scene.AddMeasurePoint(Vector3.Zero);
        scene.AddMeasurePoint(Vector3.UnitX);
        Assert.AreEqual(1, scene.CompletedMeasurements.Count);

        // Start the next distance; the pending start must survive history edits.
        scene.AddMeasurePoint(new Vector3(2f, 0f, 0f));
        Assert.IsTrue(scene.MeasureHasStart);
        Assert.IsFalse(scene.MeasureHasEnd);

        Assert.IsTrue(scene.RemoveMeasureAt(0));
        Assert.AreEqual(0, scene.CompletedMeasurements.Count);
        Assert.IsTrue(scene.MeasureHasStart);
        Assert.AreEqual(2f, scene.MeasureStartWorld!.Value.X, 1e-4f);
        Assert.IsFalse(scene.MeasureHasEnd,
            "the half-picked segment is not re-anchored to removed history");
    }

    [TestMethod]
    public void Completed_annotation_rows_use_localized_labels()
    {
        var distance = ViewportEnumLabelConverter.Instance.Convert(
            new ViewportMeasureSegment(
                ViewportMeasurePoint.FromVector(Vector3.Zero),
                ViewportMeasurePoint.FromVector(new Vector3(3f, 4f, 0f))),
            typeof(string), "measure-annotation",
            System.Globalization.CultureInfo.InvariantCulture);
        Assert.AreEqual(
            NovaStrings.Format("viewport.measure.annotation.distance", 5d),
            distance);

        var angle = ViewportEnumLabelConverter.Instance.Convert(
            new ViewportMeasureSegment(
                ViewportMeasurePoint.FromVector(Vector3.UnitX),
                ViewportMeasurePoint.FromVector(Vector3.UnitZ),
                ViewportMeasurePoint.FromVector(Vector3.Zero)),
            typeof(string), "measure-annotation",
            System.Globalization.CultureInfo.InvariantCulture);
        Assert.AreEqual(
            NovaStrings.Format("viewport.measure.annotation.angle", 90d),
            angle);
    }

    [TestMethod]
    public void Switching_measure_mode_drops_pending_picks_but_keeps_completed_annotations()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        scene.ToggleMeasure();
        Assert.IsTrue(scene.AddMeasurePoint(Vector3.Zero));
        Assert.IsTrue(scene.AddMeasurePoint(Vector3.UnitX));
        Assert.AreEqual(1, scene.CompletedMeasurements.Count);

        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(1f, 1f, 0f)));
        scene.MeasureMode = SceneViewportMeasureMode.Angle;
        Assert.IsFalse(scene.MeasureHasStart,
            "switching gesture drops the half-picked point");
        Assert.AreEqual(1, scene.CompletedMeasurements.Count,
            "completed distance annotations survive the mode switch");
        Assert.IsFalse(scene.CompletedMeasurements[0].IsAngle);
    }

    [TestMethod]
    public void Degenerate_angle_reports_zero_degrees_instead_of_faking_a_direction()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        scene.ToggleMeasure();
        scene.MeasureMode = SceneViewportMeasureMode.Angle;

        var segment = new ViewportMeasureSegment(
            ViewportMeasurePoint.FromVector(Vector3.Zero),
            ViewportMeasurePoint.FromVector(Vector3.Zero),
            ViewportMeasurePoint.FromVector(Vector3.Zero));
        Assert.AreEqual(0d, segment.AngleDegrees);
        Assert.IsTrue(segment.IsAngle);

        // The pending readout follows the same rule: zero-length rays have no
        // angle and the property stays null.
        Assert.IsTrue(scene.AddMeasurePoint(Vector3.Zero));
        Assert.IsTrue(scene.AddMeasurePoint(Vector3.Zero));
        Assert.IsTrue(scene.AddMeasurePoint(Vector3.UnitX));
        Assert.IsNull(scene.MeasureAngle);
        Assert.IsFalse(scene.HasMeasureAngle);
    }

    [TestMethod]
    public void Measure_mode_label_is_localized_without_exposing_the_enum_name()
    {
        Assert.AreEqual("Distance", SceneViewportViewModel.MeasureModeDisplayName(
            SceneViewportMeasureMode.Distance));
        Assert.AreEqual("Angle", SceneViewportViewModel.MeasureModeDisplayName(
            SceneViewportMeasureMode.Angle));
    }

    [TestMethod]
    public void Measure_active_checkbox_entering_clears_only_the_pending_segment()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        scene.ToggleMeasure();
        scene.AddMeasurePoint(Vector3.Zero);
        scene.AddMeasurePoint(Vector3.UnitX);
        Assert.IsNotNull(scene.MeasureDistance);

        scene.MeasureActive = false;
        scene.MeasureActive = true;
        Assert.IsTrue(scene.MeasureActive);
        Assert.IsFalse(scene.MeasureHasStart);
        Assert.IsNull(scene.MeasureDistance);
        Assert.AreEqual(1, scene.CompletedMeasurements.Count,
            "completed annotations survive re-entering ruler mode");
    }

    [TestMethod]
    public void Clear_measure_drops_pending_and_completed_annotations()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;

        Assert.IsFalse(scene.HasMeasureAnnotations);
        scene.ToggleMeasure();
        Assert.IsTrue(scene.AddMeasurePoint(Vector3.Zero));
        Assert.IsTrue(scene.HasMeasureAnnotations,
            "a pending first pick can be cleared");
        scene.ClearMeasure();
        Assert.IsFalse(scene.MeasureHasStart);
        Assert.IsFalse(scene.HasMeasureAnnotations);

        Assert.IsTrue(scene.AddMeasurePoint(Vector3.Zero));
        Assert.IsTrue(scene.AddMeasurePoint(Vector3.UnitX));
        Assert.AreEqual(1, scene.CompletedMeasurements.Count);
        Assert.IsTrue(scene.HasMeasureAnnotations);

        // Completed annotations can also be cleared after leaving ruler mode.
        scene.ExitMeasure();
        Assert.IsTrue(scene.MeasureVisible,
            "completed annotations stay visible without ruler mode");
        scene.ClearMeasure();
        Assert.AreEqual(0, scene.CompletedMeasurements.Count);
        Assert.IsFalse(scene.HasMeasureAnnotations);
        Assert.IsFalse(scene.MeasureVisible);
    }

    [TestMethod]
    public void Remove_last_drops_the_pending_pick_or_the_newest_annotation()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        scene.ToggleMeasure();

        Assert.IsTrue(scene.AddMeasurePoint(Vector3.Zero));
        Assert.IsTrue(scene.RemoveLastMeasure());
        Assert.IsFalse(scene.MeasureHasStart);
        Assert.IsFalse(scene.HasMeasureAnnotations);

        Assert.IsTrue(scene.AddMeasurePoint(Vector3.Zero));
        Assert.IsTrue(scene.AddMeasurePoint(Vector3.UnitX));
        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(10f, 0f, 0f)));
        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(10f, 2f, 0f)));
        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(20f, 0f, 0f)));
        Assert.IsTrue(scene.AddMeasurePoint(new Vector3(20f, 0f, 3f)));
        Assert.AreEqual(3, scene.CompletedMeasurements.Count);

        Assert.IsTrue(scene.RemoveLastMeasure());
        Assert.AreEqual(2, scene.CompletedMeasurements.Count);
        Assert.AreEqual(2d, scene.MeasureDistance!.Value, 1e-6d,
            "the previous segment becomes the ruler anchor");

        scene.ExitMeasure();
        Assert.IsTrue(scene.RemoveLastMeasure());
        Assert.AreEqual(1, scene.CompletedMeasurements.Count);
        Assert.AreEqual(1d, scene.MeasureDistance!.Value, 1e-6d);
        Assert.IsTrue(scene.RemoveLastMeasure());
        Assert.AreEqual(0, scene.CompletedMeasurements.Count);
        Assert.IsFalse(scene.MeasureVisible);
        Assert.IsFalse(scene.RemoveLastMeasure(), "nothing left to remove");
    }

    [TestMethod]
    public void Telemetry_uses_an_em_dash_when_draw_calls_are_unavailable()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;

        scene.UpdateMetrics(1d / 60d, drawCalls: null);

        Assert.AreEqual("60 FPS", scene.FpsText);
        Assert.AreEqual("16.7 ms", scene.FrameTimeText);
        Assert.AreEqual("—", scene.DrawCallsText);

        scene.UpdateMetrics(1d / 30d, drawCalls: 123);
        Assert.AreEqual("30 FPS", scene.FpsText);
        Assert.AreEqual("123", scene.DrawCallsText);
    }

    [TestMethod]
    public void Telemetry_reports_triangle_and_vertex_counts_from_render_stats()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;

        scene.UpdateMetrics(1d / 60d, drawCalls: 12,
            renderStats: new ViewportRenderStats(12, 3456, 2048, 9),
            entityCount: 9);

        Assert.AreEqual("12", scene.DrawCallsText);
        Assert.AreEqual("3456", scene.TrianglesText);
        Assert.AreEqual("2048", scene.VerticesText);
        Assert.AreEqual("9", scene.ObjectsText);
    }

    [TestMethod]
    public void Telemetry_reports_scene_object_and_live_selection_counts()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        var workspace = fixture.ViewModel.Workspace;
        var nodes = workspace.Document.Root.Children.ToArray();
        Assert.IsTrue(nodes.Length >= 2, "sample scene needs two nodes");
        workspace.Selection.SetSelection(new[] { nodes[0].Id, nodes[1].Id });

        scene.UpdateMetrics(1d / 60d, drawCalls: 12, entityCount: 9);

        Assert.AreEqual("9", scene.ObjectsText);
        Assert.AreEqual("2", scene.SelectedText);
        Assert.AreEqual("9 objects · 2 selected", scene.SceneCountsText);
    }

    [TestMethod]
    public void Telemetry_falls_back_to_the_managed_object_count_when_offline()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;
        var expected = fixture.ViewModel.Workspace.Document.Root
            .Descendants().Count();

        scene.UpdateMetrics(1d / 60d, drawCalls: null, entityCount: null);

        Assert.AreEqual(expected.ToString(System.Globalization.CultureInfo.InvariantCulture),
            scene.ObjectsText);
    }

    [TestMethod]
    public void Telemetry_uses_an_em_dash_when_render_stats_are_unavailable()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;

        scene.UpdateMetrics(1d / 60d, drawCalls: 12);

        Assert.AreEqual("12", scene.DrawCallsText);
        Assert.AreEqual("—", scene.TrianglesText);
        Assert.AreEqual("—", scene.VerticesText);
    }

    [TestMethod]
    public void Delta_banner_clears_when_the_gesture_ends()
    {
        using var fixture = new Fixture();
        var scene = fixture.ViewModel.Scene;

        scene.SetDelta(NovaStrings.Format("viewport.axis.preview", "X"));
        Assert.IsTrue(scene.HasDelta);
        Assert.AreEqual("Axis view: X", scene.DeltaText);

        scene.SetDelta(string.Empty);
        Assert.IsFalse(scene.HasDelta);
        Assert.AreEqual(string.Empty, scene.DeltaText);
    }

    [TestMethod]
    public void Measurements_panel_reflects_the_shared_session_state()
    {
        using var fixture = new Fixture();
        using var view = new MeasurementsPanelView(fixture.ViewModel);
        var scene = fixture.ViewModel.Scene;

        Assert.AreSame(scene, view.DataContext);
        Assert.AreEqual(NovaStrings.Get("panel.measurements.title"), view.Title);

        var empty = Require<TextBlock>(view.FindControl<TextBlock>("EmptyStateText"));
        var list = Require<ScrollViewer>(view.FindControl<ScrollViewer>("AnnotationsScroll"));
        var clear = Require<Button>(view.FindControl<Button>("ClearMeasurementsButton"));

        Assert.IsTrue(empty.IsVisible, "the empty state shows before any pick");
        Assert.IsFalse(list.IsVisible);
        Assert.IsFalse(clear.IsEnabled);

        scene.ToggleMeasure();
        scene.AddMeasurePoint(Vector3.Zero);
        scene.AddMeasurePoint(Vector3.UnitX);

        Assert.IsFalse(empty.IsVisible);
        Assert.IsTrue(list.IsVisible);
        Assert.IsTrue(clear.IsEnabled);
    }

    [TestMethod]
    public void Extension_tool_strip_appears_only_after_registration()
    {
        using var fixture = new Fixture();
        using var view = new ScenePanelView(fixture.ViewModel);
        var scene = fixture.ViewModel.Scene;

        var strip = Require<ItemsControl>(
            view.FindControl<ItemsControl>("ExtensionToolStrip"));
        Assert.IsFalse(strip.IsVisible,
            "the strip must not reserve toolbar space when no tool is added");

        Assert.IsTrue(scene.RegisterTool(new ViewportToolDescriptor(
            "acme.ping", "Ping", "Ping the selection",
            Key.F5, KeyModifiers.None, activate: _ => { })));

        Assert.IsTrue(scene.HasExtensionTools);
        Assert.IsTrue(strip.IsVisible);
        Assert.AreEqual(1, strip.ItemCount);
    }

    private sealed class Fixture : IDisposable
    {
        public Fixture()
        {
            var path = Path.Combine(
                Path.GetTempPath(), $"nova-scene-chrome-{Guid.NewGuid():N}.json");
            ViewModel = new EditorShellViewModel(EditorWorkspace.CreateSample(path));
        }

        public EditorShellViewModel ViewModel { get; }

        public void Dispose() => ViewModel.Hierarchy.Dispose();
    }

    private static T Require<T>(object? value) where T : class
    {
        Assert.IsNotNull(value);
        Assert.IsInstanceOfType(value, typeof(T));
        return (T)value;
    }
}
