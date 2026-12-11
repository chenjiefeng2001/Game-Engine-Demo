using System.Globalization;
using System.Numerics;
using Nova.Editor.Services.Model;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Conservative world-space AABB for the editor selection.
///
/// The managed document owns transforms and component metadata, not mesh vertex
/// data, so the extents come from component metadata: collider half sizes when
/// present, otherwise the unit footprint of sprite/mesh renderers and small
/// icons for cameras/lights. That is exact for unit quads/cubes and
/// conservative for other assets, which is what frame-selected fitting and the
/// bounding-box-center pivot need.
/// </summary>
public static class SelectionBounds
{
    public static bool TryCompute(IEnumerable<SceneNode> nodes,
        out Vector3 min, out Vector3 max,
        IMeshBoundsProvider? meshBounds = null)
    {
        min = new Vector3(float.MaxValue);
        max = new Vector3(float.MinValue);
        var any = false;
        foreach (var node in nodes)
        {
            if (!TryComputeNode(node, out var nodeMin, out var nodeMax,
                    meshBounds))
                continue;
            min = Vector3.Min(min, nodeMin);
            max = Vector3.Max(max, nodeMax);
            any = true;
        }

        if (!any || min.X > max.X)
        {
            min = Vector3.Zero;
            max = Vector3.Zero;
            return false;
        }
        return true;
    }

    public static bool TryComputeNode(SceneNode node, out Vector3 min,
        out Vector3 max, IMeshBoundsProvider? meshBounds = null)
    {
        if (meshBounds is not null &&
            meshBounds.TryGetNodeBounds(node, out var localMin, out var localMax))
        {
            return TryTransformBounds(node, localMin, localMax, out min, out max);
        }

        var world = TransformGizmoMath.WorldTransform(node);
        var half = LocalHalfExtents(node);
        var scaled = new Vector3(
            MathF.Abs(half.X * world.Scale.X),
            MathF.Abs(half.Y * world.Scale.Y),
            MathF.Abs(half.Z * world.Scale.Z));
        // Sum the absolute contribution of each local axis. Transforming the
        // extent vector as a whole and taking Abs() under-estimates rotated
        // boxes (a cube rotated 45 degrees even collapses to zero on one axis),
        // which would make min/max alignment snap to the wrong edge.
        var rotated =
            Vector3.Abs(Vector3.Transform(Vector3.UnitX, world.Rotation))
                * scaled.X +
            Vector3.Abs(Vector3.Transform(Vector3.UnitY, world.Rotation))
                * scaled.Y +
            Vector3.Abs(Vector3.Transform(Vector3.UnitZ, world.Rotation))
                * scaled.Z;
        min = world.Position - rotated;
        max = world.Position + rotated;
        return
            float.IsFinite(min.X) && float.IsFinite(min.Y) && float.IsFinite(min.Z) &&
            float.IsFinite(max.X) && float.IsFinite(max.Y) && float.IsFinite(max.Z);
    }

    /// <summary>
    /// Transforms the mesh-local AABB corners through the node's world matrix
    /// and takes the enclosing world AABB. Corner transformation (rather than a
    /// half-extent rotation) preserves asymmetric meshes whose pivot is not at
    /// the geometric center.
    /// </summary>
    private static bool TryTransformBounds(SceneNode node, Vector3 localMin,
        Vector3 localMax, out Vector3 min, out Vector3 max)
    {
        var world = TransformGizmoMath.WorldTransform(node);
        min = new Vector3(float.MaxValue);
        max = new Vector3(float.MinValue);
        var any = false;
        for (var index = 0; index < 8; index++)
        {
            var local = new Vector3(
                (index & 1) == 0 ? localMin.X : localMax.X,
                (index & 2) == 0 ? localMin.Y : localMax.Y,
                (index & 4) == 0 ? localMin.Z : localMax.Z);
            var scaled = new Vector3(
                local.X * world.Scale.X,
                local.Y * world.Scale.Y,
                local.Z * world.Scale.Z);
            var point = Vector3.Transform(scaled, world.Rotation) + world.Position;
            if (!float.IsFinite(point.X) || !float.IsFinite(point.Y) ||
                !float.IsFinite(point.Z))
            {
                continue;
            }

            min = Vector3.Min(min, point);
            max = Vector3.Max(max, point);
            any = true;
        }

        return any;
    }

