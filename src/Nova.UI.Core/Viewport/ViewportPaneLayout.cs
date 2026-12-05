namespace Nova.UI.Core.Viewport;

/// <summary>
/// v1.34 quad-pane geometry. Mirrors the native 2x2 split: slot 1 top-left,
/// 2 top-right, 3 bottom-left, 4 bottom-right, with the odd pixel going to the
/// right/bottom pane so every pixel is owned by exactly one pane.
/// </summary>
public static class ViewportPaneLayout
{
    public const int SlotCount = 4;

    /// <summary>Pane under a top-left-origin point; 1 outside a valid size.</summary>
    public static int PaneAtPoint(double x, double y, double width, double height)
    {
        if (width <= 0d || height <= 0d)
            return 1;
        var right = x >= width * 0.5d;
        var bottom = y >= height * 0.5d;
        // Slots are 1 TL, 2 TR, 3 BL, 4 BR: the column adds 1, the row adds 2.
        return (bottom ? 2 : 0) + (right ? 1 : 0) + 1;
    }

    /// <summary>Top-left-origin rectangle of one slot in <paramref name="width"/>
    /// x <paramref name="height"/> space.</summary>
    public static void PaneRect(int slot, double width, double height,
        out double x, out double y, out double paneWidth, out double paneHeight)
    {
        var index = Math.Clamp(slot, 1, SlotCount) - 1;
        var right = index % 2 != 0;
        var bottom = index >= 2;
        // Mirror the native integer half-split: the right/bottom pane owns the
        // odd remainder pixel, so the panes neither overlap nor leave a gap.
        var halfWidth = Math.Floor(Math.Max(0d, width) * 0.5d);
        var halfHeight = Math.Floor(Math.Max(0d, height) * 0.5d);
        x = right ? halfWidth : 0d;
        y = bottom ? halfHeight : 0d;
        paneWidth = right ? Math.Max(0d, width) - halfWidth : halfWidth;
        paneHeight = bottom ? Math.Max(0d, height) - halfHeight : halfHeight;
    }
}
