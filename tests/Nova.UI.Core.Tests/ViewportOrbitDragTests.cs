using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class ViewportOrbitDragTests
{
    [TestMethod]
    public void Resolve_matches_native_alt_orbit_sensitivity()
    {
        var (yawDelta, pitchDelta) = ViewportOrbitDrag.Resolve(10d, -20d);

        Assert.AreEqual(3f, yawDelta, 1e-4f,
            "horizontal drag increases yaw at 0.3 degrees per pixel");
        Assert.AreEqual(6f, pitchDelta, 1e-4f,
            "dragging up increases pitch, matching EditorCamera");
    }

    [TestMethod]
    public void Resolve_ignores_non_finite_deltas()
    {
        Assert.AreEqual(
            (0f, 0f),
            ViewportOrbitDrag.Resolve(double.NaN, 4d));
        Assert.AreEqual(
            (0f, 0f),
            ViewportOrbitDrag.Resolve(4d, double.PositiveInfinity));
    }

    [TestMethod]
    public void ResolveRoll_uses_horizontal_drag_only()
    {
        Assert.AreEqual(0.3f * 10f, ViewportOrbitDrag.ResolveRoll(10d), 1e-4f,
            "roll shares the orbit sensitivity on the horizontal axis");
        Assert.AreEqual(-0.3f * 25f, ViewportOrbitDrag.ResolveRoll(-25d), 1e-4f,
            "dragging left must roll the negative way");
        Assert.AreEqual(0f, ViewportOrbitDrag.ResolveRoll(double.NaN),
            "non-finite deltas are ignored");
    }
}
