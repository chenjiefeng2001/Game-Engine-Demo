using Avalonia;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Layout;
using Avalonia.Media;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls;

/// <summary>
/// Compact four-cell rectangle editor: X / Y / W / H. Used for the native
/// Camera viewport instead of exposing its space-separated transport string.
/// </summary>
public class NovaRectField : UserControl
{
    public static readonly StyledProperty<double?> XProperty =
        AvaloniaProperty.Register<NovaRectField, double?>(
            nameof(X), defaultBindingMode: BindingMode.TwoWay);

    public static readonly StyledProperty<double?> YProperty =
        AvaloniaProperty.Register<NovaRectField, double?>(
            nameof(Y), defaultBindingMode: BindingMode.TwoWay);

    public static readonly StyledProperty<double?> WidthValueProperty =
        AvaloniaProperty.Register<NovaRectField, double?>(
            nameof(WidthValue), defaultBindingMode: BindingMode.TwoWay);

    public static readonly StyledProperty<double?> HeightValueProperty =
        AvaloniaProperty.Register<NovaRectField, double?>(
            nameof(HeightValue), defaultBindingMode: BindingMode.TwoWay);

    public static readonly StyledProperty<double?> MinimumProperty =
        AvaloniaProperty.Register<NovaRectField, double?>(nameof(Minimum));

    public static readonly StyledProperty<double?> MaximumProperty =
        AvaloniaProperty.Register<NovaRectField, double?>(nameof(Maximum));

    public static readonly StyledProperty<double> StepProperty =
        AvaloniaProperty.Register<NovaRectField, double>(nameof(Step), 1d);

    public static readonly StyledProperty<string> FormatProperty =
        AvaloniaProperty.Register<NovaRectField, string>(nameof(Format), "0.###");

    public static readonly StyledProperty<bool> IsInvalidProperty =
        AvaloniaProperty.Register<NovaRectField, bool>(nameof(IsInvalid));

    private static readonly IBrush XBrush = new SolidColorBrush(Color.Parse("#E05252"));
    private static readonly IBrush YBrush = new SolidColorBrush(Color.Parse("#4CAF50"));
    private static readonly IBrush WBrush = new SolidColorBrush(Color.Parse("#42A5F5"));
    private static readonly IBrush HBrush = new SolidColorBrush(Color.Parse("#F0A030"));

    private readonly NovaNumberField _x;
    private readonly NovaNumberField _y;
    private readonly NovaNumberField _width;
    private readonly NovaNumberField _height;

    public NovaRectField()
    {
        Classes.Add(NovaControlClasses.RectField);
        MinHeight = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeight);

        var grid = new NovaGrid
        {
            ColumnSpacing = 4d,
            RowSpacing = 4d,
        };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        _x = CreateCell(grid, 0, 0, "X", XBrush, XProperty);
        _y = CreateCell(grid, 0, 1, "Y", YBrush, YProperty);
        _width = CreateCell(grid, 1, 0, "W", WBrush, WidthValueProperty);
        _height = CreateCell(grid, 1, 1, "H", HBrush, HeightValueProperty);
        Content = grid;
    }

    protected override Type StyleKeyOverride => typeof(UserControl);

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

    public double? WidthValue
    {
        get => GetValue(WidthValueProperty);
        set => SetValue(WidthValueProperty, value);
    }

    public double? HeightValue
    {
        get => GetValue(HeightValueProperty);
        set => SetValue(HeightValueProperty, value);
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

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);

        if (change.Property == IsInvalidProperty)
        {
            _x.IsInvalid = IsInvalid;
            _y.IsInvalid = IsInvalid;
            _width.IsInvalid = IsInvalid;
            _height.IsInvalid = IsInvalid;
        }
        else if (change.Property == MinimumProperty
                 || change.Property == MaximumProperty
                 || change.Property == StepProperty
                 || change.Property == FormatProperty)
        {
            ApplyRange();
        }
    }

    private NovaNumberField CreateCell(
        Grid grid,
        int row,
        int column,
        string label,
        IBrush brush,
        StyledProperty<double?> property)
    {
        var cell = new Grid();
        var field = new NovaNumberField
        {
            Value = GetValue(property),
            MinWidth = 0,
            FontSize = 10,
            Padding = new Thickness(13, 0, 0, 0),
        };
        field.Bind(
            NovaNumberField.ValueProperty,
            new Binding(property.Name) { Source = this, Mode = BindingMode.TwoWay });

        var axis = new TextBlock
        {
            Text = label,
            Foreground = brush,
            FontWeight = FontWeight.SemiBold,
            VerticalAlignment = VerticalAlignment.Center,
            HorizontalAlignment = HorizontalAlignment.Left,
            Margin = new Thickness(4, 0, 0, 0),
            Width = 9,
            Background = Brushes.Transparent,
            IsHitTestVisible = false,
        };

        cell.Children.Add(field);
        cell.Children.Add(axis);
        Grid.SetRow(cell, row);
        Grid.SetColumn(cell, column);
        grid.Children.Add(cell);
        return field;
    }

    private void ApplyRange()
    {
        foreach (var field in new[] { _x, _y, _width, _height })
        {
            field.Minimum = Minimum;
            field.Maximum = Maximum;
            field.Step = Step;
            field.Format = Format;
        }
    }
}
