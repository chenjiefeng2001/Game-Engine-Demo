using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls;

/// <summary>
/// Compact color slot with an HSV popover. Dragging the SV square or hue/alpha
/// sliders previews locally; Apply raises one commit for the owner.
/// </summary>
public class NovaColorField : UserControl
{
    public static readonly StyledProperty<string> HexProperty =
        AvaloniaProperty.Register<NovaColorField, string>(nameof(Hex), "#FFFFFFFF");

    public static readonly StyledProperty<bool> IsInvalidProperty =
        AvaloniaProperty.Register<NovaColorField, bool>(nameof(IsInvalid));

    private readonly Border _swatch;
    private readonly TextBlock _hexText;
    private readonly Button _button;
    private readonly Flyout _flyout;
    private readonly NovaColorSvSquare _sv;
    private readonly Slider _hue;
    private readonly Slider _alpha;
    private readonly Border _preview;
    private readonly NovaTextField _hexField;

    private double _h;
    private double _s;
    private double _v = 1d;
    private byte _a = 255;
    private bool _syncing;

    public NovaColorField()
    {
        Classes.Add(NovaControlClasses.ColorField);
        Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeight);
        MinHeight = Height;

        _swatch = new Border
        {
            Width = 16,
            Height = 16,
            CornerRadius = new CornerRadius(3),
            BorderThickness = new Thickness(1),
            BorderBrush = new SolidColorBrush(Color.Parse("#66000000")),
            VerticalAlignment = VerticalAlignment.Center,
            Background = Brushes.White,
        };
        _hexText = new TextBlock
        {
            VerticalAlignment = VerticalAlignment.Center,
            Classes = { NovaControlClasses.Mono },
        };
        var buttonGrid = new NovaGrid
        {
            ColumnDefinitions = new ColumnDefinitions("Auto,*"),
            ColumnSpacing = NovaTokens.Dark.GetNumber(TokenKeys.SpacingSm),
            VerticalAlignment = VerticalAlignment.Center,
        };
        buttonGrid.Children.Add(_swatch);
        Grid.SetColumn(_hexText, 1);
        buttonGrid.Children.Add(_hexText);

