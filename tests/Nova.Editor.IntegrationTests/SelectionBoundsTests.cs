using System.Numerics;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Managed selection AABB used by frame-selected fitting and the
/// bounding-box-center pivot. The document owns transforms and component
/// metadata, so the extents must be derived from those, never from the old
/// fixed eight-unit distance.
/// </summary>
[TestClass]
public sealed class SelectionBoundsTests
{
    [TestMethod]
    public void Mesh_bounds_follow_position_and_scale()
    {
        var node = Node("bounds.mesh", "Mesh", new Vector3(1f, 2f, 3f));
        node.AttachComponent(SceneComponentTypes.Mesh);
        node.SetProperty("scale.x", 2d);
        node.SetProperty("scale.y", 2d);
        node.SetProperty("scale.z", 2d);

        Assert.IsTrue(SelectionBounds.TryComputeNode(node, out var min, out var max));
        Assert.AreEqual(new Vector3(0f, 1f, 2f), min);
        Assert.AreEqual(new Vector3(2f, 3f, 4f), max);
        Assert.AreEqual(new Vector3(1f, 2f, 3f),
            SelectionBounds.Center(min, max));
    }

    [TestMethod]
    public void Multi_selection_uses_the_union_aabb_center_not_the_median()
    {
        var left = Node("bounds.left", "Left", new Vector3(-3f, 1f, 0f));
        left.AttachComponent(SceneComponentTypes.Sprite);
        left.SetProperty("scale.x", 2d);
        left.SetProperty("scale.y", 2d);
        var right = Node("bounds.right", "Right", new Vector3(2.5f, 0f, 0f));
        right.AttachComponent(SceneComponentTypes.Sprite);
        right.SetProperty("scale.x", 0.5d);

        Assert.IsTrue(SelectionBounds.TryCompute(
            new[] { left, right }, out var min, out var max));
        Assert.AreEqual(new Vector3(-4f, -0.5f, 0f), min);
        Assert.AreEqual(new Vector3(2.75f, 2f, 0f), max);
        Assert.AreEqual(new Vector3(-0.625f, 0.75f, 0f),
            SelectionBounds.Center(min, max));
        Assert.AreNotEqual(TransformGizmoMath.Pivot(new[] { left, right }),
            SelectionBounds.Center(min, max),
            "the AABB center differs from the position median");
    }

    [TestMethod]
    public void Collider_half_extents_drive_the_bounds()
    {
        var node = Node("bounds.collider", "Collider", Vector3.Zero);
        node.AttachComponent(SceneComponentTypes.Collider);
        node.SetProperty("collider.shape", "Box");
        node.SetProperty("collider.halfX", 2d);
        node.SetProperty("collider.halfY", 1d);

        Assert.IsTrue(SelectionBounds.TryComputeNode(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-2f, -1f, -1f), min);
        Assert.AreEqual(new Vector3(2f, 1f, 1f), max);
    }

    [TestMethod]
    public void Circle_collider_radius_is_symmetric()
    {
        var node = Node("bounds.circle", "Circle", Vector3.Zero);
        node.AttachComponent(SceneComponentTypes.Collider);
        node.SetProperty("collider.shape", "Circle");
        node.SetProperty("collider.radius", 3d);

        Assert.IsTrue(SelectionBounds.TryComputeNode(node, out var min, out var max));
        Assert.AreEqual(new Vector3(-3f, -3f, -3f), min);
        Assert.AreEqual(new Vector3(3f, 3f, 3f), max);
    }

    [TestMethod]
    public void Empty_selection_returns_false()
    {
        Assert.IsFalse(SelectionBounds.TryCompute(
            Array.Empty<SceneNode>(), out _, out _));
    }

    private static SceneNode Node(string id, string name, Vector3 position)
    {
        var node = new SceneNode(new UiId(id), name, "Entity");
        node.AttachComponent(SceneComponentTypes.Transform);
        node.SetProperty("position.x", (double)position.X);
        node.SetProperty("position.y", (double)position.Y);
        node.SetProperty("position.z", (double)position.Z);
        return node;
    }
}
