namespace Nova.UI.Core.Hierarchy;

/// <summary>
/// Result of a tree key gesture: the new row index plus an optional expansion
/// change the caller must apply to the projection.
/// </summary>
public readonly record struct HierarchyNavigationResult(
    int Index,
    string? ExpandId,
    bool Expanded,
    bool Handled);

/// <summary>
/// Pure tree keyboard semantics over the flattened rows. Keeping it here (not in
/// the view) makes the arrow rules testable without a visual tree:
/// <c>→</c> expands a collapsed node or steps into its first child;
/// <c>←</c> collapses an expanded node or returns to the parent row.
/// </summary>
public static class HierarchyNavigation
{
    public static int MoveUp(IReadOnlyList<HierarchyEntry> rows, int index)
        => rows.Count == 0 ? -1 : Math.Clamp(index - 1, 0, rows.Count - 1);

    public static int MoveDown(IReadOnlyList<HierarchyEntry> rows, int index)
        => rows.Count == 0 ? -1 : Math.Clamp(index + 1, 0, rows.Count - 1);

    public static int Home(IReadOnlyList<HierarchyEntry> rows)
        => rows.Count == 0 ? -1 : 0;

    public static int End(IReadOnlyList<HierarchyEntry> rows)
        => rows.Count == 0 ? -1 : rows.Count - 1;

    public static HierarchyNavigationResult Right(
        IReadOnlyList<HierarchyEntry> rows,
        int index)
    {
        if (index < 0 || index >= rows.Count)
            return new HierarchyNavigationResult(index, null, false, false);

        var row = rows[index];
        if (!row.HasChildren)
            return new HierarchyNavigationResult(index, null, false, false);

        if (!row.IsExpanded)
            return new HierarchyNavigationResult(index, row.EntityId, true, true);

        // Expanded parent: step into the first child if it is the next row.
        var next = index + 1;
        if (next < rows.Count && rows[next].Depth == row.Depth + 1)
            return new HierarchyNavigationResult(next, null, false, true);

        return new HierarchyNavigationResult(index, null, false, false);
    }

    public static HierarchyNavigationResult Left(
        IReadOnlyList<HierarchyEntry> rows,
        int index)
    {
        if (index < 0 || index >= rows.Count)
            return new HierarchyNavigationResult(index, null, false, false);

        var row = rows[index];
        if (row.HasChildren && row.IsExpanded)
            return new HierarchyNavigationResult(index, row.EntityId, false, true);

        var parent = ParentIndex(rows, index);
        return parent < 0
            ? new HierarchyNavigationResult(index, null, false, false)
            : new HierarchyNavigationResult(parent, null, false, true);
    }

    /// <summary>Nearest preceding row one level up; DFS order makes it the parent.</summary>
    public static int ParentIndex(IReadOnlyList<HierarchyEntry> rows, int index)
    {
        if (index <= 0 || index >= rows.Count)
            return -1;

        var depth = rows[index].Depth;
        for (var i = index - 1; i >= 0; i--)
        {
            if (rows[i].Depth < depth)
                return rows[i].Depth == depth - 1 ? i : -1;
        }

        return -1;
    }

    /// <summary>Shift+Click / Shift+Arrow contiguous range, inclusive, in row order.</summary>
    public static IReadOnlyList<string> Range(
        IReadOnlyList<HierarchyEntry> rows,
        int anchor,
        int focus)
    {
        if (rows.Count == 0 || anchor < 0 || focus < 0)
            return Array.Empty<string>();

        var from = Math.Min(anchor, focus);
        var to = Math.Max(anchor, focus);
        from = Math.Clamp(from, 0, rows.Count - 1);
        to = Math.Clamp(to, 0, rows.Count - 1);

        var result = new List<string>(to - from + 1);
        for (var i = from; i <= to; i++)
            result.Add(rows[i].EntityId);
        return result;
    }

    /// <summary>Ctrl+Click toggle over an existing selection, preserving row order.</summary>
    public static IReadOnlyList<string> Toggle(
        IReadOnlyList<HierarchyEntry> rows,
        IReadOnlyCollection<string> selection,
        string entityId)
    {
        var next = new HashSet<string>(selection, StringComparer.Ordinal);
        if (!next.Add(entityId))
            next.Remove(entityId);

        return rows
            .Where(row => next.Contains(row.EntityId))
            .Select(row => row.EntityId)
            .ToArray();
    }
}
