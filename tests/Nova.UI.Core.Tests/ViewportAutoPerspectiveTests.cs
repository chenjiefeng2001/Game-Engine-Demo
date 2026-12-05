using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class ViewportAutoPerspectiveTests
{
    [TestMethod]
    public void Axis_views_cover_the_six_standard_orientations()
    {
        // Front/back/left/right: pitch flat, yaw on a quarter turn.
        Assert.IsTrue(ViewportAutoPerspective.IsAxisView(0f, 0f));
        Assert.IsTrue(ViewportAutoPerspective.IsAxisView(90f, 0f));
        Assert.IsTrue(ViewportAutoPerspective.IsAxisView(-90f, 0f));
        Assert.IsTrue(ViewportAutoPerspective.IsAxisView(180f, 0f));

        // Top/bottom: pitch at the pole, yaw is irrelevant.
        Assert.IsTrue(ViewportAutoPerspective.IsAxisView(0f, -89.9f));
        Assert.IsTrue(ViewportAutoPerspective.IsAxisView(37f, 89.9f));

        // A free orbit is not an axis view.
        Assert.IsFalse(ViewportAutoPerspective.IsAxisView(37f, 45f));
        Assert.IsFalse(ViewportAutoPerspective.IsAxisView(45f, 0f));
    }

    [TestMethod]
    public void Perspective_switch_requires_an_enabled_orthographic_non_axis_view()
    {
        Assert.IsFalse(ViewportAutoPerspective.ShouldSwitchToPerspective(
            enabled: false, orthographic: true, 45f, 30f));
        Assert.IsFalse(ViewportAutoPerspective.ShouldSwitchToPerspective(
            enabled: true, orthographic: false, 45f, 30f));
        Assert.IsFalse(ViewportAutoPerspective.ShouldSwitchToPerspective(
            enabled: true, orthographic: true, 90f, 0f));
        Assert.IsTrue(ViewportAutoPerspective.ShouldSwitchToPerspective(
            enabled: true, orthographic: true, 45f, 30f));
    }

    [TestMethod]
    public void Orthographic_switch_requires_the_preference_and_an_axis_view()
    {
        Assert.IsFalse(ViewportAutoPerspective.ShouldSwitchToOrthographic(
            enabled: false, 0f, 0f));
        Assert.IsTrue(ViewportAutoPerspective.ShouldSwitchToOrthographic(
            enabled: true, 0f, 0f));
        Assert.IsFalse(ViewportAutoPerspective.ShouldSwitchToOrthographic(
            enabled: true, 45f, 30f));
    }

    [TestMethod]
    public void Did_orbit_wraps_yaw_and_ignores_sub_epsilon_noise()
    {
        // 179 -> -179 is a two-degree move, not a 358-degree one.
        Assert.IsTrue(ViewportAutoPerspective.DidOrbit(179f, 0f, -179f, 0f));
        Assert.IsFalse(ViewportAutoPerspective.DidOrbit(10f, 5f, 10.05f, 5f));
        Assert.IsTrue(ViewportAutoPerspective.DidOrbit(10f, 5f, 10f, 5.5f));
        Assert.IsFalse(ViewportAutoPerspective.DidOrbit(
            float.NaN, 0f, 10f, 0f));
    }
}
