namespace Nova.UI.Core.Hierarchy;

/// <summary>One visible outliner row produced by the flattened projection.</summary>
public readonly record struct HierarchyEntry(
    string EntityId,
    int Depth,
    bool HasChildren,
    bool IsExpanded,
    bool IsAncestorGhost);

/// <summary>
/// The tree behind the outliner. It is fed by incremental
/// <see cref="HierarchyNodeRecord"/> updates (stable ids, parent + order), never
/// by row indices, so adding, renaming or moving a node does not rebuild the
/// tree. Expansion lives here too: it is view state, not document state.
/// </summary>
public sealed class HierarchyProjection
{
    private const string NoParent = "";

    private sealed class NodeState(HierarchyNodeRecord record)
    {
        public HierarchyNodeRecord Record { get; set; } = record;
        public bool IsExpanded { get; set; } = record.ParentId is null;
    }

    private readonly Dictionary<string, NodeState> _nodes = new(StringComparer.Ordinal);
    private readonly Dictionary<string, List<string>> _children = new(StringComparer.Ordinal);
    private int _revision;

    public int Count => _nodes.Count;

    public int Revision => _revision;

    /// <summary>Monotonic revision; consumers can cache projections per revision.</summary>
    public HierarchyNodeRecord? Find(string entityId)
        => _nodes.TryGetValue(entityId, out var state) ? state.Record : null;

    public string? ParentIdOf(string entityId)
        => _nodes.TryGetValue(entityId, out var state) ? state.Record.ParentId : null;

    public IReadOnlyList<string> ChildrenOf(string entityId)
        => _children.TryGetValue(entityId, out var list)
            ? list.ToArray()
            : Array.Empty<string>();

    public bool IsExpanded(string entityId)
        => _nodes.TryGetValue(entityId, out var state) && state.IsExpanded;

    /// <summary>True when the visible projection must be re-read after the call.</summary>
    public bool Upsert(HierarchyNodeRecord record)
    {
        ArgumentNullException.ThrowIfNull(record);
        ArgumentException.ThrowIfNullOrWhiteSpace(record.Id);

        if (_nodes.TryGetValue(record.Id, out var existing))
        {
            var old = existing.Record;
            existing.Record = record;

            // Renames (same parent, same order) must not re-sort the sibling
            // list: that would make every keystroke O(n log n).
            if (!string.Equals(old.ParentId, record.ParentId, StringComparison.Ordinal)
                || old.Order != record.Order)
            {
                Detach(old.ParentId, record.Id);
                InsertOrdered(record.ParentId, record.Id);
            }

            _revision++;
            return true;
        }

        _nodes[record.Id] = new NodeState(record);
        InsertOrdered(record.ParentId, record.Id);
        _revision++;
        return true;
    }

    /// <summary>Removes a node and everything below it; returns the removed ids.</summary>
    public IReadOnlyList<string> Remove(string entityId)
    {
        if (!_nodes.TryGetValue(entityId, out var state))
            return Array.Empty<string>();

        var removed = new List<string>();
        CollectSubtree(entityId, removed);

        Detach(state.Record.ParentId, entityId);
        foreach (var id in removed)
            _nodes.Remove(id);

        _revision++;
        return removed;
    }

    public void Clear()
    {
        _nodes.Clear();
        _children.Clear();
        _revision++;
    }

    public bool SetExpanded(string entityId, bool expanded)
    {
        if (!_nodes.TryGetValue(entityId, out var state) || state.IsExpanded == expanded)
            return false;

        state.IsExpanded = expanded;
        _revision++;
        return true;
    }

    public bool ToggleExpanded(string entityId) => SetExpanded(entityId, !IsExpanded(entityId));

    /// <summary>Expands every ancestor of a node (external selection reveal).</summary>
    public bool ExpandAncestors(string entityId)
    {
        var changed = false;
        foreach (var ancestor in Ancestors(entityId))
            changed |= SetExpanded(ancestor, true);
        return changed;
    }

    /// <summary>Ancestors from the immediate parent up to the root.</summary>
    public IReadOnlyList<string> Ancestors(string entityId)
    {
        var result = new List<string>();
        if (!_nodes.TryGetValue(entityId, out var state))
            return result;

        var parent = state.Record.ParentId;
        while (parent is not null && _nodes.TryGetValue(parent, out var parentState))
        {
            result.Add(parent);
            parent = parentState.Record.ParentId;
        }

        return result;
    }

    public int DepthOf(string entityId)
    {
        var depth = 0;
        var parent = ParentIdOf(entityId);
        while (parent is not null)
        {
            depth++;
            parent = ParentIdOf(parent);
        }

        return depth;
    }

    /// <summary>True when <paramref name="ancestorId"/> is above <paramref name="descendantId"/>.</summary>
    public bool IsAncestorOf(string ancestorId, string descendantId)
    {
        var parent = ParentIdOf(descendantId);
        while (parent is not null)
        {
            if (string.Equals(parent, ancestorId, StringComparison.Ordinal))
                return true;
            parent = ParentIdOf(parent);
        }

        return false;
    }