        _button = new Button
        {
            Classes = { NovaControlClasses.Button },
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeight),
            Padding = new Thickness(6, 0),
            Content = buttonGrid,
        };
        AutomationProperties.SetName(_button, NovaStrings.Get("inspector.color.title"));
        AutomationProperties.SetAutomationId(_button, "nova.inspector.color");
        ToolTip.SetTip(_button, NovaStrings.Get("inspector.color.title"));

        _sv = new NovaColorSvSquare { Width = 220, Height = 120 };
        _sv.Changed += (_, _) =>
        {
            if (_syncing) return;
            _h = _sv.Hue;
            _s = _sv.Saturation;
            _v = _sv.Value;
            UpdatePreview();
        };

        _hue = new Slider
        {
            Minimum = 0,
            Maximum = 360,
            Height = 20,
            Background = HueBrush(),
        };
        _hue.PropertyChanged += (_, change) =>
        {
            if (change.Property != Slider.ValueProperty || _syncing) return;
            _h = _hue.Value;
            _sv.Hue = _h;
            UpdatePreview();
        };

        _alpha = new Slider { Minimum = 0, Maximum = 255, Height = 20 };
        _alpha.PropertyChanged += (_, change) =>
        {
            if (change.Property != Slider.ValueProperty || _syncing) return;
            _a = (byte)Math.Clamp(Math.Round(_alpha.Value), 0, 255);
            UpdatePreview();
        };

        _preview = new Border
        {
            Width = 44,
            Height = 24,
            CornerRadius = new CornerRadius(3),
            BorderThickness = new Thickness(1),
            BorderBrush = new SolidColorBrush(Color.Parse("#66000000")),
            VerticalAlignment = VerticalAlignment.Center,
        };
        _hexField = new NovaTextField
        {
            Width = 116,
            Watermark = NovaStrings.Get("inspector.color.hex"),
        };
        _hexField.TextCommitted += (_, text) => ApplyHexDraft(text);

        var previewRow = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 8,
            Children =
            {
                _preview,
                _hexField,
            },
        };

        var apply = new Button
        {
            Content = NovaStrings.Get("inspector.color.apply"),
            Classes = { NovaControlClasses.Primary },
            Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeightSm),
        };
        apply.Click += (_, _) => ApplyAndClose();
        var cancel = new Button
        {
            Content = NovaStrings.Get("inspector.color.cancel"),
            Classes = { NovaControlClasses.Subtle },
            Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeightSm),
        };
        cancel.Click += (_, _) => _flyout?.Hide();

        var actions = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 6,
            HorizontalAlignment = HorizontalAlignment.Right,
            Children = { cancel, apply },
        };

        var content = new StackPanel
        {
            Width = 248,
            Spacing = 8,
            Children =
            {
                new TextBlock
                {
                    Text = NovaStrings.Get("inspector.color.title"),
                    FontWeight = FontWeight.SemiBold,
                },
                _sv,
                _hue,
                _alpha,
                previewRow,
                actions,
            },
        };

        _flyout = new Flyout { Content = content, Placement = PlacementMode.TopEdgeAlignedLeft };
        _flyout.Opened += (_, _) => SyncFromHex(Hex);
        _button.Flyout = _flyout;
        Content = _button;

        SyncFromHex(Hex);
    }

    protected override Type StyleKeyOverride => typeof(UserControl);

    public string Hex
    {
        get => GetValue(HexProperty);
        set => SetValue(HexProperty, value);
    }

    public bool IsInvalid
    {
        get => GetValue(IsInvalidProperty);
        set => SetValue(IsInvalidProperty, value);
    }

    public event EventHandler<string>? ColorCommitted;

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);

        if (change.Property == HexProperty)
        {
            SyncFromHex(Hex);
            return;
        }

        if (change.Property == IsInvalidProperty)
        {
            if (IsInvalid) Classes.Add(NovaControlClasses.Invalid);
            else Classes.Remove(NovaControlClasses.Invalid);
        }
    }

    internal void ApplyForTest() => ApplyAndClose();

    private void ApplyHexDraft(string text)
    {
        if (TryParse(text, out var h, out var s, out var v, out var a))
        {
            _h = h;
            _s = s;
            _v = v;
            _a = a;
            SyncVisuals();
        }
        else
        {
            _hexField.IsInvalid = true;
        }
    }

    private void ApplyAndClose()
    {
        var hex = Format(_h, _s, _v, _a);
        SetCurrentValue(HexProperty, hex);
        ColorCommitted?.Invoke(this, hex);
        _flyout.Hide();
    }

    private void SyncFromHex(string value)
    {
        if (!TryParse(value, out var h, out var s, out var v, out var a))
        {
            _h = 0;
            _s = 0;
            _v = 1;
            _a = 255;
        }
        else
        {
            _h = h;
            _s = s;
            _v = v;
            _a = a;
        }

        SyncVisuals();
    }

    private void SyncVisuals()
    {
        _syncing = true;
        try
        {
            _sv.Hue = _h;
            _sv.Saturation = _s;
            _sv.Value = _v;
            _hue.Value = _h;
            _alpha.Value = _a;
            _hexField.Text = Format(_h, _s, _v, _a);
            _hexField.MarkCommitted(_hexField.Text ?? string.Empty);
            _hexField.IsInvalid = false;
        }
        finally
        {
            _syncing = false;
        }

        UpdatePreview();
        _hexText.Text = Format(_h, _s, _v, _a);
        _swatch.Background = new SolidColorBrush(ToColor(_h, _s, _v, _a));
    }

    private void UpdatePreview()
    {
        var color = ToColor(_h, _s, _v, 255);
        _preview.Background = new SolidColorBrush(color);
        _alpha.Background = new LinearGradientBrush
        {
            StartPoint = new RelativePoint(0, 0.5, RelativeUnit.Relative),
            EndPoint = new RelativePoint(1, 0.5, RelativeUnit.Relative),
            GradientStops =
            {
                new GradientStop(Color.FromArgb(0, color.R, color.G, color.B), 0),
                new GradientStop(Color.FromArgb(255, color.R, color.G, color.B), 1),
            },
        };
        _hexText.Text = Format(_h, _s, _v, _a);
        _swatch.Background = new SolidColorBrush(ToColor(_h, _s, _v, _a));
    }

    public static string Format(double h, double s, double v, byte a)
    {
        var color = ToColor(h, s, v, 255);
        return $"#{color.R:X2}{color.G:X2}{color.B:X2}{a:X2}";
    }

    public static Color ToColor(double h, double s, double v, byte a)
    {
        h = ((h % 360d) + 360d) % 360d;
        s = Math.Clamp(s, 0d, 1d);
        v = Math.Clamp(v, 0d, 1d);
        var c = v * s;
        var x = c * (1d - Math.Abs(h / 60d % 2d - 1d));
        var m = v - c;
        var (r, g, b) = h switch
        {
            < 60d => (c, x, 0d),
            < 120d => (x, c, 0d),
            < 180d => (0d, c, x),
            < 240d => (0d, x, c),
            < 300d => (x, 0d, c),
            _ => (c, 0d, x),
        };
        return Color.FromArgb(
            a,
            (byte)Math.Round((r + m) * 255d),
            (byte)Math.Round((g + m) * 255d),
            (byte)Math.Round((b + m) * 255d));
    }

    public static bool TryParse(
        string? text,
        out double h,
        out double s,
        out double v,
        out byte a)
    {
        h = 0;
        s = 0;
        v = 1;
        a = 255;
        if (string.IsNullOrWhiteSpace(text))
            return false;

        var value = text.Trim().TrimStart('#');
        if (value.Length is not (6 or 8))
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

        if (value.Length == 8
            && !byte.TryParse(value.AsSpan(6, 2), System.Globalization.NumberStyles.HexNumber,
                System.Globalization.CultureInfo.InvariantCulture, out a))
        {
            return false;
        }

        var max = Math.Max(r, Math.Max(g, b)) / 255d;
        var min = Math.Min(r, Math.Min(g, b)) / 255d;
        var delta = max - min;
        v = max;
        s = max <= 0d ? 0d : delta / max;
        if (delta <= 0d)
        {
            h = 0;
            return true;
        }

        h = max == r / 255d
            ? 60d * (((g - b) / 255d / delta) % 6d)
            : max == g / 255d
                ? 60d * (((b - r) / 255d / delta) + 2d)
                : 60d * (((r - g) / 255d / delta) + 4d);
        if (h < 0d) h += 360d;
        return true;
    }

    private static IBrush HueBrush()
    {
        var brush = new LinearGradientBrush
        {
            StartPoint = new RelativePoint(0, 0.5, RelativeUnit.Relative),
            EndPoint = new RelativePoint(1, 0.5, RelativeUnit.Relative),
        };
        for (var index = 0; index <= 6; index++)
        {
            var color = ToColor(index * 60d, 1d, 1d, 255);
            brush.GradientStops.Add(new GradientStop(color, index / 6d));
        }
        return brush;
    }
}

