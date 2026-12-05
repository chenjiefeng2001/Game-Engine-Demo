using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Tokens;

namespace Nova.UI.Controls;

/// <summary>
/// Asset slot: type icon, project-relative path, missing/invalid state, locate
/// and browse affordances, and a drop target for the Assets panel payload.
/// </summary>
public class NovaAssetReferenceField : UserControl
{
    public static readonly StyledProperty<string> PathProperty =
        AvaloniaProperty.Register<NovaAssetReferenceField, string>(nameof(Path), string.Empty);

    public static readonly StyledProperty<NovaIconKind> IconProperty =
        AvaloniaProperty.Register<NovaAssetReferenceField, NovaIconKind>(
            nameof(Icon), NovaIconKind.File);

    public static readonly StyledProperty<bool> IsMissingProperty =
        AvaloniaProperty.Register<NovaAssetReferenceField, bool>(nameof(IsMissing));

    public static readonly StyledProperty<bool> IsInvalidProperty =
        AvaloniaProperty.Register<NovaAssetReferenceField, bool>(nameof(IsInvalid));

    public static readonly StyledProperty<string> StatusProperty =
        AvaloniaProperty.Register<NovaAssetReferenceField, string>(nameof(Status), string.Empty);

    public static readonly StyledProperty<string> DragFormatProperty =
        AvaloniaProperty.Register<NovaAssetReferenceField, string>(
            nameof(DragFormat), "nova/asset-path");

    private readonly TextBlock _path;
    private readonly NovaPathIcon _status;
    private readonly Button _locate;
    private readonly Button _browse;

    public NovaAssetReferenceField()
    {
        Classes.Add(NovaControlClasses.AssetReferenceField);
        Height = NovaTokens.Dark.GetNumber(TokenKeys.ControlHeight);
        MinHeight = Height;

        var icon = new NovaPathIcon
        {
            Width = 14,
            Height = 14,
            VerticalAlignment = VerticalAlignment.Center,
        };
        icon.Bind(NovaPathIcon.KindProperty, new Binding(nameof(Icon)) { Source = this });

        _path = new TextBlock
        {
            VerticalAlignment = VerticalAlignment.Center,
            TextTrimming = TextTrimming.CharacterEllipsis,
            Text = NovaStrings.Get("inspector.asset.none"),
            Classes = { NovaControlClasses.Muted },
        };
        // The inspector column is narrow, so the missing/invalid state is a
        // compact warning glyph with the full sentence kept in ToolTip and
        // AutomationProperties.HelpText. Text status next to the two affordances
        // clipped into the browse button at inspector widths.
        _status = new NovaPathIcon
        {
            Kind = NovaIconKind.Warning,
            Width = 12,
            Height = 12,
            VerticalAlignment = VerticalAlignment.Center,
            IsVisible = false,
            Margin = new Thickness(2, 0, 2, 0),
        };

        _locate = CreateButton(
            NovaIconKind.Search,
            NovaStrings.Get("inspector.asset.locate"),
            "nova.inspector.asset.locate");
        _locate.Click += (_, _) => LocateRequested?.Invoke(this, EventArgs.Empty);
        _browse = CreateButton(
            NovaIconKind.DotsHorizontal,
            NovaStrings.Get("inspector.asset.browse"),
            "nova.inspector.asset.browse");
        _browse.Click += (_, _) => BrowseRequested?.Invoke(this, EventArgs.Empty);

        var grid = new NovaGrid
        {
            ColumnDefinitions = new ColumnDefinitions("18,*,Auto,Auto,Auto"),
            ColumnSpacing = NovaTokens.Dark.GetNumber(TokenKeys.SpacingXs),
            VerticalAlignment = VerticalAlignment.Center,
        };
        grid.Children.Add(icon);
        Grid.SetColumn(_path, 1);
        grid.Children.Add(_path);
        Grid.SetColumn(_status, 2);
        grid.Children.Add(_status);
        Grid.SetColumn(_locate, 3);
        grid.Children.Add(_locate);
        Grid.SetColumn(_browse, 4);
        grid.Children.Add(_browse);
        Content = grid;

        DragDrop.SetAllowDrop(this, true);
        AddHandler(DragDrop.DragOverEvent, OnDragOver);
        AddHandler(DragDrop.DropEvent, OnDrop);
        ApplyState();
    }

