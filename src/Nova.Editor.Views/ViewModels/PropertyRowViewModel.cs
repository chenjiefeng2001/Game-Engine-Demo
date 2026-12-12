using Avalonia.Media;
using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.UI;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// One inspector row. Commits are routed through <see cref="EditorWorkspace"/>,
/// which validates and records an undoable command. The row never writes model
/// properties directly.
/// <para>
/// The row is bound to one specific document/node/session at construction. If a
/// deferred binding (text, vector axis, drag/drop) fires after the selection or
/// session changed, <see cref="CanCommitToCurrentWorkspace"/> fails and the row
/// refuses to write the new session's node.
/// </para>
/// </summary>
public sealed class PropertyRowViewModel : ObservableObject
{
    private readonly EditorWorkspace _workspace;
    private readonly SceneNode _node;
    private readonly PropertyDefinition _definition;
    private readonly SceneDocument _document;
    private readonly Guid _contextId;
    private readonly IReadOnlyList<SceneNode>? _batchNodes;
    private bool _isMixed;

    private bool _suppress;
    private double? _numberValue;
    private string _textValue = string.Empty;
    private bool _boolValue;
    private string _choiceValue = string.Empty;
    private string? _error;
    private bool _searchMatch = true;
    private double? _rectX;
    private double? _rectY;
    private double? _rectWidth;
    private double? _rectHeight;

    public PropertyRowViewModel(EditorWorkspace workspace, SceneNode node, PropertyDefinition definition,
        IReadOnlyList<SceneNode>? batchNodes = null)
    {
        _workspace = workspace;
        _node = node;
        _definition = definition;
        _document = workspace.Document;
        _contextId = workspace.Document.ContextId;
        _batchNodes = batchNodes;
        RefreshFromModel();
    }

    /// <summary>True while other batch targets hold a different value.</summary>
    public bool IsMixed => _isMixed;

    /// <summary>
    /// True only while this row still belongs to the document, node instance and
    /// session it was created for. Every commit checks this before touching the
    /// workspace, so a stale row cannot write a different session's node.
    /// </summary>
    public bool CanCommitToCurrentWorkspace
        => ReferenceEquals(_workspace.Document, _document)
           && _workspace.SessionId == _contextId
           && ReferenceEquals(_workspace.Document.Find(_node.Id), _node);

    public string Key => _definition.Key;
    public string Label => _isMixed
        ? _definition.Label + " *"
        : _definition.Label;

    /// <summary>Enum option lists are not repeated under the editor anymore.</summary>
    public string Description => string.Empty;

    public bool IsNumber => _definition.Kind == PropertyEditorKind.Number;
    public bool IsSlider => _definition.Kind == PropertyEditorKind.Slider;
    public bool IsText => _definition.Kind == PropertyEditorKind.Text;
    public bool IsBool => _definition.Kind == PropertyEditorKind.Boolean;
    public bool IsChoice => _definition.Kind == PropertyEditorKind.Choice;
    public bool IsRect => _definition.Kind == PropertyEditorKind.Rect;
    public bool IsAsset => _definition.Kind == PropertyEditorKind.Asset;
    public bool IsBitMask => _definition.Kind == PropertyEditorKind.BitMask;

    /// <summary>Layer is the only choice field that accepts imported custom values.</summary>
    public bool IsCustomLayerRow => Key == "sprite.layer";

    /// <summary>A real ComboBox now represents the layer, including imported custom values.</summary>
    public bool IsChoiceAndNotCustom => IsChoice;

    /// <summary>Color rows use the dedicated HSV field.</summary>
    public bool IsColor => _definition.Kind == PropertyEditorKind.Color;

    public NovaIconKind AssetIcon => Key switch
    {
        "sprite.asset" => NovaIconKind.Image,
        "script.asset" => NovaIconKind.Script,
        "mesh.asset" or "meshRenderer.mesh" => NovaIconKind.Mesh,
        _ => NovaIconKind.File,
    };

