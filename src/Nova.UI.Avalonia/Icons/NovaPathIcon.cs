using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;

namespace Nova.UI.Avalonia.Icons;

/// <summary>
/// Single-color vector icon vocabulary. No Unicode emoji or symbol glyphs are
/// allowed in UI strings; every affordance selects a geometry from here.
/// </summary>
public enum NovaIconKind
{
    ChevronRight,
    ChevronDown,
    Eye,
    EyeOff,
    Lock,
    Unlock,
    Plus,
    DotsHorizontal,
    DotsVertical,
    Search,
    Select,
    Move,
    Rotate,
    Scale,
    World,
    Local,
    Snap,
    Camera,
    Grid,
    Gizmo,
    Scene,
    Entity,
    Light,
    Folder,
    File,
    Image,
    Script,
    Audio,
    ChevronUp,
    ChevronLeft,
    Collapse,
    Expand,
    Close,
    Play,
    Pause,
    Step,
    Undo,
    Redo,
    Refresh,
    Warning,
    Error,
    Mesh,
    Physics,
    Collider,
    Copy,
    Paste,
    Tag,
    Layers,
}

public static class NovaIconGeometries
{
    // 14x14 viewbox, filled monochrome paths (F0 = even-odd for cut-outs).
    public const string ChevronRight = "M5,3 L10,7 L5,11 Z";
    public const string ChevronDown = "M3,5 L11,5 L7,10 Z";
    public const string Eye =
        "F0 M1,7 C3.5,3.8 5.2,3 7,3 C8.8,3 10.5,3.8 13,7 C10.5,10.2 8.8,11 7,11 C5.2,11 3.5,10.2 1,7 Z "
        + "M5.5,7 A1.5,1.5 0 1 0 8.5,7 A1.5,1.5 0 1 0 5.5,7 Z";
    public const string EyeOff =
        "F0 M1,7 C3.5,3.8 5.2,3 7,3 C8.8,3 10.5,3.8 13,7 C10.5,10.2 8.8,11 7,11 C5.2,11 3.5,10.2 1,7 Z "
        + "M5.5,7 A1.5,1.5 0 1 0 8.5,7 A1.5,1.5 0 1 0 5.5,7 Z "
        + "M1.6,1 L2.8,1 L12.4,12.2 L11.2,12.2 Z";
    public const string Lock =
        "F0 M4,6 L4,4 A3,3 0 0 1 10,4 L10,6 L11,6 L11,12 L3,12 L3,6 Z "
        + "M5.5,6 L5.5,4 A1.5,1.5 0 0 1 8.5,4 L8.5,6 Z";
    public const string Unlock =
        "F0 M4,6 L4,4 A3,3 0 0 1 10,4 L10,4.8 L8.5,4.8 L8.5,4 A1.5,1.5 0 0 0 5.5,4 L5.5,6 Z "
        + "M3,6 L11,6 L11,12 L3,12 Z";
    public const string Plus = "M6,2 L8,2 L8,6 L12,6 L12,8 L8,8 L8,12 L6,12 L6,8 L2,8 L2,6 L6,6 Z";
    public const string DotsHorizontal =
        "F0 M2.6,7 A1.3,1.3 0 1 0 5.2,7 A1.3,1.3 0 1 0 2.6,7 Z "
        + "M5.7,7 A1.3,1.3 0 1 0 8.3,7 A1.3,1.3 0 1 0 5.7,7 Z "
        + "M8.8,7 A1.3,1.3 0 1 0 11.4,7 A1.3,1.3 0 1 0 8.8,7 Z";

