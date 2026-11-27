using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>
/// Reparents (or reorders) a node and restores its previous parent + index on
/// undo. Cycle prevention is enforced by the workspace before the command is
/// created and again by <see cref="SceneDocument.MoveNode"/>.
/// </summary>
public sealed class MoveNodeCommand : IUndoableCommand
{
    private readonly SceneDocument _document;
    private readonly SceneNode _node;
    private readonly SceneNode _newParent;
    private readonly int _newIndex;

    private SceneNode? _oldParent;
    private int _oldIndex;

    public MoveNodeCommand(
        SceneDocument document,
        SceneNode node,
        SceneNode newParent,
        int newIndex)
    {
        _document = document ?? throw new ArgumentNullException(nameof(document));
        _node = node ?? throw new ArgumentNullException(nameof(node));
        _newParent = newParent ?? throw new ArgumentNullException(nameof(newParent));
        _newIndex = newIndex;
    }

    public UiId Id => new("editor.move-node");
    public string Label => $"Move {_node.Name}";
    public SceneNode Node => _node;
    public Guid ContextId => _document.ContextId;

    public bool CanExecute()
        => _document.Contains(_node.Id)
           && _document.Contains(_newParent.Id)
           && !ReferenceEquals(_node, _document.Root)
           && !ReferenceEquals(_node, _newParent)
           && !_node.IsAncestorOf(_newParent);

    public bool CanUndo() => _document.Contains(_node.Id) && _oldParent is not null;

    public void Execute()
    {
        _oldParent = _node.Parent;
        _oldIndex = _oldParent?.IndexOf(_node) ?? 0;
        _document.MoveNode(_node, _newParent, _newIndex);
    }

    public void Undo()
    {
        if (_oldParent is null)
            return;

        _document.MoveNode(_node, _oldParent, _oldIndex);
    }
}
