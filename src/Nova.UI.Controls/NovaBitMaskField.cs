using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Layout;
using Avalonia.Media;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls;

/// <summary>
/// 16-bit layer mask editor. The popover edits a pending value; Apply writes the
/// value once so a multi-layer selection is a single undo entry.
/// </summary>
public class NovaBitMaskField : UserControl
{
    public static readonly StyledProperty<int> ValueProperty =
        AvaloniaProperty.Register<NovaBitMaskField, int>(
            nameof(Value), defaultBindingMode: BindingMode.TwoWay);

    public static readonly StyledProperty<bool> IsInvalidProperty =
        AvaloniaProperty.Register<NovaBitMaskField, bool>(nameof(IsInvalid));

    private const int LayerCount = 16;
    private const int AllLayers = (1 << LayerCount) - 1;

    private readonly Button _button;
    private readonly TextBlock _summary;
    private readonly TextBlock _popupSummary;
    private readonly Flyout _flyout;
    private readonly NovaCheckBox[] _layers = new NovaCheckBox[LayerCount];
    private int _pending;

    public NovaBitMaskField()
    {
        Classes.Add(NovaControlClasses.BitMaskField);
        Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeight);
        MinHeight = Height;

        _summary = new TextBlock
        {
            VerticalAlignment = VerticalAlignment.Center,
            TextTrimming = TextTrimming.CharacterEllipsis,
        };
        var arrow = new NovaPathIcon
        {
            Kind = NovaIconKind.ChevronDown,
            Width = 12,
            Height = 12,
            VerticalAlignment = VerticalAlignment.Center,
            HorizontalAlignment = HorizontalAlignment.Right,
        };
        var buttonGrid = new NovaGrid
        {
            ColumnDefinitions = new ColumnDefinitions("*,Auto"),
            ColumnSpacing = NovaTokens.Dark.GetNumber(TokenKeys.SpacingXs),
        };
        buttonGrid.Children.Add(_summary);
        Grid.SetColumn(arrow, 1);
        buttonGrid.Children.Add(arrow);