    public const string DotsVertical =
        "F0 M7,2.6 A1.3,1.3 0 1 0 7,5.2 A1.3,1.3 0 1 0 7,2.6 Z "
        + "M7,5.7 A1.3,1.3 0 1 0 7,8.3 A1.3,1.3 0 1 0 7,5.7 Z "
        + "M7,8.8 A1.3,1.3 0 1 0 7,11.4 A1.3,1.3 0 1 0 7,8.8 Z";
    public const string Search =
        "F0 M6,2.2 A3.8,3.8 0 1 0 6,9.8 A3.8,3.8 0 1 0 6,2.2 Z "
        + "M5,5.4 A2.6,2.6 0 1 1 5,8.6 A2.6,2.6 0 1 1 5,5.4 Z "
        + "M8.8,9.2 L12.4,12.8 L11.6,13.5 L8,9.9 Z";

    public const string Select = "M3,1 L3,12 L6.4,8.8 L8.8,13 L10.9,12 L8.5,7.9 L13,7.9 Z";

    public const string Move =
        "M7,1 L10,4 L8,4 L8,6 L12,6 L12,8 L8,8 L8,10 L10,10 L7,13 L4,10 L6,10 "
        + "L6,8 L2,8 L2,6 L6,6 L6,4 L4,4 Z";

    public const string Rotate =
        "F0 M7,2 A5,5 0 0 1 12,7 L10.5,7 A3.5,3.5 0 0 0 7,3.5 Z "
        + "M10.5,4.2 L13,7 L10.5,9.8 Z";

    public const string Scale =
        "M2,12 L2,7 L4,9 L9,4 L7,2 L12,2 L12,7 L10,5 L5,10 L7,12 Z";

    public const string World =
        "F0 M7,1 A6,6 0 1 0 7,13 A6,6 0 1 0 7,1 Z "
        + "M6.4,1.2 L7.6,1.2 L7.6,12.8 L6.4,12.8 Z "
        + "M1.2,6.4 L12.8,6.4 L12.8,7.6 L1.2,7.6 Z";

    public const string Local =
        "F0 M7,1 L12.5,4 L12.5,10 L7,13 L1.5,10 L1.5,4 Z "
        + "M7,3 L3.5,5 L7,7 L10.5,5 Z "
        + "M3,6.2 L3,9.1 L6.2,10.8 L6.2,7.8 Z "
        + "M7.8,7.8 L7.8,10.8 L11,9.1 L11,6.2 Z";

    public const string Snap =
        "F0 M3,2 L6,2 L6,7 A1,1 0 0 0 8,7 L8,2 L11,2 L11,7 "
        + "A4,4 0 0 1 3,7 Z";

    public const string Camera =
        "F0 M1,4 L8,4 L8,3 L11,3 L11,5 L13,5 L13,11 L1,11 Z "
        + "M4.5,6 A2.2,2.2 0 1 0 4.5,10.4 A2.2,2.2 0 1 0 4.5,6 Z";

    public const string Grid =
        "F0 M1,2 L13,2 L13,3 L1,3 Z M1,6.5 L13,6.5 L13,7.5 L1,7.5 Z "
        + "M1,11 L13,11 L13,12 L1,12 Z M2,1 L3,1 L3,13 L2,13 Z "
        + "M6.5,1 L7.5,1 L7.5,13 L6.5,13 Z M11,1 L12,1 L12,13 L11,13 Z";

    public const string Gizmo = Move;

    public const string Scene =
        "F0 M1,2 L13,2 L13,12 L1,12 Z "
        + "M2,3 L2,11 L12,11 L12,3 Z "
        + "M3.2,10.6 L5.6,6.8 L7.2,9 L8.8,6.4 L11,10.6 Z";

    public const string Entity =
        "F0 M7,1.4 L12.2,4.2 L7,7 L1.8,4.2 Z "
        + "M1.8,5.2 L6.4,7.8 L6.4,12.4 L1.8,9.8 Z "
        + "M12.2,5.2 L7.6,7.8 L7.6,12.4 L12.2,9.8 Z";

