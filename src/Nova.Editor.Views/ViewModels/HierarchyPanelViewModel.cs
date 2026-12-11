using System.Collections.ObjectModel;
using Nova.Editor.Services;
using Nova.Editor.Services.Hierarchy;
using Nova.UI;
using Nova.UI.Core.Hierarchy;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// Modern outliner projection. The tree model is seeded once from the document
/// and then kept current from <see cref="IUiStateReader.GetChanges"/>: one
/// record per stable node id. Rows are reconciled by id, so a rename or a move
/// never rebuilds the list control.
///
/// Editor-only state (visibility eye / lock) lives here on purpose: the native
/// bridge does not expose those fields and this work order must not widen the
/// ABI, so they are filters over the managed projection.
/// </summary>
public sealed class HierarchyPanelViewModel : ObservableObject, IDisposable
{
    private readonly EditorShellViewModel _shell;
    private readonly EditorWorkspace _workspace;
    private readonly HierarchyProjection _model = new();
    private readonly Dictionary<string, HierarchyRowViewModel> _cache = new(StringComparer.Ordinal);
    private readonly HashSet<string> _selection = new(StringComparer.Ordinal);

    private List<string> _order = new();
    private HierarchySearchQuery _query;
    private HierarchyExpansionSnapshot? _preSearchExpansion;
    private string _searchText = string.Empty;
    private string? _primary;
    private bool _syncing;
    private bool _disposed;

    public HierarchyPanelViewModel(EditorShellViewModel shell)
    {
        _shell = shell ?? throw new ArgumentNullException(nameof(shell));
        _workspace = shell.Workspace;

        Reseed();
        _workspace.UiState.Changed += OnStateChanged;
        _workspace.Selection.Changed += OnWorkspaceSelectionChanged;
        _workspace.StructureChanged += OnDocumentStructureChanged;
        _workspace.SessionChanged += OnSessionChanged;

        // Seed the selection from the workspace: the outliner is often created
        // after the workspace already selected the default entity.
        if (_workspace.Selection.SelectedId is { } selected)
        {
            _model.ExpandAncestors(selected.Value);
            Project();
            SelectOnly(selected.Value);
            RevealRequested?.Invoke(this, selected.Value);
        }

        RefreshPrefabs();
    }

    public ObservableCollection<HierarchyRowViewModel> Rows { get; } = new();

    /// <summary>EC-03 prefab sources available to the Hierarchy flyout.</summary>
    public ObservableCollection<PrefabEntryViewModel> Prefabs { get; } = new();

    private string _prefabName = string.Empty;

    public string PrefabName
    {
        get => _prefabName;
        set => Set(ref _prefabName, value ?? string.Empty);
    }

    public bool HasPrefabs => Prefabs.Count > 0;

    /// <summary>EC-03 bulk reconciliation: every stale prefab instance root.</summary>
    public int PrefabConflictCount => _workspace.PrefabConflicts().Count;

    public bool HasPrefabConflicts => PrefabConflictCount > 0;

    public string PrefabConflictSummary
        => NovaStrings.Format("prefab.conflicts.count", PrefabConflictCount);

    /// <summary>Cycles to the next stale instance and selects it.</summary>
    public void SelectNextPrefabConflict()
    {
        var result = _workspace.SelectNextPrefabConflict();
        _shell.StatusText = result.Success
            ? result.Message ?? NovaStrings.Get("prefab.conflicts.none")
            : result.Message ?? NovaStrings.Get("status.command.failed");
        RaiseConflictState();
    }

    /// <summary>Reverts every stale instance in one undoable transaction.</summary>
    public void RevertAllPrefabConflicts()
    {
        var count = PrefabConflictCount;
        var result = _workspace.RevertAllPrefabConflicts();
        _shell.StatusText = result.Success
            ? count == 0
                ? NovaStrings.Get("prefab.conflicts.none")
                : NovaStrings.Format("prefab.conflicts.reverted", count)
            : result.Message ?? NovaStrings.Get("status.command.failed");
        RefreshPrefabs();
        RaiseConflictState();
    }

    public bool CanCreatePrefab
        => _primary is { } primary
           && _workspace.Document.Find(new UiId(primary)) is { } node
           && !ReferenceEquals(node, _workspace.Document.Root)
           && node.PrefabSourceId is null;

