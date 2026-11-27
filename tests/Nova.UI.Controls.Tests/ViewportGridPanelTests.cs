using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Nova.UI.Avalonia.Layout;
using Nova.UI.Core.Layout;

namespace Nova.UI.Controls.Tests;

/// <summary>
/// The viewport grid panel is the shell surface for the scene panel: it places
/// toolbar / canvas / status from <see cref="ViewportGridSpec"/> and reports the
/// framebuffer size for the canvas. These tests pin placement, collapse
/// behaviour and the DPI hand-off without any graphics backend.
/// </summary>
[TestClass]
public sealed class ViewportGridPanelTests
{
    [TestMethod]
    public void Panel_places_toolbar_canvas_and_status_from_the_spec()
    {
        var toolbar = new Border { Height = 28 };
        var canvas = new Border();
        var status = new Border { Height = 22 };

        var panel = new ViewportGridPanel { Width = 1280, Height = 720 };
        panel.Children.Add(WithRegion(toolbar, ViewportGridSpec.ToolbarRegionId));
        panel.Children.Add(WithRegion(canvas, ViewportGridSpec.CanvasRegionId));
        panel.Children.Add(WithRegion(status, ViewportGridSpec.StatusRegionId));

        Layout(panel, 1280d, 720d);

        Assert.IsTrue(panel.HasSolvedLayout);
        Assert.AreEqual(0d, toolbar.Bounds.Y, 1e-9);
        Assert.AreEqual(28d, toolbar.Bounds.Height, 1e-9);
        Assert.AreEqual(28d, canvas.Bounds.Y, 1e-9);
        Assert.AreEqual(670d, canvas.Bounds.Height, 1e-9);
        Assert.AreEqual(698d, status.Bounds.Y, 1e-9);
        Assert.AreEqual(22d, status.Bounds.Height, 1e-9);
        Assert.AreEqual(1280d, canvas.Bounds.Width, 1e-9);
        Assert.AreEqual(1280d, status.Bounds.Width, 1e-9);
    }

    [TestMethod]
    public void Panel_collapses_status_before_toolbar_when_height_is_tight()
    {
        var toolbar = new Border();
        var canvas = new Border();
        var status = new Border();

        var panel = new ViewportGridPanel();
        panel.Children.Add(WithRegion(toolbar, ViewportGridSpec.ToolbarRegionId));
        panel.Children.Add(WithRegion(canvas, ViewportGridSpec.CanvasRegionId));
        panel.Children.Add(WithRegion(status, ViewportGridSpec.StatusRegionId));

        Layout(panel, 600d, 150d);

        var layout = panel.LastLayout;
        Assert.IsNotNull(layout);
        Assert.IsTrue(layout.Clamped);
        Assert.AreEqual(0d, status.Bounds.Height, 1e-9);
        Assert.AreEqual(28d, toolbar.Bounds.Height, 1e-9);
        Assert.AreEqual(122d, canvas.Bounds.Height, 1e-9);
        CollectionAssert.Contains(
            new List<string>(layout.Diagnostics),
            "status-collapsed:insufficient-height");
    }

    [TestMethod]
    public void Panel_honors_show_flags_without_reserving_hidden_rows()
    {
        var toolbar = new Border();
        var canvas = new Border();
        var status = new Border();

        var panel = new ViewportGridPanel { ShowToolbar = false };
        panel.Children.Add(WithRegion(toolbar, ViewportGridSpec.ToolbarRegionId));
        panel.Children.Add(WithRegion(canvas, ViewportGridSpec.CanvasRegionId));
        panel.Children.Add(WithRegion(status, ViewportGridSpec.StatusRegionId));

        Layout(panel, 800d, 400d);

        Assert.AreEqual(0d, toolbar.Bounds.Height, 1e-9);
        Assert.AreEqual(0d, canvas.Bounds.Y, 1e-9);
        Assert.AreEqual(378d, canvas.Bounds.Height, 1e-9);
        Assert.AreEqual(378d, status.Bounds.Y, 1e-9);
    }

    [TestMethod]
    public void Panel_reports_framebuffer_size_at_the_window_scale()
    {
        var canvas = new Border();
        var panel = new ViewportGridPanel();
        panel.Children.Add(WithRegion(canvas, ViewportGridSpec.CanvasRegionId));

        Layout(panel, 640d, 400d);

        // Only the canvas is mounted, so no chrome row is reserved.
        var dip = panel.CanvasRegion;
        Assert.AreEqual(640d, dip.Width, 1e-9);
        Assert.AreEqual(400d, dip.Height, 1e-9);

        // Detached from a TopLevel the panel keeps the neutral 1.0 scale.
        Assert.AreEqual(1d, panel.RenderScaling, 1e-9);
        Assert.AreEqual(
            new ViewportPixelSize(640, 400, 1d),
            panel.FramebufferSize);
    }

