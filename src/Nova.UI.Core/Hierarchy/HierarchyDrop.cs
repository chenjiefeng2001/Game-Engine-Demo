namespace Nova.UI.Core.Hierarchy;

/// <summary>Where a drop would land relative to the hovered row.</summary>
public enum HierarchyDropZone
{
    /// <summary>Insert as a sibling before the hovered row (top 25%).</summary>
    Before,

    /// <summary>Drop into the hovered row as its last child (middle 50%).</summary>
    Inside,

    /// <summary>Insert as a sibling after the hovered row (bottom 25%).</summary>
    After,
}

public readonly record struct HierarchyDropTarget(string TargetId, HierarchyDropZone Zone);

/// <summary>Resolved drop: a parent and the index inside that parent's children.</summary>
public readonly record struct HierarchyDropPlacement(string? ParentId, int Index)
{
    /// <summary><see cref="int.MaxValue"/> means "append".</summary>
    public static HierarchyDropPlacement Append(string? parentId) => new(parentId, int.MaxValue);
}

public static class HierarchyDrop
{
    public const double BeforeFraction = 0.25d;
    public const double AfterFraction = 0.75d;

    /// <summary>3-zone split: top 25% before, middle 50% inside, bottom 25% after.</summary>
    public static HierarchyDropZone ZoneFor(double offsetY, double rowHeight)
    {
        if (!double.IsFinite(offsetY) || !double.IsFinite(rowHeight) || rowHeight <= 0d)
            return HierarchyDropZone.Inside;

        var ratio = Math.Clamp(offsetY / rowHeight, 0d, 1d);
        if (ratio < BeforeFraction)
            return HierarchyDropZone.Before;
        if (ratio > AfterFraction)
            return HierarchyDropZone.After;
        return HierarchyDropZone.Inside;
    }

    /// <summary>
    /// Rejects self-drops and the cycle that would appear when a node is dropped
    /// onto one of its own descendants. The scene root can never be the source.
    /// </summary>
    public static bool CanDrop(
        HierarchyProjection projection,
        string sourceId,
        HierarchyDropTarget target,
        out string? reason)
    {
        ArgumentNullException.ThrowIfNull(projection);
        reason = null;

        if (string.IsNullOrEmpty(sourceId) || string.IsNullOrEmpty(target.TargetId))
        {
            reason = "empty-id";
            return false;
        }

        if (projection.Find(sourceId) is not { } source)
        {
            reason = "missing-source";
            return false;
        }

        if (source.ParentId is null)
        {
            reason = "root-source";
            return false;
        }

        if (string.Equals(sourceId, target.TargetId, StringComparison.Ordinal))
        {
            reason = "self-drop";
            return false;
        }

        if (projection.Find(target.TargetId) is null)
        {
            reason = "missing-target";
            return false;
        }

        if (projection.IsAncestorOf(sourceId, target.TargetId))
        {
            reason = "cycle";
            return false;
        }

        return true;
    }

    /// <summary>Converts a validated target into the parent + index to insert at.</summary>
    public static HierarchyDropPlacement Placement(
        HierarchyProjection projection,
        HierarchyDropTarget target)
    {
        ArgumentNullException.ThrowIfNull(projection);

        if (target.Zone == HierarchyDropZone.Inside)
            return HierarchyDropPlacement.Append(target.TargetId);

        var targetNode = projection.Find(target.TargetId)
            ?? throw new InvalidOperationException($"Unknown drop target '{target.TargetId}'.");
        var parentId = targetNode.ParentId;
        var siblings = parentId is null
            ? projection.Flatten().Where(row => row.Depth == 0).Select(row => row.EntityId).ToArray()
            : projection.ChildrenOf(parentId).ToArray();

        var index = Array.IndexOf(siblings, target.TargetId);
        if (index < 0)
            index = siblings.Length;

        return new HierarchyDropPlacement(
            parentId,
            target.Zone == HierarchyDropZone.After ? index + 1 : index);
    }
}
