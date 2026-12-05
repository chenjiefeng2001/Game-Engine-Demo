using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>
/// EC-01 attach-component transaction. The property set is supplied by the
/// component schema, so undo restores the exact pre-add value map and redo never
/// invents defaults.
/// </summary>
public sealed class AddComponentCommand : IUndoableCommand
{
    private readonly SceneDocument _document;
    private readonly SceneNode _node;
    private readonly string _componentType;
    private readonly PropertyDefinition[] _definitions;
    private readonly HashSet<string> _createdProperties = new(StringComparer.Ordinal);
    private readonly Dictionary<string, object?> _removedPropertyOverrides = new(StringComparer.Ordinal);
    private readonly bool _hadPrefabOverride;
    private readonly object? _oldPrefabOverride;

    public AddComponentCommand(
        SceneDocument document,
        SceneNode node,
        string componentType)
    {
        _document = document ?? throw new ArgumentNullException(nameof(document));
        _node = node ?? throw new ArgumentNullException(nameof(node));
        ArgumentException.ThrowIfNullOrWhiteSpace(componentType);

        _componentType = componentType;
        _definitions = [.. SceneNodeSchema.DefinitionsFor(componentType)];
        _hadPrefabOverride = node.PrefabOverrides.ContainsKey("component:" + componentType);
        _oldPrefabOverride = _hadPrefabOverride
            ? node.PrefabOverrides["component:" + componentType]
            : null;
    }

    public UiId Id => new("editor.add-component");
    public string Label => $"Add {_componentType}";

    public SceneNode Node => _node;
    public string ComponentType => _componentType;
    public Guid ContextId => _document.ContextId;

    public bool CanExecute()
        => _document.Contains(_node.Id)
           && !_node.HasComponent(_componentType)
           && _definitions.Length > 0;

    public bool CanUndo()
        => _document.Contains(_node.Id) && _node.HasComponent(_componentType);

    public void Execute()
    {
        _node.AttachComponent(_componentType);
        if (_node.IsPrefabInstance)
            _node.SetPrefabOverride("component:" + _componentType, true);
        _createdProperties.Clear();
        _removedPropertyOverrides.Clear();
        foreach (var definition in _definitions)
        {
            var overrideKey = "property:" + definition.Key;
            if (_node.PrefabOverrides.ContainsKey(overrideKey))
            {
                _removedPropertyOverrides[overrideKey] = _node.PrefabOverrides[overrideKey];
                _node.RemovePrefabOverride(overrideKey);
            }

            if (_node.HasProperty(definition.Key))
                continue;

            _node.SetProperty(definition.Key, definition.DefaultValue);
            _createdProperties.Add(definition.Key);
        }
    }

    public void Undo()
    {
        _node.DetachComponent(_componentType);
        if (_node.IsPrefabInstance)
        {
            if (_hadPrefabOverride)
                _node.SetPrefabOverride("component:" + _componentType, _oldPrefabOverride);
            else
                _node.RemovePrefabOverride("component:" + _componentType);
        }
        foreach (var key in _createdProperties)
        {
            // A later schema merge could share a key with another component; only
            // remove keys whose owner is no longer attached.
            if (!SceneNodeSchema.ForNode(_node).Any(property =>
                    string.Equals(property.Key, key, StringComparison.Ordinal)))
            {
                _node.RemoveProperty(key);
            }
        }

        foreach (var (key, value) in _removedPropertyOverrides)
            _node.SetPrefabOverride(key, value);
        _removedPropertyOverrides.Clear();
        _createdProperties.Clear();
    }
}