    /// <summary>Creates a prefab from the primary selection.</summary>
    public void CreatePrefabFromSelection()
    {
        if (!CanCreatePrefab || _primary is null)
            return;

        var result = _workspace.CreatePrefab(
            new UiId(_primary),
            string.IsNullOrWhiteSpace(PrefabName) ? null : PrefabName);
        PrefabName = string.Empty;
        _shell.StatusText = result.Success
            ? NovaStrings.Get("prefab.create.done")
            : result.Message ?? NovaStrings.Get("status.command.failed");
        RefreshPrefabs();
    }

    /// <summary>Instantiates a prefab under the current selection.</summary>
    public void InstantiatePrefab(PrefabEntryViewModel entry)
    {
        var result = _workspace.InstantiatePrefab(entry.Id);
        _shell.StatusText = result.Success
            ? NovaStrings.Format("prefab.instantiate.done", entry.Name)
            : result.Message ?? NovaStrings.Get("status.command.failed");
        RefreshPrefabs();
    }

    public void RefreshPrefabs()
    {
        Prefabs.Clear();
        foreach (var asset in _workspace.Prefabs.Prefabs)
            Prefabs.Add(new PrefabEntryViewModel(asset));
        Raise(nameof(HasPrefabs));
        RaiseConflictState();
    }

    private void RaiseConflictState()
    {
        Raise(nameof(PrefabConflictCount));
        Raise(nameof(HasPrefabConflicts));
        Raise(nameof(PrefabConflictSummary));
    }

    public string SearchText
    {
        get => _searchText;
        set
        {
            if (!Set(ref _searchText, value ?? string.Empty))
                return;
            ApplySearch();
        }
    }

    public bool HasSearch => !_query.IsEmpty;

    public int TotalCount => _model.Count;

    public int VisibleCount => Rows.Count;

    public int SelectedCount => _selection.Count;

    public string FooterText
        => NovaStrings.Format("hierarchy.footer", VisibleCount, TotalCount, SelectedCount);

    public IReadOnlyCollection<string> SelectedIds => _selection;

    public string? PrimarySelection => _primary;

    /// <summary>Raised when the visible row set is replaced; the view re-syncs selection.</summary>
    public event EventHandler? RowsRebuilt;

    /// <summary>Raised when a row must be brought into view (external selection).</summary>
    public event EventHandler<string>? RevealRequested;

    public int IndexOf(string entityId)
    {
        for (var i = 0; i < Rows.Count; i++)
        {
            if (string.Equals(Rows[i].Id, entityId, StringComparison.Ordinal))
                return i;
        }

        return -1;
    }

    public bool IsHidden(string entityId) => !ReadVisibility(entityId);

    public bool IsLocked(string entityId) => ReadLock(entityId);

    private bool ReadVisibility(string entityId)
        => _workspace.UiState.Get(
            new UiId(HierarchyUiKeys.VisibilityUiId(entityId)),
            HierarchyUiKeys.ValueKey) is not bool visible || visible;

    private bool ReadLock(string entityId)
        => _workspace.UiState.Get(
            new UiId(HierarchyUiKeys.LockUiId(entityId)),
            HierarchyUiKeys.ValueKey) is bool locked && locked;

    // ── Selection ──────────────────────────────────────────────────────────

    public void SetSelectionFromView(IReadOnlyList<string> ids, string? primary)
    {
        _selection.Clear();
        foreach (var id in ids)
            _selection.Add(id);

        if (primary is not null && _selection.Count == 0)
            _selection.Add(primary);

        _primary = primary ?? _selection.FirstOrDefault();
        RaiseSelection();
        PushSelectionToWorkspace();
    }

    public void SelectOnly(string entityId)
    {
        _selection.Clear();
        _selection.Add(entityId);
        _primary = entityId;
        RaiseSelection();
        PushSelectionToWorkspace();
    }

    /// <summary>
    /// Makes an entity the active (primary) object — the node the Active pivot,
    /// Cursor to Active and Align/Distribute-to-Active operations read. Mirrors
    /// Blender's right-click semantics: an already-selected member keeps the
    /// rest of the selection and only the primary moves; an unselected entity
    /// becomes the sole selection. Re-activating the current active object is
    /// a no-op. Selection is editor state only; nothing enters undo.
    /// </summary>
    public void SetActive(string entityId)
    {
        if (string.IsNullOrWhiteSpace(entityId))
            return;

        if (!_selection.Contains(entityId))
        {
            SelectOnly(entityId);
            return;
        }

        if (string.Equals(_primary, entityId, StringComparison.Ordinal))
            return;

        _primary = entityId;
        RaiseSelection();
        PushSelectionToWorkspace();
    }

