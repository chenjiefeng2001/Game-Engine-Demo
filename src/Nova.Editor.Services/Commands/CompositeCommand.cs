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
        _commands = Array.AsReadOnly(list);
    }

    public IReadOnlyList<IUndoableCommand> Commands => _commands;

    public UiId Id { get; } = new("editor.composite");
    public string Label { get; }
    public Guid ContextId { get; }

    public int Count => _commands.Count;

    public bool CanExecute() => _commands.All(command => command.CanExecute());

    public bool CanUndo() => _commands.All(command => command.CanUndo());

    public void Execute()
    {
        var completed = 0;
        try
        {
            for (; completed < _commands.Count; completed++)
                _commands[completed].Execute();
        }
        catch
        {
            var rollbackErrors = new List<Exception>();
            for (var index = completed - 1; index >= 0; index--)
            {
                try
                {
                    _commands[index].Undo();
                }
                catch (Exception ex)
                {
                    rollbackErrors.Add(ex);
                }
            }

            if (rollbackErrors.Count > 0)
                throw new AggregateException("composite command failed and rollback was incomplete", rollbackErrors);
            throw;
        }
    }

    public void Undo()
    {
        List<Exception>? errors = null;
        for (var index = _commands.Count - 1; index >= 0; index--)
        {
            try
            {
                _commands[index].Undo();
            }
            catch (Exception ex)
            {
                // One failing child must not prevent the remaining children from
                // being unwound; report all failures once the stack is drained.
                (errors ??= []).Add(ex);
            }
        }
        if (errors is not null)
            throw new AggregateException("composite command undo was incomplete", errors);
    }
}
