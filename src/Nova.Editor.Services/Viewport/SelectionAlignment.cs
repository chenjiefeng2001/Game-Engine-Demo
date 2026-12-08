using System.Numerics;
using Nova.Editor.Services.Model;

namespace Nova.Editor.Services.Viewport;

public enum SelectionAlignAxis
{
    X = 0,
    Y = 1,
    Z = 2,
}

public enum SelectionAlignMode
{
    Min,
    Center,
    Max,
}

public enum SelectionDistributeMode
{
    /// <summary>Equal distance between object centres (Blender "Even Space").</summary>
    Centers,
    /// <summary>Equal empty gaps between object bounds (Blender "Even Gaps").</summary>
    Gaps,
}

public readonly record struct SelectionAlignTarget(
    SceneNode Node, TransformSnapshot Transform);

/// <summary>
/// World-space alignment over a multi-selection. Each node is translated so
/// its world AABB edge (Min/Max) or centre (Center) lands on the selection's
/// corresponding coordinate along one axis. This matches the bounds-based
/// Align tools in Blender/Unity; when mesh bounds are unavailable the node's
/// pivot stands in for its box, which is the documented conservative fallback.
///
/// Callers must pass subtree roots only: an ancestor and its descendant cannot
/// both be aligned independently because moving the parent changes the child's
/// world frame after the plan was computed.
/// </summary>
public static class SelectionAlignment
{
    public static IReadOnlyList<SelectionAlignTarget> Plan(
        IEnumerable<SceneNode> nodes,
        SelectionAlignAxis axis,
        SelectionAlignMode mode,
        IMeshBoundsProvider? meshBounds = null)
    {
        ArgumentNullException.ThrowIfNull(nodes);
        var list = nodes.ToArray();
        if (list.Length == 0)
            return Array.Empty<SelectionAlignTarget>();

        var axisIndex = (int)axis;
        var boxes = SelectionAlignmentBounds.Compute(list, meshBounds);

        var target = mode switch
        {
            SelectionAlignMode.Min => boxes.SelectionMin(axisIndex),
            SelectionAlignMode.Max => boxes.SelectionMax(axisIndex),
            _ => (boxes.SelectionMin(axisIndex) + boxes.SelectionMax(axisIndex))
                * 0.5f,
        };

        var result = new SelectionAlignTarget[list.Length];
        for (var index = 0; index < list.Length; index++)
        {
            var edge = mode switch
            {
                SelectionAlignMode.Min => boxes.Min(index, axisIndex),
                SelectionAlignMode.Max => boxes.Max(index, axisIndex),
                _ => (boxes.Min(index, axisIndex) + boxes.Max(index, axisIndex))
                    * 0.5f,
            };
            var deltaValue = target - edge;
            var delta = axisIndex switch
            {
                0 => new Vector3(deltaValue, 0f, 0f),
                1 => new Vector3(0f, deltaValue, 0f),
                _ => new Vector3(0f, 0f, deltaValue),
            };
            result[index] = new SelectionAlignTarget(
                list[index], TransformGizmoMath.TranslateWorld(list[index], delta));
        }

        return result;
    }
}

