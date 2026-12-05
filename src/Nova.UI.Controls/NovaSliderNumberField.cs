using Avalonia;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Layout;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls;

/// <summary>
/// Bounded numeric editor with a compact slider on the left and a fixed-width
/// number field on the right. Dragging previews through the field text only; the
/// model is written once on pointer release so one drag is one undo entry.
/// </summary>
public class NovaSliderNumberField : UserControl
{
    public static readonly StyledProperty<double?> ValueProperty =
        AvaloniaProperty.Register<NovaSliderNumberField, double?>(
            nameof(Value), defaultBindingMode: BindingMode.TwoWay);

    public static readonly StyledProperty<double?> MinimumProperty =
        AvaloniaProperty.Register<NovaSliderNumberField, double?>(nameof(Minimum), 0d);

    public static readonly StyledProperty<double?> MaximumProperty =
        AvaloniaProperty.Register<NovaSliderNumberField, double?>(nameof(Maximum), 100d);

    public static readonly StyledProperty<double> StepProperty =
        AvaloniaProperty.Register<NovaSliderNumberField, double>(nameof(Step), 1d);

    public static readonly StyledProperty<string> FormatProperty =
        AvaloniaProperty.Register<NovaSliderNumberField, string>(nameof(Format), "0.###");

    public static readonly StyledProperty<bool> IsInvalidProperty =
        AvaloniaProperty.Register<NovaSliderNumberField, bool>(nameof(IsInvalid));

    private readonly Slider _slider;
    private readonly NovaNumberField _number;
    private readonly ColumnDefinition _trackColumn;
    private readonly ColumnDefinition _numberColumn;
    private bool _updating;
    private bool _dragging;
    private bool _pending;

    public NovaSliderNumberField()
    {
        Classes.Add(NovaControlClasses.SliderNumberField);
        Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeight);
        MinHeight = Height;

        _slider = new Slider
        {
            Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeight),
            MinWidth = 64,
            VerticalAlignment = VerticalAlignment.Center,
            HorizontalAlignment = HorizontalAlignment.Stretch,
        };
        _slider.Classes.Add(NovaControlClasses.Slider);
        _number = new NovaNumberField
        {
            Width = 54,
            MinWidth = 54,
            VerticalAlignment = VerticalAlignment.Center,
        };
        _number.ValueCommitted += (_, value) => Commit(value);

        _slider.PropertyChanged += (_, change) =>
        {
            if (change.Property != Slider.ValueProperty || _updating)
                return;

            if (_dragging)
            {
                _pending = true;
                _number.SetPreview(_slider.Value);
                return;
            }

            Commit(_slider.Value);
        };
        _slider.PointerPressed += (_, e) =>
        {
            if (!e.GetCurrentPoint(_slider).Properties.IsLeftButtonPressed)
                return;
            _dragging = true;
            _pending = false;
        };
        _slider.PointerReleased += (_, _) => EndDrag();
        _slider.PointerCaptureLost += (_, _) => EndDrag();

        var grid = new NovaGrid
        {
            ColumnSpacing = 6,
            VerticalAlignment = VerticalAlignment.Center,
        };
        _trackColumn = new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) };
        _numberColumn = new ColumnDefinition { Width = new GridLength(54) };
        grid.ColumnDefinitions.Add(_trackColumn);
        grid.ColumnDefinitions.Add(_numberColumn);
        grid.Children.Add(_slider);
        Grid.SetColumn(_number, 1);
        grid.Children.Add(_number);
        Content = grid;

        // A narrow inspector cannot show a usable track beside a 54 DIP number
        // field; collapse the track and let the number field take the row.
        SizeChanged += (_, change) => ApplyResponsiveLayout(change.NewSize.Width);
        ApplyResponsiveLayout(240d);

        ApplyRange();
        SyncFromValue();
    }

    private void ApplyResponsiveLayout(double width)
    {
        var showTrack = width >= 240d;
        _slider.IsVisible = showTrack;
        _trackColumn.Width = showTrack
            ? new GridLength(1, GridUnitType.Star)
            : new GridLength(0);
        _numberColumn.Width = showTrack
            ? new GridLength(54)
            : new GridLength(1, GridUnitType.Star);
        if (showTrack)
        {
            _number.Width = 54;
            _number.MinWidth = 54;
            _number.HorizontalAlignment = HorizontalAlignment.Left;
        }
        else
        {
            _number.Width = double.NaN;
            _number.MinWidth = 54;
            _number.HorizontalAlignment = HorizontalAlignment.Stretch;
        }
    }

    /// <summary>Applies the documented 240 DIP track breakpoint; test hook.</summary>
    internal void ApplyLayoutForTest(double width) => ApplyResponsiveLayout(width);

    protected override Type StyleKeyOverride => typeof(UserControl);

    public double? Value
    {
        get => GetValue(ValueProperty);
        set => SetValue(ValueProperty, value);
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

    public bool IsInvalid
    {
        get => GetValue(IsInvalidProperty);
        set => SetValue(IsInvalidProperty, value);
    }

    /// <summary>Raised after the single model write for a drag or typed commit.</summary>
    public event EventHandler<double>? ValueCommitted;

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);

        if (change.Property == ValueProperty)
        {
            if (!_updating)
                SyncFromValue();
            return;
        }

        if (change.Property == IsInvalidProperty)
        {
            _number.IsInvalid = IsInvalid;
            return;
        }

        if (change.Property == MinimumProperty
            || change.Property == MaximumProperty
            || change.Property == StepProperty
            || change.Property == FormatProperty)
        {
            ApplyRange();
            SyncFromValue();
        }
    }

    internal void BeginDragForTest() => _dragging = true;

    internal void PreviewForTest(double value)
    {
        _slider.Value = value;
    }

    internal void EndDragForTest() => EndDrag();

    private void EndDrag()
    {
        if (!_dragging)
            return;

        _dragging = false;
        if (_pending)
        {
            _pending = false;
            Commit(_slider.Value);
        }
    }

    private void Commit(double value)
    {
        var clamped = Clamp(value);
        if (Nullable.Equals(Value, clamped))
        {
            SyncFromValue();
            return;
        }

        SetCurrentValue(ValueProperty, (double?)clamped);
        ValueCommitted?.Invoke(this, clamped);
    }

    private void SyncFromValue()
    {
        var value = Clamp(Value ?? Minimum ?? 0d);
        _updating = true;
        try
        {
            _slider.Value = value;
            _number.Value = Value ?? value;
        }
        finally
        {
            _updating = false;
        }
    }

    private void ApplyRange()
    {
        var min = Minimum ?? 0d;
        var max = Maximum ?? 100d;
        if (max <= min)
            max = min + 1d;

        _slider.Minimum = min;
        _slider.Maximum = max;
        _slider.SmallChange = Step <= 0d ? 1d : Step;
        _slider.LargeChange = Step <= 0d ? 10d : Step * 10d;
        _slider.TickFrequency = Step <= 0d ? 1d : Step;
        _number.Minimum = Minimum;
        _number.Maximum = Maximum;
        _number.Step = Step;
        _number.Format = Format;
    }

    private double Clamp(double value)
    {
        if (Minimum is { } min && value < min)
            value = min;
        if (Maximum is { } max && value > max)
            value = max;
        return value;
    }
}
