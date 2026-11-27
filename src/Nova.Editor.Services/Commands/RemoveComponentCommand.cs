using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>
/// EC-01 detach-component transaction. Captures the component's display index
/// and every owned property value so undo restores the exact card order and
/// values instead of re-seeding schema defaults.
/// </summary>
public sealed class RemoveComponentCommand : IUndoableCommand
{
    private readonly SceneDocument _document;
    private readonly SceneNode _node;
    private readonly string _componentType;
    private readonly PropertyDefinition[] _definitions;
    private readonly Dictionary<string, object?> _removedValues = new(StringComparer.Ordinal);
    private readonly bool _hadPrefabOverride;
    private readonly object? _oldPrefabOverride;
    private int _index;

    public RemoveComponentCommand(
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

    public UiId Id => new("editor.remove-component");
    public string Label => $"Remove {_componentType}";

    public SceneNode Node => _node;
    public string ComponentType => _componentType;
    public Guid ContextId => _document.ContextId;

    public bool CanExecute()
        => _document.Contains(_node.Id)
           && _node.HasComponent(_componentType)
           && _definitions.Length > 0;

    public bool CanUndo()
        => _document.Contains(_node.Id) && !_node.HasComponent(_componentType);

    public void Execute()
    {
        _index = _node.Components
            .Select((component, index) => (component, index))
            .FirstOrDefault(pair => string.Equals(
                pair.component, _componentType, StringComparison.Ordinal)).index;
        _removedValues.Clear();

        foreach (var definition in _definitions)
        {
            if (!_node.HasProperty(definition.Key))
                continue;

            _removedValues[definition.Key] = _node.GetProperty(definition.Key);
            _node.RemoveProperty(definition.Key);
        }

        _node.DetachComponent(_componentType);
        if (_node.IsPrefabInstance)
            _node.SetPrefabOverride("component:" + _componentType, false);
    }

    public void Undo()
    {
        _node.InsertComponent(_index, _componentType);
        foreach (var (key, value) in _removedValues)
            _node.SetProperty(key, value);
        if (_node.IsPrefabInstance)
        {
            if (_hadPrefabOverride)
                _node.SetPrefabOverride("component:" + _componentType, _oldPrefabOverride);
            else
                _node.RemovePrefabOverride("component:" + _componentType);
        }
    }
}
