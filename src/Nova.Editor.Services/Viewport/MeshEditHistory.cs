namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Bounded undo/redo snapshot stacks for session mesh editing. The VM
/// records a snapshot of geometry state before every committed edit;
/// restoring pops the target snapshot and records the current state on
/// the opposite stack. Recording a fresh edit clears the redo stack.
/// </summary>
public sealed class MeshEditHistory<T> where T : class
{
    private readonly List<T> _undo = [];
    private readonly List<T> _redo = [];
    private readonly int _capacity;

    public MeshEditHistory(int capacity = 64)
    {
        _capacity = Math.Max(1, capacity);
    }

    public bool CanUndo => _undo.Count > 0;

    public bool CanRedo => _redo.Count > 0;

    public int UndoCount => _undo.Count;

    public int RedoCount => _redo.Count;

    /// <summary>Records the state before a committed edit.</summary>
    public void Record(T before)
    {
        _undo.Add(before);
        while (_undo.Count > _capacity)
            _undo.RemoveAt(0);
        _redo.Clear();
    }

    /// <summary>
    /// Pops the most recent undo snapshot as the restore target and
    /// pushes <paramref name="current"/> onto the redo stack.
    /// </summary>
    public bool TryPopUndo(out T target, T current)
        => TryPop(_undo, _redo, out target, current);

    /// <summary>
    /// Pops the most recent redo snapshot as the restore target and
    /// pushes <paramref name="current"/> onto the undo stack.
    /// </summary>
    public bool TryPopRedo(out T target, T current)
        => TryPop(_redo, _undo, out target, current);

    private static bool TryPop(List<T> from, List<T> to, out T target,
        T current)
    {
        target = default!;
        if (from.Count == 0)
            return false;
        target = from[^1];
        from.RemoveAt(from.Count - 1);
        to.Add(current);
        return true;
    }

    public void Clear()
    {
        _undo.Clear();
        _redo.Clear();
    }
}
