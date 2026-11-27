using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>
/// EC-03 create-prefab transaction. The source subtree becomes the first
/// instance; undo removes the prefab file and restores the exact prior node
/// metadata, redo re-registers the same identity.
/// </summary>
public sealed class CreatePrefabCommand : IUndoableCommand
{
    private sealed record NodeMetadata(
        Guid? SourceId,
        string? LocalId,
        bool IsRoot,
        Dictionary<string, object?> Overrides);

    private readonly SceneDocument _document;
    private readonly SceneNode _source;
    private readonly PrefabCatalog _prefabs;
    private readonly string? _name;
    private readonly Dictionary<SceneNode, NodeMetadata> _before = new();
    private PrefabAsset? _asset;

    public CreatePrefabCommand(
        SceneDocument document,
        SceneNode source,
        PrefabCatalog prefabs,
        string? name = null)
    {
        _document = document ?? throw new ArgumentNullException(nameof(document));
        _source = source ?? throw new ArgumentNullException(nameof(source));
        _prefabs = prefabs ?? throw new ArgumentNullException(nameof(prefabs));
        _name = name;
        Capture();
    }

    public UiId Id => new("editor.create-prefab");
    public string Label => $"Create Prefab from {_source.Name}";
    public Guid ContextId => _document.ContextId;

    public PrefabAsset? Asset => _asset;

    public bool CanExecute()
        => _document.Contains(_source.Id)
           && !ReferenceEquals(_source, _document.Root)
           && _source.PrefabSourceId is null;

    public bool CanUndo()
        => _document.Contains(_source.Id) && _asset is not null;

    public void Execute()
    {
        if (_asset is null)
        {
            _asset = _prefabs.Create(_source, _name);
        }
        else
        {
            _prefabs.Register(_asset, save: true);
            PrefabCatalog.Link(_source, _asset.Id);
        }
    }

    public void Undo()
    {
        if (_asset is not null)
            _prefabs.Delete(_asset);

        foreach (var (node, metadata) in _before)
        {
            node.PrefabSourceId = metadata.SourceId;
            node.PrefabLocalId = metadata.LocalId;
            node.IsPrefabRoot = metadata.IsRoot;
            node.CopyPrefabOverridesFrom(metadata.Overrides);
        }
    }

    private void Capture()
    {
        foreach (var node in Traverse(_source))
        {
            _before[node] = new NodeMetadata(
                node.PrefabSourceId,
                node.PrefabLocalId,
                node.IsPrefabRoot,
                node.PrefabOverrides.ToDictionary(
                    pair => pair.Key,
                    pair => pair.Value,
                    StringComparer.Ordinal));
        }
    }

    private static IEnumerable<SceneNode> Traverse(SceneNode root)
    {
        yield return root;
        foreach (var descendant in root.Descendants())
            yield return descendant;
    }
}
