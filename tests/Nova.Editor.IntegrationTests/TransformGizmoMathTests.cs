using System.Numerics;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.UI;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class TransformGizmoMathTests
{
    private static float[] IdentityVp() => new float[]
    {
        1f, 0f, 0f, 0f,
        0f, 1f, 0f, 0f,
        0f, 0f, 1f, 0f,
        0f, 0f, 0f, 1f,
    };

    [TestMethod]
    public void Nearest_vertex_search_picks_closest_within_radius()
    {
        var positions = new[]
        {
            new Vector3(-0.8f, 0f, 0f),
            new Vector3(0.75f, 0.05f, 0f),
            new Vector3(0f, 0.9f, 0f),
        };
        // Identity VP over 100x100: screen x = (ndc+1)/2*100, y flipped.
        // Vertex 1 projects to about (87.5, 47.5); vertex 0 to (10, 50).
        Assert.IsTrue(TransformGizmoMath.TryFindNearestVertex(
            positions, IdentityVp(), 100f, 100f, new Vector2(85f, 48f), 24f,
            out var index));
        Assert.AreEqual(1, index);
        // Sweet spot between two vertices but outside both radii when the
        // radius is tiny.
        Assert.IsFalse(TransformGizmoMath.TryFindNearestVertex(
            positions, IdentityVp(), 100f, 100f, new Vector2(50f, 50f), 5f,
            out _));
        Assert.IsFalse(TransformGizmoMath.TryFindNearestVertex(
            Array.Empty<Vector3>(), IdentityVp(), 100f, 100f,
            new Vector2(50f, 50f), 24f, out _));
        Assert.IsFalse(TransformGizmoMath.TryFindNearestVertex(
            positions, null, 100f, 100f, new Vector2(50f, 50f), 24f,
            out _));
    }

    [TestMethod]
    public void Nearest_vertex_search_skips_behind_camera()
    {
        // VP whose w row negates forward points: w = -z, so a point at
        // z=+1 has w=-1 and must be skipped; z=-1 has w=1 and projects.
        var vp = IdentityVp();
        vp[11] = -1f;
        vp[15] = 0f;
        var positions = new[] { new Vector3(0f, 0f, 1f), new Vector3(0f, 0f, -1f) };
        Assert.IsTrue(TransformGizmoMath.TryFindNearestVertex(
            positions, vp, 100f, 100f, new Vector2(50f, 50f), 24f,
            out var index));
        Assert.AreEqual(1, index);
    }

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
        TransformGizmoMath.WritePreview(node, TransformSnapshot.FromValues(
            [0d, 0d, 0d, 0d, 0d, 0d, 1d, 1d, 1d]));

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
        TransformGizmoMath.WritePreview(node, TransformSnapshot.FromValues(
            [0d, 0d, 0d, 0d, 0d, 0d, 1d, 1d, 1d]));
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
    public void Plane_scale_keeps_the_excluded_axis_and_expands_around_the_pivot()
    {
        var node = new SceneNode(new UiId("gizmo.plane-scale"), "Node", "Entity");
        node.AttachComponent(SceneComponentTypes.Transform);
        TransformGizmoMath.WritePreview(node, TransformSnapshot.FromValues(
            [1d, 0d, 0d, 0d, 0d, 0d, 1d, 1d, 1d]));

        var scaled = TransformGizmoMath.ScalePlaneAroundPivot(
            node, Vector3.Zero, excludedAxis: 0,
            Vector3.UnitY, Vector3.UnitZ, factor: 2f);
        Assert.AreEqual(1f, scaled[6], 1e-4f,
            "the excluded X scale must stay at its neutral value");
        Assert.AreEqual(2f, scaled[7], 1e-4f);
        Assert.AreEqual(2f, scaled[8], 1e-4f);
        Assert.AreEqual(1f, scaled[0], 1e-4f, "position X is untouched");
        Assert.AreEqual(0f, scaled[1], 1e-4f);
        Assert.AreEqual(0f, scaled[2], 1e-4f);

        var offset = new SceneNode(new UiId("gizmo.plane-offset"), "Offset",
            "Entity");
        offset.AttachComponent(SceneComponentTypes.Transform);
        offset.SetProperty("position.x", 5d);
        offset.SetProperty("position.y", 2d);
        var moved = TransformGizmoMath.ScalePlaneAroundPivot(
            offset, Vector3.Zero, excludedAxis: 0,
            Vector3.UnitY, Vector3.UnitZ, factor: 2f);
        Assert.AreEqual(5f, moved[0], 1e-4f,
            "the excluded axis must not move the pivot offset");
        Assert.AreEqual(4f, moved[1], 1e-4f);
    }

    [TestMethod]
    public void Preview_roundtrips_all_nine_transform_properties()
    {
        var node = new SceneNode(new UiId("gizmo.roundtrip"), "Roundtrip", "Entity");
        node.AttachComponent(SceneComponentTypes.Transform);
        var values = new[]
        {
            1d, 2d, 3d, 10d, 20d, 30d, 1.5d, 2.5d, 3.5d,
        };
        TransformGizmoMath.WritePreview(node, TransformSnapshot.FromValues(values));
        CollectionAssert.AreEqual(values, TransformGizmoMath.ReadTransform(node).Values.ToArray());
    }

    [TestMethod]
    public void Preview_roundtrip_preserves_double_precision_on_unmodified_axes()
    {
        var node = new SceneNode(new UiId("gizmo.precision"), "Precision", "Entity");
        node.AttachComponent(SceneComponentTypes.Transform);
        const double x = 0.12345678901234567d;
        const double y = 123456.78901234567d;
        node.SetProperty("position.x", x);
        node.SetProperty("position.y", y);

        var snapshot = TransformGizmoMath.ReadTransform(node);
        Assert.IsFalse(TransformGizmoMath.WritePreview(node, snapshot));
        Assert.AreEqual(x, (double)node.GetProperty("position.x")!);
        Assert.AreEqual(y, (double)node.GetProperty("position.y")!);
    }

    [TestMethod]
    public void Preview_preserves_missing_property_mask_and_zero_move_is_noop()
    {
        var node = new SceneNode(new UiId("gizmo.missing"), "Missing", "Entity");
        node.AttachComponent(SceneComponentTypes.Transform);
        node.SetProperty("position.x", 2d);

        var snapshot = TransformGizmoMath.ReadTransform(node);
        Assert.IsFalse(snapshot.HasProperty(1));
        Assert.IsFalse(TransformGizmoMath.WritePreview(node, snapshot));
        Assert.IsFalse(node.HasProperty("position.y"));
        Assert.IsFalse(node.HasProperty("rotation.x"));

        var translated = TransformGizmoMath.TranslateWorld(node, Vector3.Zero);
        Assert.IsFalse(TransformGizmoMath.WritePreview(node, translated));
        Assert.IsFalse(node.HasProperty("position.y"));
        Assert.AreEqual(2d, node.GetProperty("position.x"));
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

    [TestMethod]
    public void Local_gizmo_axes_match_the_native_drawn_axes()
    {
        var rotation = Quaternion.CreateFromYawPitchRoll(MathF.PI / 2f, 0f, 0f);
        Assert.IsTrue(TransformGizmoMath.TryBuildAxes(
            Orthographic(800f, 600f), Vector3.Zero, rotation,
            localSpace: true, 800f, 600f, out var local));
        Assert.IsTrue(TransformGizmoMath.TryBuildAxes(
            Orthographic(800f, 600f), Vector3.Zero, Quaternion.Identity,
            localSpace: false, 800f, 600f, out var world));

        // Native fills ScreenGizmoCamera.axisX/Y/Z from the primary's world
        // basis; the managed hit test must use that same rotated basis.
        var expectedX = Vector3.Transform(Vector3.UnitX, rotation);
        var expectedZ = Vector3.Transform(Vector3.UnitZ, rotation);
        Assert.AreEqual(expectedX.X, local.WorldX.X, 1e-5f);
        Assert.AreEqual(expectedX.Z, local.WorldX.Z, 1e-5f);
        Assert.AreEqual(expectedZ.X, local.WorldZ.X, 1e-5f);
        Assert.AreEqual(expectedZ.Z, local.WorldZ.Z, 1e-5f);

        // The projected handles move with the basis; otherwise a "local" gizmo
        // would draw one axis and drag another.
        Assert.IsTrue(
            MathF.Abs(local.X.X - world.X.X) + MathF.Abs(local.X.Y - world.X.Y) > 1f);
        Assert.IsTrue(
            MathF.Abs(local.Z.X - world.Z.X) + MathF.Abs(local.Z.Y - world.Z.Y) > 1f);
    }

    [TestMethod]
    public void Scale_tool_uses_local_axes_even_in_world_space()
    {
        Assert.IsTrue(SceneViewportGizmoPolicy.UsesLocalAxes(
            SceneViewportTool.Scale, SceneViewportSpace.World));
        Assert.IsTrue(SceneViewportGizmoPolicy.UsesLocalAxes(
            SceneViewportTool.Scale, SceneViewportSpace.Local));
        Assert.IsFalse(SceneViewportGizmoPolicy.UsesLocalAxes(
            SceneViewportTool.Move, SceneViewportSpace.World));
        Assert.IsFalse(SceneViewportGizmoPolicy.UsesLocalAxes(
            SceneViewportTool.Rotate, SceneViewportSpace.World));
        Assert.IsTrue(SceneViewportGizmoPolicy.UsesLocalAxes(
            SceneViewportTool.Rotate, SceneViewportSpace.Local));

        Assert.IsTrue(SceneViewportGizmoPolicy.UsesViewAxes(
            SceneViewportTool.Move, SceneViewportSpace.View));
        Assert.IsTrue(SceneViewportGizmoPolicy.UsesViewAxes(
            SceneViewportTool.Rotate, SceneViewportSpace.View));
        Assert.IsFalse(SceneViewportGizmoPolicy.UsesViewAxes(
            SceneViewportTool.Scale, SceneViewportSpace.View),
            "scale stays local even in View orientation");
        Assert.IsFalse(SceneViewportGizmoPolicy.UsesViewAxes(
            SceneViewportTool.Move, SceneViewportSpace.Local));
    }

    [TestMethod]
    public void View_gizmo_axes_follow_the_camera_basis()
    {
        // Camera at +X looking at the origin with +Y up: screen right is -Z,
        // screen up is +Y, and the view direction is -X.
        var view = Matrix4x4.CreateLookAt(
            new Vector3(10f, 0f, 0f), Vector3.Zero, Vector3.UnitY);
        var projection = Matrix4x4.CreateOrthographic(20f, 20f, 0.1f, 100f);
        var viewProjection = RowMajor(view * projection);

        Assert.IsTrue(TransformGizmoMath.TryBuildAxes(
            viewProjection, Vector3.Zero, Quaternion.Identity,
            localSpace: false, viewSpace: true, 800f, 600f, out var axes));

        Assert.AreEqual(0f, axes.WorldX.X, 1e-4f);
        Assert.AreEqual(0f, axes.WorldX.Y, 1e-4f);
        Assert.AreEqual(-1f, axes.WorldX.Z, 1e-4f);
        Assert.AreEqual(1f, axes.WorldY.Y, 1e-4f);
        Assert.AreEqual(-1f, axes.WorldZ.X, 1e-4f);

        // The same pose in World orientation keeps the world basis, so the
        // assertion above cannot pass by silently falling back to world.
        Assert.IsTrue(TransformGizmoMath.TryBuildAxes(
            viewProjection, Vector3.Zero, Quaternion.Identity,
            localSpace: false, 800f, 600f, out var world));
        Assert.AreEqual(1f, world.WorldX.X, 1e-4f);
        Assert.AreEqual(0f, world.WorldX.Z, 1e-4f);
    }

    [TestMethod]
    public void Local_view_isolates_selection_and_descendants()
    {
        var root = new SceneNode(new UiId("local.root"), "Root", "Scene");
        var parent = new SceneNode(new UiId("local.parent"), "Parent", "Entity");
        root.AddChild(parent);
        var child = new SceneNode(new UiId("local.child"), "Child", "Entity");
        parent.AddChild(child);
        var other = new SceneNode(new UiId("local.other"), "Other", "Entity");
        root.AddChild(other);

        var visible = SceneViewportGizmoPolicy.LocalViewVisibleSet([parent]);
        CollectionAssert.AreEquivalent(
            new[] { parent.Id, child.Id }, visible.ToArray());
        Assert.IsFalse(visible.Contains(other.Id),
            "a sibling outside the selected subtree must stay hidden");
    }

    [TestMethod]
    public void Vertex_and_edge_snap_project_the_pivot()
    {
        var pivot = new Vector3(1f, 1f, 1f);
        var vertex = new Vector3(4f, 5f, 6f);
        var vertexDelta = TransformGizmoMath.SnapWorldDeltaToPoint(
            pivot, vertex);
        Assert.AreEqual(new Vector3(3f, 4f, 5f), vertexDelta);

        var edgeDelta = TransformGizmoMath.SnapWorldDeltaToEdge(
            pivot, new Vector3(4f, 3f, 0f),
            Vector3.Zero, new Vector3(10f, 0f, 0f));
        Assert.AreEqual(new Vector3(3f, -1f, -1f), edgeDelta,
            "the target projects to (4,0,0), so the delta is target - pivot");
    }

    [TestMethod]
    public void Pick_point_snap_resolves_each_mode_from_native_targets()
    {
        var hit = new Vector3(3.2f, 4.1f, 0f);
        var vertex = hit + new Vector3(0f, 0f, 0.1f);
        var face = hit + new Vector3(0.1f, -0.1f, 0f);
        var edgeA = Vector3.Zero;
        var edgeB = new Vector3(10f, 0f, 0f);

        Assert.AreEqual(hit, TransformGizmoMath.SnapPickPoint(
            hit, vertex, face, edgeA, edgeB,
            SceneViewportSnapMode.Surface, 0.5f),
            "surface snap keeps the existing hit point");
        Assert.AreEqual(vertex, TransformGizmoMath.SnapPickPoint(
            hit, vertex, face, edgeA, edgeB,
            SceneViewportSnapMode.Vertex, 0.5f));
        Assert.AreEqual(face, TransformGizmoMath.SnapPickPoint(
            hit, vertex, face, edgeA, edgeB,
            SceneViewportSnapMode.Face, 0.5f),
            "face snap lands on the native face center");
        var edgePoint = TransformGizmoMath.SnapPickPoint(
            hit, vertex, face, edgeA, edgeB,
            SceneViewportSnapMode.Edge, 0.5f);
        Assert.AreEqual(hit.X, edgePoint.X, 1e-5f);
        Assert.AreEqual(0f, edgePoint.Y, 1e-5f);
        Assert.AreEqual(0f, edgePoint.Z, 1e-5f);

        var absolute = TransformGizmoMath.SnapPickPoint(
            hit, vertex, face, edgeA, edgeB,
            SceneViewportSnapMode.Absolute, 0.5f);
        Assert.AreEqual(3f, absolute.X, 1e-5f);
        Assert.AreEqual(4f, absolute.Y, 1e-5f);
        Assert.AreEqual(0f, absolute.Z, 1e-5f);
        Assert.AreEqual(hit, TransformGizmoMath.SnapPickPoint(
            hit, vertex, face, edgeA, edgeB,
            SceneViewportSnapMode.Incremental, 0.5f),
            "incremental snap is delta-based, not a point snap");
    }

    [TestMethod]
    public void Surface_snap_projects_the_pivot_onto_the_picked_plane()
    {
        var pivot = new Vector3(0f, 1f, 0f);
        var delta = new Vector3(2f, 0f, 3f);
        var planePoint = new Vector3(0f, 0f, 0f);
        var planeNormal = Vector3.UnitY;

        var snapped = TransformGizmoMath.SnapWorldDeltaToPlane(
            pivot, delta, planePoint, planeNormal);
        Assert.AreEqual(0f, pivot.Y + snapped.Y, 1e-4f,
            "the moved pivot must land on the picked plane");
        Assert.AreEqual(2f, snapped.X, 1e-4f);
        Assert.AreEqual(3f, snapped.Z, 1e-4f);
    }

    [TestMethod]
    public void Normal_orientation_uses_the_surface_normal_as_z()
    {
        var basis = TransformGizmoMath.NormalBasis(Vector3.UnitZ);
        Assert.AreEqual(1f, basis.Z.Z, 1e-4f);
        Assert.AreEqual(0f, Vector3.Dot(basis.X, basis.Z), 1e-4f);
        Assert.AreEqual(1f, basis.X.Length(), 1e-4f);
        Assert.AreEqual(1f, basis.Y.Length(), 1e-4f);

        var slanted = TransformGizmoMath.NormalBasis(
            Vector3.Normalize(new Vector3(1f, 1f, 0f)));
        Assert.AreEqual(0.7071f, slanted.Z.X, 1e-3f);
        Assert.AreEqual(0.7071f, slanted.Z.Y, 1e-3f);
    }

    [TestMethod]
    public void Selection_cycle_advances_and_wraps()
    {
        var first = new UiId("cycle.a");
        var second = new UiId("cycle.b");
        var third = new UiId("cycle.c");
        var candidates = new[] { first, second, third };

        Assert.AreEqual(first, SelectionCyclePolicy.Next(candidates, null));
        Assert.AreEqual(second, SelectionCyclePolicy.Next(candidates, first));
        Assert.AreEqual(third, SelectionCyclePolicy.Next(candidates, second));
        Assert.AreEqual(first, SelectionCyclePolicy.Next(candidates, third));
        Assert.AreEqual(first, SelectionCyclePolicy.Next(
            candidates, new UiId("cycle.other")));
        Assert.IsNull(SelectionCyclePolicy.Next([], first));
    }

    [TestMethod]
    public void Gimbal_orientation_separates_the_euler_rings()
    {
        var node = TransformNode("gizmo.gimbal", 0d);
        node.SetProperty("rotation.y", 90d);

        var basis = TransformGizmoMath.GimbalBasis(node);
        Assert.AreEqual(-1f, basis.X.Z, 1e-4f,
            "the outer Y rotation swings the X ring onto -Z");
        Assert.AreEqual(1f, basis.Y.Y, 1e-4f,
            "the Y ring is unaffected by its own rotation");
        Assert.AreEqual(1f, basis.Z.Z, 1e-4f,
            "the outer Z ring stays on the world Z axis");

        Assert.IsTrue(SceneViewportGizmoPolicy.UsesGimbalAxes(
            SceneViewportTool.Move, SceneViewportSpace.Gimbal));
        Assert.IsFalse(SceneViewportGizmoPolicy.UsesGimbalAxes(
            SceneViewportTool.Scale, SceneViewportSpace.Gimbal),
            "scale stays on the local axes");
    }

    [TestMethod]
    public void Camera_view_maps_forward_to_editor_yaw_and_pitch()
    {
        Assert.IsTrue(TransformGizmoMath.TryCameraView(
            new Vector3(1f, 2f, 3f), Quaternion.Identity, 10f, 75f,
            out var focus, out var yaw, out var pitch, out var fov));

        Assert.AreEqual(new Vector3(1f, 2f, 13f), focus,
            "focus sits one camera-distance along local +Z");
        Assert.AreEqual(90f, yaw, 1e-4f,
            "local +Z maps to the editor camera yaw of 90 degrees");
        Assert.AreEqual(0f, pitch, 1e-4f);
        Assert.AreEqual(75f, fov, 1e-4f);
    }

    [TestMethod]
    public void Camera_view_clamps_the_field_of_view_to_the_editor_range()
    {
        Assert.IsTrue(TransformGizmoMath.TryCameraView(
            Vector3.Zero, Quaternion.Identity, 5f, 500f,
            out _, out _, out _, out var fov));
        Assert.AreEqual(120f, fov, 1e-4f);
    }

    [TestMethod]
    public void Cursor_pivot_uses_the_explicit_cursor_position()
    {
        var median = new Vector3(1f, 0f, 0f);
        var primary = new Vector3(2f, 0f, 0f);
        var cursor = new Vector3(3f, 4f, 5f);

        Assert.AreEqual(cursor, SceneViewportGizmoPolicy.ResolvePivot(
            SceneViewportPivotMode.Cursor, median, primary, cursor));
        Assert.AreEqual(primary, SceneViewportGizmoPolicy.ResolvePivot(
            SceneViewportPivotMode.Active, median, primary, cursor));
        Assert.AreEqual(primary, SceneViewportGizmoPolicy.ResolvePivot(
            SceneViewportPivotMode.Individual, median, primary, cursor));
        Assert.AreEqual(median, SceneViewportGizmoPolicy.ResolvePivot(
            SceneViewportPivotMode.Median, median, primary, cursor));
    }

    [TestMethod]
    public void Bounds_pivot_uses_the_supplied_aabb_center()
    {
        var median = new Vector3(1f, 0f, 0f);
        var primary = new Vector3(2f, 0f, 0f);
        var cursor = new Vector3(3f, 4f, 5f);
        var bounds = new Vector3(-0.25f, 1f, 0f);

        Assert.AreEqual(bounds, SceneViewportGizmoPolicy.ResolvePivot(
            SceneViewportPivotMode.Bounds, median, primary, cursor, bounds));
        Assert.AreEqual(primary, SceneViewportGizmoPolicy.ResolvePivot(
            SceneViewportPivotMode.Bounds, median, primary, cursor),
            "callers without bounds data keep the primary fallback");
    }

    [TestMethod]
    public void Individual_pivot_rotates_each_object_around_its_own_origin()
    {
        var first = TransformNode("gizmo.pivot.rotate.a", 1d);
        var second = TransformNode("gizmo.pivot.rotate.b", 5d);
        var firstStart = TransformGizmoMath.WorldTransform(first);
        var secondStart = TransformGizmoMath.WorldTransform(second);

        TransformGizmoMath.WritePreview(first,
            TransformGizmoMath.RotateAroundPivot(
                first, firstStart.Position, Vector3.UnitY, 90f));
        TransformGizmoMath.WritePreview(second,
            TransformGizmoMath.RotateAroundPivot(
                second, secondStart.Position, Vector3.UnitY, 90f));

        Assert.AreEqual(firstStart.Position.X,
            TransformGizmoMath.WorldTransform(first).Position.X, 1e-4f,
            "individual rotation keeps the object's own origin fixed");
        Assert.AreEqual(secondStart.Position.X,
            TransformGizmoMath.WorldTransform(second).Position.X, 1e-4f);
        Assert.AreEqual(90d,
            Convert.ToDouble(first.GetProperty("rotation.y")), 1e-4);
        Assert.AreEqual(90d,
            Convert.ToDouble(second.GetProperty("rotation.y")), 1e-4);
    }

    [TestMethod]
    public void Individual_pivot_scale_keeps_each_origin_fixed()
    {
        var first = TransformNode("gizmo.pivot.scale.a", 1d);
        var second = TransformNode("gizmo.pivot.scale.b", 5d);
        var firstStart = TransformGizmoMath.WorldTransform(first);
        var secondStart = TransformGizmoMath.WorldTransform(second);

        TransformGizmoMath.WritePreview(first,
            TransformGizmoMath.ScaleAroundPivot(
                first, firstStart.Position, 0, Vector3.UnitX, 2f,
                uniform: false));
        TransformGizmoMath.WritePreview(second,
            TransformGizmoMath.ScaleAroundPivot(
                second, secondStart.Position, 0, Vector3.UnitX, 2f,
                uniform: false));

        Assert.AreEqual(firstStart.Position.X,
            TransformGizmoMath.WorldTransform(first).Position.X, 1e-4f,
            "individual scale keeps the object's own origin fixed");
        Assert.AreEqual(secondStart.Position.X,
            TransformGizmoMath.WorldTransform(second).Position.X, 1e-4f);
        Assert.AreEqual(2d,
            Convert.ToDouble(first.GetProperty("scale.x")), 1e-4);
        Assert.AreEqual(2d,
            Convert.ToDouble(second.GetProperty("scale.x")), 1e-4);
    }

    [TestMethod]
    public void Incremental_snap_rounds_the_delta_not_the_absolute_position()
    {
        var pivot = new Vector3(0.3f, 0f, 0f);
        var delta = new Vector3(0.4f, 0f, 0f);

        var incremental = TransformGizmoMath.SnapWorldDeltaIncremental(
            delta, 0.5f);
        Assert.AreEqual(0.5f, incremental.X, 1e-4f);

        // Absolute snaps the target (0.7) to the 0.5 grid, so the applied
        // delta becomes 0.2; the two modes must not collapse into one.
        var absolute = TransformGizmoMath.SnapWorldDelta(pivot, delta, 0.5f);
        Assert.AreEqual(0.2f, absolute.X, 1e-4f);
    }

    [TestMethod]
    public void Axis_snap_honors_absolute_and_incremental_modes()
    {
        var pivot = new Vector3(0.3f, 0f, 0f);

        var incremental = TransformGizmoMath.SnapAxisUnits(
            pivot, Vector3.UnitX, 0.4f, 0.5f, absolute: false);
        Assert.AreEqual(0.5f, incremental, 1e-4f);

        var absolute = TransformGizmoMath.SnapAxisUnits(
            pivot, Vector3.UnitX, 0.4f, 0.5f, absolute: true);
        Assert.AreEqual(0.2f, absolute, 1e-4f);
    }

    [TestMethod]
    public void Rotate_ring_and_scale_box_are_drag_targets_in_their_tools()
    {
        var axes = new GizmoAxes(
            new Vector2(0f, 0f),
            new Vector2(100f, 0f),
            new Vector2(0f, 100f),
            new Vector2(-100f, 100f),
            Vector3.UnitX,
            Vector3.UnitY,
            Vector3.UnitZ,
            XVisible: true,
            YVisible: true,
            ZVisible: true);

        // 0.72 * 100 = 72 px ring radius. A probe at 45 degrees sits on the
        // Z ring (radial is perpendicular to Z's projected direction).
        Assert.IsTrue(TransformGizmoMath.TryHit(
            axes, new Vector2(50.9f, 50.9f), 1f, out var ring, tool: 2));
        Assert.IsTrue(ring.IsRing);
        Assert.AreEqual(2, ring.Axis);
        Assert.AreEqual(0f, ring.ScreenDirection.X + ring.ScreenDirection.Y, 1e-4f,
            "the ring tangent is perpendicular to the radial");

        // Ring band tolerance is the same 12 px as the axis line.
        Assert.IsFalse(TransformGizmoMath.TryHit(
            axes, new Vector2(36f, 36f), 1f, out _, tool: 2),
            "outside the ring band the rotate gizmo must not start a drag");

        // Scale keeps the same 12 px tip tolerance; the box is visual only.
        Assert.IsTrue(TransformGizmoMath.TryHit(
            axes, new Vector2(5f, 101f), 1f, out var box, tool: 3));
        Assert.AreEqual(1, box.Axis);
        Assert.IsFalse(box.IsRing);
    }

    [TestMethod]
    public void Plane_handles_are_hit_before_the_axes_and_report_their_axis_pair()
    {
        var axes = new GizmoAxes(
            new Vector2(0f, 0f),
            new Vector2(100f, 0f),
            new Vector2(0f, 100f),
            new Vector2(-100f, 100f),
            Vector3.UnitX,
            Vector3.UnitY,
            Vector3.UnitZ,
            XVisible: true,
            YVisible: true,
            ZVisible: true);

        Assert.IsTrue(TransformGizmoMath.TryHit(
            axes, new Vector2(30f, 30f), 1f, out var xy));
        Assert.AreEqual(0, xy.Plane);
        Assert.AreEqual(-1, xy.Axis);

        Assert.IsTrue(TransformGizmoMath.TryHit(
            axes, new Vector2(12f, 20f), 1f, out var xzProbe));
        Assert.AreEqual(1, xzProbe.Plane);

        // The axis is still reachable outside the plane triangle.
        Assert.IsTrue(TransformGizmoMath.TryHit(
            axes, new Vector2(70f, 0f), 1f, out var axis));
        Assert.AreEqual(0, axis.Axis);
        Assert.AreEqual(-1, axis.Plane);
    }

    private static SceneNode TransformNode(string id, double x)
    {
        var node = new SceneNode(new UiId(id), id, "Entity");
        node.AttachComponent(SceneComponentTypes.Transform);
        node.SetProperty("position.x", x);
        node.SetProperty("position.y", 0d);
        node.SetProperty("position.z", 0d);
        node.SetProperty("rotation.x", 0d);
        node.SetProperty("rotation.y", 0d);
        node.SetProperty("rotation.z", 0d);
        node.SetProperty("scale.x", 1d);
        node.SetProperty("scale.y", 1d);
        node.SetProperty("scale.z", 1d);
        return node;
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

    // TryProject consumes a column-major view-projection. A row-major copy of
    // the System.Numerics row-vector matrix is exactly that layout.
    private static float[] RowMajor(Matrix4x4 matrix) =>
    [
        matrix.M11, matrix.M12, matrix.M13, matrix.M14,
        matrix.M21, matrix.M22, matrix.M23, matrix.M24,
        matrix.M31, matrix.M32, matrix.M33, matrix.M34,
        matrix.M41, matrix.M42, matrix.M43, matrix.M44,
    ];
}