    public static Vector3 Center(Vector3 min, Vector3 max) => (min + max) * 0.5f;

    /// <summary>Radius of the world AABB diagonal; never zero for fitting.</summary>
    public static float Radius(Vector3 min, Vector3 max)
        => MathF.Max(0.5f, (max - min).Length() * 0.5f);

    /// <summary>Eight world-space corners, ordered min/min/min first.</summary>
    public static IEnumerable<Vector3> Corners(Vector3 min, Vector3 max)
    {
        for (var index = 0; index < 8; index++)
        {
            yield return new Vector3(
                (index & 1) == 0 ? min.X : max.X,
                (index & 2) == 0 ? min.Y : max.Y,
                (index & 4) == 0 ? min.Z : max.Z);
        }
    }

    private static Vector3 LocalHalfExtents(SceneNode node)
    {
        if (node.HasComponent(SceneComponentTypes.Collider))
        {
            var shape = Text(node, "collider.shape", "Box");
            if (string.Equals(shape, "Circle", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(shape, "Sphere3D", StringComparison.OrdinalIgnoreCase))
            {
                var radius = (float)Number(node, "collider.radius", 0.5d);
                return new Vector3(radius, radius, radius);
            }

            if (string.Equals(shape, "Capsule3D",
                    StringComparison.OrdinalIgnoreCase))
            {
                var radius = (float)Number(node, "collider.radius", 0.25d);
                var halfHeight = (float)Number(node, "collider.capsuleHeight", 1.0d) * 0.5f;
                return new Vector3(radius, Math.Max(radius, halfHeight), radius);
            }

            var halfX = (float)Number(node, "collider.halfX", 0.5d);
            var halfY = (float)Number(node, "collider.halfY", 0.5d);
            if (string.Equals(shape, "Box3D", StringComparison.OrdinalIgnoreCase))
            {
                var halfZ = (float)Number(node, "collider.halfZ", 0.5d);
                return new Vector3(halfX, halfY, halfZ);
            }
            return new Vector3(halfX, halfY, halfY);
        }

        if (node.HasComponent(SceneComponentTypes.Sprite))
            return new Vector3(0.5f, 0.5f, 0f);
        if (node.HasComponent(SceneComponentTypes.Mesh) ||
            node.HasComponent(SceneComponentTypes.MeshRenderer))
            return new Vector3(0.5f, 0.5f, 0.5f);
        if (node.HasComponent(SceneComponentTypes.Camera))
            return new Vector3(0.25f, 0.2f, 0.3f);
        if (node.HasComponent(SceneComponentTypes.Light))
            return new Vector3(0.25f, 0.25f, 0.25f);
        return new Vector3(0.5f, 0.5f, 0.5f);
    }

    private static double Number(SceneNode node, string key, double fallback)
    {
        var value = node.GetProperty(key);
        return value switch
        {
            null => fallback,
            double d => double.IsFinite(d) ? d : fallback,
            float f => float.IsFinite(f) ? f : fallback,
            int i => i,
            long l => l,
            string s when double.TryParse(s, NumberStyles.Float,
                CultureInfo.InvariantCulture, out var parsed) &&
                double.IsFinite(parsed) => parsed,
            _ => fallback,
        };
    }

    private static string Text(SceneNode node, string key, string fallback)
        => node.GetProperty(key) is string value && !string.IsNullOrWhiteSpace(value)
            ? value
            : fallback;
}
