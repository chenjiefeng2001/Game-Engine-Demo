using Nova.UI;

namespace Nova.UI.Core.Commands;

/// <summary>Linear undo/redo history. Commands are applied at most once per stack entry.</summary>
public sealed class CommandHistory : ICommandHistory
{
    private readonly List<IUndoableCommand> _undo = new();
    private readonly List<IUndoableCommand> _redo = new();
    private readonly int _maxDepth;
    private readonly Func<bool>? _authoringGate;
    private Guid _contextId;

    /// <param name="maxDepth">Maximum retained undo entries.</param>
    /// <param name="contextId">
    /// Document/workspace token. When non-empty, commands carrying a different
    /// non-empty token are rejected. Empty means unbound (tests/legacy history).
    /// </param>
    /// <param name="authoringGate">
    /// Optional service-owned gate checked by Execute/Undo/Redo. When supplied,
    /// callers cannot bypass runtime/save/closed authoring locks through history.
    /// </param>
    public CommandHistory(int maxDepth = 100, Guid contextId = default,
        Func<bool>? authoringGate = null)
    {
        if (maxDepth <= 0) throw new ArgumentOutOfRangeException(nameof(maxDepth));
        _maxDepth = maxDepth;
        _contextId = contextId;
        _authoringGate = authoringGate;
    }

    // Query-side parity with Execute/Undo/Redo: callers must not see availability
    // that the authoring gate or session context would immediately reject.
    public bool CanUndo => AuthoringAllowed && _undo.Any(c => SafeCanUndo(c) && ContextMatches(c));
    public bool CanRedo => AuthoringAllowed && _redo.Any(c => SafeCanExecute(c) && ContextMatches(c));

    private bool AuthoringAllowed
    {
        get
        {
            try
            {
                return _authoringGate?.Invoke() ?? true;
            }
            catch
            {
                // A broken gate must fail closed, never make history look usable.
                return false;
            }
        }
    }

    private static bool SafeCanUndo(IUndoableCommand command)
    {
        try { return command.CanUndo(); }
        catch { return false; }
    }

    private static bool SafeCanExecute(IUndoableCommand command)
    {
        try { return command.CanExecute(); }
        catch { return false; }
    }

    private bool ContextMatches(IUndoableCommand command)
        => command.ContextId == Guid.Empty
           || _contextId == Guid.Empty
           || command.ContextId == _contextId;
    public int UndoCount => _undo.Count;
    public int RedoCount => _redo.Count;

    /// <summary>Undo stack projection with actor attribution (agent:&lt;id&gt;).</summary>
    public IReadOnlyList<CommandHistoryEntry> UndoEntries
        => _undo.Select(command => new CommandHistoryEntry(
            command.Id, command.Label, command.ActorTag ?? string.Empty)).ToArray();

    /// <summary>
    /// One-click rollback for a contiguous trailing segment of commands owned
    /// by @p actorTag. Stops at the first human/foreign command, respects the
    /// authoring gate and context, prunes stale entries like Undo, and returns
    /// the number of commands undone.
    /// </summary>
    public int RollbackTrailingActor(string actorTag)
    {
        if (!AgentActorTags.IsAgent(actorTag))
            throw new ArgumentException(
                "Rollback requires an agent:<id> actor tag.", nameof(actorTag));
        EnsureAuthoringAllowed();
        var undone = 0;
        while (_undo.Count > 0)
        {
            var top = _undo[^1];
            if (!string.Equals(top.ActorTag ?? string.Empty, actorTag,
                    StringComparison.Ordinal))
                break;
            EnsureContext(top);
            if (!SafeCanUndo(top))
            {
                _undo.RemoveAt(_undo.Count - 1);
                RaiseChanged();
                continue;
            }
            Undo();
            undone++;
        }
        return undone;
    }

    public event EventHandler? Changed;
    public event EventHandler<UndoableCommandEventArgs>? Executed;
    public event EventHandler<UndoableCommandEventArgs>? Undone;
    public event EventHandler<UndoableCommandEventArgs>? Redone;

    public void Execute(IUndoableCommand command)
    {
        ArgumentNullException.ThrowIfNull(command);
        EnsureAuthoringAllowed();
        EnsureContext(command);
        if (!command.CanExecute())
            throw new InvalidOperationException($"Command '{command.Id}' cannot execute in the current state.");

        command.Execute();
        Record(command);

        Raise(Executed, new UndoableCommandEventArgs(command));
        RaiseChanged();
    }

    public void Undo()
    {
        EnsureAuthoringAllowed();
        var pruned = false;
        while (_undo.Count > 0)
        {
            var command = _undo[^1];
            EnsureContext(command);
            if (!SafeCanUndo(command))
            {
                // A stale top entry must not make every earlier command
                // unreachable. Discard it and continue to the next undoable one.
                _undo.RemoveAt(_undo.Count - 1);
                pruned = true;
                continue;
            }

            command.Undo();
            _undo.RemoveAt(_undo.Count - 1);
            _redo.Add(command);

            Raise(Undone, new UndoableCommandEventArgs(command));
            if (pruned) RaiseChanged();
            return;
        }

        if (pruned) RaiseChanged();
    }

    public void Redo()
    {
        EnsureAuthoringAllowed();
        var pruned = false;
        while (_redo.Count > 0)
        {
            var command = _redo[^1];
            EnsureContext(command);
            if (!SafeCanExecute(command))
            {
                _redo.RemoveAt(_redo.Count - 1);
                pruned = true;
                continue;
            }

            command.Execute();
            _redo.RemoveAt(_redo.Count - 1);
            _undo.Add(command);

            Raise(Redone, new UndoableCommandEventArgs(command));
            if (pruned) RaiseChanged();
            return;
        }

        if (pruned) RaiseChanged();
    }

    public void Clear()
    {
        if (_undo.Count == 0 && _redo.Count == 0) return;
        _undo.Clear();
        _redo.Clear();
        RaiseChanged();
    }

    public void Reset(Guid contextId)
    {
        _contextId = contextId;
        _undo.Clear();
        _redo.Clear();
        RaiseChanged();
    }

    private void EnsureAuthoringAllowed()
    {
        if (!AuthoringAllowed)
            throw new InvalidOperationException("authoring is locked");
    }

    private void EnsureContext(IUndoableCommand command)
    {
        if (_contextId != Guid.Empty &&
            command.ContextId != Guid.Empty &&
            command.ContextId != _contextId)
        {
            throw new InvalidOperationException(
                $"Command '{command.Id}' belongs to another workspace context.");
        }
    }

    private void Raise(
        EventHandler<UndoableCommandEventArgs>? handlers,
        UndoableCommandEventArgs args)
    {
        if (handlers is null) return;

        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler<UndoableCommandEventArgs>)handler)(this, args);
            }
            catch
            {
                // History observers (UI command state) cannot undo a completed
                // command or abort a lifecycle reset.
            }
        }
    }

    private void RaiseChanged()
    {
        var handlers = Changed;
        if (handlers is null) return;

        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler)handler)(this, EventArgs.Empty);
            }
            catch
            {
                // See Raise: projection errors are isolated from history state.
            }
        }
    }

    private void Record(IUndoableCommand command)
    {
        _undo.Add(command);
        if (_undo.Count > _maxDepth)
            _undo.RemoveAt(0);
        _redo.Clear();
    }
}
