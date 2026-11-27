using Nova.UI;

namespace Nova.Editor.Services.Selection;

public sealed class SelectionChangedEventArgs : EventArgs
{
    public SelectionChangedEventArgs(UiId? previous, UiId? current)
    {
        Previous = previous;
        Current = current;
    }

    public UiId? Previous { get; }
    public UiId? Current { get; }
}

/// <summary>Selection is workspace state, not a static global.</summary>
public sealed class SelectionService
{
    private readonly HashSet<UiId> _ids = [];
    private UiId? _primary;

    public UiId? SelectedId => _primary;

    public IReadOnlyCollection<UiId> SelectedIds => _ids;

    public event EventHandler<SelectionChangedEventArgs>? Changed;

    public bool Select(UiId? id)
    {
        if (id is not { } value)
            return SetSelection(Array.Empty<UiId>(), null);
        return SetSelection(new[] { value }, value);
    }

    public bool SetSelection(IEnumerable<UiId> ids, UiId? primary = null)
    {
        ArgumentNullException.ThrowIfNull(ids);
        var next = ids.Distinct().ToArray();
        UiId? nextPrimary = primary is { } requested && next.Contains(requested)
            ? requested
            : next.Length > 0 ? next[0] : null;
        if (_ids.Count == next.Length && _ids.SetEquals(next) && _primary == nextPrimary)
            return false;

        var previousIds = _ids.ToArray();
        var previous = _primary;
        _ids.Clear();
        foreach (var id in next) _ids.Add(id);
        _primary = nextPrimary;
        RaiseChanged(new SelectionChangedEventArgs(previous, nextPrimary));
        return true;
    }

    public bool Toggle(UiId id, bool additive)
    {
        if (!additive)
            return Select(id);
        var next = _ids.ToHashSet();
        if (!next.Add(id)) next.Remove(id);
        return SetSelection(next, next.Contains(_primary ?? id)
            ? _primary : next.Count > 0 ? next.First() : null);
    }

    public bool Clear() => SetSelection([], null);

    private void RaiseChanged(SelectionChangedEventArgs args)
    {
        var handlers = Changed;
        if (handlers is null) return;

        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler<SelectionChangedEventArgs>)handler)(this, args);
            }
            catch
            {
                // Selection observers must not be able to abort a lifecycle
                // transition after the model has already changed.
            }
        }
    }
}
