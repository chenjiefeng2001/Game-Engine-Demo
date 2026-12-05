using System.Numerics;
using Nova.Editor.Services.Model;
using Nova.UI;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Alt+click selection cycling. The native region pick returns the candidates
/// near the cursor; the policy advances to the next candidate and wraps.
/// </summary>
public static class SelectionCyclePolicy
{
    public static UiId? Next(IReadOnlyList<UiId> candidates, UiId? current)
    {
        if (candidates.Count == 0)
            return null;
        if (current is not { } selected)
            return candidates[0];
        var index = -1;
        for (var i = 0; i < candidates.Count; i++)
        {
            if (candidates[i] == selected)
            {
                index = i;
                break;
            }
        }
        return index < 0
            ? candidates[0]
            : candidates[(index + 1) % candidates.Count];
    }
}

/// <summary>
/// Small pure policy seam for the two rules that used to live inline in the
/// view: Scale always uses the primary selection's local axes, and Move/Rotate
/// follow the World/Local toggle. Keeping it here makes the rule testable
/// without a window or a native backend.
/// </summary>
public static class SceneViewportGizmoPolicy
{
    public static bool UsesLocalAxes(
        SceneViewportTool tool, SceneViewportSpace space)
        => tool == SceneViewportTool.Scale || space == SceneViewportSpace.Local;

    /// <summary>
    /// View orientation aligns Move/Rotate with the editor camera basis. Scale
    /// deliberately stays on the local axes, matching the transform math.
    /// </summary>
    public static bool UsesViewAxes(
        SceneViewportTool tool, SceneViewportSpace space)
        => tool != SceneViewportTool.Scale && space == SceneViewportSpace.View;

    /// <summary>
    /// Gimbal orientation uses the Euler ring basis. Scale deliberately stays
    /// on the local axes, matching the transform math.
    /// </summary>
    public static bool UsesGimbalAxes(
        SceneViewportTool tool, SceneViewportSpace space)
        => tool != SceneViewportTool.Scale &&
           space == SceneViewportSpace.Gimbal;

    /// <summary>
    /// Surface-normal orientation. Scale stays on the local axes.
    /// </summary>
    public static bool UsesNormalAxes(
        SceneViewportTool tool, SceneViewportSpace space)
        => tool != SceneViewportTool.Scale &&
           space == SceneViewportSpace.Normal;

    /// <summary>
    /// Resolves the single gizmo pivot for the current mode. Median averages
    /// the selection; Active/Individual use the primary; Bounds uses the
    /// selection AABB center; Cursor uses the explicit scene cursor.
    /// </summary>
    public static Vector3 ResolvePivot(
        SceneViewportPivotMode mode, Vector3 median, Vector3 primary,
        Vector3 cursor)
        => ResolvePivot(mode, median, primary, cursor, primary);

    /// <summary>
    /// Overload used when the caller can supply the selection AABB center.
    /// Callers without bounds data keep the old primary fallback behavior.
    /// </summary>
    public static Vector3 ResolvePivot(
        SceneViewportPivotMode mode, Vector3 median, Vector3 primary,
        Vector3 cursor, Vector3 bounds)
        => mode switch
        {
            SceneViewportPivotMode.Median => median,
            SceneViewportPivotMode.Cursor => cursor,
            SceneViewportPivotMode.Bounds => bounds,
            _ => primary,
        };

    /// <summary>
    /// Visible set for Local View: each selected root plus all of its
    /// descendants. Ancestors stay active (their own renderers are hidden by
    /// the projection override), so nested isolated objects keep rendering.
    /// </summary>
    public static HashSet<UiId> LocalViewVisibleSet(
        IEnumerable<SceneNode> selected)
    {
        var visible = new HashSet<UiId>();
        foreach (var node in selected)
        {
            visible.Add(node.Id);
            foreach (var descendant in node.Descendants())
                visible.Add(descendant.Id);
        }
        return visible;
    }
}
