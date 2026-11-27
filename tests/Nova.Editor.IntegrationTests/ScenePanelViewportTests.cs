using Avalonia;
using Avalonia.Controls;
using Nova.Editor.Services;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia.Layout;
using Nova.UI.Controls;
using Nova.UI.Core.Layout;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// The scene panel must be a real three-region viewport surface driven by the
/// shared <see cref="ViewportGridSpec"/> — not a static placeholder. These
/// tests pin the regions, the DIP/pixel readout source and the backend hand-off
/// point without needing a font manager or a window.
/// </summary>
[TestClass]
public sealed class ScenePanelViewportTests
{
    [TestMethod]
    public void Scene_panel_hosts_the_canvas_and_status_without_a_toolbar_strip()
    {
        var viewModel = CreateViewModel();
        var view = new ScenePanelView(viewModel);

        var grid = Require<ViewportGridPanel>(view.FindControl<ViewportGridPanel>("ViewportGrid"));
        Assert.IsFalse(grid.ShowToolbar, "the redundant host strip is removed");
        Assert.IsNull(grid.FindRegion(ViewportGridSpec.ToolbarRegionId));
        Assert.IsNotNull(grid.FindRegion(ViewportGridSpec.CanvasRegionId));
        Assert.IsNotNull(grid.FindRegion(ViewportGridSpec.StatusRegionId));

        var surface = Require<ContentControl>(
            view.FindControl<ContentControl>("ViewportSurface"));
        Assert.AreSame(surface, view.ViewportSurfaceHost);
    }

    [TestMethod]
    public void Scene_panel_reports_the_canvas_from_the_shared_spec()
    {
        var viewModel = CreateViewModel();
        var view = new ScenePanelView(viewModel);

        var grid = SolveGrid(view, 1024d, 640d);

        Assert.IsTrue(view.HasViewportGeometry);
        Assert.AreEqual(grid.CanvasRegion, view.CanvasRegion);
        Assert.AreEqual(640d - 22d, view.CanvasRegion.Height, 1e-9);
        Assert.AreEqual(
            ViewportGridSpec.ToPixels(grid.CanvasRegion, grid.RenderScaling),
            view.FramebufferSize);

        var (dip, pixels) = ViewportReadout.Canvas(grid.CanvasRegion, grid.RenderScaling);
        Assert.AreEqual("1024 × 618 DIP", dip);
        Assert.AreEqual("1024 × 618 px @ 1.00", pixels);

        var sizeText = Require<TextBlock>(view.FindControl<TextBlock>("ViewportSizeText"));
        Assert.AreEqual(dip, sizeText.Text);

        var pixelText = Require<TextBlock>(view.FindControl<TextBlock>("ViewportPixelText"));
        Assert.AreEqual(pixels, pixelText.Text);
    }

    [TestMethod]
    public void Scene_panel_reports_offline_until_the_host_becomes_available()
    {
        var viewModel = CreateViewModel();
        var view = new ScenePanelView(viewModel);

        var hint = Require<NovaGrid>(view.FindControl<NovaGrid>("ViewportEmptyHint"));
        var state = Require<TextBlock>(view.FindControl<TextBlock>("ViewportStateText"));

        Assert.IsTrue(hint.IsVisible);
        Assert.AreEqual("Offline", state.Text);

        viewModel.Workspace.Viewport.SetAvailable(true);

        Assert.IsFalse(hint.IsVisible);
        Assert.AreEqual(viewModel.Workspace.Viewport.BackendName, state.Text);

        viewModel.Workspace.Viewport.SetAvailable(false);

        Assert.IsTrue(hint.IsVisible);
        Assert.AreEqual("Offline", state.Text);

        view.Dispose();
    }