    public const string Light =
        "F0 M7,3.6 A3.4,3.4 0 1 0 7,10.4 A3.4,3.4 0 1 0 7,3.6 Z "
        + "M6.5,1 L7.5,1 L7.5,2.8 L6.5,2.8 Z "
        + "M6.5,11.2 L7.5,11.2 L7.5,13 L6.5,13 Z "
        + "M1,6.5 L2.8,6.5 L2.8,7.5 L1,7.5 Z "
        + "M11.2,6.5 L13,6.5 L13,7.5 L11.2,7.5 Z "
        + "M2.1,2.1 L3.2,2.1 L3.2,3.2 L2.1,3.2 Z "
        + "M10.8,2.1 L11.9,2.1 L11.9,3.2 L10.8,3.2 Z "
        + "M2.1,10.8 L3.2,10.8 L3.2,11.9 L2.1,11.9 Z "
        + "M10.8,10.8 L11.9,10.8 L11.9,11.9 L10.8,11.9 Z";

    public const string Folder =
        "F0 M1,3 L5.2,3 L6.4,4.4 L13,4.4 L13,11 L1,11 Z";

    public const string File =
        "F0 M3,1.5 L8.4,1.5 L11,4.1 L11,12.5 L3,12.5 Z "
        + "M8.4,1.5 L8.4,4.1 L11,4.1 Z";

    public const string Image =
        "F0 M1.5,2 L12.5,2 L12.5,12 L1.5,12 Z "
        + "M2.6,3.1 L2.6,10.9 L11.4,10.9 L11.4,3.1 Z "
        + "M3.6,9.9 L6.1,6.3 L7.7,8.4 L9.1,6.9 L11.2,9.9 Z "
        + "M4.6,3.8 A1.1,1.1 0 1 0 4.6,6 A1.1,1.1 0 1 0 4.6,3.8 Z";

    public const string Script =
        "F0 M3,1.5 L8.4,1.5 L11,4.1 L11,12.5 L3,12.5 Z "
        + "M8.4,1.5 L8.4,4.1 L11,4.1 Z "
        + "M4.4,6.2 L9.6,6.2 L9.6,7.1 L4.4,7.1 Z "
        + "M4.4,8 L9.6,8 L9.6,8.9 L4.4,8.9 Z "
        + "M4.4,9.8 L7.8,9.8 L7.8,10.7 L4.4,10.7 Z";

    public const string Audio =
        "F0 M2,5.4 L4.6,5.4 L7.6,2.6 L7.6,11.4 L4.6,8.6 L2,8.6 Z "
        + "M9,4.4 C10.2,5.6 10.2,8.4 9,9.6 L9.8,10.4 C11.4,8.8 11.4,5.2 9.8,3.6 Z "
        + "M11,2.6 C13.2,4.8 13.2,9.2 11,11.4 L11.8,12.2 C14.5,9.5 14.5,4.5 11.8,1.8 Z";

    public const string ChevronUp = "M3,9 L11,9 L7,5 Z";

    public const string ChevronLeft = "M9,3 L5,7 L9,11 Z";

    public const string Collapse = "M2,6 L12,6 L12,8 L2,8 Z";

    public const string Expand = "M2,6 L12,6 L12,8 L2,8 Z";

    public const string Close = "M3.2,4.4 L4.4,3.2 L7,5.8 L9.6,3.2 L10.8,4.4 "
        + "L8.2,7 L10.8,9.6 L9.6,10.8 L7,8.2 L4.4,10.8 L3.2,9.6 L5.8,7 Z";

    public const string Warning =
        "F0 M7,1.5 L13,12.5 L1,12.5 Z "
        + "M6.4,5 L7.6,5 L7.6,9 L6.4,9 Z "
        + "M6.4,10 L7.6,10 L7.6,11.2 L6.4,11.2 Z";

    public const string Error =
        "F0 M7,1 A6,6 0 1 0 7,13 A6,6 0 1 0 7,1 Z "
        + "M4.9,5.7 L5.7,4.9 L9.1,8.3 L8.3,9.1 Z "
        + "M8.3,4.9 L9.1,5.7 L5.7,9.1 L4.9,8.3 Z";

