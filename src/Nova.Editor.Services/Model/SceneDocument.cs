using System.Collections.ObjectModel;
using Nova.UI;

namespace Nova.Editor.Services.Model;

/// <summary>
/// Source of truth for the editor scene. The UI never mutates nodes directly;
/// undoable commands call these methods.
/// </summary>
public sealed class SceneDocument
{
    private readonly Dictionary<UiId, SceneNode> _index = new();
    private readonly List<SceneNode> _roots = new();
    private readonly ReadOnlyCollection<SceneNode> _rootsView;
    private long _revision = 1;

    public event EventHandler? Changed;
    public event EventHandler? TopologyChanged;

    public SceneDocument(SceneNode root, Guid? contextId = null)
    {
        Root = root ?? throw new ArgumentNullException(nameof(root));
        if (root.Parent is not null) throw new InvalidOperationException("Root already has a parent.");
        ContextId = contextId ?? Guid.NewGuid();
        _roots.Add(root);
        _rootsView = _roots.AsReadOnly();
        RegisterTree(root);
    }

    /// <summary>Opaque token used to reject commands from another document/workspace.</summary>
    public Guid ContextId { get; }
    public long Revision => _revision;

    public void MarkChanged()
    {
        _revision++;
        Changed?.Invoke(this, EventArgs.Empty);
    }

    public SceneNode Root { get; }
    public IReadOnlyList<SceneNode> Roots => _rootsView;

    public SceneNode? Find(UiId id) => _index.TryGetValue(id, out var node) ? node : null;

    public bool Contains(UiId id) => _index.ContainsKey(id);

    /// <summary>
    /// Idempotently registers a subtree that a command attached directly to a
    /// node (for example structural prefab revert). Nodes already indexed by
    /// this exact reference are skipped; a different node claiming the same id
    /// is rejected. No topology event is raised: attaching the tree is the
    /// command's responsibility, this only makes <see cref="Find"/> see it.
    /// </summary>
    public void EnsureIndexed(SceneNode node)
    {
        ArgumentNullException.ThrowIfNull(node);

        var pending = new List<SceneNode>();
        var subtreeIds = new HashSet<UiId>();
        foreach (var item in node.Descendants().Prepend(node))
        {
            if (!subtreeIds.Add(item.Id))
                throw new InvalidOperationException($"Duplicate node id '{item.Id}' in subtree.");
            if (_index.TryGetValue(item.Id, out var indexed))
            {
                if (!ReferenceEquals(indexed, item))
                    throw new InvalidOperationException(
                        $"Node id '{item.Id}' is already registered to a different node.");
                continue;
            }
            pending.Add(item);
        }

        foreach (var item in pending)
            _index.Add(item.Id, item);
    }

    public void AddNode(SceneNode parent, SceneNode node, int? index = null)
    {
        AddNodeCore(parent, node, index);
        TopologyChanged?.Invoke(this, EventArgs.Empty);
    }

    private void AddNodeCore(SceneNode parent, SceneNode node, int? index)
    {
        if (!_index.TryGetValue(parent.Id, out var indexedParent) ||
            !ReferenceEquals(indexedParent, parent))
            throw new InvalidOperationException($"Parent '{parent.Id}' is not in this document.");
        var subtree = node.Descendants().Prepend(node).ToArray();
        var subtreeIds = new HashSet<UiId>();
        foreach (var item in subtree)
        {
            if (!subtreeIds.Add(item.Id) || _index.ContainsKey(item.Id))
                throw new InvalidOperationException($"Node '{item.Id}' already exists in this document.");
        }

        parent.AddChild(node, index);
        RegisterTree(node);
    }

    public void RemoveNode(SceneNode node)
    {
        RemoveNodeCore(node);
        TopologyChanged?.Invoke(this, EventArgs.Empty);
    }

    private void RemoveNodeCore(SceneNode node)
    {
        if (ReferenceEquals(node, Root))
            throw new InvalidOperationException("The document root cannot be removed.");
        if (!_index.TryGetValue(node.Id, out var indexedNode) ||
            !ReferenceEquals(indexedNode, node))
            throw new InvalidOperationException($"Node '{node.Id}' is not in this document.");
        if (node.Parent is null)
            throw new InvalidOperationException($"Node '{node.Id}' is not attached.");

        node.Parent.RemoveChild(node);
        UnregisterTree(node);
    }

    /// <summary>
    /// Reparents or reorders a node. Rejects cycles and moves of the root; the
    /// node keeps its identity, so undo restores it by moving it back.
    /// </summary>
    public void MoveNode(SceneNode node, SceneNode newParent, int index)
    {
        ArgumentNullException.ThrowIfNull(node);
        ArgumentNullException.ThrowIfNull(newParent);

        if (ReferenceEquals(node, Root))
            throw new InvalidOperationException("The document root cannot be moved.");
        if (!_index.TryGetValue(node.Id, out var indexedNode) ||
            !ReferenceEquals(indexedNode, node))
            throw new InvalidOperationException($"Node '{node.Id}' is not in this document.");
        if (!_index.TryGetValue(newParent.Id, out var indexedParent) ||
            !ReferenceEquals(indexedParent, newParent))
            throw new InvalidOperationException($"Parent '{newParent.Id}' is not in this document.");
        if (ReferenceEquals(node, newParent) || node.IsAncestorOf(newParent))
            throw new InvalidOperationException("A node cannot be moved into its own subtree.");
        if (node.Parent is null)
            throw new InvalidOperationException($"Node '{node.Id}' is not attached.");

        var oldParent = node.Parent;
        var oldIndex = oldParent.IndexOf(node);
        var targetIndex = index;
        if (ReferenceEquals(oldParent, newParent) && oldIndex >= 0 && targetIndex > oldIndex)
            targetIndex--;

        RemoveNodeCore(node);
        AddNodeCore(newParent, node, targetIndex);
        TopologyChanged?.Invoke(this, EventArgs.Empty);
    }

    public IEnumerable<SceneNode> AllNodes()
    {
        foreach (var root in _roots)
        {
            yield return root;
            foreach (var descendant in root.Descendants())
                yield return descendant;
        }
    }

    private void RegisterTree(SceneNode node)
    {
        if (!_index.TryAdd(node.Id, node))
            throw new InvalidOperationException($"Duplicate node id '{node.Id}'.");
        foreach (var child in node.Children)
            RegisterTree(child);
    }

    private void UnregisterTree(SceneNode node)
    {
        _index.Remove(node.Id);
        foreach (var child in node.Children)
            UnregisterTree(child);
    }
}
