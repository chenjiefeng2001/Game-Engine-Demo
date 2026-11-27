using Avalonia;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls;

/// <summary>
/// Inline Vector3 editor: one row, three equal axis columns, each an 18 DIP
/// colored axis label plus a numeric field. Dragging an axis label scrubs the
/// value (Shift gives 0.1x precision); invalid text is rejected by the field and
/// marked with the shared invalid border instead of permanent range copy.
/// </summary>
public class NovaVector3Field : UserControl
{
    public static readonly StyledProperty<double?> XProperty =
        AvaloniaProperty.Register<NovaVector3Field, double?>(
            nameof(X), defaultBindingMode: BindingMode.TwoWay);

    public static readonly StyledProperty<double?> YProperty =
        AvaloniaProperty.Register<NovaVector3Field, double?>(
            nameof(Y), defaultBindingMode: BindingMode.TwoWay);

    public static readonly StyledProperty<double?> ZProperty =
        AvaloniaProperty.Register<NovaVector3Field, double?>(
            nameof(Z), defaultBindingMode: BindingMode.TwoWay);

    public static readonly StyledProperty<bool> IsZVisibleProperty =
        AvaloniaProperty.Register<NovaVector3Field, bool>(nameof(IsZVisible), true);

    public static readonly StyledProperty<double?> MinimumProperty =
        AvaloniaProperty.Register<NovaVector3Field, double?>(nameof(Minimum));

    public static readonly StyledProperty<double?> MaximumProperty =
        AvaloniaProperty.Register<NovaVector3Field, double?>(nameof(Maximum));

    public static readonly StyledProperty<double> StepProperty =
        AvaloniaProperty.Register<NovaVector3Field, double>(nameof(Step), 0.1d);

    public static readonly StyledProperty<string> FormatProperty =
        AvaloniaProperty.Register<NovaVector3Field, string>(nameof(Format), "0.###");

    public static readonly StyledProperty<string> AxisLabelProperty =
        AvaloniaProperty.Register<NovaVector3Field, string>(nameof(AxisLabel), string.Empty);

    private static readonly IBrush XBrush = new SolidColorBrush(Color.Parse("#E05252"));
    private static readonly IBrush YBrush = new SolidColorBrush(Color.Parse("#4CAF50"));
    private static readonly IBrush ZBrush = new SolidColorBrush(Color.Parse("#42A5F5"));

    private readonly AxisEntry _xAxis;
    private readonly AxisEntry _yAxis;
    private readonly AxisEntry _zAxis;
    private readonly ColumnDefinition _zColumn;

    private AxisEntry? _scrubAxis;
    private double _scrubStartX;
    private double _scrubStartValue;

