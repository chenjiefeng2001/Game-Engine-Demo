using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class ViewportGesturePolicyTests
{
    [TestMethod]
    public void Click_without_drag_issues_a_point_pick_when_region_pick_is_supported()
    {
        Assert.IsFalse(ViewportGesturePolicy.IsMarquee(0d, 0d));
        Assert.IsFalse(ViewportGesturePolicy.IsMarquee(2d, 2d));
        Assert.AreEqual(
            ViewportLeftReleaseAction.PointPick,
            ViewportGesturePolicy.ResolveLeftRelease(
                supportsRegionPick: true,
                supportsPick: true,
                deltaX: 0d,
                deltaY: 0d));
    }

    [TestMethod]
    public void Marquee_release_below_threshold_falls_back_to_point_pick()
    {
        Assert.AreEqual(
            ViewportLeftReleaseAction.PointPick,
            ViewportGesturePolicy.ResolveLeftRelease(
                supportsRegionPick: true,
                supportsPick: true,
                deltaX: 2d,
                deltaY: 2d));
        Assert.AreEqual(
            ViewportLeftReleaseAction.RegionPick,
            ViewportGesturePolicy.ResolveLeftRelease(
                supportsRegionPick: true,
                supportsPick: true,
                deltaX: 3d,
                deltaY: 3d));
    }

    [TestMethod]
    public void A_one_axis_drag_is_not_a_marquee()
    {
        Assert.IsFalse(ViewportGesturePolicy.IsMarquee(40d, 2d));
        Assert.IsFalse(ViewportGesturePolicy.IsMarquee(2d, 40d));
    }

    [TestMethod]
    public void Both_axes_must_reach_the_threshold()
    {
        Assert.IsTrue(ViewportGesturePolicy.IsMarquee(3d, 3d));
        Assert.IsTrue(ViewportGesturePolicy.IsMarquee(-120d, 48d));
    }

    [TestMethod]
    public void Double_click_focuses_only_when_the_second_click_stays_put()
    {
        Assert.IsTrue(
            ViewportGesturePolicy.ShouldFocusAfterClick(2, 1d, 2d),
            "a stationary double click frames the picked selection");
        Assert.IsTrue(
            ViewportGesturePolicy.ShouldFocusAfterClick(3, 0d, 0d),
            "a triple click still frames");
        Assert.IsFalse(
            ViewportGesturePolicy.ShouldFocusAfterClick(1, 0d, 0d),
            "a single click only selects");
        Assert.IsFalse(
            ViewportGesturePolicy.ShouldFocusAfterClick(2, 40d, 0d),
            "a second-click drag must not steal the camera");
        Assert.IsFalse(
            ViewportGesturePolicy.ShouldFocusAfterClick(2, 3d, 3d),
            "the double-click threshold matches the context-click threshold");
    }

    [TestMethod]
    public void A_click_on_a_region_backend_falls_back_to_point_pick()
    {
        Assert.AreEqual(
            ViewportLeftReleaseAction.PointPick,
            ViewportGesturePolicy.ResolveLeftRelease(
                supportsRegionPick: true,
                supportsPick: true,
                deltaX: 1d,
                deltaY: 2d));
        Assert.AreEqual(
            ViewportLeftReleaseAction.RegionPick,
            ViewportGesturePolicy.ResolveLeftRelease(
                supportsRegionPick: true,
                supportsPick: true,
                deltaX: 40d,
                deltaY: 20d));
        Assert.AreEqual(
            ViewportLeftReleaseAction.None,
            ViewportGesturePolicy.ResolveLeftRelease(
                supportsRegionPick: false,
                supportsPick: false,
                deltaX: 1d,
                deltaY: 1d));
    }
}