        _button = new Button
        {
            Classes = { NovaControlClasses.Field },
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeight),
            Padding = new Thickness(8, 0),
            Content = buttonGrid,
        };
        AutomationProperties.SetName(_button, NovaStrings.Get("inspector.bitmask.title"));
        AutomationProperties.SetAutomationId(_button, "nova.inspector.bitmask");
        ToolTip.SetTip(_button, NovaStrings.Get("inspector.bitmask.tip"));

        _popupSummary = new TextBlock
        {
            Classes = { NovaControlClasses.Muted },
            TextWrapping = TextWrapping.Wrap,
        };

        var layers = new NovaGrid
        {
            ColumnDefinitions = new ColumnDefinitions("*,*,*,*"),
            RowDefinitions = new RowDefinitions("Auto,Auto,Auto,Auto"),
            ColumnSpacing = 6,
            RowSpacing = 4,
        };
        for (var index = 0; index < LayerCount; index++)
        {
            var layer = index + 1;
            var check = new NovaCheckBox
            {
                Content = layer.ToString(System.Globalization.CultureInfo.InvariantCulture),
                Tag = layer,
                MinHeight = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeightSm),
                VerticalContentAlignment = VerticalAlignment.Center,
            };
            check.Click += (_, _) => ToggleLayer(layer);
            _layers[index] = check;
            Grid.SetRow(check, index / 4);
            Grid.SetColumn(check, index % 4);
            layers.Children.Add(check);
        }

        var all = new Button
        {
            Content = NovaStrings.Get("inspector.bitmask.all"),
            Classes = { NovaControlClasses.Subtle },
            Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeightSm),
        };
        all.Click += (_, _) => SetPending(AllLayers);
        var none = new Button
        {
            Content = NovaStrings.Get("inspector.bitmask.none"),
            Classes = { NovaControlClasses.Subtle },
            Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeightSm),
        };
        none.Click += (_, _) => SetPending(0);
        var apply = new Button
        {
            Content = NovaStrings.Get("inspector.bitmask.apply"),
            Classes = { NovaControlClasses.Primary },
            Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeightSm),
        };
        apply.Click += (_, _) => ApplyPending();
        var cancel = new Button
        {
            Content = NovaStrings.Get("inspector.bitmask.cancel"),
            Classes = { NovaControlClasses.Subtle },
            Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeightSm),
        };
        cancel.Click += (_, _) => _flyout?.Hide();

        var actions = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 6,
            HorizontalAlignment = HorizontalAlignment.Right,
        };
        actions.Children.Add(all);
        actions.Children.Add(none);
        actions.Children.Add(cancel);
        actions.Children.Add(apply);

        var content = new StackPanel
        {
            Width = 248,
            Spacing = 8,
        };
        content.Children.Add(new TextBlock
        {
            Text = NovaStrings.Get("inspector.bitmask.title"),
            FontWeight = FontWeight.SemiBold,
        });
        content.Children.Add(layers);
        content.Children.Add(_popupSummary);
        content.Children.Add(actions);

        _flyout = new Flyout { Content = content, Placement = PlacementMode.TopEdgeAlignedLeft };
        _flyout.Opened += (_, _) => SetPending(Value);
        _button.Flyout = _flyout;
        Content = _button;
        ApplySummary(Value);
    }

    protected override Type StyleKeyOverride => typeof(UserControl);

    public int Value
    {
        get => GetValue(ValueProperty);
        set => SetValue(ValueProperty, value);
    }

    public bool IsInvalid
    {
        get => GetValue(IsInvalidProperty);
        set => SetValue(IsInvalidProperty, value);
    }

    public string Summary => _summary.Text ?? string.Empty;

    public event EventHandler<int>? ValueCommitted;

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);

        if (change.Property == ValueProperty)
        {
            ApplySummary(Value);
            if (IsInvalid) Classes.Add(NovaControlClasses.Invalid);
            return;
        }

        if (change.Property == IsInvalidProperty)
        {
            if (IsInvalid) Classes.Add(NovaControlClasses.Invalid);
            else Classes.Remove(NovaControlClasses.Invalid);
        }
    }

    internal int PendingValueForTest => _pending;

    internal void SetPendingForTest(int value) => SetPending(value);

    internal void ApplyPendingForTest() => ApplyPending();

    private void ToggleLayer(int layer)
    {
        var mask = 1 << (layer - 1);
        SetPending((_pending & mask) != 0 ? _pending & ~mask : _pending | mask);
    }

    private void SetPending(int value)
    {
        _pending = Math.Clamp(value, 0, AllLayers);
        for (var index = 0; index < _layers.Length; index++)
            _layers[index].IsChecked = (_pending & (1 << index)) != 0;
        _popupSummary.Text = Describe(_pending);
    }

    private void ApplyPending()
    {
        SetCurrentValue(ValueProperty, _pending);
        ValueCommitted?.Invoke(this, _pending);
        _flyout.Hide();
    }

    private void ApplySummary(int value)
    {
        _summary.Text = Describe(value);
        AutomationProperties.SetHelpText(_button, _summary.Text);
    }

    private static string Describe(int value)
    {
        value = Math.Clamp(value, 0, AllLayers);
        if (value == 0)
            return NovaStrings.Get("inspector.bitmask.none");
        if (value == AllLayers)
            return NovaStrings.Get("inspector.bitmask.all");

        var layers = new List<string>();
        var start = -1;
        for (var bit = 0; bit <= LayerCount; bit++)
        {
            var set = bit < LayerCount && (value & (1 << bit)) != 0;
            if (set && start < 0)
                start = bit;
            else if (!set && start >= 0)
            {
                var first = start + 1;
                var last = bit;
                layers.Add(first == last
                    ? first.ToString(System.Globalization.CultureInfo.InvariantCulture)
                    : $"{first}-{last}");
                start = -1;
            }
        }

        return string.Join(", ", layers);
    }
}
