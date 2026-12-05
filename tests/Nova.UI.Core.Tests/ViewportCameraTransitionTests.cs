using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

/// <summary>
/// Frame/Focus/Camera-View transition math. The view drives this from the
/// animation frame, so the interpolation is testable without a window.
/// </summary>
[TestClass]
public sealed class ViewportCameraTransitionTests
{
    private static ViewportCameraSnapshot Snapshot(
        float focusX, float yaw, int projection = 0)
        => new(projection, focusX, 0f, 0f, yaw, 0f, 10f, 60f, 5f, 0.1f, 1000f);

    [TestMethod]
    public void Transition_reaches_the_destination_and_stops()
    {
        var transition = new ViewportCameraTransition();
        transition.Start(Snapshot(0f, 0f), Snapshot(10f, 90f), 1.0d);

        Assert.IsTrue(transition.TrySample(0.5d, out var half));
        Assert.AreEqual(5f, half.FocusX, 1e-4f);
        Assert.AreEqual(45f, half.Yaw, 1e-4f);
        Assert.IsTrue(transition.IsActive);

        Assert.IsTrue(transition.TrySample(0.6d, out var end));
        Assert.AreEqual(10f, end.FocusX, 1e-4f);
        Assert.AreEqual(90f, end.Yaw, 1e-4f);
        Assert.IsFalse(transition.IsActive);
        Assert.IsFalse(transition.TrySample(0.1d, out _));
    }

    [TestMethod]
    public void Yaw_uses_the_shortest_path()
    {
        var transition = new ViewportCameraTransition();
        transition.Start(Snapshot(0f, 350f), Snapshot(0f, 10f), 1.0d);

        Assert.IsTrue(transition.TrySample(0.5d, out var half));
        Assert.AreEqual(0f, half.Yaw % 360f, 1e-3f,
            "350 -> 10 must pass through 0, not the long way around");
    }

    [TestMethod]
    public void Projection_switches_at_the_midpoint()
    {
        var transition = new ViewportCameraTransition();
        transition.Start(
            Snapshot(0f, 0f, ViewportCameraState.ProjectionPerspective),
            Snapshot(0f, 0f, ViewportCameraState.ProjectionOrthographic),
            1.0d);

        Assert.IsTrue(transition.TrySample(0.40d, out var before));
        Assert.AreEqual(
            ViewportCameraState.ProjectionPerspective, before.Projection);
        Assert.IsTrue(transition.TrySample(0.20d, out var after));
        Assert.AreEqual(
            ViewportCameraState.ProjectionOrthographic, after.Projection);
    }
}
