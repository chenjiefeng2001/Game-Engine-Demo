using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

public enum PrefabStateAction
{
    Apply,
    Revert,
    Unpack,
}

/// <summary>
/// EC-03 undoable Apply/Revert/Unpack transaction. It snapshots the instance and
/// template node states (including prefab metadata and override maps) so undo
/// restores the exact prior state, not just property values.
/// </summary>
public sealed class PrefabStateCommand : IUndoableCommand
{
    private sealed record NodeState(
        string Name,
        string[] Components,
        Dictionary<string, object?> Properties,
        Guid? SourceId,
        string? LocalId,
        long? SourceRevision,
        bool IsRoot,
        Dictionary<string, object?> Overrides,
        string? SourceDigest,
        string? SourcePath,
        bool LegacySourceIdentity,
        string? NativeSyncState,
        NativePrefabInstance? NativePrefab);

    private readonly SceneDocument _document;
    private readonly SceneNode _instanceRoot;
    private readonly PrefabAsset _asset;
    private readonly PrefabCatalog _catalog;
    private readonly PrefabStateAction _action;
    private readonly SceneNode _templateRootBefore;
    private readonly Dictionary<SceneNode, NodeState> _instanceBefore = new();
    private readonly Dictionary<SceneNode, NodeState> _templateBefore = new();

    public PrefabStateCommand(
        SceneDocument document,
        SceneNode instanceRoot,
        PrefabAsset asset,
        PrefabCatalog catalog,
        PrefabStateAction action)
    {
        _document = document ?? throw new ArgumentNullException(nameof(document));
        _instanceRoot = instanceRoot ?? throw new ArgumentNullException(nameof(instanceRoot));
        _asset = asset ?? throw new ArgumentNullException(nameof(asset));
        _catalog = catalog ?? throw new ArgumentNullException(nameof(catalog));
        _action = action;
        _templateRootBefore = _asset.Template;

        foreach (var node in Traverse(_instanceRoot))
            _instanceBefore[node] = Capture(node);
        foreach (var node in Traverse(_asset.Template))
            _templateBefore[node] = Capture(node);
    }

    public UiId Id => new("editor.prefab-state");
    public string Label => _action switch
    {
        PrefabStateAction.Apply => $"Apply {_asset.Name} overrides",
        PrefabStateAction.Revert => $"Revert {_asset.Name} overrides",
        _ => $"Unpack {_asset.Name}",
    };

    public Guid ContextId => _document.ContextId;
    public PrefabStateAction Action => _action;

    public bool CanExecute()
        => _document.Contains(_instanceRoot.Id) && !_asset.MissingSource;

    public bool CanUndo()
        => _document.Contains(_instanceRoot.Id);

    public void Execute()
    {
        switch (_action)
        {
            case PrefabStateAction.Apply:
                _catalog.ApplyOverrides(_instanceRoot, _asset);
                break;
            case PrefabStateAction.Revert:
                _catalog.RevertOverrides(_instanceRoot, _asset);
                break;
            case PrefabStateAction.Unpack:
                _catalog.Unpack(_instanceRoot);
                break;
        }
    }

    public void Undo()
    {
        foreach (var (node, state) in _instanceBefore)
            Restore(node, state);

        foreach (var (node, state) in _templateBefore)
            Restore(node, state);

        if (_action == PrefabStateAction.Apply)
        {
            // Apply replaces the template with an instance snapshot; undo must
            // put the previous template object back before saving so the old
            // child structure (not just node state) is restored.
            _asset.Template = _templateRootBefore;
            _catalog.Save(_asset);
        }
    }

    private static NodeState Capture(SceneNode node)
        => new(
            node.Name,
            node.Components.ToArray(),
            node.Properties.ToDictionary(
                pair => pair.Key,
                pair => pair.Value,
                StringComparer.Ordinal),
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
            node.NativePrefab);

    private static void Restore(SceneNode node, NodeState state)
    {
        node.Name = state.Name;
        node.SetComponents(state.Components);
        node.ClearProperties();
        foreach (var (key, value) in state.Properties)
            node.SetProperty(key, value);
        node.PrefabSourceId = state.SourceId;
        node.PrefabLocalId = state.LocalId;
        node.PrefabSourceRevision = state.SourceRevision;
        node.IsPrefabRoot = state.IsRoot;
        node.PrefabSourceDigest = state.SourceDigest;
        node.PrefabSourcePath = state.SourcePath;
        node.PrefabLegacySourceIdentity = state.LegacySourceIdentity;
        node.PrefabNativeSyncState = state.NativeSyncState;
        node.NativePrefab = state.NativePrefab;
        node.CopyPrefabOverridesFrom(state.Overrides);
    }

    private static IEnumerable<SceneNode> Traverse(SceneNode root)
    {
        yield return root;
        foreach (var descendant in root.Descendants())
            yield return descendant;
    }
}