/// <summary>
/// World-space distribution over three or more subtree roots. The first and
/// last object on the axis stay fixed; intermediate objects move so centres
/// are evenly spaced (<see cref="SelectionDistributeMode.Centers"/>) or the
/// empty gaps between their bounds are equal
/// (<see cref="SelectionDistributeMode.Gaps"/>).
/// </summary>
public static class SelectionDistribution
{
    public static IReadOnlyList<SelectionAlignTarget> Plan(
        IEnumerable<SceneNode> nodes,
        SelectionAlignAxis axis,
        SelectionDistributeMode mode,
        IMeshBoundsProvider? meshBounds = null)
    {
        ArgumentNullException.ThrowIfNull(nodes);
        var list = nodes.ToArray();
        if (list.Length < 3)
            return Array.Empty<SelectionAlignTarget>();

        var axisIndex = (int)axis;
        var boxes = SelectionAlignmentBounds.Compute(list, meshBounds);
        var entries = new DistributionEntry[list.Length];
        for (var index = 0; index < list.Length; index++)
        {
            entries[index] = new DistributionEntry(
                list[index],
                boxes.Min(index, axisIndex),
                boxes.Max(index, axisIndex),
                index);
        }
        // Sort by centre then original order so the plan is deterministic even
        // when several objects share the same coordinate.
        Array.Sort(entries, (left, right) =>
        {
            var compared = left.Center.CompareTo(right.Center);
            return compared != 0 ? compared : left.Order.CompareTo(right.Order);
        });

        var targets = new float[entries.Length];
        var first = entries[0];
        var last = entries[^1];
        if (mode == SelectionDistributeMode.Centers)
        {
            for (var index = 1; index < entries.Length - 1; index++)
            {
                var t = (float)index / (entries.Length - 1);
                targets[index] = first.Center + (last.Center - first.Center) * t;
            }
        }
        else
        {
            var occupied = 0f;
            for (var index = 1; index < entries.Length - 1; index++)
                occupied += entries[index].Width;
            var gaps = entries.Length - 1;
            var gap = (last.Min - first.Max - occupied) / gaps;
            var cursor = first.Max;
            for (var index = 1; index < entries.Length - 1; index++)
            {
                cursor += gap;
                targets[index] = cursor + entries[index].Width * 0.5f;
                cursor += entries[index].Width;
            }
        }

        var result = new SelectionAlignTarget[entries.Length];
        for (var index = 0; index < entries.Length; index++)
        {
            var entry = entries[index];
            var deltaValue = index == 0 || index == entries.Length - 1
                ? 0f
                : targets[index] - entry.Center;
            var delta = axisIndex switch
            {
                0 => new Vector3(deltaValue, 0f, 0f),
                1 => new Vector3(0f, deltaValue, 0f),
                _ => new Vector3(0f, 0f, deltaValue),
            };
            result[index] = new SelectionAlignTarget(
                entry.Node, TransformGizmoMath.TranslateWorld(entry.Node, delta));
        }

        return result;
    }

    private readonly record struct DistributionEntry(
        SceneNode Node, float Min, float Max, int Order)
    {
        public float Center => (Min + Max) * 0.5f;
        public float Width => Max - Min;
    }
}

/// <summary>
/// Shared world-AABB pass for align/distribute. Bounds come from the optional
/// mesh provider (real vertex extents), otherwise the conservative component
/// metadata in <see cref="SelectionBounds"/>; a node that cannot produce a
/// finite box falls back to its pivot so the operation never fabricates a size.
/// </summary>
internal sealed class SelectionAlignmentBounds
{
    private readonly Vector3[] _min;
    private readonly Vector3[] _max;

    private SelectionAlignmentBounds(int count)
    {
        _min = new Vector3[count];
        _max = new Vector3[count];
    }

    public static SelectionAlignmentBounds Compute(
        IReadOnlyList<SceneNode> nodes, IMeshBoundsProvider? meshBounds)
    {
        var boxes = new SelectionAlignmentBounds(nodes.Count);
        for (var index = 0; index < nodes.Count; index++)
        {
            var node = nodes[index];
            if (SelectionBounds.TryComputeNode(node, out var min, out var max,
                    meshBounds))
            {
                boxes._min[index] = min;
                boxes._max[index] = max;
            }
            else
            {
                var pivot = TransformGizmoMath.WorldTransform(node).Position;
                boxes._min[index] = pivot;
                boxes._max[index] = pivot;
            }
        }
        return boxes;
    }

    public float SelectionMin(int axis)
    {
        var value = float.MaxValue;
        foreach (var box in _min)
            value = MathF.Min(value, Component(box, axis));
        return value;
    }

    public float SelectionMax(int axis)
    {
        var value = float.MinValue;
        foreach (var box in _max)
            value = MathF.Max(value, Component(box, axis));
        return value;
    }

    public float Min(int index, int axis) => Component(_min[index], axis);
    public float Max(int index, int axis) => Component(_max[index], axis);

    private static float Component(Vector3 value, int axis) => axis switch
    {
        0 => value.X,
        1 => value.Y,
        _ => value.Z,
    };
}
