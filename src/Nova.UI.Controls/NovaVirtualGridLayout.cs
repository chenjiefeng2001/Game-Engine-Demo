namespace Nova.UI.Controls;

/// <summary>
/// Pure layout math for <see cref="NovaVirtualizingGrid"/>. Keeping the tile
/// arithmetic free of Avalonia types means the realized-window policy can be
/// tested without a visual tree, and the panel and the legacy wrap panel can
/// share exactly the same row/column rounding.
/// </summary>
public readonly struct VirtualGridLayoutResult
{
    public VirtualGridLayoutResult(
        int columns,
        int rows,
        double extentWidth,
        double extentHeight,
        int firstIndex,
        int lastIndex)
    {
        Columns = columns;
        Rows = rows;
        ExtentWidth = extentWidth;
        ExtentHeight = extentHeight;
        FirstIndex = firstIndex;
        LastIndex = lastIndex;
    }

    public int Columns { get; }
    public int Rows { get; }
    public double ExtentWidth { get; }
    public double ExtentHeight { get; }
    public int FirstIndex { get; }
    public int LastIndex { get; }

    public int RealizedCount => LastIndex < FirstIndex ? 0 : LastIndex - FirstIndex + 1;
}

/// <summary>
/// Tile geometry and realized-index calculation for a fixed-size virtualizing
/// grid. The policy is deliberately conservative: only rows that intersect the
/// effective viewport plus the requested buffer are realized, so the container
/// count is bounded by the viewport, never by the catalog size.
/// </summary>
public static class NovaVirtualGridLayout
{
    public static int ColumnCount(double availableWidth, double tileWidth, double spacing)
    {
        var tile = Math.Max(24d, tileWidth);
        var gap = Math.Max(0d, spacing);
        var width = double.IsInfinity(availableWidth) || double.IsNaN(availableWidth) ||
                    availableWidth <= 0d
            ? tile
            : availableWidth;
        return Math.Max(1, (int)((width + gap) / (tile + gap)));
    }

    public static VirtualGridLayoutResult Solve(
        int itemCount,
        double availableWidth,
        double viewportTop,
        double viewportHeight,
        double tileWidth,
        double tileHeight,
        double spacing,
        int bufferRows)
    {
        var tileWidthEffective = Math.Max(24d, tileWidth);
        var tileHeightEffective = Math.Max(24d, tileHeight);
        var gap = Math.Max(0d, spacing);
        var columns = ColumnCount(availableWidth, tileWidthEffective, gap);
        var rows = itemCount <= 0 ? 0 : (itemCount + columns - 1) / columns;
        var extentWidth = double.IsInfinity(availableWidth) ||
                          double.IsNaN(availableWidth) ||
                          availableWidth <= 0d
            ? columns * tileWidthEffective + (columns - 1) * gap
            : availableWidth;
        var extentHeight = rows == 0
            ? 0d
            : rows * tileHeightEffective + (rows - 1) * gap;

        if (itemCount <= 0 || rows == 0 || viewportHeight <= 0d)
            return new(columns, rows, extentWidth, extentHeight, 0, -1);

        var pitch = tileHeightEffective + gap;
        var buffer = Math.Max(0, bufferRows);
        var top = Math.Max(0d, viewportTop);
        var firstRow = (int)Math.Floor(top / pitch) - buffer;
        var lastRow = (int)Math.Ceiling((top + viewportHeight) / pitch) - 1 + buffer;
        firstRow = Math.Clamp(firstRow, 0, rows - 1);
        lastRow = Math.Clamp(lastRow, 0, rows - 1);

        if (firstRow > lastRow)
            return new(columns, rows, extentWidth, extentHeight, 0, -1);

        var firstIndex = firstRow * columns;
        var lastIndex = Math.Min(itemCount - 1, (lastRow + 1) * columns - 1);
        return new(columns, rows, extentWidth, extentHeight, firstIndex, lastIndex);
    }
}
