using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.Services.Commands;

/// <summary>
/// The single model-edit path used by the inspector. Validation happens before
/// the command is created; the command itself only applies/reverts the value and
/// publishes the projection callback.
/// </summary>
public sealed class EditPropertyCommand : IUndoableCommand
{
    /// <summary>Display-only companion fields invalidated by an authoritative edit.</summary>
    private static readonly IReadOnlyDictionary<string, string> ClearedCompanions =
        new Dictionary<string, string>(StringComparer.Ordinal)
        {
            ["sprite.layer"] = "sprite.layer.display",
        };

    private readonly SceneDocument _document;
    private readonly SceneNode _node;
    private readonly string _key;
    private readonly object? _oldValue;
    private readonly object? _newValue;
    private readonly bool _hadPrefabOverride;
    private readonly object? _oldPrefabOverride;
    private readonly string? _nativeFlagKey;
    private readonly bool _hadNativeFlag;
    private readonly object? _oldNativeFlag;
    private readonly string? _companionKey;
    private readonly bool _hadCompanion;
    private readonly object? _oldCompanion;
    private readonly Action<UiId, string, object?>? _published;
    private readonly Action<Exception>? _projectionFailure;
    private readonly bool _allowMissing;

    public EditPropertyCommand(
        SceneDocument document,
        SceneNode node,
        string key,
        object? newValue,
        Action<UiId, string, object?>? published = null,
        Action<Exception>? projectionFailure = null)
        : this(document, node, key, newValue, published, projectionFailure, allowMissing: false)
    {
    }

    internal EditPropertyCommand(
        SceneDocument document,
        SceneNode node,
        string key,
        object? newValue,
        Action<UiId, string, object?>? published,
        Action<Exception>? projectionFailure,
        bool allowMissing)
    {
        _document = document ?? throw new ArgumentNullException(nameof(document));
        _node = node ?? throw new ArgumentNullException(nameof(node));
        ArgumentException.ThrowIfNullOrWhiteSpace(key);

        _key = key;
        _oldValue = IsActiveSelf ? node.ActiveSelf : node.GetProperty(key);
        _newValue = newValue;
        _hadPrefabOverride = node.PrefabOverrides.ContainsKey("property:" + key);
        _oldPrefabOverride = _hadPrefabOverride
            ? node.PrefabOverrides["property:" + key]
            : null;
        if (SceneNodeSchema.TryGetNativeManagedFlag(_key, out var nativeFlagKey))
        {
            _nativeFlagKey = nativeFlagKey;
            _hadNativeFlag = node.HasProperty(nativeFlagKey);
            _oldNativeFlag = _hadNativeFlag ? node.GetProperty(nativeFlagKey) : null;
        }
        if (ClearedCompanions.TryGetValue(_key, out var companionKey))
        {
            _companionKey = companionKey;
            _hadCompanion = node.HasProperty(companionKey);
            _oldCompanion = _hadCompanion ? node.GetProperty(companionKey) : null;
        }
        _published = published;
        _projectionFailure = projectionFailure;
        _allowMissing = allowMissing;
    }

    public UiId Id => new("editor.edit-property");
    public string Label => $"Set {_key}";
    public Guid ContextId => _document.ContextId;
    public UiId NodeId => _node.Id;
    public string Key => _key;
    public object? OldValue => _oldValue;
    public object? NewValue => _newValue;

    private bool IsActiveSelf
        => string.Equals(_key, SceneNode.ActiveSelfPropertyKey, StringComparison.Ordinal);

    public bool CanExecute()
        => _document.Contains(_node.Id)
           && (IsActiveSelf
               ? _newValue is bool
               : _node.HasProperty(_key) || _allowMissing)
           && !Equals(_oldValue, _newValue);

    public bool CanUndo()
        => _document.Contains(_node.Id) && (IsActiveSelf || _node.HasProperty(_key));

    public void Execute() => Apply(_newValue, recordOverride: true);

    public void Undo() => Apply(_oldValue, recordOverride: false);

    private void Apply(object? value, bool recordOverride)
    {
        if (IsActiveSelf)
        {
            if (value is not bool activeSelf)
                throw new InvalidOperationException("entity.activeSelf requires a Boolean value.");
            _node.ActiveSelf = activeSelf;
        }
        else
        {
            _node.SetProperty(_key, value);
        }

        if (_nativeFlagKey is not null)
            RestoreNativeManagementFlag(
                _nativeFlagKey, _hadNativeFlag, _oldNativeFlag, recordOverride);
        if (_companionKey is not null)
        {
            if (!recordOverride && _hadCompanion)
                _node.SetProperty(_companionKey, _oldCompanion);
            else
                _node.RemoveProperty(_companionKey);
        }

        if (_node.IsPrefabInstance)
        {
            if (recordOverride)
            {
                _node.SetPrefabOverride("property:" + _key, value);
            }
            else if (_hadPrefabOverride)
            {
                _node.SetPrefabOverride("property:" + _key, _oldPrefabOverride);
            }
            else
            {
                _node.RemovePrefabOverride("property:" + _key);
            }
        }

        if (_published is null) return;
        try
        {
            _published(_node.Id, _key, value);
        }
        catch (Exception ex)
        {
            // Projection is an observer. A broken UI subscriber must not turn a
            // successfully applied model change into an unrecorded command.
            _projectionFailure?.Invoke(ex);
        }
    }

    private void RestoreNativeManagementFlag(
        string key,
        bool existed,
        object? oldValue,
        bool managed)
    {
        if (managed)
            _node.SetProperty(key, true);
        else if (existed)
            _node.SetProperty(key, oldValue);
        else
            _node.RemoveProperty(key);
    }
}