    public void SelectAll()
    {
        _selection.Clear();
        foreach (var row in Rows)
            _selection.Add(row.Id);
        _primary = Rows.Count > 0 ? Rows[0].Id : null;
        RaiseSelection();
        PushSelectionToWorkspace();
    }

    /// <summary>
    /// Ctrl+I in the hierarchy or viewport: select every visible row that was
    /// not selected and deselect the ones that were. The previous primary is
    /// kept only when it survives the inversion.
    /// </summary>
    public void InvertSelection()
    {
        var previousPrimary = _primary;
        var previous = _selection.ToHashSet();
        _selection.Clear();
        foreach (var row in Rows)
        {
            if (!previous.Contains(row.Id))
                _selection.Add(row.Id);
        }

        _primary = previousPrimary is { } kept && _selection.Contains(kept)
            ? kept
            : Rows.FirstOrDefault(row => _selection.Contains(row.Id))?.Id;
        RaiseSelection();
        PushSelectionToWorkspace();
    }

    public void ToggleAt(int index)
    {
        if (index < 0 || index >= Rows.Count)
            return;

        var id = Rows[index].Id;
        if (!_selection.Add(id))
            _selection.Remove(id);

        _primary = id;
        RaiseSelection();
        PushSelectionToWorkspace();
    }

    public void SelectRange(int anchorIndex, int focusIndex)
    {
        var ids = HierarchyNavigation.Range(Rows.ToEntries(), anchorIndex, focusIndex);
        _selection.Clear();
        foreach (var id in ids)
            _selection.Add(id);
        _primary = focusIndex >= 0 && focusIndex < Rows.Count ? Rows[focusIndex].Id : _primary;
        RaiseSelection();
        PushSelectionToWorkspace();
    }

    public int MoveFocus(int index, int delta)
    {
        var next = delta < 0
            ? HierarchyNavigation.MoveUp(Rows.ToEntries(), index)
            : HierarchyNavigation.MoveDown(Rows.ToEntries(), index);

        if (next >= 0 && next < Rows.Count)
        {
            SelectOnly(Rows[next].Id);
            RevealRequested?.Invoke(this, Rows[next].Id);
        }

        return next;
    }

    // ── Expansion / tree keys ──────────────────────────────────────────────

    public bool ToggleExpanded(string entityId)
    {
        if (!_model.ToggleExpanded(entityId))
            return false;

        Project();
        return true;
    }

    /// <summary>→ semantics: expand a collapsed node, otherwise enter the first child.</summary>
    public int ExpandOrEnter(int index)
    {
        var result = HierarchyNavigation.Right(Rows.ToEntries(), index);
        if (!result.Handled)
            return index;

        if (result.ExpandId is { } expandId)
        {
            _model.SetExpanded(expandId, result.Expanded);
            Project();
        }

        if (result.Index >= 0 && result.Index < Rows.Count)
        {
            SelectOnly(Rows[result.Index].Id);
            RevealRequested?.Invoke(this, Rows[result.Index].Id);
        }

        return result.Index;
    }

    /// <summary>← semantics: collapse an expanded node, otherwise go to the parent.</summary>
    public int CollapseOrParent(int index)
    {
        var result = HierarchyNavigation.Left(Rows.ToEntries(), index);
        if (!result.Handled)
            return index;

        if (result.ExpandId is { } expandId)
        {
            _model.SetExpanded(expandId, result.Expanded);
            Project();
        }

        if (result.Index >= 0 && result.Index < Rows.Count)
        {
            SelectOnly(Rows[result.Index].Id);
            RevealRequested?.Invoke(this, Rows[result.Index].Id);
        }

        return result.Index;
    }

    /// <summary>Alt+Click on the arrow: expand or collapse the whole subtree.</summary>
    public void SetSubtreeExpanded(string entityId, bool expanded)
    {
        if (_model.Find(entityId) is null)
            return;

        _model.SetExpanded(entityId, expanded);
        foreach (var descendant in Descendants(entityId))
            _model.SetExpanded(descendant, expanded);

        Project();
    }

    // ── Search ────────────────────────────────────────────────────────────

