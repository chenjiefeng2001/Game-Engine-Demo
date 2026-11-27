using Avalonia;
using Avalonia.Controls;

namespace Nova.UI.Controls;

/// <summary>
/// Grid with token-driven gutters. Avalonia 11.2 has no built-in
/// <c>Grid.ColumnSpacing</c>, so this control reserves the gutter from the
/// measured/arranged size and offsets each child by its column/row index. All
/// composite layouts use this instead of per-child magic margins.
/// </summary>
public class NovaGrid : Grid
{
    public static readonly StyledProperty<double> ColumnSpacingProperty =
        AvaloniaProperty.Register<NovaGrid, double>(nameof(ColumnSpacing));

    public static readonly StyledProperty<double> RowSpacingProperty =
        AvaloniaProperty.Register<NovaGrid, double>(nameof(RowSpacing));

    public double ColumnSpacing
    {
        get => GetValue(ColumnSpacingProperty);
        set => SetValue(ColumnSpacingProperty, value);
    }

    public double RowSpacing
    {
        get => GetValue(RowSpacingProperty);
        set => SetValue(RowSpacingProperty, value);
    }

    protected override Size MeasureOverride(Size availableSize)
    {
        var horizontal = HorizontalGutter();
        var vertical = VerticalGutter();

        var inner = new Size(
            double.IsFinite(availableSize.Width) ? Math.Max(0d, availableSize.Width - horizontal) : availableSize.Width,
            double.IsFinite(availableSize.Height) ? Math.Max(0d, availableSize.Height - vertical) : availableSize.Height);

        var desired = base.MeasureOverride(inner);
        return new Size(desired.Width + horizontal, desired.Height + vertical);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        var horizontal = HorizontalGutter();
        var vertical = VerticalGutter();

        var inner = new Size(
            Math.Max(0d, finalSize.Width - horizontal),
            Math.Max(0d, finalSize.Height - vertical));

        base.ArrangeOverride(inner);

        var columnSpacing = Math.Max(0d, ColumnSpacing);
        var rowSpacing = Math.Max(0d, RowSpacing);
        if (columnSpacing <= 0d && rowSpacing <= 0d)
            return finalSize;

        foreach (var child in Children)
        {
            if (!child.IsVisible)
                continue;

            var x = child.Bounds.X + GetColumn(child) * columnSpacing;
            var y = child.Bounds.Y + GetRow(child) * rowSpacing;
            child.Arrange(new Rect(x, y, child.Bounds.Width, child.Bounds.Height));
        }

        return finalSize;
    }

    private double HorizontalGutter()
        => Math.Max(0d, ColumnSpacing) * Math.Max(0, ColumnDefinitions.Count - 1);

    private double VerticalGutter()
        => Math.Max(0d, RowSpacing) * Math.Max(0, RowDefinitions.Count - 1);
}
