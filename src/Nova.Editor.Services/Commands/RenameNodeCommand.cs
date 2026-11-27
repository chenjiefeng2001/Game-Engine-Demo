using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>Renames a node (F2 / context menu) with full undo support.</summary>
public sealed class RenameNodeCommand : IUndoableCommand
{
    private readonly SceneDocument _document;
    private readonly SceneNode _node;
    private readonly string _newName;
    private string _oldName = string.Empty;

    public RenameNodeCommand(SceneDocument document, SceneNode node, string newName)
    {
        _document = document ?? throw new ArgumentNullException(nameof(document));
        _node = node ?? throw new ArgumentNullException(nameof(node));
        _newName = newName?.Trim() ?? string.Empty;
    }

    public UiId Id => new("editor.rename-node");
    public string Label => $"Rename {_oldName}";
    public SceneNode Node => _node;
    public Guid ContextId => _document.ContextId;

    public bool CanExecute()
        => _document.Contains(_node.Id)
           && _newName.Length > 0
           && !string.Equals(_newName, _node.Name, StringComparison.Ordinal);

    public bool CanUndo() => _document.Contains(_node.Id);

    public void Execute()
    {
        _oldName = _node.Name;
        _node.Name = _newName;
    }

    public void Undo()
    {
        if (_oldName.Length > 0)
            _node.Name = _oldName;
    }
}
