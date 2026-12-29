using System.Numerics;
using Nova.Editor.Services.Viewport;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class ViewportPanelSelectionPolicyTests
{
    [TestMethod]
    public void Marquee_regions_build_box_circle_and_lasso_shapes()
    {
        var box = ViewportPanelSelectionPolicy.BuildRegion(
            SceneViewportSelectionShape.Box,
            new Vector2(2, 3), new Vector2(8, 9));
        Assert.AreEqual(SceneViewportSelectionShape.Box, box.Shape);
        Assert.IsTrue(box.Contains(new Vector2(5, 5)));
        Assert.IsFalse(box.Contains(new Vector2(20, 5)));

        var circle = ViewportPanelSelectionPolicy.BuildRegion(
            SceneViewportSelectionShape.Circle,
            new Vector2(0, 0), new Vector2(0, 5));
        Assert.AreEqual(SceneViewportSelectionShape.Circle, circle.Shape);
        Assert.AreEqual(5f, circle.CircleRadius, 1e-5);
        Assert.IsTrue(circle.Contains(new Vector2(4, 0)));
        Assert.IsFalse(circle.Contains(new Vector2(6, 0)));

        var lasso = ViewportPanelSelectionPolicy.BuildRegion(
            SceneViewportSelectionShape.Lasso,
            new Vector2(0, 0), new Vector2(8, 0),
            [new Vector2(0, 0), new Vector2(8, 0), new Vector2(4, 6)]);
        Assert.AreEqual(SceneViewportSelectionShape.Lasso, lasso.Shape);
        Assert.AreEqual(3, lasso.Points!.Count);
    }

    [TestMethod]
    public void Circle_sampling_is_deterministic_and_radius_bounded()
    {
        var points = ViewportPanelSelectionPolicy.SampleCircle(
            new Vector2(10, 20), new Vector2(13, 24), segments: 32);
        Assert.AreEqual(32, points.Count);
        foreach (var point in points)
        {
            var radius = (point - new Vector2(10, 20)).Length();
            Assert.AreEqual(5f, radius, 1e-4f);
        }
        var again = ViewportPanelSelectionPolicy.SampleCircle(
            new Vector2(10, 20), new Vector2(13, 24), segments: 32);
        CollectionAssert.AreEqual(points.ToArray(), again.ToArray());
    }
}
