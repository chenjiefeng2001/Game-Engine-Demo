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
    /// Tools whose drag proportional editing can weight. Select never drives a
    /// transform, so it never acquires falloff neighbors.
    /// </summary>
    public static bool AppliesTo(SceneViewportTool tool)
        => tool is SceneViewportTool.Move
            or SceneViewportTool.Rotate
            or SceneViewportTool.Scale;

    /// <summary>
    /// The fraction of a rotation a neighbor receives. The weight is clamped
    /// to [0, 1]; a non-finite input contributes nothing instead of poisoning
    /// the preview snapshot with NaN.
    /// </summary>
    public static float WeightedDegrees(float degrees, float weight)
    {
        if (!float.IsFinite(degrees))
            return 0f;
        return degrees * ClampWeight(weight);
    }

    /// <summary>
    /// The scale factor a neighbor receives: the identity blended toward the
    /// drag factor by the weight, i.e. <c>1 + (factor - 1) * weight</c>. A
    /// zero-weight neighbor keeps factor 1 (no scale), a full-weight neighbor
    /// scale is indistinguishable from the selection's own factor.
    /// </summary>
    public static float WeightedScaleFactor(float factor, float weight)
    {
        if (!float.IsFinite(factor))
            return 1f;
        var clamped = Math.Max(TransformGizmoMath.MinimumScaleFactor, factor);
        return 1f + (clamped - 1f) * ClampWeight(weight);
    }

    /// <summary>
    /// Multiplicative wheel adjustment used while a transform drag is running:
    /// each notch scales the radius by 1.1 (fractional deltas scale
    /// proportionally). The result is clamped to the same bounds the radius
    /// setter enforces, so the wheel cannot escape the authored range.
    /// </summary>
    public static float AdjustRadius(float radius, float wheelDelta)
    {
        var clamped = float.IsFinite(radius)
            ? Math.Clamp(radius, MinimumRadius, MaximumRadius)
            : radius > 0f ? MaximumRadius : MinimumRadius;
        if (!float.IsFinite(wheelDelta) || wheelDelta == 0f)
            return clamped;

        var adjusted = clamped * MathF.Pow(1.1f, wheelDelta);
        return float.IsFinite(adjusted)
            ? Math.Clamp(adjusted, MinimumRadius, MaximumRadius)
            : wheelDelta > 0f ? MaximumRadius : MinimumRadius;
    }

    private static float ClampWeight(float weight)
        => float.IsFinite(weight) ? Math.Clamp(weight, 0f, 1f) : 0f;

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