    public bool IsAssetMissing
    {
        get
        {
            if (!IsAsset || string.IsNullOrWhiteSpace(_textValue))
                return false;
            if (_workspace.AssetCatalog?.FindByRelativePath(_textValue) is not null)
                return false;

            var root = _workspace.AssetRootPath;
            return string.IsNullOrWhiteSpace(root)
                   || !File.Exists(Path.Combine(
                       root,
                       _textValue.Replace('/', Path.DirectorySeparatorChar)));
        }
    }

    public string AssetStatus
    {
        get
        {
            if (!IsAsset)
                return string.Empty;
            if (string.IsNullOrWhiteSpace(_textValue))
                return string.Empty;
            return IsAssetMissing ? NovaStrings.Get("inspector.asset.missing") : string.Empty;
        }
    }

    /// <summary>
    /// Live preview for the hex color row; null when the draft is invalid. Native
    /// light colors are #RRGGBB or #RRGGBBAA, so an 8-digit draft previews its RGB
    /// bytes rather than Avalonia's #AARRGGBB order.
    /// </summary>
    public IBrush? ColorBrush
        => IsColor && TryParsePreviewColor(_textValue, out var color)
            ? new SolidColorBrush(color)
            : null;

    /// <summary>Integer projection used by the bit-mask editor.</summary>
    public int IntegerValue
    {
        get => (int)(_numberValue ?? 0d);
        set
        {
            if (_suppress || IntegerValue == value)
                return;
            NumberValue = value;
            Raise(nameof(IntegerValue));
        }
    }

    /// <summary>Rect values parsed from the transport string for the rect field.</summary>
    public double? RectX
    {
        get => _rectX;
        set => SetRect(ref _rectX, value, nameof(RectX));
    }

    public double? RectY
    {
        get => _rectY;
        set => SetRect(ref _rectY, value, nameof(RectY));
    }

    public double? RectWidth
    {
        get => _rectWidth;
        set => SetRect(ref _rectWidth, value, nameof(RectWidth));
    }

    public double? RectHeight
    {
        get => _rectHeight;
        set => SetRect(ref _rectHeight, value, nameof(RectHeight));
    }

    private static bool TryParsePreviewColor(string text, out Color color)
    {
        color = default;
        var value = text.TrimStart('#');
        if (value.Length == 8)
            value = value[..6];
        if (value.Length != 6)
            return false;

        if (!byte.TryParse(value.AsSpan(0, 2), System.Globalization.NumberStyles.HexNumber,
                System.Globalization.CultureInfo.InvariantCulture, out var r)
            || !byte.TryParse(value.AsSpan(2, 2), System.Globalization.NumberStyles.HexNumber,
                System.Globalization.CultureInfo.InvariantCulture, out var g)
            || !byte.TryParse(value.AsSpan(4, 2), System.Globalization.NumberStyles.HexNumber,
                System.Globalization.CultureInfo.InvariantCulture, out var b))
        {
            return false;
        }

        color = Color.FromRgb(r, g, b);
        return true;
    }

    public double? Minimum => _definition.Minimum;
    public double? Maximum => _definition.Maximum;
    public double Step => _definition.Step;
    public string Format => _definition.Format;
    public IReadOnlyList<string> Options
    {
        get
        {
            var options = _definition.Options ?? [];
            // Imported custom sorting layers must remain selectable in the real
            // ComboBox instead of forcing the old free-text editor back in.
            if (!IsCustomLayerRow || options.Contains(_choiceValue, StringComparer.Ordinal))
                return options;
            return [.. options, _choiceValue];
        }
    }

    /// <summary>Current property-search match state; schema visibility ANDs with it.</summary>
    public void SetSearchMatch(bool matches)
    {
        if (_searchMatch == matches)
            return;
        _searchMatch = matches;
        Raise(nameof(IsVisible));
    }

    public string? Error
    {
        get => _error;
        private set
        {
            if (Set(ref _error, value)) Raise(nameof(HasError));
        }
    }

    public bool HasError => !string.IsNullOrEmpty(Error);