    protected override Type StyleKeyOverride => typeof(UserControl);

    public string Path
    {
        get => GetValue(PathProperty);
        set => SetValue(PathProperty, value);
    }

    public NovaIconKind Icon
    {
        get => GetValue(IconProperty);
        set => SetValue(IconProperty, value);
    }

    public bool IsMissing
    {
        get => GetValue(IsMissingProperty);
        set => SetValue(IsMissingProperty, value);
    }

    public bool IsInvalid
    {
        get => GetValue(IsInvalidProperty);
        set => SetValue(IsInvalidProperty, value);
    }

    public string Status
    {
        get => GetValue(StatusProperty);
        set => SetValue(StatusProperty, value);
    }

    /// <summary>Drag payload format shared with the Assets panel.</summary>
    public string DragFormat
    {
        get => GetValue(DragFormatProperty);
        set => SetValue(DragFormatProperty, value);
    }

    public event EventHandler? BrowseRequested;

    public event EventHandler? LocateRequested;

    /// <summary>Raised for a dropped asset path so the owner can commit it.</summary>
    public event EventHandler<string>? CommitRequested;

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);

        if (change.Property == PathProperty
            || change.Property == IsMissingProperty
            || change.Property == IsInvalidProperty
            || change.Property == StatusProperty)
        {
            ApplyState();
        }
    }

    private void ApplyState()
    {
        var empty = string.IsNullOrWhiteSpace(Path);
        _path.Text = empty ? NovaStrings.Get("inspector.asset.none") : Path;
        _path.Classes.Set(NovaControlClasses.Muted, empty);
        _path.Classes.Set(NovaControlClasses.Invalid, !empty && (IsMissing || IsInvalid));
        _status.IsVisible = !string.IsNullOrWhiteSpace(Status);
        _status.Classes.Set(NovaControlClasses.Invalid, IsMissing || IsInvalid);
        AutomationProperties.SetName(_status, Status);
        ToolTip.SetTip(this, string.IsNullOrWhiteSpace(Status) ? Path : Status);
        AutomationProperties.SetName(this, empty
            ? NovaStrings.Get("inspector.asset.none")
            : Path);
        AutomationProperties.SetHelpText(this, Status);
    }

    private static Button CreateButton(NovaIconKind icon, string name, string automationId)
    {
        var button = new Button
        {
            Classes = { NovaControlClasses.Subtle },
            Width = 22,
            Height = 22,
            Padding = new Thickness(0),
            VerticalAlignment = VerticalAlignment.Center,
            Content = new NovaPathIcon { Kind = icon, Width = 12, Height = 12 },
        };
        AutomationProperties.SetName(button, name);
        AutomationProperties.SetAutomationId(button, automationId);
        ToolTip.SetTip(button, name);
        return button;
    }

    private void OnDragOver(object? sender, DragEventArgs e)
    {
        if (!string.IsNullOrWhiteSpace(DragFormat)
            && e.Data.Contains(DragFormat))
        {
            e.DragEffects = DragDropEffects.Copy;
            e.Handled = true;
            return;
        }

        e.DragEffects = DragDropEffects.None;
    }

    private void OnDrop(object? sender, DragEventArgs e)
    {
        if (string.IsNullOrWhiteSpace(DragFormat)
            || !e.Data.Contains(DragFormat)
            || e.Data.Get(DragFormat) is not string payload
            || string.IsNullOrWhiteSpace(payload))
        {
            return;
        }

        var prefix = DragFormat + ":";
        var relative = payload.StartsWith(prefix, StringComparison.Ordinal)
            ? payload[prefix.Length..]
            : payload;
        if (relative.Length == 0)
            return;

        CommitRequested?.Invoke(this, relative);
        e.Handled = true;
    }
}
