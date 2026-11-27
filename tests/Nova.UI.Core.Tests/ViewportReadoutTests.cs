using System.Globalization;

using Nova.UI.Core.Layout;

namespace Nova.UI.Core.Tests;

/// <summary>
/// The status-row readout is derived from the same spec that solves the canvas,
/// so the displayed DIP and pixel numbers can never disagree.
/// </summary>
[TestClass]
public sealed class ViewportReadoutTests
{
    [TestMethod]
    public void DipText_uses_the_solved_region_geometry()
    {
        var layout = ViewportGridSpec.Default.Solve(1024d, 640d);

        Assert.AreEqual("1024 × 590 DIP", ViewportReadout.DipText(layout.Canvas));
    }

    [TestMethod]
    public void PixelText_uses_the_to_pixels_rounding()
    {
        var layout = ViewportGridSpec.Default.Solve(1024d, 640d);

        Assert.AreEqual(
            "1024 × 590 px @ 1.00",
            ViewportReadout.PixelText(ViewportGridSpec.ToPixels(layout.Canvas, 1d)));

        Assert.AreEqual(
            "1280 × 738 px @ 1.25",
            ViewportReadout.PixelText(ViewportGridSpec.ToPixels(layout.Canvas, 1.25d)));
    }

    [TestMethod]
    public void Canvas_returns_both_forms_from_one_solve()
    {
        var layout = ViewportGridSpec.Default.Solve(1024d, 640d);

        var (dip, pixels) = ViewportReadout.Canvas(layout.Canvas, 2d);

        Assert.AreEqual("1024 × 590 DIP", dip);
        Assert.AreEqual("2048 × 1180 px @ 2.00", pixels);
    }

    [TestMethod]
    public void Readout_never_prints_negative_values()
    {
        var empty = new ViewportRegion(ViewportGridSpec.CanvasRegionId, 0d, 0d, -12d, -40d);

        Assert.AreEqual("0 × 0 DIP", ViewportReadout.DipText(empty));
        Assert.AreEqual(
            "0 × 0 px @ 1.00",
            ViewportReadout.PixelText(ViewportGridSpec.ToPixels(empty, 0d)));
    }

    [TestMethod]
    public void Readout_offers_a_single_place_to_translate_the_status_row()
    {
        // The readout keys are the ones the i18n layer will translate later; the
        // formatting itself stays culture-invariant so numbers never shift.
        var layout = ViewportGridSpec.Default.Solve(800d, 600d);
        var text = ViewportReadout.DipText(layout.Canvas);

        Assert.IsFalse(text.Contains(',', StringComparison.Ordinal));
        Assert.AreEqual(
            string.Format(
                CultureInfo.InvariantCulture,
                "{0:0} × {1:0} DIP",
                layout.Canvas.Width,
                layout.Canvas.Height),
            text);
    }
}
