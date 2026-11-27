using Avalonia.Automation;
using Avalonia.Controls;
using Nova.Editor.Services;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;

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

        scene.ShowBoundsOverlay = true;
        Assert.AreEqual(3, scene.OverlayMask);
        Assert.IsTrue(scene.ShowOriginOverlay);
        Assert.IsTrue(scene.ShowBoundsOverlay);

        scene.ShowOriginOverlay = false;
        Assert.AreEqual(2, scene.OverlayMask);
        Assert.IsFalse(scene.ShowOriginOverlay);

        scene.ShowColliderOverlay = true;
        Assert.AreEqual(6, scene.OverlayMask);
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
