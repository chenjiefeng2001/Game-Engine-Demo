using System;
using System.Collections.Generic;
using System.Linq;

namespace AvaloniaEditor.Hierarchy;

public sealed class HierarchySelectionService
{
    private readonly HashSet<ulong> _ids = new();
    public IReadOnlySet<ulong> SelectedEntityIds => _ids;
    public ulong PrimaryEntityId { get; private set; }
    public ulong AnchorEntityId { get; private set; }

    /// <summary>
    /// Deterministic selection order. Consumers that need a stable Primary or
    /// ordered multi-selection must use this instead of HashSet enumeration.
    /// </summary>
    public IReadOnlyList<ulong> OrderedEntityIds => _ids.OrderBy(id => id).ToArray();

    /// <summary>
    /// Raised at most once per real state mutation. No-op operations are silent.
    /// </summary>
    public event Action? Changed;

    public bool IsSelected(ulong id) => _ids.Contains(id);

    public void SelectSingle(ulong id) => Mutate(() =>
    {
        _ids.Clear();
        if (id != 0) _ids.Add(id);
        PrimaryEntityId = id;
        AnchorEntityId = id;
    });

    public void Add(ulong id) => Mutate(() =>
    {
        if (id == 0) return;
        if (_ids.Add(id))
        {
            PrimaryEntityId = id;
            AnchorEntityId = id;
        }
    });

    public void Toggle(ulong id) => Mutate(() =>
    {
        if (id == 0) return;
        if (!_ids.Add(id))
        {
            _ids.Remove(id);
            RepairPrimaryAndAnchor();
        }
        else
        {
            PrimaryEntityId = id;
            AnchorEntityId = id;
        }
    });

    public void Remove(ulong id) => Mutate(() =>
    {
        if (id == 0 || !_ids.Remove(id)) return;
        RepairPrimaryAndAnchor();
    });

    public void SelectRange(IReadOnlyList<ulong> visibleOrder, ulong id) => Mutate(() =>
    {
        int anchor = -1, target = -1;
        for (int i = 0; i < visibleOrder.Count; i++)
        {
            if (visibleOrder[i] == AnchorEntityId) anchor = i;
            if (visibleOrder[i] == id) target = i;
        }
        if (target < 0) return;
        if (anchor < 0)
        {
            _ids.Clear();
            if (id != 0) _ids.Add(id);
            PrimaryEntityId = id;
            AnchorEntityId = id;
            return;
        }
        _ids.Clear();
        int first = Math.Min(anchor, target);
        int last = Math.Max(anchor, target);
        for (int i = first; i <= last; i++)
        {
            ulong visibleId = visibleOrder[i];
            if (visibleId != 0) _ids.Add(visibleId);
        }
        PrimaryEntityId = id;
        if (!_ids.Contains(AnchorEntityId)) AnchorEntityId = DeterministicPrimary();
    });

    public void SelectAll(IEnumerable<ulong> visibleIds) => Mutate(() =>
    {
        _ids.Clear();
        foreach (var id in visibleIds) if (id != 0) _ids.Add(id);
        PrimaryEntityId = DeterministicPrimary();
        AnchorEntityId = PrimaryEntityId;
    });

    public void SetSelection(IEnumerable<ulong> ids, ulong primary) => Mutate(() =>
    {
        _ids.Clear();
        foreach (var id in ids) if (id != 0) _ids.Add(id);
        PrimaryEntityId = _ids.Contains(primary) ? primary : DeterministicPrimary();
        AnchorEntityId = PrimaryEntityId;
    });

    public void SetPrimary(ulong id) => Mutate(() =>
    {
        if (id != 0 && _ids.Contains(id)) PrimaryEntityId = id;
    });

    public void SetAnchor(ulong id) => Mutate(() =>
    {
        if (id != 0 && _ids.Contains(id)) AnchorEntityId = id;
    });

    public void Clear() => Mutate(() =>
    {
        _ids.Clear();
        PrimaryEntityId = 0;
        AnchorEntityId = 0;
    });

    public void ReconcileVisible(IReadOnlySet<ulong> visibleIds) => Mutate(() =>
    {
        _ids.RemoveWhere(id => !visibleIds.Contains(id));
        RepairPrimaryAndAnchor();
    });

    private ulong DeterministicPrimary() => _ids.Count == 0 ? 0 : _ids.Min();

    private void RepairPrimaryAndAnchor()
    {
        if (!_ids.Contains(PrimaryEntityId))
            PrimaryEntityId = DeterministicPrimary();
        if (!_ids.Contains(AnchorEntityId))
            AnchorEntityId = PrimaryEntityId;
    }

    private void Mutate(Action mutation)
    {
        string before = Signature();
        mutation();
        if (Signature() != before) Changed?.Invoke();
    }

    private string Signature()
        => $"{PrimaryEntityId}|{AnchorEntityId}|{string.Join(",", _ids.OrderBy(id => id))}";
}