    public const string Mesh =
        "F0 M7,0.8 L13,4.2 L13,9.8 L7,13.2 L1,9.8 L1,4.2 Z "
        + "M7,2.6 L3,4.9 L3,9.1 L7,11.4 L11,9.1 L11,4.9 Z "
        + "M6.4,4.6 L7.6,4.6 L7.6,7.4 L10.5,9.2 L9.9,10.2 L7.6,8.9 L7.6,11.4 "
        + "L6.4,11.4 L6.4,8.9 L4.1,10.2 L3.5,9.2 L6.4,7.4 Z";

    public const string Physics =
        "F0 M7,1 L12.5,4 L12.5,10 L7,13 L1.5,10 L1.5,4 Z "
        + "M7,3 L3.5,5 L7,7 L10.5,5 Z "
        + "M3,6.2 L6,7.9 L6,11 L3,9.3 Z "
        + "M8,7.9 L11,6.2 L11,9.3 L8,11 Z";

    public const string Collider =
        "F0 M2,2 L5,2 L5,3 L2,3 Z M7,2 L12,2 L12,3 L7,3 Z "
        + "M2,5 L3,5 L3,8 L2,8 Z M11,5 L12,5 L12,8 L11,8 Z "
        + "M2,10 L7,10 L7,11 L2,11 Z M9,10 L12,10 L12,11 L9,11 Z "
        + "M5,4 L6,4 L6,7 L5,7 Z M8,7 L9,7 L9,9 L8,9 Z";

    public const string Copy =
        "F0 M4,3 L10,3 L10,11 L4,11 Z M5.2,4.2 L5.2,9.8 L8.8,9.8 L8.8,4.2 Z "
        + "M2,5 L3.2,5 L3.2,12 L9,12 L9,13 L2,13 Z";

    public const string Paste =
        "F0 M3,3 L11,3 L11,12 L3,12 Z M4.2,4.2 L4.2,10.8 L9.8,10.8 L9.8,4.2 Z "
        + "M5,1 L9,1 L9,3 L5,3 Z";

    public const string Tag =
        "F0 M2,2 L8,2 L12,6 L7,12 L2,7 Z "
        + "M5,4 A1,1 0 1 0 5,6 A1,1 0 1 0 5,4 Z";

    public const string Layers =
        "F0 M7,1 L13,4.2 L7,7.4 L1,4.2 Z "
        + "M1,6.4 L7,9.6 L13,6.4 L13,8.1 L7,11.3 L1,8.1 Z "
        + "M1,9.9 L7,13.1 L13,9.9 L13,11.6 L7,14.8 L1,11.6 Z";

    public const string Undo =
        "M6.2,3.2 L6.2,5.1 C9.4,5.1 11.6,6.9 11.6,9.4 C11.6,10.2 11.4,10.9 11.1,11.5 "
        + "L9.8,10.6 C10,10.2 10.1,9.8 10.1,9.4 C10.1,7.8 8.7,6.7 6.2,6.7 L6.2,8.6 L2.4,5.9 Z";

    public const string Redo =
        "M7.8,3.2 L7.8,5.1 C4.6,5.1 2.4,6.9 2.4,9.4 C2.4,10.2 2.6,10.9 2.9,11.5 "
        + "L4.2,10.6 C4,10.2 3.9,9.8 3.9,9.4 C3.9,7.8 5.3,6.7 7.8,6.7 L7.8,8.6 L11.6,5.9 Z";

    public const string Refresh = Redo;

    public const string Play = "M3,1.5 L12,7 L3,12.5 Z";

    public const string Pause =
        "M3,2 L6,2 L6,12 L3,12 Z M8,2 L11,2 L11,12 L8,12 Z";

    public const string Step =
        "M2,2 L9.5,7 L2,12 Z M10.8,2 L12.8,2 L12.8,12 L10.8,12 Z";