    /// <summary>
    /// Schema-dependent sub-field visibility. A point light has no usable
    /// radius only when it is directional; a box collider owns half extents and
    /// a circle owns a radius. The value is recomputed after every model refresh
    /// so changing the choice row immediately hides the irrelevant editors.
    /// </summary>
    public bool IsVisible
    {
        get
        {
            if (!_searchMatch)
                return false;
            // Native Camera bounds is an opaque transport string with no usable
            // editor semantics. Keep the imported property, but do not expose a
            // fake "value" row for it.
            if (Key == "camera.bounds")
                return false;
            if (Key == "light.radius")
                return string.Equals(
                    _node.GetProperty("light.type")?.ToString() ?? "Directional",
                    "Point",
                    StringComparison.Ordinal);
            if (Key == "collider.radius")
            {
                var shape = _node.GetProperty("collider.shape")?.ToString() ?? "Box";
                return shape is "Circle" or "Sphere3D" or "Capsule3D";
            }
            if (Key is "collider.halfX" or "collider.halfY")
            {
                var shape = _node.GetProperty("collider.shape")?.ToString() ?? "Box";
                return shape is "Box" or "Box3D";
            }
            if (Key == "collider.halfZ")
                return string.Equals(
                    _node.GetProperty("collider.shape")?.ToString() ?? "Box",
                    "Box3D",
                    StringComparison.Ordinal);
            if (Key == "collider.capsuleHeight")
                return string.Equals(
                    _node.GetProperty("collider.shape")?.ToString() ?? "Box",
                    "Capsule3D",
                    StringComparison.Ordinal);
            return true;
        }
    }

    /// <summary>
    /// Stable identity for the editor, used as an automation id by the row.
    /// </summary>
    public string AutomationId => "nova.inspector.property." + Key;