    private void ApplySearch()
    {
        var query = HierarchySearchQuery.Parse(_searchText);
        if (_query.IsEmpty && !query.IsEmpty)
            _preSearchExpansion = _model.CaptureExpansion();
        else if (!_query.IsEmpty && query.IsEmpty && _preSearchExpansion is not null)
        {
            _model.RestoreExpansion(_preSearchExpansion);
            _preSearchExpansion = null;
        }

        _query = query;
        Raise(nameof(HasSearch));
        Project();

        // A search that leaves exactly one match is the common "jump to" gesture.
        // Ghost ancestors are part of the path, not matches, so they do not count.
        var matches = Rows.Where(row => !row.IsAncestorGhost).ToArray();
        if (!query.IsEmpty && matches.Length == 1)
        {
            SelectOnly(matches[0].Id);
            RevealRequested?.Invoke(this, matches[0].Id);
        }
    }

    // ── Inline rename ─────────────────────────────────────────────────────

    public void BeginRename(HierarchyRowViewModel row)
    {
        ArgumentNullException.ThrowIfNull(row);
        if (row.IsEditing)
            return;

        row.EditName = row.Name;
        row.IsEditing = true;
    }

    public bool CommitRename(HierarchyRowViewModel row)
    {
        ArgumentNullException.ThrowIfNull(row);
        if (!row.IsEditing)
            return false;

        row.IsEditing = false;
        var result = _workspace.RenameNode(new UiId(row.Id), row.EditName);
        return result.Success;
    }

    public void CancelRename(HierarchyRowViewModel row)
    {
        ArgumentNullException.ThrowIfNull(row);
        row.IsEditing = false;
    }

    // ── Editor-only state ─────────────────────────────────────────────────

    public void ToggleVisibility(HierarchyRowViewModel row)
    {
        ArgumentNullException.ThrowIfNull(row);
        var visible = !ReadVisibility(row.Id);
        _workspace.UiState.Set(
            new UiId(HierarchyUiKeys.VisibilityUiId(row.Id)),
            HierarchyUiKeys.ValueKey,
            visible);
        row.IsVisible = visible;
    }

    public void ToggleLock(HierarchyRowViewModel row)
    {
        ArgumentNullException.ThrowIfNull(row);
        var locked = !ReadLock(row.Id);
        _workspace.UiState.Set(
            new UiId(HierarchyUiKeys.LockUiId(row.Id)),
            HierarchyUiKeys.ValueKey,
            locked);
        row.IsLocked = locked;
    }

    public void DeleteSelection()
    {
        var targets = _selection
            .Select(id => _model.Find(id))
            .Where(record => record is not null && record.ParentId is not null)
            .Select(record => record!)
            .OrderByDescending(record => _model.DepthOf(record.Id))
            .ToArray();

        foreach (var target in targets)
            _workspace.DeleteNode(new UiId(target.Id));

        if (_primary is { } primary && _model.Find(primary) is null)
        {
            _primary = Rows.FirstOrDefault()?.Id;
            _selection.Clear();
            if (_primary is not null)
                _selection.Add(_primary);
            RaiseSelection();
        }
    }

    // ── Drag & drop ───────────────────────────────────────────────────────

    public bool CanDrop(string sourceId, string targetId, HierarchyDropZone zone)
        => HierarchyDrop.CanDrop(
            _model,
            sourceId,
            new HierarchyDropTarget(targetId, zone),
            out _);

    /// <summary>
    /// Applies a validated 3-zone drop through the workspace command stack.
    /// Returns the new parent id so the view can expand it and reveal the row.
    /// </summary>
    public string? Drop(string sourceId, string targetId, HierarchyDropZone zone)
    {
        var dropTarget = new HierarchyDropTarget(targetId, zone);
        if (!HierarchyDrop.CanDrop(_model, sourceId, dropTarget, out _))
            return null;

        var placement = HierarchyDrop.Placement(_model, dropTarget);
        var result = _workspace.MoveNode(
            new UiId(sourceId),
            placement.ParentId is null ? null : new UiId(placement.ParentId),
            placement.Index);
        if (!result.Success)
            return null;

        if (placement.ParentId is { } parentId)
            _model.SetExpanded(parentId, true);

        Project();
        SelectOnly(sourceId);
        RevealRequested?.Invoke(this, sourceId);
        return placement.ParentId;
    }

    // ── Projection plumbing ───────────────────────────────────────────────

