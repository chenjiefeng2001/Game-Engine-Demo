using Nova.UI;

namespace Nova.UI.Core.Commands;

/// <summary>
/// Wraps a command so history provenance carries an agent:&lt;id&gt; actor tag
/// without changing the command's own behaviour or context.
/// </summary>
public sealed class AgentAttributedCommand : IUndoableCommand
{
    public AgentAttributedCommand(string actorTag, IUndoableCommand inner)
    {
        if (!AgentActorTags.IsAgent(actorTag))
            throw new ArgumentException(
                "Agent attributed commands require an agent:<id> actor tag.",
                nameof(actorTag));
        ArgumentNullException.ThrowIfNull(inner);
        ActorTag = actorTag;
        Inner = inner;
    }

    public IUndoableCommand Inner { get; }
    public UiId Id => Inner.Id;
    public string Label => Inner.Label;
    public Guid ContextId => Inner.ContextId;
    public string ActorTag { get; }

    public bool CanExecute() => Inner.CanExecute();
    public bool CanUndo() => Inner.CanUndo();
    public void Execute() => Inner.Execute();
    public void Undo() => Inner.Undo();
}
