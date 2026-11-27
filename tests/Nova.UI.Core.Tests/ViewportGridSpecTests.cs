using Nova.UI.Core.Layout;

namespace Nova.UI.Core.Tests;

/// <summary>
/// The viewport grid spec is the single source for the scene-surface chrome
/// geometry and for the DIP→pixel conversion. These tests pin the contract the
/// shell and the native frame host both depend on.
/// </summary>
[TestClass]
public sealed class ViewportGridSpecTests
{
    [TestMethod]
    public void Solve_allocates_chrome_and_gives_all_remaining_height_to_the_canvas()
    {
        var layout = ViewportGridSpec.Default.Solve(1280d, 720d);

        Assert.IsFalse(layout.Clamped);
        Assert.AreEqual(0, layout.Diagnostics.Count);

        Assert.AreEqual(28d, layout.Toolbar.Height, 1e-9);
        Assert.AreEqual(0d, layout.Toolbar.Y, 1e-9);
        Assert.AreEqual(22d, layout.Status.Height, 1e-9);
        Assert.AreEqual(720d - 28d - 22d, layout.CanvasHeight, 1e-9);
        Assert.AreEqual(1280d, layout.CanvasWidth, 1e-9);

        Assert.AreEqual(28d, layout.Canvas.Y, 1e-9);
        Assert.AreEqual(720d - 22d, layout.Status.Y, 1e-9);

        // Regions tile the container exactly with no gaps and no overlaps.
        Assert.AreEqual(3, layout.Regions.Count);
        Assert.AreEqual(
            layout.Toolbar.Height + layout.Canvas.Height + layout.Status.Height,
            720d,
            1e-9);
        Assert.AreEqual(1280d, layout.Canvas.Width, 1e-9);
        Assert.AreEqual(1280d, layout.Status.Width, 1e-9);
    }

    [TestMethod]
    public void Solve_collapses_status_first_then_toolbar_and_records_diagnostics()
    {
        // 150 DIP is enough for the canvas minimum once the status row is gone,
        // so only the status row collapses.
        var statusOnly = ViewportGridSpec.Default.Solve(400d, 150d);

        Assert.IsTrue(statusOnly.Clamped);
        Assert.AreEqual(0d, statusOnly.Status.Height, 1e-9);
        Assert.AreEqual(0d, statusOnly.Status.Width, 1e-9);
        Assert.AreEqual(28d, statusOnly.Toolbar.Height, 1e-9);
        Assert.AreEqual(150d - 28d, statusOnly.CanvasHeight, 1e-9);
        CollectionAssert.Contains(
            new List<string>(statusOnly.Diagnostics),
            "status-collapsed:insufficient-height");

        // 100 DIP cannot hold the toolbar plus the 120 DIP canvas minimum, so
        // the toolbar collapses too.
        var allCollapsed = ViewportGridSpec.Default.Solve(400d, 100d);

        Assert.IsTrue(allCollapsed.Clamped);
        Assert.AreEqual(0d, allCollapsed.Toolbar.Height, 1e-9);
        Assert.AreEqual(0d, allCollapsed.Status.Height, 1e-9);
        Assert.AreEqual(100d, allCollapsed.CanvasHeight, 1e-9);
        CollectionAssert.Contains(
            new List<string>(allCollapsed.Diagnostics),
            "toolbar-collapsed:insufficient-height");
    }

    [TestMethod]
    public void Solve_keeps_the_canvas_width_and_flags_a_narrow_container()
    {
        var layout = ViewportGridSpec.Default.Solve(120d, 600d);

        Assert.AreEqual(120d, layout.CanvasWidth, 1e-9);
        Assert.AreEqual(120d, layout.Canvas.Width, 1e-9);
        CollectionAssert.Contains(
            new List<string>(layout.Diagnostics),
            "canvas-below-min-width");
    }

    [TestMethod]
    public void Solve_honors_chrome_visibility_flags_without_extra_rows()
    {
        var spec = ViewportGridSpec.Default with { ShowStatus = false };
        var noStatus = spec.Solve(800d, 400d);

        Assert.AreEqual(2, noStatus.Regions.Count);
        Assert.AreEqual(28d, noStatus.Toolbar.Height, 1e-9);
        Assert.AreEqual(0d, noStatus.Status.Height, 1e-9);
        Assert.AreEqual(400d - 28d, noStatus.CanvasHeight, 1e-9);
        Assert.IsFalse(noStatus.Clamped);

        var bare = (ViewportGridSpec.Default with { ShowToolbar = false, ShowStatus = false })
            .Solve(800d, 400d);

        Assert.AreEqual(1, bare.Regions.Count);
        Assert.AreEqual(400d, bare.Canvas.Height, 1e-9);
        Assert.IsFalse(bare.Clamped);
    }