/// <summary>HSV saturation/value square used by <see cref="NovaColorField"/>.</summary>
public sealed class NovaColorSvSquare : Control
{
    private double _hue;
    private double _saturation;
    private double _value = 1d;

    public double Hue
    {
        get => _hue;
        set
        {
            _hue = value;
            InvalidateVisual();
        }
    }

    public double Saturation
    {
        get => _saturation;
        set
        {
            _saturation = Math.Clamp(value, 0d, 1d);
            InvalidateVisual();
        }
    }

    public double Value
    {
        get => _value;
        set
        {
            _value = Math.Clamp(value, 0d, 1d);
            InvalidateVisual();
        }
    }

    public event EventHandler? Changed;

    public override void Render(DrawingContext context)
    {
        base.Render(context);
        var bounds = new Rect(Bounds.Size);
        if (bounds.Width <= 0 || bounds.Height <= 0)
            return;

        var baseColor = NovaColorField.ToColor(Hue, 1d, 1d, 255);
        context.DrawRectangle(new SolidColorBrush(baseColor), null, bounds);
        context.DrawRectangle(
            new LinearGradientBrush
            {
                StartPoint = new RelativePoint(0, 0.5, RelativeUnit.Relative),
                EndPoint = new RelativePoint(1, 0.5, RelativeUnit.Relative),
                GradientStops =
                {
                    new GradientStop(Colors.White, 0),
                    new GradientStop(Color.FromArgb(0, 255, 255, 255), 1),
                },
            },
            null,
            bounds);
        context.DrawRectangle(
            new LinearGradientBrush
            {
                StartPoint = new RelativePoint(0.5, 0, RelativeUnit.Relative),
                EndPoint = new RelativePoint(0.5, 1, RelativeUnit.Relative),
                GradientStops =
                {
                    new GradientStop(Color.FromArgb(0, 0, 0, 0), 0),
                    new GradientStop(Colors.Black, 1),
                },
            },
            null,
            bounds);

        var x = Saturation * bounds.Width;
        var y = (1d - Value) * bounds.Height;
        context.DrawEllipse(null, new Pen(Brushes.White, 1.5), new Point(x, y), 5, 5);
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed)
            return;
        e.Pointer.Capture(this);
        SetFromPoint(e.GetPosition(this));
        e.Handled = true;
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        if (Equals(e.Pointer.Captured, this))
        {
            SetFromPoint(e.GetPosition(this));
            e.Handled = true;
        }
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        if (Equals(e.Pointer.Captured, this))
        {
            SetFromPoint(e.GetPosition(this));
            e.Pointer.Capture(null);
            e.Handled = true;
        }
    }

    private void SetFromPoint(Point point)
    {
        var width = Math.Max(1d, Bounds.Width);
        var height = Math.Max(1d, Bounds.Height);
        Saturation = Math.Clamp(point.X / width, 0d, 1d);
        Value = Math.Clamp(1d - point.Y / height, 0d, 1d);
        Changed?.Invoke(this, EventArgs.Empty);
    }
}
