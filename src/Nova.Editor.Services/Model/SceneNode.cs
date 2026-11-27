using Nova.UI;

namespace Nova.Editor.Services.Model;

/// <summary>
/// Mutable scene node owned by the editor document. Identity is stable for the
/// lifetime of the document; display indexes are never used as identity.
/// </summary>
public sealed class SceneNode
{
    private readonly Dictionary<string, object?> _properties = new(StringComparer.Ordinal);
    private readonly Dictionary<string, object?> _prefabOverrides = new(StringComparer.Ordinal);
    private readonly List<SceneNode> _children = new();
    private readonly List<string> _components = new();

    public SceneNode(UiId id, string name, string type)
    {
        if (id.IsEmpty) throw new ArgumentException("SceneNode requires a stable id.", nameof(id));
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        ArgumentException.ThrowIfNullOrWhiteSpace(type);

        Id = id;
        Name = name;
        Type = type;
    }

    public UiId Id { get; }
    public string Name { get; set; }
    public string Type { get; }
    public SceneNode? Parent { get; private set; }

    public IReadOnlyList<SceneNode> Children => _children;
    public IReadOnlyDictionary<string, object?> Properties => _properties;

    /// <summary>
    /// Ordered component contract type ids attached to this node. Transform is
    /// first when present; ordering is display order for the Inspector.
    /// </summary>
    public IReadOnlyList<string> Components => _components;

    public bool HasComponent(string typeId)
        => _components.Contains(typeId, StringComparer.Ordinal);

    /// <summary>Attaches a component contract type; duplicates are rejected.</summary>
    public void AttachComponent(string typeId)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(typeId);
        if (HasComponent(typeId))
            throw new InvalidOperationException($"Node '{Id}' already has component '{typeId}'.");
        _components.Add(typeId);
    }

    /// <summary>Detaches a component contract type; false when it was absent.</summary>
    public bool DetachComponent(string typeId)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(typeId);
        return _components.Remove(typeId);
    }

    /// <summary>Reinserts a detached component at its previous display index.</summary>
    public void InsertComponent(int index, string typeId)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(typeId);
        if (HasComponent(typeId))
            throw new InvalidOperationException($"Node '{Id}' already has component '{typeId}'.");
        if (index < 0 || index >= _components.Count)
            _components.Add(typeId);
        else
            _components.Insert(index, typeId);
    }

    // Prefab instance metadata (EC-03). A template node has PrefabLocalId only;
    // an instance node additionally carries PrefabSourceId. The instance root is
    // the only node with IsPrefabRoot = true.
    public Guid? PrefabSourceId { get; set; }
    public string? PrefabLocalId { get; set; }
    public long? PrefabSourceRevision { get; set; }
    public bool IsPrefabRoot { get; set; }
    public bool IsPrefabInstance => PrefabSourceId.HasValue;

    // Native scene v2 prefab source identity (P8). Managed authoring does not
    // need these to edit, but a native scene imported by the editor must keep
    // them so a re-save can describe the same prefab source instead of silently
    // downgrading it to a legacy identity.
    public string? PrefabSourceDigest { get; set; }
    public string? PrefabSourcePath { get; set; }
    public bool PrefabLegacySourceIdentity { get; set; }

    // Native sync state that has no managed counterpart yet
    // ("overrides", "apply_pending", "recovery_required" or "conflict").
    public string? PrefabNativeSyncState { get; set; }

    /// <summary>
    /// Verbatim native scene v2 prefab envelope (local id map, override records
    /// and reconciliation) for an imported instance. Managed prefab authoring
    /// keeps its own model; this exists so a native scene can be edited and
    /// re-projected without silently flattening its prefab metadata.
    /// </summary>
    public NativePrefabInstance? NativePrefab { get; set; }
    public IReadOnlyDictionary<string, object?> PrefabOverrides => _prefabOverrides;
    public int PrefabOverrideCount => _prefabOverrides.Count;

    public void SetPrefabOverride(string key, object? value)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(key);
        _prefabOverrides[key] = value;
    }

    public bool RemovePrefabOverride(string key) => _prefabOverrides.Remove(key);

    public void ClearPrefabOverrides() => _prefabOverrides.Clear();

    public void CopyPrefabOverridesFrom(IReadOnlyDictionary<string, object?> source)
    {
        _prefabOverrides.Clear();
        foreach (var (key, value) in source)
            _prefabOverrides[key] = value;
    }

    public bool IsAttached => Parent is not null;

    public void AddChild(SceneNode child, int? index = null)
    {
        ArgumentNullException.ThrowIfNull(child);
        if (ReferenceEquals(child, this)) throw new InvalidOperationException("A node cannot parent itself.");
        if (child.Parent is not null)
            throw new InvalidOperationException($"Node '{child.Id}' already has a parent.");

        child.Parent = this;
        if (index.HasValue && index.Value >= 0 && index.Value < _children.Count)
            _children.Insert(index.Value, child);
        else
            _children.Add(child);
    }

    public bool RemoveChild(SceneNode child)
    {
        if (!_children.Remove(child)) return false;
        child.Parent = null;
        return true;
    }

    public int IndexOf(SceneNode child) => _children.IndexOf(child);

    /// <summary>True when this node sits above <paramref name="other"/> in the tree.</summary>
    public bool IsAncestorOf(SceneNode other)
    {
        ArgumentNullException.ThrowIfNull(other);
        var parent = other.Parent;
        while (parent is not null)
        {
            if (ReferenceEquals(parent, this))
                return true;
            parent = parent.Parent;
        }

        return false;
    }

    public object? GetProperty(string key)
        => _properties.TryGetValue(key, out var value) ? value : null;

    public void SetProperty(string key, object? value)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(key);
        _properties[key] = value;
    }

    public bool HasProperty(string key) => _properties.ContainsKey(key);

    public bool RemoveProperty(string key) => _properties.Remove(key);

    public void ClearProperties() => _properties.Clear();

    /// <summary>Replaces the component contract list (prefab revert/apply).</summary>
    public void SetComponents(IEnumerable<string> types)
    {
        ArgumentNullException.ThrowIfNull(types);
        _components.Clear();
        foreach (var type in types)
        {
            ArgumentException.ThrowIfNullOrWhiteSpace(type);
            if (!_components.Contains(type, StringComparer.Ordinal))
                _components.Add(type);
        }
    }

    public IEnumerable<SceneNode> Descendants()
    {
        foreach (var child in _children)
        {
            yield return child;
            foreach (var descendant in child.Descendants())
                yield return descendant;
        }
    }
}