    [TestMethod]
    public void Solve_never_throws_on_zero_negative_or_non_finite_input()
    {
        foreach (var (width, height) in new[]
                 {
                     (0d, 720d),
                     (1280d, 0d),
                     (-64d, 720d),
                     (double.NaN, 720d),
                     (double.PositiveInfinity, 720d),
                     (1280d, double.NaN),
                 })
        {
            var layout = ViewportGridSpec.Default.Solve(width, height);

            Assert.IsTrue(layout.Clamped, $"{width}×{height} must clamp");
            Assert.AreEqual(0d, layout.CanvasWidth, 1e-9);
            Assert.AreEqual(0d, layout.CanvasHeight, 1e-9);
            Assert.IsTrue(layout.Canvas.IsEmpty);
            CollectionAssert.Contains(
                new List<string>(layout.Diagnostics),
                "container-empty");
        }
    }

    [TestMethod]
    public void Solve_clamps_chrome_rows_to_the_container_height()
    {
        // A 20 DIP container cannot host a 28 DIP toolbar: the row must be
        // clamped to the available height, never overflow it.
        var layout = ViewportGridSpec.Default.Solve(400d, 20d);

        Assert.IsTrue(layout.Clamped);
        Assert.AreEqual(20d, layout.Toolbar.Height + layout.Status.Height + layout.Canvas.Height, 1e-9);
        Assert.IsTrue(layout.Canvas.Height >= 0d);
        Assert.AreEqual(400d, layout.Canvas.Width, 1e-9);
    }

    [TestMethod]
    public void Find_returns_the_region_by_id_including_collapsed_ones()
    {
        var layout = ViewportGridSpec.Default.Solve(800d, 500d);

        var toolbar = layout.Find(ViewportGridSpec.ToolbarRegionId);
        Assert.IsNotNull(toolbar);
        Assert.AreEqual(layout.Toolbar, toolbar.Value);

        var canvas = layout.Find(ViewportGridSpec.CanvasRegionId);
        Assert.IsNotNull(canvas);
        Assert.AreEqual(layout.Canvas, canvas.Value);

        var status = layout.Find(ViewportGridSpec.StatusRegionId);
        Assert.IsNotNull(status);
        Assert.AreEqual(layout.Status, status.Value);

        Assert.IsNull(layout.Find("viewport.missing"));
    }

    [TestMethod]
    public void Find_keeps_collapsed_chrome_addressable()
    {
        var layout = ViewportGridSpec.Default.Solve(400d, 100d);

        var status = layout.Find(ViewportGridSpec.StatusRegionId);
        Assert.IsNotNull(status);
        Assert.IsTrue(status.Value.IsEmpty);

        var toolbar = layout.Find(ViewportGridSpec.ToolbarRegionId);
        Assert.IsNotNull(toolbar);
        Assert.IsTrue(toolbar.Value.IsEmpty);
    }

    [TestMethod]
    public void ToPixels_rounds_up_at_every_common_dpi_scale()
    {
        // 720 DIP - 28 toolbar - 22 status = 670 DIP canvas height.
        var canvas = ViewportGridSpec.Default.Solve(1280d, 720d).Canvas;

        Assert.AreEqual(new ViewportPixelSize(1280, 670, 1d),
            ViewportGridSpec.ToPixels(canvas, 1d));

        Assert.AreEqual(new ViewportPixelSize(1600, 838, 1.25d),
            ViewportGridSpec.ToPixels(canvas, 1.25d));

        Assert.AreEqual(new ViewportPixelSize(1920, 1005, 1.5d),
            ViewportGridSpec.ToPixels(canvas, 1.5d));

        Assert.AreEqual(new ViewportPixelSize(2560, 1340, 2d),
            ViewportGridSpec.ToPixels(canvas, 2d));

        // Fractional DIP sizes always round up so the framebuffer never
        // undersamples the DIP surface.
        var fractional = new ViewportRegion(
            ViewportGridSpec.CanvasRegionId, 0d, 0d, 100.4d, 100.4d);
        Assert.AreEqual(
            new ViewportPixelSize(126, 126, 1.25d),
            ViewportGridSpec.ToPixels(fractional, 1.25d));
    }

    [TestMethod]
    public void ToPixels_treats_invalid_scale_as_unscaled_and_empty_canvas_as_zero()
    {
        var empty = new ViewportRegion(ViewportGridSpec.CanvasRegionId, 0d, 0d, 0d, 0d);

        Assert.AreEqual(
            new ViewportPixelSize(0, 0, 2d),
            ViewportGridSpec.ToPixels(empty, 2d),
            "an empty canvas keeps the requested scale but allocates no pixels");

        var canvas = ViewportGridSpec.Default.Solve(300d, 300d).Canvas;
        // 300 DIP - 28 toolbar - 22 status = 250 DIP canvas height.
        foreach (var scale in new[] { 0d, -1d, double.NaN, double.PositiveInfinity })
        {
            Assert.AreEqual(
                new ViewportPixelSize(300, 250, 1d),
                ViewportGridSpec.ToPixels(canvas, scale),
                $"scale {scale}");
        }
    }
}
