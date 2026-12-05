using System.Numerics;
using Nova.Editor.Services.Viewport;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Pure screen-space selection geometry shared by box, lasso and circle
/// marquees. v1.33 submits circle/polygon masks to the native depth-tested pick;
/// the managed predicates remain the fallback and through-selection path.
/// </summary>
[TestClass]
public sealed class ViewportSelectionGeometryTests
{
    [TestMethod]
    public void Box_region_contains_points_in_both_drag_directions()
    {
        var forward = ViewportSelectionRegion.Box(
            new Vector2(10f, 20f), new Vector2(40f, 60f));
        var backward = ViewportSelectionRegion.Box(
            new Vector2(40f, 60f), new Vector2(10f, 20f));

        foreach (var region in new[] { forward, backward })
        {
            Assert.AreEqual(new Vector2(10f, 20f), region.Min);
            Assert.AreEqual(new Vector2(40f, 60f), region.Max);
            Assert.IsTrue(region.Contains(new Vector2(25f, 40f)));
            Assert.IsTrue(region.Contains(new Vector2(10f, 20f)));
            Assert.IsFalse(region.Contains(new Vector2(9f, 40f)));
            Assert.IsFalse(region.Contains(new Vector2(25f, 61f)));
        }
    }

    [TestMethod]
    public void Circle_region_uses_the_drag_radius()
    {
        var region = ViewportSelectionRegion.Circle(new Vector2(5f, 5f), 3f);

        Assert.AreEqual(new Vector2(2f, 2f), region.Min);
        Assert.AreEqual(new Vector2(8f, 8f), region.Max);
        Assert.IsTrue(region.Contains(new Vector2(5f, 5f)));
        Assert.IsTrue(region.Contains(new Vector2(8f, 5f)));
        Assert.IsFalse(region.Contains(new Vector2(5f, 9f)));
        Assert.IsFalse(region.Contains(new Vector2(0f, 0f)));
    }

    [TestMethod]
    public void Lasso_uses_even_odd_for_a_concave_outline()
    {
        // Triangle with a V notch cut into the top edge.
        var points = new List<Vector2>
        {
            new(0f, 0f),
            new(10f, 0f),
            new(10f, 10f),
            new(5f, 5f),
            new(0f, 10f),
        };
        var region = ViewportSelectionRegion.Lasso(
            new Vector2(0f, 0f), new Vector2(10f, 10f), points);

        Assert.AreEqual(new Vector2(0f, 0f), region.Min);
        Assert.AreEqual(new Vector2(10f, 10f), region.Max);
        Assert.IsTrue(region.Contains(new Vector2(5f, 2f)),
            "the lower body of the lasso is filled");
        Assert.IsFalse(region.Contains(new Vector2(5f, 8f)),
            "the notch above the concave vertex stays empty");
    }

    [TestMethod]
    public void Lasso_with_fewer_than_three_points_selects_nothing()
    {
        var region = ViewportSelectionRegion.Lasso(
            new Vector2(1f, 1f), new Vector2(4f, 4f),
            new List<Vector2> { new(1f, 1f), new(4f, 4f) });

        Assert.IsFalse(region.Contains(new Vector2(2f, 2f)));
    }

    [TestMethod]
    public void Enclose_requires_the_whole_bounds_inside_a_box_region()
    {
        var region = ViewportSelectionRegion.Box(
            new Vector2(10f, 20f), new Vector2(40f, 60f));

        Assert.IsTrue(region.ContainsBounds(
            new Vector2(15f, 25f), new Vector2(35f, 55f)));
        Assert.IsFalse(region.ContainsBounds(
            new Vector2(5f, 25f), new Vector2(35f, 55f)),
            "a bounds edge outside the box rejects enclose");
        Assert.IsFalse(region.ContainsBounds(
            new Vector2(15f, 25f), new Vector2(45f, 55f)));
    }

    [TestMethod]
    public void Enclose_requires_all_corners_inside_a_circle()
    {
        var region = ViewportSelectionRegion.Circle(new Vector2(5f, 5f), 5f);

        Assert.IsTrue(region.ContainsBounds(
            new Vector2(4f, 4f), new Vector2(6f, 6f)));
        Assert.IsFalse(region.ContainsBounds(
            new Vector2(0f, 0f), new Vector2(10f, 10f)),
            "a rectangle wider than the circle cannot be enclosed");
    }

