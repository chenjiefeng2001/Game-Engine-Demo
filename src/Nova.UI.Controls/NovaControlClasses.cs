namespace Nova.UI.Controls;

public enum NovaButtonKind
{
    Default,
    Primary,
    Subtle,
    Danger,
}

/// <summary>
/// Style class vocabulary shared by controls and NovaThemeAdapter. Keeping this
/// pure makes the visual contract testable without initializing Avalonia.
/// </summary>
public static class NovaControlClasses
{
    public const string Button = "nova-button";
    public const string Primary = "nova-primary";
    public const string Subtle = "nova-subtle";
    public const string Danger = "nova-danger";
    public const string TextField = "nova-text-field";
    public const string NumberField = "nova-number-field";
    public const string Vector3Field = "nova-vector3-field";
    public const string Vector2Field = "nova-vector2-field";
    public const string SliderNumberField = "nova-slider-number-field";
    public const string Slider = "nova-slider";
    public const string RectField = "nova-rect-field";
    public const string AssetReferenceField = "nova-asset-reference-field";
    public const string ColorField = "nova-color-field";
    public const string BitMaskField = "nova-bitmask-field";
    public const string CheckBox = "nova-checkbox";
    public const string ComboBox = "nova-combo-box";
    public const string Field = "nova-field";
    public const string ResponsiveGrid = "nova-responsive-grid";
    public const string VirtualizingGrid = "nova-virtualizing-grid";
    public const string Invalid = "nova-invalid";
    public const string PropertyRow = "nova-property-row";
    public const string InspectorSection = "nova-inspector-section";
    public const string Surface = "nova-panel";
    public const string Elevated = "nova-elevated";
    public const string Toolbar = "nova-toolbar";
    public const string Status = "nova-status";
    public const string Divider = "nova-divider";
    public const string Mono = "nova-mono";
    public const string Muted = "nova-muted";
    public const string SectionTitle = "nova-section-title";
    public const string PropertyLabel = "nova-property-label";

    public static string For(NovaButtonKind kind) => kind switch
    {
        NovaButtonKind.Primary => Primary,
        NovaButtonKind.Subtle => Subtle,
        NovaButtonKind.Danger => Danger,
        _ => string.Empty,
    };

    public static IReadOnlyList<string> Variants { get; } =
        [Primary, Subtle, Danger];

    /// <summary>P0 surface delivered by v0.2. Used by contract tests and the playground.</summary>
    public static IReadOnlyList<string> P0Controls { get; } =
    [
        "Box", "Row", "Column", "Grid", "ScrollArea", "Surface",
        "Text", "Icon", "Divider",
        "Button", "IconButton", "TextField", "NumberField", "Toggle", "Select",
        "PropertyRow", "InspectorSection", "TreeView", "ListView", "Splitter",
        "SliderNumberField", "Vector2Field", "Vector3Field", "RectField",
        "AssetReferenceField", "ColorField", "BitMaskField",
    ];
}
