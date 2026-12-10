using System.Numerics;
using Nova.Editor.Services.Model;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// A neighbor dragged by proportional editing. The node is outside the current
/// selection; <see cref="Weight"/> scales the transform delta it receives.
/// </summary>
public readonly record struct ProportionalTarget(SceneNode Node, float Weight);

/// <summary>
/// Falloff and neighbor selection for object-mode proportional editing. Kept
/// free of Avalonia so the curve and the inclusion rules can be regression
/// tested without a window or a native backend.
/// </summary>
public static class ProportionalEditingPolicy
{
    public const float MinimumRadius = 0.01f;

    public const float MaximumRadius = 1000f;

    /// <summary>
    /// Weight of a neighbor at <paramref name="distance"/> from the pivot.
    /// Distances at or beyond the radius contribute nothing; a non-finite or
    /// non-positive radius is rejected instead of being guessed at.
    /// </summary>
    public static float Weight(float distance, float radius,
        SceneViewportFalloff falloff)
    {
        if (!float.IsFinite(distance) || distance < 0f)
            return 0f;
        if (!float.IsFinite(radius) || radius <= 0f)
            return 0f;

        var t = distance / radius;
        if (t >= 1f)
            return 0f;

        return falloff switch
        {
            SceneViewportFalloff.Constant => 1f,
            SceneViewportFalloff.Linear => 1f - t,
            SceneViewportFalloff.Sharp => (1f - t) * (1f - t),
            SceneViewportFalloff.Sphere => MathF.Sqrt(1f - t * t),
            SceneViewportFalloff.Root => MathF.Sqrt(1f - t),
            SceneViewportFalloff.Smooth =>
                1f - (3f * t * t - 2f * t * t * t),
            _ => 0f,
        };
    }

    /// <summary>
    /// Collects every unrelated, effectively visible node whose world origin
    /// falls inside the falloff radius. Selected nodes, their descendants and
    /// their ancestors are excluded: those already move through their parent or
    /// are the drag itself, so adding them again would double-transform them.
    /// </summary>
    public static IReadOnlyList<ProportionalTarget> CollectNeighbors(
        SceneNode root, IReadOnlyList<SceneNode> selected, Vector3 pivot,
        float radius, SceneViewportFalloff falloff)
    {
        ArgumentNullException.ThrowIfNull(root);
        ArgumentNullException.ThrowIfNull(selected);

        var excluded = new HashSet<SceneNode>(ReferenceEqualityComparer.Instance);
        foreach (var node in selected)
        {
            excluded.Add(node);
            foreach (var descendant in node.Descendants())
                excluded.Add(descendant);
            for (var ancestor = node.Parent;
                 ancestor is not null;
                 ancestor = ancestor.Parent)
            {
                excluded.Add(ancestor);
            }
        }

        var targets = new List<ProportionalTarget>();
        foreach (var node in root.Descendants())
        {
            if (excluded.Contains(node) || !IsEffectivelyActive(node))
                continue;

            var distance = Vector3.Distance(
                pivot, TransformGizmoMath.WorldTransform(node).Position);
            var weight = Weight(distance, radius, falloff);
            if (weight > 0f)
                targets.Add(new ProportionalTarget(node, weight));
        }

        return targets;
    }

    private static bool IsEffectivelyActive(SceneNode node)
    {
        for (var current = node; current is not null; current = current.Parent)
        {
            if (!current.ActiveSelf)
                return false;
        }

        return true;
    }
}