    [TestMethod]
    public void Panel_finds_regions_by_id_and_ignores_untagged_children()
    {
        var toolbar = new Border();
        var canvas = new Border();
        var stray = new Border();

        var panel = new ViewportGridPanel();
        panel.Children.Add(WithRegion(toolbar, ViewportGridSpec.ToolbarRegionId));
        panel.Children.Add(WithRegion(canvas, ViewportGridSpec.CanvasRegionId));
        panel.Children.Add(stray);

        Layout(panel, 500d, 300d);

        Assert.AreSame(toolbar, panel.FindRegion(ViewportGridSpec.ToolbarRegionId));
        Assert.AreSame(canvas, panel.FindRegion(ViewportGridSpec.CanvasRegionId));
        Assert.IsNull(panel.FindRegion(ViewportGridSpec.StatusRegionId));
        Assert.AreEqual(new Rect(0d, 0d, 0d, 0d), stray.Bounds);
    }

    [TestMethod]
    public void Panel_allows_a_custom_spec_override()
    {
        var toolbar = new Border();
        var canvas = new Border();
        var status = new Border();
        var panel = new ViewportGridPanel
        {
            Spec = ViewportGridSpec.Default with
            {
                ToolbarHeight = 40d,
                StatusHeight = 24d,
                MinCanvasHeight = 100d,
            },
        };
        panel.Children.Add(WithRegion(toolbar, ViewportGridSpec.ToolbarRegionId));
        panel.Children.Add(WithRegion(canvas, ViewportGridSpec.CanvasRegionId));
        panel.Children.Add(WithRegion(status, ViewportGridSpec.StatusRegionId));

        Layout(panel, 900d, 500d);

        var layout = panel.LastLayout;
        Assert.IsNotNull(layout);
        Assert.AreEqual(40d, layout.Toolbar.Height, 1e-9);
        Assert.AreEqual(24d, layout.Status.Height, 1e-9);
        Assert.AreEqual(500d - 40d - 24d, layout.Canvas.Height, 1e-9);
        Assert.AreEqual(40d, canvas.Bounds.Y, 1e-9);
    }

    [TestMethod]
    public void Panel_reports_an_empty_canvas_for_a_zero_sized_container()
    {
        var canvas = new Border();
        var panel = new ViewportGridPanel();
        panel.Children.Add(WithRegion(canvas, ViewportGridSpec.CanvasRegionId));

        Layout(panel, 0d, 0d);

        Assert.IsFalse(panel.HasSolvedLayout);
        Assert.IsTrue(panel.CanvasRegion.IsEmpty);
        Assert.IsTrue(panel.FramebufferSize.IsEmpty);
    }

    [TestMethod]
    public void Panel_reuses_the_solved_geometry_for_repeated_identical_sizes()
    {
        var canvas = new Border();
        var panel = new ViewportGridPanel();
        panel.Children.Add(WithRegion(canvas, ViewportGridSpec.CanvasRegionId));

        var notifications = 0;
        panel.ViewportLayoutChanged += (_, _) => notifications++;

        Layout(panel, 800d, 480d);
        var first = panel.CanvasRegion;
        var firstPixels = panel.FramebufferSize;
        Assert.AreEqual(1, notifications, "the first arrange reports the solved layout once");

        // Identical container size with no invalidation must not move the canvas
        // or re-derive the framebuffer: that is what lets a presenter keep its
        // backing surface across steady frames.
        Layout(panel, 800d, 480d);
        var second = panel.CanvasRegion;

        Assert.AreEqual(first, second);
        Assert.AreEqual(firstPixels, panel.FramebufferSize);
        Assert.AreEqual(1, notifications, "a clean re-layout stays silent");

        panel.InvalidateArrange();
        Layout(panel, 800d, 480d);

        Assert.AreEqual(first, panel.CanvasRegion, "a real re-arrange solves the same geometry");
        Assert.AreEqual(2, notifications, "a real re-arrange reports once");
    }

    [TestMethod]
    public void Panel_keeps_the_canvas_stable_when_only_the_scale_changes()
    {
        var canvas = new Border();
        var panel = new ViewportGridPanel();
        panel.Children.Add(WithRegion(canvas, ViewportGridSpec.CanvasRegionId));

        Layout(panel, 800d, 480d);
        var dip = panel.CanvasRegion;

        Layout(panel, 800d, 480d);

        Assert.AreEqual(dip, panel.CanvasRegion, "DIP geometry is scale-independent");
        Assert.AreEqual(
            ViewportGridSpec.ToPixels(dip, panel.RenderScaling),
            panel.FramebufferSize);
    }

    private static T WithRegion<T>(T control, string region) where T : Control
    {
        ViewportGridPanel.SetRegion(control, region);
        return control;
    }

    private static void Layout(Control control, double width, double height)
    {
        control.Measure(new Size(width, height));
        control.Arrange(new Rect(0d, 0d, width, height));
    }
}