    [TestMethod]
    public void Enclose_works_for_a_lasso_outline()
    {
        var region = ViewportSelectionRegion.Lasso(
            new Vector2(0f, 0f), new Vector2(10f, 10f),
            new List<Vector2>
            {
                new(0f, 0f), new(10f, 0f), new(10f, 10f), new(0f, 10f),
            });

        Assert.IsTrue(region.ContainsBounds(
            new Vector2(2f, 2f), new Vector2(8f, 8f)));
        Assert.IsFalse(region.ContainsBounds(
            new Vector2(2f, 2f), new Vector2(12f, 8f)));
    }

    [TestMethod]
    public void Projected_world_origin_falls_inside_a_box_region()
    {
        var identity = new float[]
        {
            1f, 0f, 0f, 0f,
            0f, 1f, 0f, 0f,
            0f, 0f, 1f, 0f,
            0f, 0f, 0f, 1f,
        };
        var region = ViewportSelectionRegion.Box(
            new Vector2(250f, 50f), new Vector2(350f, 150f));

        Assert.IsTrue(TransformGizmoMath.TryProjectWorld(
            identity, new Vector3(0.5f, 0.5f, 0f), 400f, 400f,
            out var inside));
        Assert.AreEqual(new Vector2(300f, 100f), inside);
        Assert.IsTrue(region.Contains(inside));

        Assert.IsTrue(TransformGizmoMath.TryProjectWorld(
            identity, new Vector3(-0.5f, 0.5f, 0f), 400f, 400f,
            out var outside));
        Assert.IsFalse(region.Contains(outside));
    }

    [TestMethod]
    public void Projection_rejects_points_behind_the_camera()
    {
        var identity = new float[]
        {
            1f, 0f, 0f, 0f,
            0f, 1f, 0f, 0f,
            0f, 0f, 1f, 0f,
            0f, 0f, 0f, 1f,
        };

        // Identity has w = 1, so force a negative fourth row to place the point
        // behind the camera and require a clean false result.
        var flipped = new float[]
        {
            1f, 0f, 0f, 0f,
            0f, 1f, 0f, 0f,
            0f, 0f, 1f, 0f,
            0f, 0f, -1f, 0f,
        };
        Assert.IsFalse(TransformGizmoMath.TryProjectWorld(
            flipped, Vector3.One, 400f, 400f, out _));
        Assert.IsTrue(TransformGizmoMath.TryProjectWorld(
            identity, Vector3.One, 400f, 400f, out _));
    }

    [TestMethod]
    public void Polygon_wire_formats_points_in_scaled_pixels()
    {
        var wire = ViewportRegionPickMask.FormatPolygonWire(
            new List<Vector2> { new(1.5f, 2f), new(3f, 4f), new(5f, 6f) }, 2f);

        Assert.AreEqual("3,4;6,8;10,12", wire);
    }

    [TestMethod]
    public void Polygon_wire_requires_three_points()
    {
        Assert.AreEqual(string.Empty, ViewportRegionPickMask.FormatPolygonWire(
            new List<Vector2> { new(0f, 0f), new(1f, 1f) }));
        Assert.AreEqual(string.Empty, ViewportRegionPickMask.FormatPolygonWire(
            Array.Empty<Vector2>()));
    }

    [TestMethod]
    public void Polygon_wire_decimates_long_outlines_within_native_budget()
    {
        var points = new List<Vector2>();
        for (var i = 0; i < 1000; i++)
            points.Add(new Vector2(i, i));

        var wire = ViewportRegionPickMask.FormatPolygonWire(points);
        var count = wire.Split(';').Length;

        Assert.IsTrue(count <= ViewportRegionPickMask.MaxPolygonPoints,
            $"expected <= {ViewportRegionPickMask.MaxPolygonPoints}, got {count}");
        Assert.AreEqual("0,0", wire.Split(';')[0]);
        Assert.AreEqual("999,999", wire.Split(';')[^1]);
    }

    [TestMethod]
    public void Region_pick_mask_values_match_the_frozen_native_pick_args()
    {
        Assert.AreEqual(1, ViewportRegionPickMask.Box);
        Assert.AreEqual(2, ViewportRegionPickMask.Circle);
        Assert.AreEqual(3, ViewportRegionPickMask.Polygon);
    }
}
