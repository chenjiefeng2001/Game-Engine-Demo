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

    /// <summary>v1.40 layout ids, matching EngineHost_SetViewportLayout.</summary>
    public const int LayoutSingle = 0;
    public const int LayoutQuad = 1;
    public const int LayoutColumns = 2;
    public const int LayoutRows = 3;

    /// <summary>Number of panes a layout composes (1, 2 or 4).</summary>
    public static int SlotCountForLayout(int layout)
        => layout is LayoutColumns or LayoutRows ? 2
         : layout == LayoutQuad ? SlotCount
         : 1;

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

    /// <summary>
    /// v1.40: pane under a top-left-origin point for a concrete layout id.
    /// Columns only consumes <paramref name="splitX"/> and rows only
    /// <paramref name="splitY"/>, mirroring <c>EngineHost::PaneAtPoint</c>.
    /// </summary>
    public static int PaneAtPoint(double x, double y, double width, double height,
        int layout, double splitX, double splitY)
    {
        if (width <= 0d || height <= 0d)
            return 1;
        if (layout == LayoutColumns)
            return x >= SplitPixel(width, splitX) ? 2 : 1;
        if (layout == LayoutRows)
            return y >= SplitPixel(height, splitY) ? 2 : 1;
        if (layout == LayoutQuad)
            return PaneAtPoint(x, y, width, height, splitX, splitY);
        return 1;
    }

    /// <summary>
    /// Physical framebuffer extent for a DIP extent: <c>ceil(dip × scale)</c>,
    /// the same rounding the presentation target and
    /// <c>ViewportGridSpec.ToPixels</c> use.
    /// </summary>
    public static int PhysicalExtent(double dipExtent, double dpiScale)
    {
        var scale = ValidScale(dpiScale);
        return double.IsFinite(dipExtent) && dipExtent > 0d
            ? (int)Math.Ceiling(dipExtent * scale)
            : 0;
    }

    /// <summary>
    /// Split boundary in DIPs derived from the native framebuffer pixel split,
    /// so the splitter hit test and overlays sit on the rendered pane edge even
    /// at fractional render scaling.
    /// </summary>
    public static double SplitDip(double dipExtent, double dpiScale, double ratio)
    {
        var scale = ValidScale(dpiScale);
        var pixels = PhysicalExtent(dipExtent, scale);
        return pixels <= 0 ? 0d : SplitPixel(pixels, ratio) / scale;
    }

    /// <summary>
    /// Split ratio for a DIP pointer position. The pointer is mapped to the
    /// physical framebuffer pixel under it and the ratio is derived from that
    /// pixel, so dragging the splitter writes a ratio whose native
    /// <see cref="SplitPixel"/> lands on the pixel being dragged even at
    /// fractional render scaling. A half-pixel bias keeps the integer floor
    /// stable across floating-point rounding. The result is clamped to the
    /// native 0.1..0.9 contract; invalid scales fall back to 1 and non-finite
    /// coordinates keep a neutral 0.5 split.
    /// </summary>
    public static double SplitRatioFromDip(double dipExtent, double dpiScale,
        double positionDip)
    {
        var scale = ValidScale(dpiScale);
        var pixels = PhysicalExtent(dipExtent, scale);
        if (pixels <= 1 || !double.IsFinite(positionDip))
            return 0.5d;
        var pixel = Math.Clamp(positionDip * scale, 0d, pixels);
        // Keep a pixel on each side before the ratio clamp, so the native
        // SplitPixel contract (1..extent-1) always has room.
        pixel = Math.Clamp(pixel, 1d, pixels - 1d);
        // Bias by half a pixel: the ratio must survive the native
        // floor(pixels × ratio) round trip without landing one pixel short
        // from floating-point rounding.
        return Math.Clamp((Math.Floor(pixel) + 0.5d) / pixels,
            MinSplit, MaxSplit);
    }

    /// <summary>
    /// Pane under a DIP point, resolving the split against the physical
    /// framebuffer pixels that native hit testing and rendering use. This keeps
    /// managed pane activation aligned with the pane actually drawn under the
    /// cursor at non-integer DPI scales.
    /// </summary>
    public static int PaneAtPointDip(double x, double y,
        double width, double height, double dpiScale,
        double splitX, double splitY)
    {
        var scale = ValidScale(dpiScale);
        var pixelWidth = PhysicalExtent(width, scale);
        var pixelHeight = PhysicalExtent(height, scale);
        if (pixelWidth <= 0 || pixelHeight <= 0)
            return 1;
        var splitPixelX = SplitPixel(pixelWidth, splitX);
        var splitPixelY = SplitPixel(pixelHeight, splitY);
        var right = x * scale >= splitPixelX;
        var bottom = y * scale >= splitPixelY;
        return (bottom ? 2 : 0) + (right ? 1 : 0) + 1;
    }

    /// <summary>
    /// v1.40: DIP hit test for a concrete layout id. Mirrors the native pixel
    /// split so two-pane activation uses the same boundary the host rendered.
    /// </summary>
    public static int PaneAtPointDip(double x, double y,
        double width, double height, double dpiScale, int layout,
        double splitX, double splitY)
    {
        if (layout == LayoutColumns || layout == LayoutRows || layout == LayoutQuad)
        {
            var scale = ValidScale(dpiScale);
            var pixelWidth = PhysicalExtent(width, scale);
            var pixelHeight = PhysicalExtent(height, scale);
            if (pixelWidth <= 0 || pixelHeight <= 0)
                return 1;
            if (layout == LayoutColumns)
                return x * scale >= SplitPixel(pixelWidth, splitX) ? 2 : 1;
            if (layout == LayoutRows)
                return y * scale >= SplitPixel(pixelHeight, splitY) ? 2 : 1;
            var splitPixelX = SplitPixel(pixelWidth, splitX);
            var splitPixelY = SplitPixel(pixelHeight, splitY);
            var right = x * scale >= splitPixelX;
            var bottom = y * scale >= splitPixelY;
            return (bottom ? 2 : 0) + (right ? 1 : 0) + 1;
        }
        return 1;
    }

    /// <summary>
    /// DIP rect of one slot computed from the native physical split and mapped
    /// back to DIPs. Overlay/gizmo projection uses it so the active pane covers
    /// exactly the pixels native rendered, with no sub-pixel gap or overlap.
    /// </summary>
    public static void PaneRectDip(int slot, double width, double height,
        double dpiScale, double splitX, double splitY,
        out double x, out double y, out double paneWidth, out double paneHeight)
    {
        var scale = ValidScale(dpiScale);
        var pixelWidth = PhysicalExtent(width, scale);
        var pixelHeight = PhysicalExtent(height, scale);
        if (pixelWidth <= 0 || pixelHeight <= 0)
        {
            x = 0d;
            y = 0d;
            paneWidth = 0d;
            paneHeight = 0d;
            return;
        }
        PaneRect(slot, pixelWidth, pixelHeight, splitX, splitY,
            out var pixelX, out var pixelY,
            out var pixelPaneWidth, out var pixelPaneHeight);
        x = pixelX / scale;
        y = pixelY / scale;
        paneWidth = pixelPaneWidth / scale;
        paneHeight = pixelPaneHeight / scale;
    }

    private static double ValidScale(double dpiScale)
        => double.IsFinite(dpiScale) && dpiScale > 0d ? dpiScale : 1d;

    /// <summary>
    /// Splitter hit test in DIPs. Columns only own the vertical splitter
    /// (axis 1, moves X), rows only the horizontal one (axis 2, moves Y);
    /// quad prefers the nearer splitter within tolerance. Returns 0 on a miss.
    /// </summary>
    public static int HitTestSplitterDip(double x, double y,
        double width, double height, double dpiScale, int layout,
        double splitX, double splitY, double tolerance = 6d)
    {
        if (width <= 0d || height <= 0d || !double.IsFinite(tolerance) ||
            tolerance < 0d)
            return 0;
        var scale = ValidScale(dpiScale);
        var dx = Math.Abs(x - SplitDip(width, scale, splitX));
        var dy = Math.Abs(y - SplitDip(height, scale, splitY));
        if (layout == LayoutColumns)
            return dx <= tolerance ? 1 : 0;
        if (layout == LayoutRows)
            return dy <= tolerance ? 2 : 0;
        if (layout != LayoutQuad)
            return 0;
        if (dx <= tolerance && dx <= dy)
            return 1;
        return dy <= tolerance ? 2 : 0;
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

    /// <summary>
    /// v1.40: rectangle of one slot for a concrete layout id. Columns consumes
    /// only <paramref name="splitX"/>, rows only <paramref name="splitY"/>;
    /// single fills the frame. Mirrors <c>EngineHost::PaneRect</c> so the drawn
    /// separators, hit testing and gizmo projection stay aligned.
    /// </summary>
    public static void PaneRect(int slot, double width, double height,
        int layout, double splitX, double splitY,
        out double x, out double y, out double paneWidth, out double paneHeight)
    {
        var clampedWidth = Math.Max(0d, width);
        var clampedHeight = Math.Max(0d, height);
        if (layout == LayoutColumns)
        {
            var splitPixel = SplitPixel(clampedWidth, splitX);
            var right = Math.Clamp(slot, 1, 2) == 2;
            x = right ? splitPixel : 0d;
            y = 0d;
            paneWidth = right ? clampedWidth - splitPixel : splitPixel;
            paneHeight = clampedHeight;
            return;
        }
        if (layout == LayoutRows)
        {
            var splitPixel = SplitPixel(clampedHeight, splitY);
            var bottom = Math.Clamp(slot, 1, 2) == 2;
            x = 0d;
            y = bottom ? splitPixel : 0d;
            paneWidth = clampedWidth;
            paneHeight = bottom ? clampedHeight - splitPixel : splitPixel;
            return;
        }
        if (layout == LayoutQuad)
        {
            PaneRect(slot, clampedWidth, clampedHeight, splitX, splitY,
                out x, out y, out paneWidth, out paneHeight);
            return;
        }
        x = 0d;
        y = 0d;
        paneWidth = clampedWidth;
        paneHeight = clampedHeight;
    }

    /// <summary>
    /// v1.40: DIP rect for a concrete layout id, resolved through the native
    /// physical split like <see cref="PaneRectDip(int,double,double,double,double,double,out double,out double,out double,out double)"/>.
    /// </summary>
    public static void PaneRectDip(int slot, double width, double height,
        double dpiScale, int layout, double splitX, double splitY,
        out double x, out double y, out double paneWidth, out double paneHeight)
    {
        var scale = ValidScale(dpiScale);
        var pixelWidth = PhysicalExtent(width, scale);
        var pixelHeight = PhysicalExtent(height, scale);
        if (pixelWidth <= 0 || pixelHeight <= 0)
        {
            x = 0d;
            y = 0d;
            paneWidth = 0d;
            paneHeight = 0d;
            return;
        }
        PaneRect(slot, pixelWidth, pixelHeight, layout, splitX, splitY,
            out var pixelX, out var pixelY,
            out var pixelPaneWidth, out var pixelPaneHeight);
        x = pixelX / scale;
        y = pixelY / scale;
        paneWidth = pixelPaneWidth / scale;
        paneHeight = pixelPaneHeight / scale;
    }
}
