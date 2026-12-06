namespace Nova.UI.Core.Viewport;

/// <summary>
/// v1.34/v1.35 quad-pane geometry. Mirrors the native 2x2 split: slot 1
/// top-left, 2 top-right, 3 bottom-left, 4 bottom-right. The split ratios are
/// width/height fractions in 0.1..0.9 and round to the same integer pixel as
/// <c>EngineHost::PaneRect</c>, so the drawn separators, hit testing and CPU
/// pick rays all agree. The right/bottom pane owns the odd remainder pixel.
/// </summary>
public static class ViewportPaneLayout
{
    public const int SlotCount = 4;
    public const double MinSplit = 0.1d;
    public const double MaxSplit = 0.9d;

    /// <summary>
    /// Mirror of the native rounded split: at least one pixel on each side,
    /// otherwise the ratio scaled to the extent.
    /// </summary>
    public static int SplitPixel(double extent, double ratio)
    {
        if (extent <= 0d)
            return 0;
        var floorExtent = (int)Math.Floor(extent);
        if (floorExtent <= 1)
            return 0;
        var clamped = Math.Clamp(ratio, 0d, 1d);
        var split = (int)Math.Floor(extent * clamped);
        return Math.Clamp(split, 1, floorExtent - 1);
    }

    /// <summary>Pane under a top-left-origin point; 1 outside a valid size.</summary>
    public static int PaneAtPoint(double x, double y, double width, double height)
        => PaneAtPoint(x, y, width, height, 0.5d, 0.5d);

    /// <summary>
    /// Pane under a point for an asymmetric split. Ratios outside the native
    /// 0.1..0.9 contract are clamped so hit testing stays inside the frame.
    /// </summary>
    public static int PaneAtPoint(double x, double y, double width, double height,
        double splitX, double splitY)
    {
        if (width <= 0d || height <= 0d)
            return 1;
        var splitPixelX = SplitPixel(width, splitX);
        var splitPixelY = SplitPixel(height, splitY);
        var right = x >= splitPixelX;
        var bottom = y >= splitPixelY;
        // Slots are 1 TL, 2 TR, 3 BL, 4 BR: the column adds 1, the row adds 2.
        return (bottom ? 2 : 0) + (right ? 1 : 0) + 1;
    }

    /// <summary>Top-left-origin rectangle of one slot in <paramref name="width"/>
    /// x <paramref name="height"/> space.</summary>
    public static void PaneRect(int slot, double width, double height,
        out double x, out double y, out double paneWidth, out double paneHeight)
        => PaneRect(slot, width, height, 0.5d, 0.5d,
            out x, out y, out paneWidth, out paneHeight);

    /// <summary>
    /// Rect of one slot for an asymmetric split. Mirrors the native integer
    /// split so the pane neither overlaps nor leaves a gap.
    /// </summary>
    public static void PaneRect(int slot, double width, double height,
        double splitX, double splitY,
        out double x, out double y, out double paneWidth, out double paneHeight)
    {
        var index = Math.Clamp(slot, 1, SlotCount) - 1;
        var right = index % 2 != 0;
        var bottom = index >= 2;
        var clampedWidth = Math.Max(0d, width);
        var clampedHeight = Math.Max(0d, height);
        var splitPixelX = SplitPixel(clampedWidth, splitX);
        var splitPixelY = SplitPixel(clampedHeight, splitY);
        x = right ? splitPixelX : 0d;
        y = bottom ? splitPixelY : 0d;
        paneWidth = right ? clampedWidth - splitPixelX : splitPixelX;
        paneHeight = bottom ? clampedHeight - splitPixelY : splitPixelY;
    }
}