    public HierarchyExpansionSnapshot CaptureExpansion()
        => new(_nodes
            .Where(pair => pair.Value.IsExpanded)
            .Select(pair => pair.Key)
            .ToHashSet(StringComparer.Ordinal));

    public void RestoreExpansion(HierarchyExpansionSnapshot snapshot)
    {
        ArgumentNullException.ThrowIfNull(snapshot);
        foreach (var (id, state) in _nodes)
            state.IsExpanded = snapshot.IsExpanded(id);
        _revision++;
    }

    /// <summary>
    /// Flattens the visible rows. With a non-empty query only matches and their
    /// ancestors are returned; ancestors are marked as ghosts so the view can
    /// render the path at reduced opacity without pretending they matched.
    /// </summary>
    public IReadOnlyList<HierarchyEntry> Flatten(HierarchySearchQuery query = default)
    {
        var rows = new List<HierarchyEntry>(_nodes.Count);

        if (query.IsEmpty)
        {
            foreach (var root in Roots())
                VisitVisible(root, depth: 0, rows);
            return rows;
        }

        var terms = query.Terms;
        var matches = new HashSet<string>(StringComparer.Ordinal);
        var ancestors = new HashSet<string>(StringComparer.Ordinal);
        foreach (var (id, state) in _nodes)
        {
            if (!query.Matches(state.Record, terms))
                continue;

            matches.Add(id);
            var parent = state.Record.ParentId;
            while (parent is not null && _nodes.TryGetValue(parent, out var parentState))
            {
                ancestors.Add(parent);
                parent = parentState.Record.ParentId;
            }
        }

        foreach (var root in Roots())
            VisitFiltered(root, depth: 0, matches, ancestors, rows);

        return rows;
    }

    private void VisitVisible(string id, int depth, List<HierarchyEntry> rows)
    {
        if (!_nodes.TryGetValue(id, out var state))
            return;

        // Use the live child list: copying 10k siblings per row would dominate
        // the flatten budget for wide scenes.
        _children.TryGetValue(id, out var children);
        var childCount = children?.Count ?? 0;
        rows.Add(new HierarchyEntry(
            id, depth, childCount > 0, state.IsExpanded, IsAncestorGhost: false));

        if (!state.IsExpanded || children is null)
            return;

        foreach (var child in children)
            VisitVisible(child, depth + 1, rows);
    }

    private void VisitFiltered(
        string id,
        int depth,
        HashSet<string> matches,
        HashSet<string> ancestors,
        List<HierarchyEntry> rows)
    {
        if (!_nodes.TryGetValue(id, out var state))
            return;

        var isMatch = matches.Contains(id);
        if (!isMatch && !ancestors.Contains(id))
            return;

        _children.TryGetValue(id, out var children);
        var ghost = !isMatch;
        rows.Add(new HierarchyEntry(
            id, depth, (children?.Count ?? 0) > 0, IsExpanded: true, ghost));

        if (children is null)
            return;

        foreach (var child in children)
            VisitFiltered(child, depth + 1, matches, ancestors, rows);
    }

    private IEnumerable<string> Roots()
        => _children.TryGetValue(NoParent, out var roots)
            ? roots
            : Array.Empty<string>();

    /// <summary>Binary-search insert keeps siblings ordered in O(log n) + shift.</summary>
    private void InsertOrdered(string? parentId, string id)
    {
        var key = parentId ?? NoParent;
        if (!_children.TryGetValue(key, out var list))
            _children[key] = list = new List<string>();

        var low = 0;
        var high = list.Count;
        while (low < high)
        {
            var mid = (low + high) / 2;
            if (Compare(list[mid], id) < 0)
                low = mid + 1;
            else
                high = mid;
        }

        if (low < list.Count && string.Equals(list[low], id, StringComparison.Ordinal))
            return;

        list.Insert(low, id);
    }

    private void Detach(string? parentId, string id)
    {
        var key = parentId ?? NoParent;
        if (_children.TryGetValue(key, out var list))
            list.RemoveAll(candidate => string.Equals(candidate, id, StringComparison.Ordinal));
    }

    private int Compare(string left, string right)
    {
        var leftOrder = _nodes.TryGetValue(left, out var l) ? l.Record.Order : 0;
        var rightOrder = _nodes.TryGetValue(right, out var r) ? r.Record.Order : 0;
        var byOrder = leftOrder.CompareTo(rightOrder);
        return byOrder != 0 ? byOrder : string.CompareOrdinal(left, right);
    }

    private void CollectSubtree(string id, List<string> removed)
    {
        removed.Add(id);
        if (!_children.TryGetValue(id, out var children))
            return;

        foreach (var child in children.ToArray())
            CollectSubtree(child, removed);
    }
}

/// <summary>Expansion state captured before a search, restored when it clears.</summary>
public sealed class HierarchyExpansionSnapshot
{
    private readonly HashSet<string> _expanded;

    internal HierarchyExpansionSnapshot(HashSet<string> expanded)
        => _expanded = expanded;

    public int Count => _expanded.Count;

    public IReadOnlyCollection<string> ExpandedIds => _expanded;

    internal bool IsExpanded(string entityId) => _expanded.Contains(entityId);
}