    private void Reseed()
    {
        // Expansion is view state: a structural reconcile must not collapse the
        // tree the user (or an external selection) just revealed.
        var expansion = _model.CaptureExpansion();
        _model.Clear();

        if (_workspace.IsOpen)
        {
            foreach (var record in HierarchyStatePublisher.Enumerate(_workspace.Document))
                _model.Upsert(record);

            _model.RestoreExpansion(expansion);
            if (_workspace.Selection.SelectedId is { } selected)
                _model.ExpandAncestors(selected.Value);
        }

        Project();
    }

    private void OnSessionChanged(object? sender, SessionChangedEventArgs e)
    {
        if (!e.IsOpen)
        {
            _model.Clear();
            _selection.Clear();
            _primary = null;
            _query = default;
            _preSearchExpansion = null;
            _searchText = string.Empty;
            Raise(nameof(SearchText));
            Raise(nameof(HasSearch));
            Project();
            RaiseSelection();
            return;
        }

        Reseed();
        RefreshPrefabs();
    }

    private void OnDocumentStructureChanged(object? sender, EventArgs e)
    {
        if (!_workspace.IsOpen)
            return;

        // The publisher delivers the deltas per command; this is only a safety
        // net for paths that mutate the document without a command.
        var documentCount = _workspace.Document.AllNodes().Count();
        if (_model.Count != documentCount)
            Reseed();
        else
            Project();
        RefreshPrefabs();
    }

    private void OnStateChanged(object? sender, UiStateChangedEventArgs e)
    {
        if (_disposed)
            return;

        var changed = false;
        foreach (var change in e.Changes)
        {
            if (string.Equals(change.Id.Value, HierarchyUiKeys.ResetKey, StringComparison.Ordinal))
            {
                Reseed();
                return;
            }

            if (!HierarchyUiKeys.TryParseEntityId(change.Id.Value, out var entityId))
                continue;

            if (change.NewValue is HierarchyNodeRecord record)
            {
                _model.Upsert(record);
                changed = true;
            }
            else if (_model.Remove(entityId).Count > 0)
            {
                changed = true;
            }
        }

        if (changed)
            Project();
    }

    private void OnWorkspaceSelectionChanged(object? sender, EventArgs e)
    {
        if (_disposed || _syncing)
            return;

        var id = _workspace.Selection.SelectedId?.Value;
        if (id is null)
        {
            _selection.Clear();
            _primary = null;
            RaiseSelection();
            return;
        }

        if (_model.Find(id) is null)
            return;

        // The workspace selection is single-primary. When it merely echoes the
        // primary this panel just pushed, keep the local multi-selection: the
        // footer count and the view's SelectedItems are the same projection.
        if (string.Equals(id, _primary, StringComparison.Ordinal))
            return;

        if (_model.ExpandAncestors(id))
            Project();

        // Adopt the workspace's full selection. Collapsing an external
        // multi-selection to just the primary would silently lose secondary ids
        // (and make the Inspector's selection count disagree with the hierarchy).
        var workspaceIds = _workspace.Selection.SelectedIds
            .Select(selected => selected.Value)
            .ToArray();
        if (!_selection.SetEquals(workspaceIds)
            || !string.Equals(_primary, id, StringComparison.Ordinal))
        {
            _selection.Clear();
            foreach (var selected in workspaceIds)
                _selection.Add(selected);
            _primary = id;
            RaiseSelection();
        }

        RevealRequested?.Invoke(this, id);
    }

    private void Project()
    {
        var entries = _model.Flatten(_query);
        var order = new List<string>(entries.Count);

        var rebuild = entries.Count != Rows.Count;
        if (!rebuild)
        {
            for (var i = 0; i < entries.Count; i++)
            {
                if (!string.Equals(Rows[i].Id, entries[i].EntityId, StringComparison.Ordinal))
                {
                    rebuild = true;
                    break;
                }
            }
        }

        if (rebuild)
        {
            Rows.Clear();
            for (var i = 0; i < entries.Count; i++)
                Rows.Add(GetRow(entries[i], i));
        }
        else
        {
            for (var i = 0; i < entries.Count; i++)
                UpdateRow(Rows[i], entries[i], i);
        }

        foreach (var entry in entries)
            order.Add(entry.EntityId);
        _order = order;

        // A deleted/replaced node must not survive in the selection set: the
        // footer count and the Inspector primary are projections of this local
        // selection, so prune against the authoritative model before raising.
        PruneSelection();

        // Drop cached rows that are no longer visible.
        if (_cache.Count != entries.Count)
        {
            var live = new HashSet<string>(_order, StringComparer.Ordinal);
            foreach (var stale in _cache.Keys.Where(key => !live.Contains(key)).ToArray())
                _cache.Remove(stale);
        }

        if (rebuild)
            RowsRebuilt?.Invoke(this, EventArgs.Empty);

        Raise(nameof(VisibleCount));
        Raise(nameof(TotalCount));
        Raise(nameof(SelectedCount));
        Raise(nameof(FooterText));
    }

