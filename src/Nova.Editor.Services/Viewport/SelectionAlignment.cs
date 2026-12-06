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

public readonly record struct SelectionAlignTarget(
    SceneNode Node, TransformSnapshot Transform);

/// <summary>
/// World-space alignment over a multi-selection. Each node is translated so
/// its world position lands on the selection's min/center/max coordinate along
/// one axis. Callers must pass subtree roots only: an ancestor and its
/// descendant cannot both be aligned independently because moving the parent
/// changes the child's world frame after the plan was computed.
/// </summary>
public static class SelectionAlignment
{
    public static IReadOnlyList<SelectionAlignTarget> Plan(
        IEnumerable<SceneNode> nodes,
        SelectionAlignAxis axis,
        SelectionAlignMode mode)
    {
        ArgumentNullException.ThrowIfNull(nodes);
        var list = nodes.ToArray();
        if (list.Length == 0)
            return Array.Empty<SelectionAlignTarget>();

        var axisIndex = (int)axis;
        var values = new float[list.Length];
        for (var index = 0; index < list.Length; index++)
            values[index] = Component(
                TransformGizmoMath.WorldTransform(list[index]).Position, axisIndex);

        var target = mode switch
        {
            SelectionAlignMode.Min => values.Min(),
            SelectionAlignMode.Max => values.Max(),
            _ => (values.Min() + values.Max()) * 0.5f,
        };

        var result = new SelectionAlignTarget[list.Length];
        for (var index = 0; index < list.Length; index++)
        {
            var deltaValue = target - values[index];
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

    private static float Component(Vector3 value, int axis)
        => axis switch
        {
            0 => value.X,
            1 => value.Y,
            _ => value.Z,
        };
}
