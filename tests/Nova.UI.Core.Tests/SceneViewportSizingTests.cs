using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

/// <summary>
/// DPI is the only place the viewport turns DIP into physical pixels, and a
/// resize is dispatched only when that number actually changes.
/// </summary>
[TestClass]
public sealed class SceneViewportSizingTests
{
    [TestMethod]
    public void Dip_converts_to_physical_pixels_with_ceil()
    {
        var request = ViewportSizing.ToPhysical(890d, 488d, 1d);

        Assert.AreEqual(890, request.Width);
        Assert.AreEqual(488, request.Height);
        Assert.AreEqual(1d, request.Scale);
    }

    [TestMethod]
    public void Fractional_scaling_is_ceiled()
    {
        var request = ViewportSizing.ToPhysical(890d, 488d, 1.5d);

        Assert.AreEqual((int)Math.Ceiling(890d * 1.5d), request.Width);
        Assert.AreEqual((int)Math.Ceiling(488d * 1.5d), request.Height);
        Assert.AreEqual(1.5d, request.Scale);

        var odd = ViewportSizing.ToPhysical(100.1d, 33.3d, 1.25d);
        Assert.AreEqual((int)Math.Ceiling(100.1d * 1.25d), odd.Width);
        Assert.AreEqual((int)Math.Ceiling(33.3d * 1.25d), odd.Height);
    }

    [TestMethod]
    public void Invalid_scaling_falls_back_to_one()
    {
        var request = ViewportSizing.ToPhysical(320d, 200d, double.NaN);

        Assert.AreEqual(320, request.Width);
        Assert.AreEqual(1d, request.Scale);
    }

    [TestMethod]
    public void Physical_size_is_clamped_to_the_packet_capacity()
    {
        var request = ViewportSizing.ToPhysical(4000d, 3000d, 2d);

        Assert.AreEqual(ViewportSizing.MaxWidth, request.Width);
        Assert.AreEqual(ViewportSizing.MaxHeight, request.Height);
    }

    [TestMethod]
    public void Empty_or_forced_resize_never_overwrites_the_last_valid_size()
    {
        var valid = ViewportSizing.ToPhysical(1600d, 900d, 1d);
        var empty = ViewportSizing.ToPhysical(0d, 0d, 1d);

        Assert.IsFalse(ViewportSizing.ShouldSend(valid, empty));
        Assert.IsFalse(ViewportSizing.ShouldSend(valid, empty, force: true));
        Assert.IsTrue(ViewportSizing.ShouldSend(valid, valid, force: true));
        Assert.IsFalse(ViewportSizing.ShouldSend(valid, valid));
    }

    [TestMethod]
    public void Collapsed_canvas_produces_no_resize_request()
    {
        var collapsed = ViewportSizing.ToPhysical(4d, 3d, 1d);
        Assert.IsTrue(collapsed.IsEmpty);
        Assert.IsFalse(ViewportSizing.NeedsResize(default, collapsed));

        var nan = ViewportSizing.ToPhysical(double.NaN, 100d, 1d);
        Assert.IsTrue(nan.IsEmpty);
    }

    [TestMethod]
    public void Resize_is_only_dispatched_when_the_pixel_size_changes()
    {
        var current = ViewportSizing.ToPhysical(890d, 488d, 1.5d);
        var same = ViewportSizing.ToPhysical(890d, 488d, 1.5d);
        var resized = ViewportSizing.ToPhysical(900d, 488d, 1.5d);

        Assert.IsFalse(ViewportSizing.NeedsResize(current, same));
        Assert.IsFalse(ViewportSizing.NeedsScaleChange(current, same));
        Assert.IsTrue(ViewportSizing.NeedsResize(current, resized));

        // A DPI-only change must rebuild the presentation bitmap even at the
        // same DIP size (the bitmap's Dpi is fixed at construction).
        var scaled = ViewportSizing.ToPhysical(890d, 488d, 2d);
        Assert.IsTrue(ViewportSizing.NeedsScaleChange(current, scaled));
    }
}