    private HierarchyRowViewModel GetRow(HierarchyEntry entry, int index)
    {
        if (!_cache.TryGetValue(entry.EntityId, out var row))
        {
            row = new HierarchyRowViewModel(entry.EntityId);
            _cache[entry.EntityId] = row;
        }

        UpdateRow(row, entry, index);
        return row;
    }

    private void UpdateRow(HierarchyRowViewModel row, HierarchyEntry entry, int index)
    {
        var record = _model.Find(entry.EntityId);
        row.Name = record?.Name ?? row.Name;
        row.Type = record?.Type ?? row.Type;
        row.Depth = entry.Depth;
        row.HasChildren = entry.HasChildren;
        row.CaptureExpansionState(entry.IsExpanded);
        row.IsAncestorGhost = entry.IsAncestorGhost;
        row.IsVisible = ReadVisibility(entry.EntityId);
        row.IsLocked = ReadLock(entry.EntityId);
        row.IsSelected = _selection.Contains(entry.EntityId);
        row.IsActive =
            string.Equals(_primary, entry.EntityId, StringComparison.Ordinal);
        row.IsOdd = index % 2 == 1;
        row.RebuildGuides();
    }

    private void PruneSelection()
    {
        if (_selection.Count == 0)
            return;

        var removed = _selection.RemoveWhere(id => _model.Find(id) is null);
        if (removed == 0)
            return;

        if (_primary is null || _model.Find(_primary) is null)
            _primary = _selection.Count == 0
                ? null
                : _selection.OrderBy(id => id, StringComparer.Ordinal).First();

        foreach (var row in Rows)
        {
            row.IsSelected = _selection.Contains(row.Id);
            row.IsActive =
                string.Equals(_primary, row.Id, StringComparison.Ordinal);
        }
    }

    private void RaiseSelection()
    {
        foreach (var row in Rows)
        {
            row.IsSelected = _selection.Contains(row.Id);
            row.IsActive =
                string.Equals(_primary, row.Id, StringComparison.Ordinal);
        }

        Raise(nameof(SelectedCount)); Raise(nameof(FooterText));
        Raise(nameof(CanCreatePrefab));
    }

    private void PushSelectionToWorkspace()
    {
        if (_primary is null)
        {
            // Inverting a fully selected hierarchy ends with no primary. Clear
            // the workspace set too, otherwise the viewport keeps stale picks.
            _syncing = true;
            try
            {
                _workspace.Selection.Clear();
            }
            finally
            {
                _syncing = false;
            }
            return;
        }

        _syncing = true;
        try
        {
            _workspace.Selection.SetSelection(
                _selection.Select(id => new UiId(id)),
                new UiId(_primary));
        }
        finally
        {
            _syncing = false;
        }
    }

    private IEnumerable<string> Descendants(string entityId)
    {
        foreach (var child in _model.ChildrenOf(entityId))
        {
            yield return child;
            foreach (var descendant in Descendants(child))
                yield return descendant;
        }
    }

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        _workspace.UiState.Changed -= OnStateChanged;
        _workspace.Selection.Changed -= OnWorkspaceSelectionChanged;
        _workspace.StructureChanged -= OnDocumentStructureChanged;
        _workspace.SessionChanged -= OnSessionChanged;
    }
}

internal static class HierarchyRowListExtensions
{
    public static IReadOnlyList<HierarchyEntry> ToEntries(
        this IReadOnlyList<HierarchyRowViewModel> rows)
    {
        var entries = new HierarchyEntry[rows.Count];
        for (var i = 0; i < rows.Count; i++)
        {
            var row = rows[i];
            entries[i] = new HierarchyEntry(
                row.Id, row.Depth, row.HasChildren, row.IsExpanded, row.IsAncestorGhost);
        }

        return entries;
    }
}
