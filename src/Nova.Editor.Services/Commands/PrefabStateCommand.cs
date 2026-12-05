using System.Text.Json;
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
        bool ActiveSelf,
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
        NativePrefabInstance? NativePrefab,
        IReadOnlyDictionary<string, JsonElement> NativeComponents);

    private sealed record ChildrenState(SceneNode Parent, SceneNode[] Children);

    private readonly SceneDocument _document;
    private readonly SceneNode _instanceRoot;
    private readonly PrefabAsset? _asset;
    private readonly PrefabCatalog _catalog;
    private readonly PrefabStateAction _action;
    private readonly SceneNode? _templateRootBefore;
    private readonly Dictionary<SceneNode, NodeState> _instanceBefore = new();
    private readonly Dictionary<SceneNode, NodeState> _templateBefore = new();
    private readonly List<ChildrenState> _instanceChildrenBefore = new();

    /// <param name="asset">
    /// The prefab source. Apply/Revert require it; Unpack only needs the
    /// instance, so callers may pass null for an imported instance whose prefab
    /// source is missing.
    /// </param>
    public PrefabStateCommand(
        SceneDocument document,
        SceneNode instanceRoot,
        PrefabAsset? asset,
        PrefabCatalog catalog,
        PrefabStateAction action)
    {
        _document = document ?? throw new ArgumentNullException(nameof(document));
        _instanceRoot = instanceRoot ?? throw new ArgumentNullException(nameof(instanceRoot));
        _asset = asset;
        _catalog = catalog ?? throw new ArgumentNullException(nameof(catalog));
        _action = action;
        _templateRootBefore = asset?.Template;

        foreach (var node in Traverse(_instanceRoot))
        {
            _instanceBefore[node] = Capture(node);
            _instanceChildrenBefore.Add(new ChildrenState(node, node.Children.ToArray()));
        }
        if (asset is not null)
        {
            foreach (var node in Traverse(asset.Template))
                _templateBefore[node] = Capture(node);
        }
    }

    public UiId Id => new("editor.prefab-state");
    public string Label => _action switch
    {
        PrefabStateAction.Apply => $"Apply {(_asset?.Name ?? _instanceRoot.Name)} overrides",
        PrefabStateAction.Revert => $"Revert {(_asset?.Name ?? _instanceRoot.Name)} overrides",
        _ => $"Unpack {_asset?.Name ?? _instanceRoot.Name}",
    };

    public Guid ContextId => _document.ContextId;
    public PrefabStateAction Action => _action;

    public bool CanExecute()
        => _document.Contains(_instanceRoot.Id)
           && (_action == PrefabStateAction.Unpack
               || (_asset is not null && !_asset.MissingSource));

    public bool CanUndo()
        => _document.Contains(_instanceRoot.Id);

    public void Execute()
    {
        switch (_action)
        {
            case PrefabStateAction.Apply:
                if (_asset is null)
                    throw new InvalidOperationException("apply prefab: the prefab source is unavailable");
                _catalog.ApplyOverrides(_instanceRoot, _asset);
                break;
            case PrefabStateAction.Revert:
                if (_asset is null)
                    throw new InvalidOperationException("revert prefab: the prefab source is unavailable");
                _catalog.RevertOverrides(_instanceRoot, _asset);
                // Revert can attach freshly cloned template children directly;
                // make sure the document's id index knows them.
                _document.EnsureIndexed(_instanceRoot);
                break;
            case PrefabStateAction.Unpack:
                // No template is needed: unpack only strips prefab identity.
                _catalog.Unpack(_instanceRoot);
                break;
        }
    }

    public void Undo()
    {
        if (_action == PrefabStateAction.Apply)
        {
            if (_asset is null || _templateRootBefore is null)
                throw new InvalidOperationException(
                    "undo apply prefab: the prefab source is unavailable");

            // Write the old template first. A failed save must not swap the
            // in-memory template for one that is not on disk, and the thrown
            // exception surfaces the compensation failure to the caller (the
            // history entry is deliberately not consumed).
            var candidate = new PrefabAsset(
                _asset.Id, _asset.Name, _asset.RelativePath, _templateRootBefore)
            {
                FullPath = _asset.FullPath,
            };
            if (!_catalog.Save(candidate))
            {
                throw new InvalidOperationException(
                    $"undo apply '{_asset.Name}' failed: prefab source could not be saved "
                    + $"({candidate.Error ?? "unknown error"}). "
                    + "The in-memory state still reflects the applied template.");
            }

            _asset.Template = _templateRootBefore;
            _asset.Revision = candidate.Revision;
            _asset.FullPath = candidate.FullPath;
            _asset.MissingSource = candidate.MissingSource;
            _asset.Error = candidate.Error;
        }

        // Structural revert may have added/removed/reordered children. Put the
        // original tree back before restoring node state.
        RestoreInstanceStructure();
        _document.EnsureIndexed(_instanceRoot);

        foreach (var (node, state) in _instanceBefore)
            Restore(node, state);

        foreach (var (node, state) in _templateBefore)
            Restore(node, state);
    }

    private void RestoreInstanceStructure()
    {
        foreach (var (parent, children) in _instanceChildrenBefore)
        {
            foreach (var child in parent.Children.ToArray())
            {
                if (!children.Contains(child))
                    parent.RemoveChild(child);
            }

            foreach (var child in children)
            {
                if (ReferenceEquals(child.Parent, parent))
                    parent.RemoveChild(child);
            }

            foreach (var child in children)
                parent.AddChild(child);
        }
    }

    private static NodeState Capture(SceneNode node)
        => new(
            node.Name,
            node.ActiveSelf,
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
            node.NativePrefab,
            node.CloneNativeComponents());

    private static void Restore(SceneNode node, NodeState state)
    {
        node.Name = state.Name;
        node.ActiveSelf = state.ActiveSelf;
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
        node.CopyNativeComponentsFrom(state.NativeComponents);
    }

    private static IEnumerable<SceneNode> Traverse(SceneNode root)
    {
        yield return root;
        foreach (var descendant in root.Descendants())
            yield return descendant;
    }
}
