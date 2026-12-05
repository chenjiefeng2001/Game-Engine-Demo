using System.Numerics;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class ViewportTrackballTests
{
    [TestMethod]
    public void Zero_delta_round_trips_the_orientation()
    {
        var orientation = ViewportTrackball.Orbit(30f, -20f, 45f, 0f, 0f);

        Assert.AreEqual(30f, orientation.Yaw, 1e-4f);
        Assert.AreEqual(-20f, orientation.Pitch, 1e-4f);
        Assert.AreEqual(45f, orientation.Roll, 1e-4f);
    }

    [TestMethod]
    public void Default_camera_matches_turntable_for_single_axis_drags()
    {
        var horizontal = ViewportTrackball.Orbit(0f, 0f, 0f, 3f, 0f);
        Assert.AreEqual(3f, horizontal.Yaw, 1e-4f);
        Assert.AreEqual(0f, horizontal.Pitch, 1e-4f);
        Assert.AreEqual(0f, horizontal.Roll, 1e-4f);

        var vertical = ViewportTrackball.Orbit(0f, 0f, 0f, 0f, 6f);
        Assert.AreEqual(0f, vertical.Yaw, 1e-4f);
        Assert.AreEqual(6f, vertical.Pitch, 1e-4f);
        Assert.AreEqual(0f, vertical.Roll, 1e-4f);
    }

    [TestMethod]
    public void Top_view_horizontal_drag_tumbles_instead_of_spinning()
    {
        var trackball = ViewportTrackball.Orbit(0f, -89.9f, 0f, 10f, 0f);

        Assert.IsTrue(MathF.Abs(trackball.Pitch - (-89.9f)) > 1f,
            "trackball rotates around the screen up axis, so a top view " +
            "tilts out of the pole instead of spinning in place");
        Assert.IsTrue(trackball.Pitch >= -89.9f && trackball.Pitch <= 89.9f);
    }

    [TestMethod]
    public void Basis_is_orthonormal_and_uses_the_native_right_convention()
    {
        ViewportTrackball.Basis(20f, -35f, 0f,
            out var forward, out var right, out var up);

        Assert.AreEqual(1f, forward.Length(), 1e-4f);
        Assert.AreEqual(0f, Vector3.Dot(forward, right), 1e-4f);
        Assert.AreEqual(0f, Vector3.Dot(forward, up), 1e-4f);
        Assert.IsTrue(Vector3.Dot(right, Vector3.Cross(forward, Vector3.UnitY)) > 0f,
            "right points along cross(forward, worldUp) like EditorCamera");
    }

    [TestMethod]
    public void Non_finite_input_is_ignored()
    {
        var orientation = ViewportTrackball.Orbit(
            10f, 20f, 30f, float.NaN, float.PositiveInfinity);

        Assert.AreEqual(10f, orientation.Yaw);
        Assert.AreEqual(20f, orientation.Pitch);
        Assert.AreEqual(30f, orientation.Roll);
    }
}
