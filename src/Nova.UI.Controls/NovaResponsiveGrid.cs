using Avalonia;
using Avalonia.Controls;

namespace Nova.UI.Controls;

/// <summary>
/// Wrapping tile panel for the asset grid. The column count is derived from the
/// final width, so the same card set reflows from one column at narrow dock
/// widths to many at wide widths without a breakpoint table.
/// </summary>
public class NovaResponsiveGrid : Panel
{
    public static readonly StyledProperty<double> TileWidthProperty =
        AvaloniaProperty.Register<NovaResponsiveGrid, double>(nameof(TileWidth), 96d);

    public static readonly StyledProperty<double> TileHeightProperty =
        AvaloniaProperty.Register<NovaResponsiveGrid, double>(nameof(TileHeight), 82d);

    public static readonly StyledProperty<double> SpacingProperty =
        AvaloniaProperty.Register<NovaResponsiveGrid, double>(nameof(Spacing), 8d);

    static NovaResponsiveGrid()
    {
        AffectsMeasure<NovaResponsiveGrid>(TileWidthProperty, TileHeightProperty, SpacingProperty);
        AffectsArrange<NovaResponsiveGrid>(TileWidthProperty, TileHeightProperty, SpacingProperty);
    }

    public NovaResponsiveGrid() => Classes.Add(NovaControlClasses.ResponsiveGrid);

    protected override Type StyleKeyOverride => typeof(Panel);

    public double TileWidth
    {
        get => GetValue(TileWidthProperty);
        set => SetValue(TileWidthProperty, value);
    }

    public double TileHeight
    {
        get => GetValue(TileHeightProperty);
        set => SetValue(TileHeightProperty, value);
    }

    public double Spacing
    {
        get => GetValue(SpacingProperty);
        set => SetValue(SpacingProperty, value);
    }

    protected override Size MeasureOverride(Size availableSize)
    {
        var tileWidth = EffectiveTileWidth;
        var tileHeight = EffectiveTileHeight;
        var spacing = EffectiveSpacing;
        var width = double.IsInfinity(availableSize.Width) ? tileWidth : availableSize.Width;
        var columns = Math.Max(1, (int)((width + spacing) / (tileWidth + spacing)));
        var rows = Rows(columns);

        foreach (var child in Children)
            child.Measure(new Size(tileWidth, tileHeight));

        var height = rows == 0 ? 0 : rows * tileHeight + (rows - 1) * spacing;
        return new Size(width, height);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        var tileWidth = EffectiveTileWidth;
        var tileHeight = EffectiveTileHeight;
        var spacing = EffectiveSpacing;
        var columns = Math.Max(1, (int)((finalSize.Width + spacing) / (tileWidth + spacing)));

        for (var index = 0; index < Children.Count; index++)
        {
            var column = index % columns;
            var row = index / columns;
            Children[index].Arrange(new Rect(
                column * (tileWidth + spacing),
                row * (tileHeight + spacing),
                tileWidth,
                tileHeight));
        }

        return finalSize;
    }

    private int Rows(int columns)
        => Children.Count == 0 ? 0 : (Children.Count + columns - 1) / columns;

    private double EffectiveTileWidth => Math.Max(24d, TileWidth);
    private double EffectiveTileHeight => Math.Max(24d, TileHeight);
    private double EffectiveSpacing => Math.Max(0d, Spacing);
}