    /// <summary>
    /// Range copy lives in a tooltip instead of a permanent row description; the
    /// editor itself marks out-of-range text with the shared invalid border.
    /// </summary>
    public string RangeTip
        => Minimum.HasValue || Maximum.HasValue
            ? NovaStrings.Format(
                "inspector.range.tip",
                Minimum?.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture) ?? "∞",
                Maximum?.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture) ?? "∞")
            : string.Empty;

    public double? NumberValue
    {
        get => _numberValue;
        set
        {
            if (_suppress || Nullable.Equals(_numberValue, value)) return;
            _numberValue = value;
            Raise();
            Raise(nameof(IntegerValue));
            if (value.HasValue) Commit(value.Value);
        }
    }

    public string TextValue
    {
        get => _textValue;
        set
        {
            if (_suppress || _textValue == value) return;
            _textValue = value;
            Raise();
            Raise(nameof(ColorBrush));
            Raise(nameof(IsAssetMissing));
            Raise(nameof(AssetStatus));
        }
    }

    public bool BoolValue
    {
        get => _boolValue;
        set
        {
            if (_suppress || _boolValue == value) return;
            _boolValue = value;
            Raise();
            Commit(value);
        }
    }

    public string ChoiceValue
    {
        get => _choiceValue;
        set
        {
            if (_suppress || _choiceValue == value) return;
            _choiceValue = value;
            Raise();
            Commit(value);
        }
    }

    /// <summary>
    /// Called by NovaTextField on Enter/blur. The field's current text is passed
    /// explicitly because the TextBox binding is one-way (typing must not write
    /// the model or open an undo entry on every keystroke).
    /// </summary>
    /// <returns>True when the value was applied to the current workspace.</returns>
    public bool CommitText(string? text = null)
    {
        if (!IsText && !IsRect && !IsAsset && !IsColor && !IsCustomLayerRow)
            return false;

        var candidate = text ?? _textValue;
        if (!string.Equals(_textValue, candidate, StringComparison.Ordinal))
        {
            _textValue = candidate;
            Raise(nameof(TextValue));
            Raise(nameof(ColorBrush));
            Raise(nameof(IsAssetMissing));
            Raise(nameof(AssetStatus));
        }

        if (Equals(_node.GetProperty(Key), candidate)) return CanCommitToCurrentWorkspace;
        if (!Commit(candidate)) return false;

        _workspace.PublishProperty(_node, Key, candidate);
        return true;
    }

    /// <summary>
    /// Refreshes editor fields from the model but deliberately leaves any
    /// existing error text in place. Used after a failed commit so the reason is
    /// not immediately wiped by the value rollback.
    /// </summary>
    public void RefreshValueOnly()
    {
        var value = _node.GetProperty(Key);
        _suppress = true;
        try
        {
            _numberValue = value is double d ? d : null;
            _textValue = value?.ToString() ?? string.Empty;
            _boolValue = value is bool b && b;
            _choiceValue = value?.ToString()
                           ?? _definition.DefaultValue?.ToString()
                           ?? string.Empty;
            if (IsRect && !TryParseRect(_textValue, out _rectX, out _rectY, out _rectWidth, out _rectHeight))
            {
                _rectX = null;
                _rectY = null;
                _rectWidth = null;
                _rectHeight = null;
            }
        }
        finally
        {
            _suppress = false;
        }

        _isMixed = ComputeIsMixed(value);
        Raise(nameof(IsMixed));
        Raise(nameof(Label));
        Raise(nameof(NumberValue));
        Raise(nameof(IntegerValue));
        Raise(nameof(TextValue));
        Raise(nameof(BoolValue));
        Raise(nameof(ChoiceValue));
        Raise(nameof(RectX));
        Raise(nameof(RectY));
        Raise(nameof(RectWidth));
        Raise(nameof(RectHeight));
        Raise(nameof(Options));
        Raise(nameof(IsVisible));
        Raise(nameof(ColorBrush));
        Raise(nameof(IsAssetMissing));
        Raise(nameof(AssetStatus));
    }

    private bool ComputeIsMixed(object? primaryValue)
    {
        if (_batchNodes is not { Count: > 1 })
            return false;
        foreach (var node in _batchNodes)
        {
            if (!ReferenceEquals(node, _node) &&
                !Equals(node.GetProperty(Key), primaryValue))
                return true;
        }
        return false;
    }

    /// <summary>
    /// Rebinds the row to its current model value and clears any stale error.
    /// </summary>
    public void RefreshFromModel()
    {
        RefreshValueOnly();
        Error = null;
    }

    private void SetRect(ref double? field, double? value, string propertyName)
    {
        if (_suppress || Nullable.Equals(field, value))
            return;

        field = value;
        Raise(propertyName);
        CommitRect();
    }

    private void CommitRect()
    {
        if (_suppress
            || RectX is null || RectY is null
            || RectWidth is null || RectHeight is null)
        {
            return;
        }

        var text = string.Join(
            ' ',
            RectX.Value.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture),
            RectY.Value.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture),
            RectWidth.Value.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture),
            RectHeight.Value.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture));
        CommitText(text);
    }

    private static bool TryParseRect(
        string text,
        out double? x,
        out double? y,
        out double? width,
        out double? height)
    {
        x = null;
        y = null;
        width = null;
        height = null;
        var parts = text.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length != 4)
            return false;

        var values = new double[4];
        for (var index = 0; index < parts.Length; index++)
        {
            if (!double.TryParse(
                    parts[index],
                    System.Globalization.NumberStyles.Float,
                    System.Globalization.CultureInfo.InvariantCulture,
                    out values[index]))
            {
                return false;
            }
        }

        x = values[0];
        y = values[1];
        width = values[2];
        height = values[3];
        return true;
    }

    private bool Commit(object? value)
    {
        if (!CanCommitToCurrentWorkspace)
        {
            // Deferred binding from a row that no longer owns this node: refuse
            // to call the workspace at all, and keep a stable localized reason.
            Error = NovaStrings.Get("inspector.error.stale-row");
            RefreshValueOnly();
            return false;
        }

        if (_batchNodes is { Count: > 1 })
        {
            // Multi-select commit: one composite undo entry for the batch.
            var batchResult = _workspace.TryEditProperties(
                _batchNodes, Key, value, _document);
            if (!batchResult.Success)
            {
                Error = batchResult.Message ?? NovaStrings.Get("inspector.error.stale-row");
                RefreshValueOnly();
                return false;
            }
            Error = null;
            RefreshFromModel();
            return true;
        }

        var result = _workspace.TryEditProperty(_node.Id, Key, value, _document, _node);
        if (!result.Success)
        {
            Error = result.Message ?? NovaStrings.Get("inspector.error.stale-row");
            RefreshValueOnly();
            return false;
        }

        Error = null;
        return true;
    }
}
