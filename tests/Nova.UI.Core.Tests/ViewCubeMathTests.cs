using System.Numerics;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class ViewCubeMathTests
{
    [TestMethod]
    public void Six_faces_map_to_the_standard_view_request()
    {
        Assert.AreEqual(6, ViewCubeMath.Faces.Count);
        foreach (var face in ViewCubeMath.Faces)
        {
            Assert.AreEqual(1f, face.Normal.Length(), 1e-5f);
            Assert.AreEqual(4, face.Corners.Length);
            var mapping = ViewCubeMath.ClassifyFace(face.Normal);
            Assert.AreEqual(face.Axis, mapping.Axis,
                $"axis for normal {face.Normal}");
            Assert.AreEqual(face.Negative, mapping.Negative,
                $"side for normal {face.Normal}");
        }
    }

    [TestMethod]
    public void Default_camera_sees_only_the_minus_x_face()
    {
        var visible = ViewCubeMath.VisibleFaces(0d, 0d);

        Assert.AreEqual(1, visible.Length);
        Assert.AreEqual(-1f, visible[0].Normal.X, 1e-5f);
    }

    [TestMethod]
    public void Visible_faces_are_ordered_far_to_near()
    {
        var visible = ViewCubeMath.VisibleFaces(40d, 30d);

        Assert.IsTrue(visible.Length >= 2,
            "an angled view exposes more than one face");
        var forward = ViewCubeMath.Forward(40d, 30d);
        var depths = visible
            .Select(face => Vector3.Dot(face.Normal, forward))
            .ToArray();
        for (var index = 1; index < depths.Length; index++)
            Assert.IsTrue(depths[index] <= depths[index - 1],
                "painter order must draw the nearest face last");
        Assert.AreEqual(
            visible[^1].Normal,
            ViewCubeMath.FrontFace(40d, 30d).Normal);
    }

    [TestMethod]
    public void Screen_right_matches_the_native_cross_product_order()
    {
        var defaultRight = ViewCubeMath.Right(0d, 0d);
        Assert.AreEqual(0f, defaultRight.X, 1e-5f);
        Assert.AreEqual(1f, defaultRight.Z, 1e-5f,
            "looking along +X puts world +Z on the right");
        Assert.AreEqual(
            1f, ViewCubeMath.Up(0d, 0d).Y, 1e-5f);

        var alongZ = ViewCubeMath.Right(90d, 0d);
        Assert.AreEqual(-1f, alongZ.X, 1e-5f,
            "looking along +Z puts world +X on the left");
    }

    [TestMethod]
    public void Project_flips_screen_y_for_avalonia_coordinates()
    {
        var projected = ViewCubeMath.Project(
            Vector3.UnitY, Vector3.UnitX, Vector3.UnitY);

        Assert.AreEqual(0f, projected.X, 1e-5f);
        Assert.AreEqual(-1f, projected.Y, 1e-5f);
    }

    [TestMethod]
    public void Point_containment_uses_the_polygon_interior()
    {
        Vector2[] square =
        [
            new(0f, 0f), new(4f, 0f), new(4f, 4f), new(0f, 4f),
        ];

        Assert.IsTrue(ViewCubeMath.ContainsPoint(square, new Vector2(2f, 2f)));
        Assert.IsFalse(ViewCubeMath.ContainsPoint(square, new Vector2(5f, 2f)));
        Assert.IsFalse(ViewCubeMath.ContainsPoint(square, new Vector2(-1f, 3f)));
    }
}
