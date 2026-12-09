using System.Globalization;
using System.Text.Json;
using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>
/// EC-01 detach-component transaction. Captures the component's display index,
/// opaque native payload and every owned property value so undo restores the
/// exact card order and values instead of re-seeding schema defaults.
/// </summary>
public sealed class RemoveComponentCommand : IUndoableCommand
{
    private sealed record NativeOverrideOwner(SceneNode Root, NativePrefabInstance Original);

    private readonly SceneDocument _document;
    private readonly SceneNode _node;
    private readonly string _componentType;
    private readonly PropertyDefinition[] _definitions;
    private readonly Dictionary<string, object?> _removedValues = new(StringComparer.Ordinal);
    private readonly Dictionary<string, object?> _removedPropertyOverrides = new(StringComparer.Ordinal);
    private readonly bool _hadPrefabOverride;
    private readonly object? _oldPrefabOverride;
    private static readonly string[] SpriteNativeStateKeys =
    [
        "native.spriteGuid",
        "native.spriteVisible",
        "native.spriteLayer",
        "native.spriteVisibilityManaged",
        "native.spriteLayerManaged",
        "native.spriteAssetManaged",
    ];

    // Script is entity-level native state, not a native component payload, so
    // detaching the card must clear the unresolved native GUID too. Otherwise
    // the projection keeps the script bound after the user removed it.
    private static readonly string[] ScriptNativeStateKeys =
    [
        "native.scriptGuid",
        "native.scriptAssetManaged",
    ];

    // Mesh/MeshRenderer own separate managed-ownership flags even though both
    // project onto the native Mesh component.
    private static readonly string[] MeshNativeStateKeys = ["native.meshAssetManaged"];
    private static readonly string[] MeshRendererNativeStateKeys = ["native.meshRendererAssetManaged"];

    private readonly Dictionary<string, object?> _removedNativeState = new(StringComparer.Ordinal);
    private readonly List<NativeOverrideOwner> _prunedOverrideOwners = new();
    private bool _hadNativeComponent;
    private string? _removedNativeType;
    private JsonElement? _removedNativeComponent;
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
        _removedPropertyOverrides.Clear();
        _removedNativeState.Clear();
        _prunedOverrideOwners.Clear();
        _removedNativeType = NativeComponentType(_componentType);
        // Mesh and the legacy MeshRenderer alias both project onto the native
        // Mesh component, so the payload and its override records must only be
        // dropped once no attached component still needs them.
        var nativeTypeShared = _removedNativeType is { } sharedType
            && _node.Components.Any(component =>
                !string.Equals(component, _componentType, StringComparison.Ordinal)
                && string.Equals(NativeComponentType(component), sharedType, StringComparison.Ordinal));
        _hadNativeComponent = _removedNativeType is { } nativeType
            && !nativeTypeShared
            && _node.NativeComponents.ContainsKey(nativeType);
        _removedNativeComponent = _hadNativeComponent
            ? _node.CloneNativeComponent(_removedNativeType!)
            : null;

        // Native prefab override records live on the owning instance root, not
        // on the node they describe. Prune the envelope there so a later native
        // projection cannot resurrect records for a component that no longer
        // exists (SceneProjectionSerializer only filters by mapped local id).
        if (!nativeTypeShared && _removedNativeType is { } overrideType)
            PruneNativeOverrides(overrideType);

        if (_hadNativeComponent)
            _node.RemoveNativeComponent(_removedNativeType!);
        foreach (var key in NativeStateKeys(_componentType))
        {
            if (!_node.HasProperty(key))
                continue;
            _removedNativeState[key] = _node.GetProperty(key);
            _node.RemoveProperty(key);
        }

        foreach (var definition in _definitions)
        {
            var overrideKey = "property:" + definition.Key;
            if (_node.PrefabOverrides.ContainsKey(overrideKey))
            {
                _removedPropertyOverrides[overrideKey] = _node.PrefabOverrides[overrideKey];
                _node.RemovePrefabOverride(overrideKey);
            }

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
        if (_hadNativeComponent
            && _removedNativeType is { } nativeType
            && _removedNativeComponent is { } nativeComponent)
        {
            _node.SetNativeComponent(nativeType, nativeComponent);
        }
        foreach (var (key, value) in _removedNativeState)
            _node.SetProperty(key, value);
        foreach (var (key, value) in _removedValues)
            _node.SetProperty(key, value);
        foreach (var (key, value) in _removedPropertyOverrides)
            _node.SetPrefabOverride(key, value);
        if (_node.IsPrefabInstance)
        {
            if (_hadPrefabOverride)
                _node.SetPrefabOverride("component:" + _componentType, _oldPrefabOverride);
            else
                _node.RemovePrefabOverride("component:" + _componentType);
        }

        // Restore the exact original envelope object (including every record)
        // for each captured instance root. Nested roots are handled per node.
        foreach (var (root, original) in _prunedOverrideOwners)
            root.NativePrefab = original;
    }

    private void PruneNativeOverrides(string nativeType)
    {
        if (string.IsNullOrWhiteSpace(_node.PrefabLocalId)
            || !ulong.TryParse(_node.PrefabLocalId, NumberStyles.None,
                CultureInfo.InvariantCulture, out var localId)
            || localId == 0)
        {
            return;
        }

        for (var owner = _node; owner is not null; owner = owner.Parent)
        {
            if (owner.NativePrefab is not { } envelope)
                continue;
            if (_node.PrefabSourceId is { } sourceId && envelope.PrefabId != sourceId)
                continue;
            if (!envelope.LocalToScene.ContainsKey(localId))
                continue;

            var removed = false;
            var remaining = new List<NativePrefabOverride>(envelope.Overrides.Count);
            foreach (var record in envelope.Overrides)
            {
                if (record.LocalId == localId
                    && string.Equals(record.Component, nativeType, StringComparison.Ordinal))
                {
                    removed = true;
                    continue;
                }
                remaining.Add(record);
            }
            if (!removed)
                continue;

            _prunedOverrideOwners.Add(new NativeOverrideOwner(owner, envelope));
            owner.NativePrefab = envelope.WithOverrides(remaining);
        }
    }

    /// <summary>
    /// Native-owned bookkeeping rows that the inspector never shows but the
    /// projection reads. They are entity-level properties (not part of the
    /// component's schema rows), so detaching the card must capture and clear
    /// them explicitly or the removed component keeps its native binding.
    /// </summary>
    private static string[] NativeStateKeys(string componentType) => componentType switch
    {
        SceneComponentTypes.Sprite => SpriteNativeStateKeys,
        SceneComponentTypes.Script => ScriptNativeStateKeys,
        SceneComponentTypes.Mesh => MeshNativeStateKeys,
        SceneComponentTypes.MeshRenderer => MeshRendererNativeStateKeys,
        _ => [],
    };

    private static string? NativeComponentType(string componentType)
        => string.Equals(componentType, SceneComponentTypes.MeshRenderer, StringComparison.Ordinal)
            ? SceneComponentTypes.Mesh
            : componentType;
}
