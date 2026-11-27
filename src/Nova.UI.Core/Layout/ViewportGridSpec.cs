namespace Nova.UI.Core.Layout;

/// <summary>
/// One solved viewport region in logical (DIP) coordinates. Regions never
/// overlap and never carry negative extents; a collapsed region reports
/// <see cref="Width"/> or <see cref="Height"/> of 0 instead of disappearing
/// from the list, so consumers can address it by id unconditionally.
/// </summary>
public readonly record struct ViewportRegion(string Id, double X, double Y, double Width, double Height)
{
    public bool IsEmpty => Width <= 0d || Height <= 0d;
}

/// <summary>
/// Declarative layout spec for the Nova scene viewport surface.
///
/// The spec owns only the **chrome** around the render target:
///
/// <code>
/// ┌───────────────────────────────┐
/// │ toolbar    (Auto, 可选)        │
/// ├───────────────────────────────┤
/// │ canvas     (*, 最小尺寸)       │   ← 唯一可变区域
/// ├───────────────────────────────┤
/// │ status     (Auto, 可选)        │
/// └───────────────────────────────┘
/// </code>
///
/// Rules (all logical DIP, never physical pixels):
/// - the canvas is the single <c>*</c> consumer; chrome rows keep their
///   declared height;
/// - when the container cannot fit the minimum canvas plus chrome, chrome
///   collapses in a fixed order (status first, then toolbar) and the
///   diagnostic list records why — the canvas is never squeezed below its
///   minimum;
/// - the framebuffer size is <c>ceil(canvas × dpiScale)</c> and is produced by
///   <see cref="ToPixels"/>, so DPI conversion has exactly one home.
///
/// This type has no Avalonia / graphics dependency on purpose: the shell and
/// the native side both consume the same numbers.
/// </summary>
public sealed record ViewportGridSpec
{
    public const string ToolbarRegionId = "viewport.toolbar";
    public const string CanvasRegionId = "viewport.canvas";
    public const string StatusRegionId = "viewport.status";

    /// <summary>Toolbar row height (DIP). Matches the shell toolbar rhythm.</summary>
    public double ToolbarHeight { get; init; } = 28d;

    /// <summary>Status/overlay readout row height (DIP).</summary>
    public double StatusHeight { get; init; } = 22d;

    /// <summary>Minimum canvas size (DIP): below this the chrome collapses.</summary>
    public double MinCanvasWidth { get; init; } = 160d;

    public double MinCanvasHeight { get; init; } = 120d;

    public bool ShowToolbar { get; init; } = true;

    public bool ShowStatus { get; init; } = true;

    public static ViewportGridSpec Default { get; } = new();

    /// <summary>
    /// Solves the region rectangles for a container of the given DIP size.
    /// Never throws; non-finite or negative input collapses to a zero canvas.
    /// </summary>
    public ViewportGridLayout Solve(double width, double height)
        => Solve(width, height, this);

    public static ViewportGridLayout Solve(double width, double height, ViewportGridSpec? spec = null)
    {
        var s = spec ?? Default;
        var diagnostics = new List<string>();

        var w = Finite(width);
        var h = Finite(height);
        if (w <= 0d || h <= 0d)
        {
            diagnostics.Add("container-empty");
            return EmptyResult(diagnostics);
        }

        var toolbar = s.ShowToolbar ? Clamp(s.ToolbarHeight, 0d, h) : 0d;
        var status = s.ShowStatus ? Clamp(s.StatusHeight, 0d, h) : 0d;

        // Collapse chrome in a fixed order until the canvas can hold its
        // minimum. Status goes first because it is pure readout.
        var clamped = false;
        while (h - toolbar - status < s.MinCanvasHeight)
        {
            if (status > 0d)
            {
                status = 0d;
                diagnostics.Add("status-collapsed:insufficient-height");
                clamped = true;
                continue;
            }

            if (toolbar > 0d)
            {
                toolbar = 0d;
                diagnostics.Add("toolbar-collapsed:insufficient-height");
                clamped = true;
                continue;
            }

            break;
        }

        var canvasHeight = Clamp(h - toolbar - status, 0d, h);
        var canvasWidth = w;
        if (canvasWidth < s.MinCanvasWidth)
            diagnostics.Add("canvas-below-min-width");

        double y = 0d;
        var toolbarRegion = toolbar > 0d
            ? new ViewportRegion(ToolbarRegionId, 0d, y, canvasWidth, toolbar)
            : new ViewportRegion(ToolbarRegionId, 0d, y, 0d, 0d);
        y += toolbar;

        var canvasRegion = new ViewportRegion(CanvasRegionId, 0d, y, canvasWidth, canvasHeight);
        y += canvasHeight;

        var statusRegion = status > 0d
            ? new ViewportRegion(StatusRegionId, 0d, y, canvasWidth, status)
            : new ViewportRegion(StatusRegionId, 0d, y, 0d, 0d);

        var regions = new List<ViewportRegion>(3);
        if (s.ShowToolbar) regions.Add(toolbarRegion);
        regions.Add(canvasRegion);
        if (s.ShowStatus) regions.Add(statusRegion);

        return new ViewportGridLayout(
            regions.AsReadOnly(),
            toolbarRegion,
            canvasRegion,
            statusRegion,
            canvasWidth,
            canvasHeight,
            clamped,
            diagnostics.AsReadOnly());
    }

    /// <summary>
    /// Physical framebuffer size for the solved canvas: <c>ceil(dip × scale)</c>.
    /// The only place DIP→pixel rounding for the viewport is decided.
    /// </summary>
    public static ViewportPixelSize ToPixels(ViewportRegion canvas, double dpiScale)
    {
        var scale = double.IsFinite(dpiScale) && dpiScale > 0d ? dpiScale : 1d;
        var w = canvas.Width > 0d ? (int)Math.Ceiling(canvas.Width * scale) : 0;
        var h = canvas.Height > 0d ? (int)Math.Ceiling(canvas.Height * scale) : 0;
        return new ViewportPixelSize(w, h, scale);
    }

    private static ViewportGridLayout EmptyResult(IReadOnlyList<string> diagnostics)
    {
        var empty = new ViewportRegion(CanvasRegionId, 0d, 0d, 0d, 0d);
        return new ViewportGridLayout(
            new[] { empty },
            new ViewportRegion(ToolbarRegionId, 0d, 0d, 0d, 0d),
            empty,
            new ViewportRegion(StatusRegionId, 0d, 0d, 0d, 0d),
            0d,
            0d,
            Clamped: true,
            diagnostics);
    }

    private static double Finite(double value)
        => double.IsFinite(value) ? value : 0d;

    private static double Clamp(double value, double min, double max)
        => value < min ? min : value > max ? max : value;
}

/// <summary>Physical framebuffer size derived from a DIP canvas region.</summary>
public readonly record struct ViewportPixelSize(int Width, int Height, double Scale)
{
    public bool IsEmpty => Width <= 0 || Height <= 0;
}

/// <summary>Result of <see cref="ViewportGridSpec.Solve(double, double, ViewportGridSpec?)"/>.</summary>
public sealed record ViewportGridLayout(
    IReadOnlyList<ViewportRegion> Regions,
    ViewportRegion Toolbar,
    ViewportRegion Canvas,
    ViewportRegion Status,
    double CanvasWidth,
    double CanvasHeight,
    bool Clamped,
    IReadOnlyList<string> Diagnostics)
{
    public ViewportRegion? Find(string id)
    {
        foreach (var region in Regions)
        {
            if (string.Equals(region.Id, id, StringComparison.Ordinal))
                return region;
        }

        return null;
    }
}
