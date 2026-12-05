using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Presenters;
using Avalonia.Media;
using Avalonia.Layout;
using Nova.UI.Avalonia;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls;

/// <summary>
/// Label + editor row used by the inspector. The editor is any control supplied
/// as <see cref="Value"/>; this row only owns layout and tokenized classes.
/// </summary>
public class NovaPropertyRow : UserControl
{
    public static readonly StyledProperty<string> LabelProperty =
        AvaloniaProperty.Register<NovaPropertyRow, string>(nameof(Label), string.Empty);

    public static readonly StyledProperty<string?> DescriptionProperty =
        AvaloniaProperty.Register<NovaPropertyRow, string?>(nameof(Description));

    public static readonly StyledProperty<object?> ValueProperty =
        AvaloniaProperty.Register<NovaPropertyRow, object?>(nameof(Value));

    public static readonly StyledProperty<string?> ErrorProperty =
        AvaloniaProperty.Register<NovaPropertyRow, string?>(nameof(Error));

    public static readonly StyledProperty<double> LabelWidthProperty =
        AvaloniaProperty.Register<NovaPropertyRow, double>(nameof(LabelWidth), 0d);

    private readonly TextBlock _label;
    private readonly TextBlock _description;
    private readonly TextBlock _errorText;
    private readonly ContentPresenter _presenter;
    private readonly ColumnDefinition _labelColumn;

    private const double MinLabelWidth = 118d;
    private const double MaxLabelWidth = 150d;

    public NovaPropertyRow()
    {
        Classes.Add(NovaControlClasses.PropertyRow);

        _labelColumn = new ColumnDefinition
        {
            Width = GridLength.Auto,
            MinWidth = MinLabelWidth,
            MaxWidth = MaxLabelWidth,
            SharedSizeGroup = "NovaInspectorLabel",
        };
        _label = new TextBlock
        {
            Classes = { NovaControlClasses.PropertyLabel },
            VerticalAlignment = VerticalAlignment.Center,
            TextTrimming = TextTrimming.CharacterEllipsis,
        };
        _description = new TextBlock
        {
            Classes = { NovaControlClasses.Muted },
            FontSize = NovaTokens.Dark.GetNumber(TokenKeys.FontSizeXs),
            IsVisible = false,
        };
        _errorText = new TextBlock
        {
            Classes = { NovaControlClasses.Invalid },
            FontSize = NovaTokens.Dark.GetNumber(TokenKeys.FontSizeXs),
            TextWrapping = TextWrapping.Wrap,
            IsVisible = false,
        };
        // Errors are announced politely: they appear after a commit instead of
        // stealing focus from the editor the user is still working in.
        AutomationProperties.SetLiveSetting(_errorText, AutomationLiveSetting.Polite);
        _presenter = new ContentPresenter
        {
            VerticalAlignment = VerticalAlignment.Center,
        };

        var editorGrid = new NovaGrid
        {
            RowSpacing = NovaTokens.Dark.GetNumber(TokenKeys.SpacingXxs),
        };
        editorGrid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        editorGrid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        editorGrid.Children.Add(_presenter);

        // Description and the inline error share the second row. Keeping the
        // two-row contract stable also keeps the shared label column aligned.
        var details = new StackPanel
        {
            Spacing = NovaTokens.Dark.GetNumber(TokenKeys.SpacingXxs),
        };
        details.Children.Add(_description);
        details.Children.Add(_errorText);
        Grid.SetRow(details, 1);
        editorGrid.Children.Add(details);

        var grid = new NovaGrid
        {
            ColumnSpacing = NovaTokens.Dark.GetNumber(TokenKeys.SpacingSm),
            Margin = new Thickness(0, NovaTokens.Dark.GetNumber(TokenKeys.SpacingXxs)),
        };
        grid.ColumnDefinitions.Add(_labelColumn);
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.Children.Add(_label);
        Grid.SetColumn(editorGrid, 1);
        grid.Children.Add(editorGrid);

        Content = grid;
        ApplyLabel();
        ApplyDescription();
    }

    protected override Type StyleKeyOverride => typeof(UserControl);

    public string Label
    {
        get => GetValue(LabelProperty);
        set => SetValue(LabelProperty, value);
    }

    public string? Description
    {
        get => GetValue(DescriptionProperty);
        set => SetValue(DescriptionProperty, value);
    }

    public object? Value
    {
        get => GetValue(ValueProperty);
        set => SetValue(ValueProperty, value);
    }

    /// <summary>
    /// Commit failure message shown inline under the editor. Bound from the row
    /// view model so a stale or rejected edit stays visible until the next
    /// successful edit clears it.
    /// </summary>
    public string? Error
    {
        get => GetValue(ErrorProperty);
        set => SetValue(ErrorProperty, value);
    }

    public double LabelWidth
    {
        get => GetValue(LabelWidthProperty);
        set => SetValue(LabelWidthProperty, value);
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);

        switch (change.Property)
        {
            case var property when property == LabelProperty:
                ApplyLabel();
                ApplyLabelAssociation();
                break;
            case var property when property == DescriptionProperty:
                ApplyDescription();
                break;
            case var property when property == ValueProperty:
                _presenter.Content = Value;
                ApplyLabelAssociation();
                break;
            case var property when property == ErrorProperty:
                ApplyError();
                break;
            case var property when property == LabelWidthProperty:
                if (LabelWidth > 0d)
                {
                    _labelColumn.MinWidth = 0d;
                    _labelColumn.MaxWidth = double.PositiveInfinity;
                    _labelColumn.Width = new GridLength(LabelWidth);
                }
                else
                {
                    _labelColumn.MinWidth = MinLabelWidth;
                    _labelColumn.MaxWidth = MaxLabelWidth;
                    _labelColumn.Width = GridLength.Auto;
                }
                break;
        }
    }

    private void ApplyLabel() => _label.Text = Label;

    /// <summary>
    /// Binds the visible label to the editor for assistive technology. When the
    /// platform does not expose LabeledBy, the label text becomes the name.
    /// </summary>
    private void ApplyLabelAssociation()
    {
        if (_presenter.Content is not Control root)
            return;

        // The scalar template wraps all four editors in a Grid. Labeling that
        // wrapper leaves the real input unnamed, so associate the label with
        // every focusable editor in the content (only one is visible at a time).
        foreach (var editor in Descendants(root))
        {
            NovaAutomation.SetLabeledBy(editor, _label, Label);
        }
    }

    private static IEnumerable<Control> Descendants(Control root)
    {
        yield return root;
        if (root is not Panel panel) yield break;
        foreach (var child in panel.Children)
        {
            if (child is not Control control) continue;
            foreach (var descendant in Descendants(control))
                yield return descendant;
        }
    }

    private void ApplyError()
    {
        _errorText.Text = Error;
        _errorText.IsVisible = !string.IsNullOrWhiteSpace(Error);
    }

    private void ApplyDescription()
    {
        _description.Text = Description;
        _description.IsVisible = !string.IsNullOrWhiteSpace(Description);
    }
}
