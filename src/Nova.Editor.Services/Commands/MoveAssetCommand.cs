using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>
/// EC-02 move/rename transaction across domains: the file moves inside the asset
/// catalog (keeping its GUID) and every managed scene reference that pointed at
/// the old relative path is rewritten in the same undo entry. Undo restores the
/// references first and then moves the file back, so the two never disagree.
/// </summary>
public sealed class MoveAssetCommand : IUndoableCommand
{
    /// <summary>One rewritten reference, recorded so undo can publish it again.</summary>
    public sealed record ReferenceChange(
        UiId NodeId,
        string Key,
        bool IsPrefabOverride,
        object? OldValue,
        object? NewValue);

    private readonly SceneDocument _document;
    private readonly AssetCatalog _catalog;
    private readonly AssetRecord _record;
    private readonly string _oldRelativePath;
    private readonly string _newRelativePath;
    private readonly List<ReferenceChange> _changes = new();
    private readonly IReadOnlyList<IAssetReferenceConsumer> _consumers;
    private readonly List<Action> _consumerUndos = new();

    public MoveAssetCommand(
        SceneDocument document,
        AssetCatalog catalog,
        AssetRecord record,
        string newRelativePath,
        IEnumerable<IAssetReferenceConsumer>? consumers = null)
    {
        _document = document ?? throw new ArgumentNullException(nameof(document));
        _catalog = catalog ?? throw new ArgumentNullException(nameof(catalog));
        _record = record ?? throw new ArgumentNullException(nameof(record));
        ArgumentException.ThrowIfNullOrWhiteSpace(newRelativePath);

        _oldRelativePath = record.RelativePath;
        _newRelativePath = newRelativePath.Replace('\\', '/').Trim('/');
        _consumers = consumers?.ToArray() ?? Array.Empty<IAssetReferenceConsumer>();
    }

    public UiId Id => new("editor.move-asset");
    public string Label => $"Move asset {_oldRelativePath} -> {_newRelativePath}";
    public Guid ContextId => _document.ContextId;

    public string OldRelativePath => _oldRelativePath;
    public string NewRelativePath => _newRelativePath;

    /// <summary>References rewritten by the most recent Execute.</summary>
    public IReadOnlyList<ReferenceChange> Changes => _changes;

    /// <summary>References rewritten in prefab sources by the most recent Execute.</summary>
    public int ConsumerChangedCount { get; private set; }

    public bool CanExecute()
        => _oldRelativePath.Length > 0
           && _newRelativePath.Length > 0
           && !string.Equals(_oldRelativePath, _newRelativePath, StringComparison.Ordinal)
           && (_catalog.FindByRelativePath(_oldRelativePath) is not null
               || _catalog.FindByRelativePath(_newRelativePath) is not null);

    public bool CanUndo()
        => _changes.Count > 0
           || ConsumerChangedCount > 0
           || _catalog.FindByRelativePath(_newRelativePath) is not null;

    public void Execute()
    {
        if (!_catalog.Move(_record, _newRelativePath))
        {
            throw new InvalidOperationException(
                $"could not move '{_oldRelativePath}' to '{_newRelativePath}'");
        }

        _changes.Clear();
        _consumerUndos.Clear();
        ConsumerChangedCount = 0;
        foreach (var node in _document.AllNodes())
        {
            var before = Snapshot(node);
            if (AssetReferenceRewriter.RewriteNode(node, _oldRelativePath, _newRelativePath) == 0)
                continue;
            Collect(node, before);
        }

        try
        {
            foreach (var consumer in _consumers)
            {
                if (!consumer.CanHandle(_record.Kind))
                    continue;

                var result = consumer.Rewrite(_oldRelativePath, _newRelativePath);
                if (result.Error is { Length: > 0 } error)
                    throw new InvalidOperationException(
                        $"{consumer.Name}: {error}");
                ConsumerChangedCount += result.ChangedCount;
                _consumerUndos.Add(result.Undo);
            }
        }
        catch
        {
            // The file has already moved and the scene may have been rewritten.
            // Roll the whole transaction back before surfacing the failure so
            // the history never records a half-applied move.
            Undo();
            throw;
        }
    }

    public void Undo()
    {
        foreach (var change in _changes)
        {
            var node = _document.Find(change.NodeId);
            if (node is null) continue;
            if (change.IsPrefabOverride)
                node.SetPrefabOverride(change.Key, change.OldValue);
            else
                node.SetProperty(change.Key, change.OldValue);
        }

        foreach (var undo in _consumerUndos)
            undo();

        if (!_catalog.Move(_record, _oldRelativePath))
        {
            throw new InvalidOperationException(
                $"could not move '{_newRelativePath}' back to '{_oldRelativePath}'");
        }

        // Keep _changes/_consumerUndos: the workspace publishes the restored
        // values from this list, and a redo recomputes them from scratch.
    }

    private static Dictionary<string, object?> Snapshot(SceneNode node)
    {
        var snapshot = new Dictionary<string, object?>(StringComparer.Ordinal);
        foreach (var key in AssetReferenceRewriter.ReferenceKeys)
        {
            if (node.HasProperty(key))
                snapshot[key] = node.GetProperty(key);
        }

        foreach (var (key, value) in node.PrefabOverrides)
        {
            if (IsTrackedOverride(key))
                snapshot[key] = value;
        }

        return snapshot;
    }

    private void Collect(SceneNode node, Dictionary<string, object?> before)
    {
        foreach (var (key, oldValue) in before)
        {
            var isOverride = IsTrackedOverride(key);
            var newValue = isOverride
                ? node.PrefabOverrides.GetValueOrDefault(key)
                : node.GetProperty(key);
            if (Equals(oldValue, newValue)) continue;
            _changes.Add(new ReferenceChange(node.Id, key, isOverride, oldValue, newValue));
        }
    }

    private static bool IsTrackedOverride(string overrideKey)
        => overrideKey.StartsWith("property:", StringComparison.Ordinal)
           && AssetReferenceRewriter.IsReferenceKey(overrideKey["property:".Length..]);
}
