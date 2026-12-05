using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls;

/// <summary>
/// Inline Vector3 editor: one row, three equal axis columns. Each colored axis
/// letter is embedded inside the left border of its number field so the control
/// shares the same left/right edges as every scalar row. Dragging an axis letter
/// scrubs the value (Shift gives 0.1x precision); invalid text is rejected by the
/// field and marked with the shared invalid border instead of range copy.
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

    /// <summary>Aggregated validation state propagated to all axis fields.</summary>
    public static readonly StyledProperty<bool> IsInvalidProperty =
        AvaloniaProperty.Register<NovaVector3Field, bool>(nameof(IsInvalid));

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
    private double? _scrubValue;
    private bool _isScrubbing;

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

    public bool IsInvalid
    {
        get => GetValue(IsInvalidProperty);
        set => SetValue(IsInvalidProperty, value);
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

    /// <summary>True while a pointer scrub is previewing a value.</summary>
    public bool IsScrubbing => _isScrubbing;

    /// <summary>The value currently previewed by a scrub; null when idle.</summary>
    public double? CurrentScrubValue => _scrubValue;

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);

        if (change.Property == IsInvalidProperty)
        {
            _xAxis.Field.IsInvalid = IsInvalid;
            _yAxis.Field.IsInvalid = IsInvalid;
            _zAxis.Field.IsInvalid = IsInvalid;
        }
        else if (change.Property == IsZVisibleProperty)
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

        var field = new NovaNumberField
        {
            Value = GetValue(property),
            Minimum = Minimum,
            Maximum = Maximum,
            Step = Step,
            Format = Format,
            CommitOnLostFocus = false,
            MinWidth = 0,
            // The axis letter is painted inside the field's left border. Keeping
            // the gutter inside the input means three vector fields start and end
            // on exactly the same vertical lines as every scalar row.
            Padding = new Thickness(18, 0, 4, 0),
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

        var label = new TextBlock
        {
            Text = axis,
            Foreground = brush,
            FontWeight = FontWeight.SemiBold,
            VerticalAlignment = VerticalAlignment.Center,
            HorizontalAlignment = HorizontalAlignment.Left,
            Margin = new Thickness(6, 0, 0, 0),
            Width = 12,
            Background = Brushes.Transparent,
            Focusable = true,
        };

        var entry = new AxisEntry(cell, label, field, property);
        label.PointerPressed += (_, e) => BeginScrub(entry, e);
        label.PointerMoved += (_, e) => ContinueScrub(e);
        label.PointerReleased += (_, e) => EndScrub(e);
        label.PointerCaptureLost += (_, _) => CancelScrub();
        label.KeyDown += (_, e) =>
        {
            if (e.Key == Key.Escape && _scrubAxis is not null)
            {
                CancelScrub();
                e.Handled = true;
            }
        };

        cell.Children.Add(field);
        cell.Children.Add(label);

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
        _scrubValue = _scrubStartValue;
        _isScrubbing = true;
        axis.Label.Focus();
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

        // Preview only: the visual edit text changes, but the binding and the
        // model stay put until the pointer is released.
        _scrubValue = value;
        axis.Field.SetPreview(value);
        e.Handled = true;
    }

    private void EndScrub(PointerReleasedEventArgs e)
    {
        if (_scrubAxis is { } axis)
        {
            var value = _scrubValue ?? _scrubStartValue;
            _scrubAxis = null;
            _isScrubbing = false;
            _scrubValue = null;
            SetCurrentValue(axis.Property, (double?)value);
            e.Pointer.Capture(null);
            e.Handled = true;
        }
    }

    /// <summary>
    /// Cancels a scrub without writing the model, restoring the axis field's
    /// visible value from the current binding (used by Escape and capture loss).
    /// </summary>
    private void CancelScrub()
    {
        if (_scrubAxis is not { } axis)
            return;

        axis.Field.SetPreview(GetValue(axis.Property));
        _scrubAxis = null;
        _isScrubbing = false;
        _scrubValue = null;
    }

    private void ApplyRangeToolTips()
    {
        var range = Minimum.HasValue || Maximum.HasValue
            ? NovaStrings.Format(
                "inspector.range.tip",
                FormatBound(Minimum),
                FormatBound(Maximum))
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

            // Each axis field is a separate editor; give it an explicit name and
            // a stable, non-translated id so screen readers can tell them apart.
            AutomationProperties.SetName(axis.Field, label);
            AutomationProperties.SetAutomationId(
                axis.Field,
                "nova.vector3." + name.ToLowerInvariant());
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
