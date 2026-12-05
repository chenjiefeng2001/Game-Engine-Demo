using System.Text.Json;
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
        long? SourceRevision,
        bool IsRoot,
        Dictionary<string, object?> Overrides,
        string? SourceDigest,
        string? SourcePath,
        bool LegacySourceIdentity,
        string? NativeSyncState,
        NativePrefabInstance? NativePrefab,
        IReadOnlyDictionary<string, JsonElement> NativeComponents);

    private readonly SceneDocument _document;
    private readonly SceneNode _source;
    private readonly PrefabCatalog _prefabs;
    private readonly string? _name;
    private readonly Dictionary<SceneNode, NodeMetadata> _before = new();
    private readonly Dictionary<SceneNode, NodeMetadata> _created = new();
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
        Capture(_source, _before);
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
            Capture(_source, _created);
        }
        else
        {
            // Redo keeps the same asset object (and therefore its guid). Link
            // reassigns local ids and clears instance metadata, so reapply the
            // exact post-create source revision/path/digest captured earlier.
            _prefabs.Register(_asset, save: true);
            PrefabCatalog.Link(_source, _asset.Id);
            Restore(_created);
        }
    }

    public void Undo()
    {
        if (_asset is not null && !_prefabs.Delete(_asset))
        {
            throw new InvalidOperationException(
                $"undo create prefab: source file for '{_asset.Name}' could not be deleted "
                + $"({_asset.Error ?? "unknown error"}). Node metadata was left unchanged.");
        }

        Restore(_before);
    }

    private void Capture(SceneNode root, Dictionary<SceneNode, NodeMetadata> target)
    {
        target.Clear();
        foreach (var node in Traverse(root))
        {
            target[node] = new NodeMetadata(
                node.PrefabSourceId,
                node.PrefabLocalId,
                node.PrefabSourceRevision,
                node.IsPrefabRoot,
                node.PrefabOverrides.ToDictionary(
                    pair => pair.Key,
                    pair => pair.Value,
                    StringComparer.Ordinal),
                node.PrefabSourceDigest,
                node.PrefabSourcePath,
                node.PrefabLegacySourceIdentity,
                node.PrefabNativeSyncState,
                node.NativePrefab,
                node.CloneNativeComponents());
        }
    }

    private void Restore(Dictionary<SceneNode, NodeMetadata> snapshot)
    {
        foreach (var (node, metadata) in snapshot)
        {
            node.PrefabSourceId = metadata.SourceId;
            node.PrefabLocalId = metadata.LocalId;
            node.PrefabSourceRevision = metadata.SourceRevision;
            node.IsPrefabRoot = metadata.IsRoot;
            node.PrefabSourceDigest = metadata.SourceDigest;
            node.PrefabSourcePath = metadata.SourcePath;
            node.PrefabLegacySourceIdentity = metadata.LegacySourceIdentity;
            node.PrefabNativeSyncState = metadata.NativeSyncState;
            node.NativePrefab = metadata.NativePrefab;
            node.CopyPrefabOverridesFrom(metadata.Overrides);
            node.CopyNativeComponentsFrom(metadata.NativeComponents);
        }
    }

    private static IEnumerable<SceneNode> Traverse(SceneNode root)
    {
        yield return root;
        foreach (var descendant in root.Descendants())
            yield return descendant;
    }
}