    public NovaVector3Field()
    {
        Classes.Add(NovaControlClasses.Vector3Field);

        var grid = new NovaGrid
        {
            ColumnSpacing = NovaTokens.Dark.GetNumber(TokenKeys.SpacingXs),
        };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        _zColumn = new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) };
        grid.ColumnDefinitions.Add(_zColumn);

        _xAxis = CreateAxis("X", XBrush, XProperty, column: 0, grid);
        _yAxis = CreateAxis("Y", YBrush, YProperty, column: 1, grid);
        _zAxis = CreateAxis("Z", ZBrush, ZProperty, column: 2, grid);

        Content = grid;
        ApplyRangeToolTips();
    }

    protected override Type StyleKeyOverride => typeof(UserControl);

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);

        // Cursor construction needs the platform cursor factory, which a bare
        // control instance (unit tests) does not have. Attach is the first point
        // where the drag-scrub affordance can be given its horizontal cursor.
        try
        {
            var cursor = new Cursor(StandardCursorType.SizeWestEast);
            _xAxis.Label.Cursor = cursor;
            _yAxis.Label.Cursor = cursor;
            _zAxis.Label.Cursor = cursor;
        }
        catch (InvalidOperationException)
        {
            // Headless hosts without a cursor factory keep the default cursor.
        }
    }

    public double? X
    {
        get => GetValue(XProperty);
        set => SetValue(XProperty, value);
    }

    public double? Y
    {
        get => GetValue(YProperty);
        set => SetValue(YProperty, value);
    }

    public double? Z
    {
        get => GetValue(ZProperty);
        set => SetValue(ZProperty, value);
    }

    public bool IsZVisible
    {
        get => GetValue(IsZVisibleProperty);
        set => SetValue(IsZVisibleProperty, value);
    }

    public double? Minimum
    {
        get => GetValue(MinimumProperty);
        set => SetValue(MinimumProperty, value);
    }

    public double? Maximum
    {
        get => GetValue(MaximumProperty);
        set => SetValue(MaximumProperty, value);
    }

    public double Step
    {
        get => GetValue(StepProperty);
        set => SetValue(StepProperty, value);
    }

    public string Format
    {
        get => GetValue(FormatProperty);
        set => SetValue(FormatProperty, value);
    }

    public string AxisLabel
    {
        get => GetValue(AxisLabelProperty);
        set => SetValue(AxisLabelProperty, value);
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);

        if (change.Property == IsZVisibleProperty)
        {
            _zAxis.Cell.IsVisible = IsZVisible;
            _zColumn.Width = IsZVisible
                ? new GridLength(1, GridUnitType.Star)
                : new GridLength(0);
        }
        else if (change.Property == MinimumProperty
                 || change.Property == MaximumProperty
                 || change.Property == FormatProperty
                 || change.Property == StepProperty
                 || change.Property == AxisLabelProperty)
        {
            ApplyRangeToolTips();
        }
    }

    private AxisEntry CreateAxis(
        string axis,
        IBrush brush,
        StyledProperty<double?> property,
        int column,
        Grid host)
    {
        var cell = new Grid();
        cell.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(18) });
        cell.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });

        var label = new TextBlock
        {
            Text = axis,
            Foreground = brush,
            FontWeight = FontWeight.SemiBold,
            VerticalAlignment = VerticalAlignment.Center,
            HorizontalAlignment = HorizontalAlignment.Left,
        };

        var field = new NovaNumberField
        {
            Value = GetValue(property),
            Minimum = Minimum,
            Maximum = Maximum,
            Step = Step,
            Format = Format,
            MinWidth = 0,
            Padding = new Thickness(4, 2),
        };
        field.Bind(
            NovaNumberField.ValueProperty,
            new Binding(property.Name) { Source = this, Mode = BindingMode.TwoWay });
        field.Bind(
            NovaNumberField.MinimumProperty,
            new Binding(nameof(Minimum)) { Source = this });
        field.Bind(
            NovaNumberField.MaximumProperty,
            new Binding(nameof(Maximum)) { Source = this });
        field.Bind(
            NovaNumberField.StepProperty,
            new Binding(nameof(Step)) { Source = this });
        field.Bind(
            NovaNumberField.FormatProperty,
            new Binding(nameof(Format)) { Source = this });

        var entry = new AxisEntry(cell, label, field, property);
        label.PointerPressed += (_, e) => BeginScrub(entry, e);
        label.PointerMoved += (_, e) => ContinueScrub(e);
        label.PointerReleased += (_, e) => EndScrub(e);
        label.PointerCaptureLost += (_, _) => _scrubAxis = null;

        Grid.SetColumn(label, 0);
        Grid.SetColumn(field, 1);
        cell.Children.Add(label);
        cell.Children.Add(field);

        Grid.SetColumn(cell, column);
        host.Children.Add(cell);
        return entry;
    }

    /// <summary>
    /// Drag-scrub value projection: one DIP is one step, Shift scales the step
    /// down to 0.1x, and the schema range clamps the result. Exposed for tests so
    /// the math stays honest without a platform cursor.
    /// </summary>
    public static double ScrubValue(
        double start,
        double pixelDelta,
        double step,
        bool precise,
        double? minimum,
        double? maximum)
    {
        var scale = precise ? 0.1d : 1d;
        var value = start + pixelDelta * step * scale;
        if (minimum is { } min && value < min)
            value = min;
        if (maximum is { } max && value > max)
            value = max;
        return Math.Round(value, 4);
    }

    private void BeginScrub(AxisEntry axis, PointerPressedEventArgs e)
    {
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed)
            return;

        _scrubAxis = axis;
        _scrubStartX = e.GetPosition(this).X;
        _scrubStartValue = GetValue(axis.Property) ?? 0d;
        e.Pointer.Capture((IInputElement?)e.Source);
        e.Handled = true;
    }

    private void ContinueScrub(PointerEventArgs e)
    {
        if (_scrubAxis is not { } axis)
            return;

        var shift = e.KeyModifiers.HasFlag(KeyModifiers.Shift);
        var delta = e.GetPosition(this).X - _scrubStartX;
        var value = ScrubValue(
            _scrubStartValue,
            delta,
            Step,
            shift,
            Minimum,
            Maximum);

        SetCurrentValue(axis.Property, (double?)value);
        e.Handled = true;
    }

    private void EndScrub(PointerReleasedEventArgs e)
    {
        if (_scrubAxis is not null)
        {
            _scrubAxis = null;
            e.Pointer.Capture(null);
            e.Handled = true;
        }
    }

    private void ApplyRangeToolTips()
    {
        var range = Minimum.HasValue || Maximum.HasValue
            ? $"range {FormatBound(Minimum)} .. {FormatBound(Maximum)}"
            : null;

        Apply(_xAxis, "X", range);
        Apply(_yAxis, "Y", range);
        Apply(_zAxis, "Z", range);

        void Apply(AxisEntry axis, string name, string? tooltip)
        {
            var label = string.IsNullOrWhiteSpace(AxisLabel)
                ? name
                : $"{AxisLabel} {name}";
            ToolTip.SetTip(axis.Field, tooltip is null ? label : $"{label} ({tooltip})");
        }

        static string FormatBound(double? value)
            => value?.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture) ?? "∞";
    }

    private sealed class AxisEntry
    {
        public AxisEntry(
            Grid cell,
            TextBlock label,
            NovaNumberField field,
            StyledProperty<double?> property)
        {
            Cell = cell;
            Label = label;
            Field = field;
            Property = property;
        }

        public Grid Cell { get; }
        public TextBlock Label { get; }
        public NovaNumberField Field { get; }
        public StyledProperty<double?> Property { get; }
    }
}
