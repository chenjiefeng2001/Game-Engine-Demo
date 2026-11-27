using System.Numerics;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class TransformGizmoMathTests
{
    [TestMethod]
    public void World_transform_composes_hierarchy()
    {
        var root = new SceneNode(new UiId("gizmo.root"), "Root", "Entity");
        root.AttachComponent(SceneComponentTypes.Transform);
        root.SetProperty("rotation.y", 90d);
        var child = new SceneNode(new UiId("gizmo.child"), "Child", "Entity");
        child.AttachComponent(SceneComponentTypes.Transform);
        child.SetProperty("position.x", 1d);
        root.AddChild(child);

        var world = TransformGizmoMath.WorldTransform(child);
        Assert.AreEqual(0f, world.Position.X, 1e-4f);
        Assert.AreEqual(0f, world.Position.Y, 1e-4f);
        Assert.AreEqual(-1f, world.Position.Z, 1e-4f);
    }

    [TestMethod]
    public void Axis_translate_rotate_and_scale_are_real_transform_values()
    {
        var node = new SceneNode(new UiId("gizmo.node"), "Node", "Entity");
        node.AttachComponent(SceneComponentTypes.Transform);
        TransformGizmoMath.WritePreview(node, new[]
        {
            0f, 0f, 0f, 0f, 0f, 0f, 1f, 1f, 1f,
        });

        var translated = TransformGizmoMath.Translate(
            node, 2f, snap: false, snapStep: 0.5f, Vector3.UnitX);
        Assert.AreEqual(2f, translated[0], 1e-4f);
        Assert.AreEqual(0f, translated[1], 1e-4f);

        var rotated = TransformGizmoMath.Rotate(
            node, 90f, snap: false, snapStep: 15f, Vector3.UnitY);
        Assert.AreEqual(90f, rotated[4], 1e-3f);
        Assert.AreEqual(0f, rotated[3], 1e-3f);
        Assert.AreEqual(0f, rotated[5], 1e-3f);

        var scaled = TransformGizmoMath.Scale(
            node, 2, 2f, snap: false, snapStep: 0.1f);
        Assert.AreEqual(2f, scaled[8], 1e-4f);
        Assert.AreEqual(1f, scaled[6], 1e-4f);
    }

    [TestMethod]
    public void Snap_rounds_world_delta_and_rotation()
    {
        var node = new SceneNode(new UiId("gizmo.snap"), "Snap", "Entity");
        node.AttachComponent(SceneComponentTypes.Transform);
        TransformGizmoMath.WritePreview(node, new[]
        {
            0f, 0f, 0f, 0f, 0f, 0f, 1f, 1f, 1f,
        });
        var translated = TransformGizmoMath.Translate(
            node, 0.62f, snap: true, snapStep: 0.25f, Vector3.UnitX);
        Assert.AreEqual(0.5f, translated[0], 1e-4f);
        var rotated = TransformGizmoMath.Rotate(
            node, 37f, snap: true, snapStep: 15f, Vector3.UnitY);
        Assert.AreEqual(30f, rotated[4], 1e-3f);
    }

    [TestMethod]
    public void Group_axis_and_uniform_operations_use_the_shared_pivot()
    {
        var first = Node("gizmo.group.a", 0f);
        var second = Node("gizmo.group.b", 2f);
        var nodes = new[] { first, second };
        var pivot = TransformGizmoMath.Pivot(nodes);
        Assert.AreEqual(1f, pivot.X, 1e-4f);

        var moved = nodes.Select(node => TransformGizmoMath.TranslateWorld(
            node, new Vector3(1f, 0f, 0f))).ToArray();
        Assert.AreEqual(1f, moved[0][0], 1e-4f);
        Assert.AreEqual(3f, moved[1][0], 1e-4f);

        var scaled = nodes.Select(node => TransformGizmoMath.ScaleAroundPivot(
            node, pivot, 0, Vector3.UnitX, 2f, uniform: true)).ToArray();
        Assert.AreEqual(-1f, scaled[0][0], 1e-4f);
        Assert.AreEqual(3f, scaled[1][0], 1e-4f);

        var rotated = nodes.Select(node => TransformGizmoMath.RotateAroundPivot(
            node, pivot, Vector3.UnitY, 90f)).ToArray();
        Assert.AreEqual(1f, rotated[0][0], 1e-4f);
        Assert.AreEqual(1f, rotated[1][0], 1e-4f);
        Assert.AreEqual(1f, rotated[0][2], 1e-4f);
        Assert.AreEqual(-1f, rotated[1][2], 1e-4f);

        static SceneNode Node(string id, float x)
        {
            var node = new SceneNode(new UiId(id), id, "Entity");
            node.AttachComponent(SceneComponentTypes.Transform);
            node.SetProperty("position.x", (double)x);
            return node;
        }
    }

    [TestMethod]
    public void Preview_roundtrips_all_nine_transform_properties()
    {
        var node = new SceneNode(new UiId("gizmo.roundtrip"), "Roundtrip", "Entity");
        node.AttachComponent(SceneComponentTypes.Transform);
        var values = new[]
        {
            1f, 2f, 3f, 10f, 20f, 30f, 1.5f, 2.5f, 3.5f,
        };
        TransformGizmoMath.WritePreview(node, values);
        CollectionAssert.AreEqual(values, TransformGizmoMath.ReadTransform(node));
    }

    // ── M2.2: the managed hit test must stay pixel-identical to the native
    // depth-aware gizmo. The native side lives in ScreenGizmoGeometry
    // (kScreenGizmoMinPixels 38, kScreenGizmoMaxPixels 70, size factor 0.09,
    // hover radius 9 px); the managed side owns the drag hit test.

    [TestMethod]
    public void Handle_length_matches_the_native_clamp_at_every_viewport_size()
    {
        // (width, height, expected handle length in pixels)
        var cases = new (float Width, float Height, float Expected)[]
        {
            (200f, 200f, 38f),      // clamp low: 18 px requested -> 38
            (422.22f, 422.22f, 38f),// exactly at the lower clamp
            (500f, 900f, 45f),      // min(w,h)*0.09
            (800f, 600f, 54f),
            (777.78f, 777.78f, 70f),// exactly at the upper clamp
            (1200f, 1080f, 70f),    // clamp high: 97.2 -> 70
        };
        foreach (var (width, height, expected) in cases)
        {
            Assert.IsTrue(TransformGizmoMath.TryBuildAxes(
                Orthographic(width, height), Vector3.Zero,
                Quaternion.Identity, localSpace: false, width, height,
                out var axes), $"{width}x{height} must project all axes");
            Assert.AreEqual(expected, (axes.X - axes.Origin).Length(), 1e-3f,
                $"X handle length for {width}x{height}");
            Assert.AreEqual(expected, (axes.Y - axes.Origin).Length(), 1e-3f,
                $"Y handle length for {width}x{height}");
        }
    }

    [TestMethod]
    public void Center_hit_radius_stays_at_nine_pixels_and_axis_at_twelve()
    {
        Assert.IsTrue(TransformGizmoMath.TryBuildAxes(
            Orthographic(800f, 600f), Vector3.Zero, Quaternion.Identity,
            localSpace: false, 800f, 600f, out var axes));

        // 9 px: the native hover radius (kScreenGizmoHoverRadiusPixels).
        Assert.IsTrue(TransformGizmoMath.TryHit(
            axes, axes.Origin + new Vector2(8.9f, 0f), 1f, out var center));
        Assert.IsTrue(center.IsCenter);
        Assert.AreEqual(-1, center.Axis);

        // Just outside the centre radius the pointer already belongs to the
        // X handle (the probe sits on the X axis), so it must not be reported
        // as a centre drag.
        Assert.IsTrue(TransformGizmoMath.TryHit(
            axes, axes.Origin + new Vector2(9.1f, 0f), 1f, out var notCenter));
        Assert.IsFalse(notCenter.IsCenter);
        Assert.AreEqual(0, notCenter.Axis);

        // 12 px: HitThresholdPixels, the managed axis drag tolerance.
        var midX = axes.Origin + (axes.X - axes.Origin) * 0.5f;
        Assert.IsTrue(TransformGizmoMath.TryHit(
            axes, midX + new Vector2(0f, 11.5f), 1f, out var axisHit));
        Assert.AreEqual(0, axisHit.Axis);
        Assert.IsFalse(axisHit.IsCenter);
        Assert.IsFalse(TransformGizmoMath.TryHit(
            axes, midX + new Vector2(0f, 12.5f), 1f, out _),
            "12 px is the frozen axis threshold");

        // Scaling is applied to both radii exactly like the viewport does with
        // RenderScaling, so a 2x surface keeps the same logical tolerance.
        Assert.IsTrue(TransformGizmoMath.TryHit(
            axes, midX + new Vector2(0f, 23f), 2f, out var scaled));
        Assert.AreEqual(0, scaled.Axis);
    }

    [TestMethod]
    public void Hidden_axis_is_never_a_drag_target()
    {
        // Looking straight down -Z: the Z axis projects to ~0 px and must be
        // marked invisible, matching the native axisVisible rule.
        Assert.IsTrue(TransformGizmoMath.TryBuildAxes(
            Orthographic(800f, 600f), Vector3.Zero, Quaternion.Identity,
            localSpace: false, 800f, 600f, out var axes));
        Assert.IsTrue(axes.XVisible);
        Assert.IsTrue(axes.YVisible);
        Assert.IsFalse(axes.ZVisible);

        var onHidden = axes.Origin + (axes.Z - axes.Origin) * 0.5f;
        var blocked = TransformGizmoMath.TryHit(axes, onHidden, 1f, out var hit);
        // Either no hit at all, or the centre (the handle is degenerate at the
        // origin). What must never happen is a Z-axis drag on a hidden axis.
        if (blocked) Assert.AreEqual(-1, hit.Axis);
    }

    // Straight-on orthographic view with NDC = world for [-1,1]: world +X ->
    // screen +X, world +Y -> screen -Y, world +Z -> degenerate (foreshortened
    // to zero), exactly the case the native code calls "axisVisible = false".
    // A unit world axis therefore projects to half the viewport, comfortably
    // above the 6 px MinimumAxisPixels rule at every tested size.
    private static float[] Orthographic(float width, float height)
    {
        _ = width;
        _ = height;
        return new[]
        {
            1f, 0f, 0f, 0f,
            0f, -1f, 0f, 0f,
            0f, 0f, -1f, 0f,
            0f, 0f, 0f, 1f,
        };
    }
}