    [TestMethod]
    public void Scene_panel_ignores_a_redundant_availability_notification()
    {
        var viewModel = CreateViewModel();
        var view = new ScenePanelView(viewModel);
        var transitions = 0;
        viewModel.Workspace.Viewport.AvailabilityChanged += (_, _) => transitions++;

        viewModel.Workspace.Viewport.SetAvailable(false);
        Assert.AreEqual(0, transitions);

        viewModel.Workspace.Viewport.SetAvailable(true);
        Assert.AreEqual(1, transitions);

        viewModel.Workspace.Viewport.SetAvailable(true);
        Assert.AreEqual(1, transitions);

        view.Dispose();
    }

    [TestMethod]
    public void Scene_panel_keeps_the_frame_host_reachable_for_a_backend()
    {
        var viewModel = CreateViewModel();
        var view = new ScenePanelView(viewModel);

        var grid = SolveGrid(view, 900d, 600d);

        // A backend mounts its presentation surface into the canvas region host
        // without touching the chrome around it.
        var frame = new Border { Background = Avalonia.Media.Brushes.Black };
        view.ViewportSurfaceHost.Content = frame;

        Assert.IsTrue(view.ViewportSurfaceHost.IsVisible);
        Assert.AreEqual(900d, view.CanvasRegion.Width, 1e-9);
        Assert.AreEqual(600d - 22d, view.CanvasRegion.Height, 1e-9);
        Assert.IsNotNull(grid.FindRegion(ViewportGridSpec.CanvasRegionId));
    }

    [TestMethod]
    public void Viewport_status_row_does_not_spend_its_spec_height_on_vertical_padding()
    {
        // ViewportGridSpec gives the status row 22 DIP. The theme class
        // (nova-status) uses spacing.sm; the fixed-height row must keep
        // vertical padding at zero or the readout gets clipped.
        var viewModel = CreateViewModel();
        using var view = new ScenePanelView(viewModel);

        var grid = Require<ViewportGridPanel>(view.FindControl<ViewportGridPanel>("ViewportGrid"));
        var status = Require<Border>(grid.FindRegion(ViewportGridSpec.StatusRegionId));

        Assert.IsFalse(grid.ShowToolbar, "the redundant toolbar strip is removed");
        Assert.AreEqual(0d, status.Padding.Top, 1e-9, "status must not consume its 22 DIP row");
        Assert.AreEqual(0d, status.Padding.Bottom, 1e-9, "status must not consume its 22 DIP row");
        Assert.IsTrue(
            ViewportGridSpec.Default.StatusHeight - status.BorderThickness.Top
                - status.Padding.Top - status.Padding.Bottom >= 12d,
            "status content box must fit the readout line");
    }

    [TestMethod]
    public void Scene_panel_dispose_is_idempotent_and_stops_geometry_updates()
    {
        var viewModel = CreateViewModel();
        var view = new ScenePanelView(viewModel);

        view.Dispose();
        view.Dispose();

        // Availability changes after disposal must not throw or touch controls.
        viewModel.Workspace.Viewport.SetAvailable(true);

        var hint = Require<NovaGrid>(view.FindControl<NovaGrid>("ViewportEmptyHint"));
        Assert.IsTrue(hint.IsVisible);
    }

    /// <summary>
    /// Solves the panel geometry for a container size without a visual pass: a
    /// detached UserControl has no visual root, but the spec solve is identical.
    /// </summary>
    private static ViewportGridPanel SolveGrid(ScenePanelView view, double width, double height)
    {
        var grid = Require<ViewportGridPanel>(view.FindControl<ViewportGridPanel>("ViewportGrid"));
        grid.SolveLayout(new Size(width, height));
        view.RefreshViewportReadout();
        return grid;
    }

    private static EditorShellViewModel CreateViewModel()
    {
        var path = Path.Combine(
            Path.GetTempPath(), $"nova-scene-panel-{Guid.NewGuid():N}.json");
        return new EditorShellViewModel(EditorWorkspace.CreateSample(path));
    }

    private static T Require<T>(object? value) where T : class
    {
        Assert.IsNotNull(value);
        Assert.IsInstanceOfType(value, typeof(T));
        return (T)value;
    }
}
