using Avalonia;
using Nova.UI.Avalonia.Viewport;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Frame transport must not rebuild the writeable bitmap for every pump. The
/// reuse rule lives in one place so it can be verified without a GPU: only a
/// missing surface, a changed pixel size, or a changed render scaling forces a
/// new allocation.
/// </summary>
[TestClass]
public sealed class SceneFramePresenterTests
{
    [TestMethod]
    public void Viewport_frame_present_reuses_the_rgba_buffer_and_bitmap()
    {
        var size = new PixelSize(64, 32);

        // First frame: no surface exists yet, so one allocation is required.
        Assert.IsTrue(SceneFramePresenter.RequiresReallocation(
            null, 0d, size, 1.0d));

        // Same size and scaling: reuse in place, no allocation churn.
        Assert.IsFalse(SceneFramePresenter.RequiresReallocation(
            size, 1.0d, size, 1.0d));

        // A real resize or DPI move must allocate a matching surface.
        Assert.IsTrue(SceneFramePresenter.RequiresReallocation(
            size, 1.0d, new PixelSize(64, 40), 1.0d));
        Assert.IsTrue(SceneFramePresenter.RequiresReallocation(
            size, 1.0d, size, 1.5d));
    }

    [TestMethod]
    public void Payload_fits_accepts_the_packet_header_offset()
    {
        const int width = 64;
        const int height = 32;
        var packet = new byte[ViewportFrameCodec.HeaderBytes + width * height * 4];
        var frame = new ViewportFrame(
            1, width, height, packet, ViewportFrameCodec.HeaderBytes);

        Assert.IsTrue(SceneFramePresenter.PayloadFits(frame));

        // The presenter must not infer the payload length from the array: a
        // packet can be larger than the current frame, and an offset frame can
        // be shorter than a whole decoded buffer.
        var shortFrame = new ViewportFrame(
            2, width, height, packet, packet.Length - 1);
        Assert.IsFalse(SceneFramePresenter.PayloadFits(shortFrame));

        var negativeOffset = new ViewportFrame(3, width, height, packet, -1);
        Assert.IsFalse(SceneFramePresenter.PayloadFits(negativeOffset));
    }
}
