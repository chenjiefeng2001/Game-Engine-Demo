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
}
