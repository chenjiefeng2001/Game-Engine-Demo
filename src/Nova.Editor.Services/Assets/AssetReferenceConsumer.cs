using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Services.Assets;

/// <summary>Undoable result of rewriting one consumer's reference graph.</summary>
public sealed record AssetReferenceRewriteResult(
    int ChangedCount,
    Action Undo,
    string? Error = null);

/// <summary>
/// A participant in a cross-domain asset move. Consumed by MoveAssetCommand so
/// every owner of a path is rewritten before the undo entry is recorded.
/// </summary>
public interface IAssetReferenceConsumer
{
    string Name { get; }
    bool CanHandle(AssetKind kind);
    AssetReferenceRewriteResult Rewrite(string oldRelativePath, string newRelativePath);
}

/// <summary>
/// Rewrites prefab templates on disk. A prefab stores a detached scene tree, so
/// moving a sprite/mesh/material/script without this consumer leaves the source
/// file pointing at a missing path even though the open scene looks correct.
/// </summary>
public sealed class PrefabReferenceConsumer : IAssetReferenceConsumer
{
    private readonly PrefabCatalog _prefabs;

    public PrefabReferenceConsumer(PrefabCatalog prefabs)
        => _prefabs = prefabs ?? throw new ArgumentNullException(nameof(prefabs));

    public string Name => "prefabs";

    public bool CanHandle(AssetKind kind)
        => kind is AssetKind.Image
            or AssetKind.Mesh
            or AssetKind.Material
            or AssetKind.Script
            or AssetKind.Wasm;

    public AssetReferenceRewriteResult Rewrite(
        string oldRelativePath,
        string newRelativePath)
    {
        var changes = new List<PrefabChange>();
        foreach (var prefab in _prefabs.Prefabs)
        {
            var prefabChanges = new List<NodeChange>();
            foreach (var node in Traverse(prefab.Template))
            {
                foreach (var key in AssetReferenceRewriter.ReferenceKeys)
                {
                    if (node.GetProperty(key) is not string value)
                        continue;
                    var rewritten = AssetReferenceRewriter.Rewrite(
                        value, oldRelativePath, newRelativePath);
                    if (string.Equals(rewritten, value, StringComparison.Ordinal))
                        continue;
                    prefabChanges.Add(new NodeChange(node, key, false, value));
                    node.SetProperty(key, rewritten);
                }

                foreach (var (key, value) in node.PrefabOverrides.ToArray())
                {
                    if (!key.StartsWith("property:", StringComparison.Ordinal)
                        || !AssetReferenceRewriter.IsReferenceKey(key["property:".Length..])
                        || value is not string text)
                    {
                        continue;
                    }

                    var rewritten = AssetReferenceRewriter.Rewrite(
                        text, oldRelativePath, newRelativePath);
                    if (string.Equals(rewritten, text, StringComparison.Ordinal))
                        continue;
                    prefabChanges.Add(new NodeChange(node, key, true, text));
                    node.SetPrefabOverride(key, rewritten);
                }
            }

            if (prefabChanges.Count > 0)
                changes.Add(new PrefabChange(prefab, prefabChanges));
        }

        if (changes.Count == 0)
            return new AssetReferenceRewriteResult(0, static () => { });

        foreach (var change in changes)
        {
            if (_prefabs.Save(change.Asset))
                continue;

            Restore(changes);
            return new AssetReferenceRewriteResult(
                0, static () => { },
                NovaStrings.Format(
                    "assets.error.prefab-save",
                    change.Asset.Error ?? string.Empty));
        }

        return new AssetReferenceRewriteResult(
            changes.Sum(change => change.Changes.Count),
            () =>
            {
                Restore(changes);
                foreach (var change in changes)
                    _prefabs.Save(change.Asset);
            });
    }

    private static void Restore(IReadOnlyList<PrefabChange> changes)
    {
        foreach (var change in changes)
        {
            foreach (var nodeChange in change.Changes)
            {
                if (nodeChange.IsOverride)
                    nodeChange.Node.SetPrefabOverride(nodeChange.Key, nodeChange.OldValue);
                else
                    nodeChange.Node.SetProperty(nodeChange.Key, nodeChange.OldValue);
            }
        }
    }

    private static IEnumerable<SceneNode> Traverse(SceneNode node)
    {
        yield return node;
        foreach (var child in node.Children)
        {
            foreach (var descendant in Traverse(child))
                yield return descendant;
        }
    }

    private sealed record PrefabChange(
        PrefabAsset Asset,
        IReadOnlyList<NodeChange> Changes);

    private sealed record NodeChange(
        SceneNode Node,
        string Key,
        bool IsOverride,
        string OldValue);
}
