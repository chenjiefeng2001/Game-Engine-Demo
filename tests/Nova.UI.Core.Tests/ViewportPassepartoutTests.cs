using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class ViewportPassepartoutTests
{
    [TestMethod]
    public void Wide_camera_in_square_viewport_adds_side_bands()
    {
        Assert.IsTrue(ViewportPassepartout.TryCompute(
            800d, 800d, 16d / 9d, padding: 0d, out var frame));

        Assert.AreEqual(800d, frame.Width, 1e-9);
        Assert.AreEqual(450d, frame.Height, 1e-9);
        Assert.AreEqual(0d, frame.Left, 1e-9);
        Assert.AreEqual(175d, frame.Top, 1e-9);
        Assert.AreEqual(175d, frame.TopBand.Height, 1e-9);
        Assert.AreEqual(175d, frame.BottomBand.Height, 1e-9);
        Assert.AreEqual(0d, frame.LeftBand.Width, 1e-9);
        Assert.AreEqual(0d, frame.RightBand.Width, 1e-9);
        Assert.AreEqual(800d, frame.TopBand.Width, 1e-9);
    }

    [TestMethod]
    public void Wide_camera_in_ultrawide_viewport_adds_top_and_bottom_bands()
    {
        Assert.IsTrue(ViewportPassepartout.TryCompute(
            2560d, 1080d, 16d / 9d, padding: 0d, out var frame));

        Assert.AreEqual(1920d, frame.Width, 1e-9);
        Assert.AreEqual(1080d, frame.Height, 1e-9);
        Assert.AreEqual(0d, frame.Top, 1e-9);
        Assert.AreEqual(320d, frame.Left, 1e-9);
        Assert.AreEqual(320d, frame.LeftBand.Width, 1e-9);
        Assert.AreEqual(320d, frame.RightBand.Width, 1e-9);
        Assert.AreEqual(0d, frame.TopBand.Height, 1e-9);
        Assert.AreEqual(0d, frame.BottomBand.Height, 1e-9);
    }

    [TestMethod]
    public void Padding_insets_the_frame_on_both_axes()
    {
        Assert.IsTrue(ViewportPassepartout.TryCompute(
            800d, 800d, 1d, padding: 20d, out var frame));

        Assert.AreEqual(20d, frame.Left, 1e-9);
        Assert.AreEqual(20d, frame.Top, 1e-9);
        Assert.AreEqual(760d, frame.Width, 1e-9);
        Assert.AreEqual(760d, frame.Height, 1e-9);
        Assert.AreEqual(20d, frame.TopBand.Height, 1e-9);
        Assert.AreEqual(20d, frame.BottomBand.Height, 1e-9);
        Assert.AreEqual(20d, frame.LeftBand.Width, 1e-9);
        Assert.AreEqual(20d, frame.RightBand.Width, 1e-9);
    }

    [TestMethod]
    public void Matching_aspect_produces_a_full_viewport_frame()
    {
        Assert.IsTrue(ViewportPassepartout.TryCompute(
            1600d, 900d, 16d / 9d, padding: 0d, out var frame));
        Assert.IsTrue(frame.IsFrameFullViewport);
    }

    [TestMethod]
    public void Invalid_inputs_are_rejected()
    {
        Assert.IsFalse(ViewportPassepartout.TryCompute(
            0d, 100d, 16d / 9d, 0d, out _));
        Assert.IsFalse(ViewportPassepartout.TryCompute(
            100d, 0d, 16d / 9d, 0d, out _));
        Assert.IsFalse(ViewportPassepartout.TryCompute(
            100d, 100d, 0d, 0d, out _));
        Assert.IsFalse(ViewportPassepartout.TryCompute(
            double.NaN, 100d, 16d / 9d, 0d, out _));
    }
}
