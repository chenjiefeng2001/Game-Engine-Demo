using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class ViewportPaneLayoutTests
{
    [TestMethod]
    public void Pane_at_point_matches_the_2x2_slots()
    {
        Assert.AreEqual(1, ViewportPaneLayout.PaneAtPoint(10d, 10d, 200d, 100d));
        Assert.AreEqual(2, ViewportPaneLayout.PaneAtPoint(150d, 10d, 200d, 100d));
        Assert.AreEqual(3, ViewportPaneLayout.PaneAtPoint(10d, 80d, 200d, 100d));
        Assert.AreEqual(4, ViewportPaneLayout.PaneAtPoint(150d, 80d, 200d, 100d));
        // Half-open split: the exact midpoint belongs to the right/bottom pane.
        Assert.AreEqual(4, ViewportPaneLayout.PaneAtPoint(100d, 50d, 200d, 100d));
    }

    [TestMethod]
    public void Splitter_hit_test_respects_layout_axis_and_tolerance()
    {
        Assert.AreEqual(1, ViewportPaneLayout.HitTestSplitterDip(
            100d, 20d, 200d, 100d, 1d,
            ViewportPaneLayout.LayoutColumns, 0.5d, 0.5d));
        Assert.AreEqual(0, ViewportPaneLayout.HitTestSplitterDip(
            20d, 50d, 200d, 100d, 1d,
            ViewportPaneLayout.LayoutColumns, 0.5d, 0.5d));
        Assert.AreEqual(2, ViewportPaneLayout.HitTestSplitterDip(
            20d, 50d, 200d, 100d, 1d,
            ViewportPaneLayout.LayoutRows, 0.5d, 0.5d));
        Assert.AreEqual(1, ViewportPaneLayout.HitTestSplitterDip(
            100d, 48d, 200d, 100d, 1d,
            ViewportPaneLayout.LayoutQuad, 0.5d, 0.5d));
        Assert.AreEqual(2, ViewportPaneLayout.HitTestSplitterDip(
            104d, 50d, 200d, 100d, 1d,
            ViewportPaneLayout.LayoutQuad, 0.5d, 0.5d));
        Assert.AreEqual(0, ViewportPaneLayout.HitTestSplitterDip(
            100d, 50d, 200d, 100d, 1d,
            ViewportPaneLayout.LayoutSingle, 0.5d, 0.5d));
    }

    [TestMethod]
    public void Pane_rects_cover_every_pixel_exactly_once()
    {
        const double width = 801d;
        const double height = 601d;
        ViewportPaneLayout.PaneRect(1, width, height,
            out var x1, out var y1, out var w1, out var h1);
        ViewportPaneLayout.PaneRect(2, width, height,
            out var x2, out var y2, out var w2, out var h2);
        ViewportPaneLayout.PaneRect(3, width, height,
            out var x3, out var y3, out var w3, out var h3);
        ViewportPaneLayout.PaneRect(4, width, height,
            out var x4, out var y4, out var w4, out var h4);

        Assert.AreEqual(0d, x1);
        Assert.AreEqual(0d, y1);
        Assert.AreEqual(400d, w1);
        Assert.AreEqual(300d, h1);
        Assert.AreEqual(400d, x2);
        Assert.AreEqual(401d, w2);
        Assert.AreEqual(300d, y3);
        Assert.AreEqual(301d, h3);
        Assert.AreEqual(x2 + w2, width);
        Assert.AreEqual(y3 + h3, height);
        Assert.AreEqual(0d, x3);
        Assert.AreEqual(x4, x2);
        Assert.AreEqual(y4, y3);
    }

    [TestMethod]
    public void Asymmetric_split_shifts_pane_boundaries()
    {
        const double width = 200d;
        const double height = 100d;

        // 0.25/0.75 puts the vertical boundary at 50 and the horizontal at 75.
        Assert.AreEqual(1, ViewportPaneLayout.PaneAtPoint(40d, 60d, width, height, 0.25d, 0.75d));
        Assert.AreEqual(2, ViewportPaneLayout.PaneAtPoint(60d, 60d, width, height, 0.25d, 0.75d));
        Assert.AreEqual(3, ViewportPaneLayout.PaneAtPoint(40d, 80d, width, height, 0.25d, 0.75d));
        Assert.AreEqual(4, ViewportPaneLayout.PaneAtPoint(60d, 80d, width, height, 0.25d, 0.75d));

        ViewportPaneLayout.PaneRect(1, width, height, 0.25d, 0.75d,
            out var x1, out var y1, out var w1, out var h1);
        ViewportPaneLayout.PaneRect(2, width, height, 0.25d, 0.75d,
            out var x2, out var y2, out var w2, out var h2);
        ViewportPaneLayout.PaneRect(3, width, height, 0.25d, 0.75d,
            out var x3, out var y3, out var w3, out var h3);
        ViewportPaneLayout.PaneRect(4, width, height, 0.25d, 0.75d,
            out var x4, out var y4, out var w4, out var h4);

        Assert.AreEqual(50d, w1);
        Assert.AreEqual(75d, h1);
        Assert.AreEqual(50d, x2);
        Assert.AreEqual(150d, w2);
        Assert.AreEqual(75d, y3);
        Assert.AreEqual(25d, h3);
        Assert.AreEqual(x4, x2);
        Assert.AreEqual(y4, y3);
        Assert.AreEqual(x2 + w2, width);
        Assert.AreEqual(y3 + h3, height);
        Assert.AreEqual(x3, 0d);
        Assert.AreEqual(y1, 0d);
    }

    [TestMethod]
    public void Asymmetric_split_ratios_clamp_and_keep_both_panes_visible()
    {
        // A native host rejects values outside 0.1..0.9; managed hit testing
        // clamps instead so a corrupted persisted ratio cannot collapse a pane.
        Assert.AreEqual(1, ViewportPaneLayout.PaneAtPoint(0d, 0d, 10d, 10d, -1d, -1d));
        ViewportPaneLayout.PaneRect(2, 10d, 10d, 2d, 2d, out var x, out _, out var w, out _);
        Assert.AreEqual(9d, x);
        Assert.AreEqual(1d, w);
        Assert.AreEqual(0, ViewportPaneLayout.SplitPixel(1d, 0.5d));
        Assert.AreEqual(1, ViewportPaneLayout.SplitPixel(4d, 0.1d));
    }

    [TestMethod]
    public void Pane_rect_clamps_and_handles_empty_sizes()
    {
        ViewportPaneLayout.PaneRect(0, 100d, 100d,
            out var x, out var y, out var paneWidth, out var paneHeight);
        Assert.AreEqual(0d, x);
        Assert.AreEqual(0d, y);
        Assert.AreEqual(50d, paneWidth);
        Assert.AreEqual(50d, paneHeight);

        ViewportPaneLayout.PaneRect(5, 0d, 0d,
            out _, out _, out paneWidth, out paneHeight);
        Assert.AreEqual(0d, paneWidth, 1e-9);
        Assert.AreEqual(0d, paneHeight, 1e-9);
    }

    [TestMethod]
    public void Dpi_split_matches_the_native_physical_pixel_boundary()
    {
        var scales = new[] { 1d, 1.25d, 4d / 3d, 1.5d, 1.75d, 2d };
        var sizes = new[]
        {
            (Width: 801d, Height: 601d),
            // 1001 × 1.5 = 1501.5 px forces the ceil and a one-pixel
            // difference from splitting the DIP extent directly.
            (Width: 1001d, Height: 999d),
            (Width: 1920d, Height: 1080d),
            (Width: 2560d, Height: 1440d),
        };

        foreach (var scale in scales)
        {
            foreach (var (width, height) in sizes)
            {
                Assert.AreEqual((int)Math.Ceiling(width * scale),
                    ViewportPaneLayout.PhysicalExtent(width, scale));
                Assert.AreEqual((int)Math.Ceiling(height * scale),
                    ViewportPaneLayout.PhysicalExtent(height, scale));

                foreach (var ratio in new[] { 0.5d, 0.3d, 0.7d })
                {
                    var pixelWidth = ViewportPaneLayout.PhysicalExtent(
                        width, scale);
                    var pixelHeight = ViewportPaneLayout.PhysicalExtent(
                        height, scale);
                    var expectedX = ViewportPaneLayout.SplitPixel(
                        pixelWidth, ratio) / scale;
                    var expectedY = ViewportPaneLayout.SplitPixel(
                        pixelHeight, ratio) / scale;

                    Assert.AreEqual(expectedX,
                        ViewportPaneLayout.SplitDip(width, scale, ratio),
                        scale * 1e-9,
                        $"split X at {width} DIP @ {scale}");
                    Assert.AreEqual(expectedY,
                        ViewportPaneLayout.SplitDip(height, scale, ratio),
                        scale * 1e-9,
                        $"split Y at {height} DIP @ {scale}");

                    // The half-open boundary belongs to the right/bottom pane,
                    // matching native PaneAtPoint on framebuffer pixels.
                    Assert.AreEqual(1, ViewportPaneLayout.PaneAtPointDip(
                        Math.Max(0d, expectedX - 0.01d), 1d,
                        width, height, scale, ratio, ratio));
                    Assert.AreEqual(2, ViewportPaneLayout.PaneAtPointDip(
                        expectedX, 1d, width, height, scale, ratio, ratio));
                }
            }
        }
    }

    [TestMethod]
    public void Splitter_drag_ratio_tracks_the_physical_pointer_pixel()
    {
        var scales = new[] { 1d, 1.25d, 4d / 3d, 1.5d, 1.75d, 2d };
        var sizes = new[] { 801d, 1001d, 1920d, 2560d };

        foreach (var scale in scales)
        {
            foreach (var extent in sizes)
            {
                foreach (var fraction in new[] { 0.35d, 0.5d, 0.62d })
                {
                    var position = extent * fraction;
                    var ratio = ViewportPaneLayout.SplitRatioFromDip(
                        extent, scale, position);
                    Assert.IsTrue(ratio is >= ViewportPaneLayout.MinSplit
                        and <= ViewportPaneLayout.MaxSplit,
                        $"ratio {ratio} must honour the native contract");

                    var pixels = ViewportPaneLayout.PhysicalExtent(
                        extent, scale);
                    var split = ViewportPaneLayout.SplitPixel(pixels, ratio);
                    var pointerPixel = (int)Math.Floor(position * scale);
                    Assert.AreEqual(pointerPixel, split,
                        $"drag at {extent} DIP x{scale} must split at the "
                        + "physical pixel under the pointer");

                    // The rendered splitter sits within one physical pixel of
                    // the dragged cursor rather than drifting by a DIP-scale
                    // rounding error.
                    Assert.IsTrue(Math.Abs(
                        ViewportPaneLayout.SplitDip(extent, scale, ratio) -
                        position) <= 1d / scale + 1e-9d);
                }
            }
        }
    }

    [TestMethod]
    public void Splitter_drag_ratio_clamps_and_handles_invalid_input()
    {
        const double extent = 801d;
        Assert.AreEqual(ViewportPaneLayout.MinSplit,
            ViewportPaneLayout.SplitRatioFromDip(extent, 1d, 0d));
        Assert.AreEqual(ViewportPaneLayout.MinSplit,
            ViewportPaneLayout.SplitRatioFromDip(extent, 1d, -10d));
        Assert.AreEqual(ViewportPaneLayout.MaxSplit,
            ViewportPaneLayout.SplitRatioFromDip(extent, 1d, extent));
        Assert.AreEqual(ViewportPaneLayout.MaxSplit,
            ViewportPaneLayout.SplitRatioFromDip(extent, 1d, extent * 2d));
        Assert.AreEqual(0.5d,
            ViewportPaneLayout.SplitRatioFromDip(extent, 1d, double.NaN));
        Assert.AreEqual(0.5d,
            ViewportPaneLayout.SplitRatioFromDip(0.4d, 2d, 0.2d),
            "an unusable one-pixel extent keeps a neutral split");

        // Invalid scaling falls back to unity, the same as the other helpers.
        var ratio = ViewportPaneLayout.SplitRatioFromDip(
            extent, double.NaN, 400.5d);
        Assert.AreEqual(400, ViewportPaneLayout.SplitPixel(
            ViewportPaneLayout.PhysicalExtent(extent, 1d), ratio));
        Assert.AreEqual(400, ViewportPaneLayout.SplitPixel(
            ViewportPaneLayout.PhysicalExtent(extent, 0d), ratio));
        Assert.AreEqual(400, ViewportPaneLayout.SplitPixel(
            ViewportPaneLayout.PhysicalExtent(extent, -2d), ratio));
    }

    [TestMethod]
    public void Dpi_pane_rects_tile_the_canvas_without_gaps_or_overlap()
    {
        var scales = new[] { 1d, 1.25d, 1.5d, 1.75d, 2d };
        var sizes = new[]
        {
            (Width: 801d, Height: 601d),
            (Width: 1001d, Height: 999d),
            (Width: 1920d, Height: 1080d),
        };

        foreach (var scale in scales)
        {
            foreach (var (width, height) in sizes)
            {
                foreach (var (splitX, splitY) in new[]
                {
                    (X: 0.5d, Y: 0.5d),
                    (X: 0.3d, Y: 0.7d),
                })
                {
                    ViewportPaneLayout.PaneRectDip(1, width, height,
                        scale, splitX, splitY,
                        out var x1, out var y1, out var w1, out var h1);
                    ViewportPaneLayout.PaneRectDip(2, width, height,
                        scale, splitX, splitY,
                        out var x2, out var y2, out var w2, out var h2);
                    ViewportPaneLayout.PaneRectDip(3, width, height,
                        scale, splitX, splitY,
                        out var x3, out var y3, out var w3, out var h3);
                    ViewportPaneLayout.PaneRectDip(4, width, height,
                        scale, splitX, splitY,
                        out var x4, out var y4, out var w4, out var h4);

                    var splitDipX = ViewportPaneLayout.SplitDip(
                        width, scale, splitX);
                    var splitDipY = ViewportPaneLayout.SplitDip(
                        height, scale, splitY);
                    var pixelWidth = ViewportPaneLayout.PhysicalExtent(
                        width, scale);
                    var pixelHeight = ViewportPaneLayout.PhysicalExtent(
                        height, scale);
                    var frameWidthDip = pixelWidth / scale;
                    var frameHeightDip = pixelHeight / scale;
                    Assert.AreEqual(0d, x1);
                    Assert.AreEqual(0d, y1);
                    Assert.AreEqual(splitDipX, w1, scale * 1e-9);
                    Assert.AreEqual(splitDipY, h1, scale * 1e-9);
                    Assert.AreEqual(splitDipX, x2, scale * 1e-9);
                    // The framebuffer is ceil(dip × scale), so its DIP extent
                    // may exceed the canvas by less than one pixel; the extra
                    // sliver is clipped but remains part of the native pane.
                    Assert.AreEqual(frameWidthDip, x2 + w2, scale * 1e-9);
                    Assert.AreEqual(splitDipY, y3, scale * 1e-9);
                    Assert.AreEqual(frameHeightDip, y3 + h3, scale * 1e-9);
                    Assert.AreEqual(0d, x3);
                    Assert.AreEqual(x2, x4);
                    Assert.AreEqual(y3, y4);
                    Assert.AreEqual(w2, w4);
                    Assert.AreEqual(h3, h4);

                    // Converting back to physical pixels recovers the native
                    // integer split exactly, with the remainder on pane 2/4.
                    Assert.AreEqual((int)Math.Round(w1 * scale),
                        ViewportPaneLayout.SplitPixel(pixelWidth, splitX));
                    Assert.AreEqual((int)Math.Round(h1 * scale),
                        ViewportPaneLayout.SplitPixel(pixelHeight, splitY));
                }
            }
        }
    }

    [TestMethod]
    public void Dpi_pane_hit_testing_matches_the_rects_it_draws()
    {
        var scales = new[] { 1d, 1.25d, 1.5d, 1.75d, 2d };
        var sizes = new[]
        {
            (Width: 801d, Height: 601d),
            (Width: 1001d, Height: 999d),
            (Width: 1920d, Height: 1080d),
        };

        foreach (var scale in scales)
        {
            foreach (var (width, height) in sizes)
            {
                foreach (var (splitX, splitY) in new[]
                {
                    (X: 0.5d, Y: 0.5d),
                    (X: 0.3d, Y: 0.7d),
                    (X: 0.9d, Y: 0.1d),
                })
                {
                    for (var slot = 1; slot <= ViewportPaneLayout.SlotCount;
                        slot++)
                    {
                        ViewportPaneLayout.PaneRectDip(slot, width, height,
                            scale, splitX, splitY,
                            out var x, out var y, out var w, out var h);

                        // Pane centers and near-corner insets must resolve back
                        // to the slot that owns the rect. This is the contract
                        // the canvas relies on for activation and pick rays in
                        // every quad pane, including the non-active ones.
                        var inset = Math.Min(0.5d, Math.Min(w, h) / 4d);
                        Assert.AreEqual(slot, ViewportPaneLayout.PaneAtPointDip(
                            x + w / 2d, y + h / 2d, width, height, scale,
                            splitX, splitY), $"center of slot {slot} at "
                            + $"{width}x{height} DIP @ {scale}");
                        Assert.AreEqual(slot, ViewportPaneLayout.PaneAtPointDip(
                            x + inset, y + inset, width, height, scale,
                            splitX, splitY), $"top-left inset of slot {slot}");
                        Assert.AreEqual(slot, ViewportPaneLayout.PaneAtPointDip(
                            x + w - inset, y + h - inset, width, height,
                            scale, splitX, splitY),
                            $"bottom-right inset of slot {slot}");
                    }

                    // The half-open boundary belongs to the right/bottom
                    // pane, exactly like the native integer split.
                    var splitDipX = ViewportPaneLayout.SplitDip(
                        width, scale, splitX);
                    var splitDipY = ViewportPaneLayout.SplitDip(
                        height, scale, splitY);
                    Assert.AreEqual(1, ViewportPaneLayout.PaneAtPointDip(
                        splitDipX - 0.5d / scale, splitDipY - 0.5d / scale,
                        width, height, scale, splitX, splitY));
                    Assert.AreEqual(4, ViewportPaneLayout.PaneAtPointDip(
                        splitDipX, splitDipY,
                        width, height, scale, splitX, splitY));
                }
            }
        }
    }

    [TestMethod]
    public void Dpi_helpers_fall_back_to_unity_for_invalid_scales()
    {
        Assert.AreEqual(801,
            ViewportPaneLayout.PhysicalExtent(801d, 0d));
        Assert.AreEqual(801,
            ViewportPaneLayout.PhysicalExtent(801d, double.NaN));
        Assert.AreEqual(801,
            ViewportPaneLayout.PhysicalExtent(801d, -2d));
        ViewportPaneLayout.PaneRectDip(2, 801d, 601d, 0d, 0.5d, 0.5d,
            out var x, out _, out var w, out _);
        Assert.AreEqual(400d, x);
        Assert.AreEqual(401d, w);
    }

    [TestMethod]
    public void Two_pane_layouts_mirror_the_native_split()
    {
        Assert.AreEqual(1, ViewportPaneLayout.SlotCountForLayout(
            ViewportPaneLayout.LayoutSingle));
        Assert.AreEqual(4, ViewportPaneLayout.SlotCountForLayout(
            ViewportPaneLayout.LayoutQuad));
        Assert.AreEqual(2, ViewportPaneLayout.SlotCountForLayout(
            ViewportPaneLayout.LayoutColumns));
        Assert.AreEqual(2, ViewportPaneLayout.SlotCountForLayout(
            ViewportPaneLayout.LayoutRows));

        const double width = 801d;
        const double height = 601d;
        const double splitX = 0.3d;
        const double splitY = 0.7d;
        var splitPixelX = ViewportPaneLayout.SplitPixel(width, splitX);
        var splitPixelY = ViewportPaneLayout.SplitPixel(height, splitY);

        // Columns splits left/right against the width ratio and ignores the
        // height ratio; every pane spans the full height.
        ViewportPaneLayout.PaneRect(1, width, height,
            ViewportPaneLayout.LayoutColumns, splitX, splitY,
            out var x1, out var y1, out var w1, out var h1);
        Assert.AreEqual(0d, x1);
        Assert.AreEqual(0d, y1);
        Assert.AreEqual(splitPixelX, w1);
        Assert.AreEqual(height, h1);
        ViewportPaneLayout.PaneRect(2, width, height,
            ViewportPaneLayout.LayoutColumns, splitX, splitY,
            out var x2, out var y2, out var w2, out var h2);
        Assert.AreEqual(splitPixelX, x2);
        Assert.AreEqual(0d, y2);
        Assert.AreEqual(width - splitPixelX, w2);
        Assert.AreEqual(height, h2);

        // Rows splits top/bottom against the height ratio and ignores the
        // width ratio; every pane spans the full width.
        ViewportPaneLayout.PaneRect(1, width, height,
            ViewportPaneLayout.LayoutRows, splitX, splitY,
            out var rx1, out var ry1, out var rw1, out var rh1);
        Assert.AreEqual(0d, rx1);
        Assert.AreEqual(0d, ry1);
        Assert.AreEqual(width, rw1);
        Assert.AreEqual(splitPixelY, rh1);
        ViewportPaneLayout.PaneRect(2, width, height,
            ViewportPaneLayout.LayoutRows, splitX, splitY,
            out var rx2, out var ry2, out var rw2, out var rh2);
        Assert.AreEqual(0d, rx2);
        Assert.AreEqual(splitPixelY, ry2);
        Assert.AreEqual(width, rw2);
        Assert.AreEqual(height - splitPixelY, rh2);

        // The split pixel belongs to the second pane, exactly like the native
        // half-open comparison.
        Assert.AreEqual(1, ViewportPaneLayout.PaneAtPoint(
            splitPixelX - 0.5d, height * 0.5d, width, height,
            ViewportPaneLayout.LayoutColumns, splitX, splitY));
        Assert.AreEqual(2, ViewportPaneLayout.PaneAtPoint(
            splitPixelX, height * 0.5d, width, height,
            ViewportPaneLayout.LayoutColumns, splitX, splitY));
        Assert.AreEqual(1, ViewportPaneLayout.PaneAtPoint(
            width * 0.5d, splitPixelY - 0.5d, width, height,
            ViewportPaneLayout.LayoutRows, splitX, splitY));
        Assert.AreEqual(2, ViewportPaneLayout.PaneAtPoint(
            width * 0.5d, splitPixelY, width, height,
            ViewportPaneLayout.LayoutRows, splitX, splitY));

        // Single ignores both slot and ratios.
        ViewportPaneLayout.PaneRect(2, width, height,
            ViewportPaneLayout.LayoutSingle, splitX, splitY,
            out var sx, out var sy, out var sw, out var sh);
        Assert.AreEqual(0d, sx);
        Assert.AreEqual(0d, sy);
        Assert.AreEqual(width, sw);
        Assert.AreEqual(height, sh);
        Assert.AreEqual(1, ViewportPaneLayout.PaneAtPoint(
            width, height, width, height,
            ViewportPaneLayout.LayoutSingle, splitX, splitY));
    }

    [TestMethod]
    public void Two_pane_dip_rects_and_hit_testing_agree()
    {
        const double width = 1001d;
        const double height = 999d;
        const double scale = 1.5d;
        const double splitX = 0.3d;
        const double splitY = 0.7d;

        foreach (var layout in new[]
        {
            ViewportPaneLayout.LayoutColumns,
            ViewportPaneLayout.LayoutRows,
        })
        {
            for (var slot = 1; slot <= 2; slot++)
            {
                ViewportPaneLayout.PaneRectDip(slot, width, height,
                    scale, layout, splitX, splitY,
                    out var x, out var y, out var w, out var h);
                Assert.AreEqual(slot, ViewportPaneLayout.PaneAtPointDip(
                    x + w / 2d, y + h / 2d, width, height, scale,
                    layout, splitX, splitY),
                    $"center of slot {slot} for layout {layout}");
            }
        }

        var splitDipX = ViewportPaneLayout.SplitDip(width, scale, splitX);
        var splitDipY = ViewportPaneLayout.SplitDip(height, scale, splitY);
        Assert.AreEqual(1, ViewportPaneLayout.PaneAtPointDip(
            splitDipX - 0.5d / scale, height * 0.5d, width, height, scale,
            ViewportPaneLayout.LayoutColumns, splitX, splitY));
        Assert.AreEqual(2, ViewportPaneLayout.PaneAtPointDip(
            splitDipX, height * 0.5d, width, height, scale,
            ViewportPaneLayout.LayoutColumns, splitX, splitY));
        Assert.AreEqual(1, ViewportPaneLayout.PaneAtPointDip(
            width * 0.5d, splitDipY - 0.5d / scale, width, height, scale,
            ViewportPaneLayout.LayoutRows, splitX, splitY));
        Assert.AreEqual(2, ViewportPaneLayout.PaneAtPointDip(
            width * 0.5d, splitDipY, width, height, scale,
            ViewportPaneLayout.LayoutRows, splitX, splitY));
    }
}
