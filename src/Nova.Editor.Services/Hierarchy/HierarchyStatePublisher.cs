using Nova.Editor.Services.Model;
using Nova.UI;
using Nova.UI.Core.Hierarchy;

namespace Nova.Editor.Services.Hierarchy;

/// <summary>
/// Projects the scene tree into the UI state store as one stable-id record per
/// node. The panel consumes the resulting <see cref="UiStateChange"/> stream and
/// applies incremental upserts, so structural edits do not rebuild the tree.
/// </summary>
public sealed class HierarchyStatePublisher
{
    private readonly IUiStateStore _state;
    private int _resetSequence;

    public HierarchyStatePublisher(IUiStateStore state)
        => _state = state ?? throw new ArgumentNullException(nameof(state));

    /// <summary>Publishes a full snapshot and bumps <see cref="HierarchyUiKeys.ResetKey"/>.</summary>
    public void PublishAll(SceneDocument document)
    {
        ArgumentNullException.ThrowIfNull(document);

        _state.Set(
            new UiId(HierarchyUiKeys.ResetKey),
            "sequence",
            ++_resetSequence);

        PublishSubtree(document.Root, document);
    }

    /// <summary>Publishes a node and everything below it (add, undo of delete, move).</summary>
    public void PublishSubtree(SceneNode node, SceneDocument document)
    {
        ArgumentNullException.ThrowIfNull(node);
        ArgumentNullException.ThrowIfNull(document);

        PublishNode(node);
        foreach (var child in node.Children)
            PublishSubtree(child, document);
    }

    public void PublishNode(SceneNode node)
    {
        ArgumentNullException.ThrowIfNull(node);

        var record = CreateRecord(node);
        _state.Set(new UiId(HierarchyUiKeys.UiIdFor(record.Id)), HierarchyUiKeys.NodeKey, record);
    }

    /// <summary>Removes a node record. Descendants are removed by the consumer.</summary>
    public void RemoveSubtree(UiId id)
    {
        if (id.IsEmpty)
            return;

        _state.Remove(new UiId(HierarchyUiKeys.UiIdFor(id.Value)), HierarchyUiKeys.NodeKey);
    }

    public static HierarchyNodeRecord CreateRecord(SceneNode node)
    {
        ArgumentNullException.ThrowIfNull(node);

        var parent = node.Parent;
        return new HierarchyNodeRecord(
            node.Id.Value,
            node.Name,
            node.Type,
            parent?.Id.Value,
            parent?.IndexOf(node) ?? 0);
    }

    /// <summary>Depth-first snapshot of the whole document (seed for the panel).</summary>
    public static IEnumerable<HierarchyNodeRecord> Enumerate(SceneDocument document)
    {
        ArgumentNullException.ThrowIfNull(document);
        foreach (var node in document.AllNodes())
            yield return CreateRecord(node);
    }
}
