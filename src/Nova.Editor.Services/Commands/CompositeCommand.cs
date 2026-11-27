using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>
/// Groups several undoable commands into one history entry. Execute runs the
/// children in order; Undo runs them in reverse so the model is restored in the
/// same shape regardless of how many children changed shared state.
/// </summary>
public sealed class CompositeCommand : IUndoableCommand
{
    private readonly IReadOnlyList<IUndoableCommand> _commands;

    public CompositeCommand(string label, Guid contextId, IEnumerable<IUndoableCommand> commands)
    {
        if (string.IsNullOrWhiteSpace(label))
            throw new ArgumentException("A composite command needs a label.", nameof(label));
        ArgumentNullException.ThrowIfNull(commands);

        var list = commands.ToArray();
        if (list.Length == 0)
            throw new ArgumentException("A composite command needs at least one child.", nameof(commands));

        Label = label;
        ContextId = contextId;
        _commands = list;
    }

    public UiId Id { get; } = new("editor.composite");
    public string Label { get; }
    public Guid ContextId { get; }

    public int Count => _commands.Count;

    public bool CanExecute() => _commands.All(command => command.CanExecute());

    public bool CanUndo() => _commands.All(command => command.CanUndo());

    public void Execute()
    {
        for (var index = 0; index < _commands.Count; index++)
            _commands[index].Execute();
    }

    public void Undo()
    {
        for (var index = _commands.Count - 1; index >= 0; index--)
            _commands[index].Undo();
    }
}