    public static string For(NovaIconKind kind) => kind switch
    {
        NovaIconKind.ChevronRight => ChevronRight,
        NovaIconKind.ChevronDown => ChevronDown,
        NovaIconKind.ChevronUp => ChevronUp,
        NovaIconKind.ChevronLeft => ChevronLeft,
        NovaIconKind.Eye => Eye,
        NovaIconKind.EyeOff => EyeOff,
        NovaIconKind.Lock => Lock,
        NovaIconKind.Unlock => Unlock,
        NovaIconKind.Plus => Plus,
        NovaIconKind.DotsHorizontal => DotsHorizontal,
        NovaIconKind.DotsVertical => DotsVertical,
        NovaIconKind.Search => Search,
        NovaIconKind.Select => Select,
        NovaIconKind.Move => Move,
        NovaIconKind.Rotate => Rotate,
        NovaIconKind.Scale => Scale,
        NovaIconKind.World => World,
        NovaIconKind.Local => Local,
        NovaIconKind.Snap => Snap,
        NovaIconKind.Camera => Camera,
        NovaIconKind.Grid => Grid,
        NovaIconKind.Gizmo => Gizmo,
        NovaIconKind.Scene => Scene,
        NovaIconKind.Entity => Entity,
        NovaIconKind.Light => Light,
        NovaIconKind.Folder => Folder,
        NovaIconKind.File => File,
        NovaIconKind.Image => Image,
        NovaIconKind.Script => Script,
        NovaIconKind.Audio => Audio,
        NovaIconKind.Collapse => Collapse,
        NovaIconKind.Expand => Expand,
        NovaIconKind.Close => Close,
        NovaIconKind.Undo => Undo,
        NovaIconKind.Redo => Redo,
        NovaIconKind.Refresh => Refresh,
        NovaIconKind.Play => Play,
        NovaIconKind.Pause => Pause,
        NovaIconKind.Step => Step,
        NovaIconKind.Warning => Warning,
        NovaIconKind.Error => Error,
        NovaIconKind.Mesh => Mesh,
        NovaIconKind.Physics => Physics,
        NovaIconKind.Collider => Collider,
        NovaIconKind.Copy => Copy,
        NovaIconKind.Paste => Paste,
        NovaIconKind.Tag => Tag,
        NovaIconKind.Layers => Layers,
        _ => ChevronRight,
    };
}

/// <summary>
/// Fixed-size, theme-foreground vector icon. Both sizes are token-driven at the
/// call site (14 for rows, 16 for toolbar buttons) and the geometry is single
/// color, so it inherits the control's <c>Foreground</c>.
/// </summary>
public sealed class NovaPathIcon : PathIcon
{
    public static readonly StyledProperty<NovaIconKind> KindProperty =
        AvaloniaProperty.Register<NovaPathIcon, NovaIconKind>(nameof(Kind));

    public NovaPathIcon()
    {
        Width = 14;
        Height = 14;
        HorizontalAlignment = HorizontalAlignment.Center;
        VerticalAlignment = VerticalAlignment.Center;
    }

    // Subclasses must opt into the base theme: Avalonia resolves a control
    // theme by the concrete type, so without this the icon has no template and
    // paints nothing even though Data is set.
    protected override Type StyleKeyOverride => typeof(PathIcon);

    private NovaIconKind? _appliedKind;

    public NovaIconKind Kind
    {
        get => GetValue(KindProperty);
        set => SetValue(KindProperty, value);
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == KindProperty)
            ApplyGeometryIfAttached();
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        ApplyGeometryIfAttached();
    }

    // Geometry.Parse needs the platform render interface, which detached unit
    // tests do not have. Defer until the icon is actually attached.
    private void ApplyGeometryIfAttached()
    {
        if (VisualRoot is null || _appliedKind == Kind)
            return;

        _appliedKind = Kind;
        Data = Geometry.Parse(NovaIconGeometries.For(Kind));
    }
}
