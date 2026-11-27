using Avalonia;
using Avalonia.Controls;
using Nova.UI.Core.Layout;

namespace Nova.UI.Avalonia.Layout;

/// <summary>
/// Hosts the three viewport regions (toolbar / canvas / status) and sizes them
/// from <see cref="ViewportGridSpec"/>. The spec is the single source for the
/// chrome geometry and for the DIP→pixel conversion, so the panel never carries
/// its own magic numbers.
///
/// Assign a child to a region with the attached
/// <see cref="RegionProperty"/> (one of <see cref="ViewportGridSpec"/>'s region
/// ids). Children without a region tag are ignored.
///
/// The panel is deliberately passive: it owns placement and reports the solved
/// geometry. It does not create a graphics surface, bind frames or talk to the
/// native bridge.
/// </summary>
public sealed class ViewportGridPanel : Panel
{
    /// <summary>Region id this child belongs to (attached to a child control).</summary>
    public static readonly AttachedProperty<string?> RegionProperty =
        AvaloniaProperty.RegisterAttached<ViewportGridPanel, Control, string?>("Region");

    /// <summary>Spec override; null uses <see cref="ViewportGridSpec.Default"/>.</summary>
    public static readonly StyledProperty<ViewportGridSpec?> SpecProperty =
        AvaloniaProperty.Register<ViewportGridPanel, ViewportGridSpec?>(nameof(Spec));

    /// <summary>When false the toolbar row is not reserved even if a child exists.</summary>
    public static readonly StyledProperty<bool> ShowToolbarProperty =
        AvaloniaProperty.Register<ViewportGridPanel, bool>(nameof(ShowToolbar), true);

    /// <summary>When false the status row is not reserved even if a child exists.</summary>
    public static readonly StyledProperty<bool> ShowStatusProperty =
        AvaloniaProperty.Register<ViewportGridPanel, bool>(nameof(ShowStatus), true);

    private ViewportGridLayout? _layout;
    private double _renderScaling = 1d;
    private TopLevel? _topLevel;

    public ViewportGridPanel()
    {
        ClipToBounds = true;
    }

    public static void SetRegion(Control control, string? value)
    {
        ArgumentNullException.ThrowIfNull(control);
        control.SetValue(RegionProperty, value);
    }

    public static string? GetRegion(Control control)
    {
        ArgumentNullException.ThrowIfNull(control);
        return control.GetValue(RegionProperty);
    }

    public ViewportGridSpec? Spec
    {
        get => GetValue(SpecProperty);
        set => SetValue(SpecProperty, value);
    }

    public bool ShowToolbar
    {
        get => GetValue(ShowToolbarProperty);
        set => SetValue(ShowToolbarProperty, value);
    }

    public bool ShowStatus
    {
        get => GetValue(ShowStatusProperty);
        set => SetValue(ShowStatusProperty, value);
    }

    /// <summary>True once the panel has solved at least one non-empty canvas.</summary>
    public bool HasSolvedLayout => _layout is { Canvas.IsEmpty: false };

    /// <summary>The most recently solved layout, or null before the first arrange.</summary>
    public ViewportGridLayout? LastLayout => _layout;

    /// <summary>Canvas rectangle in DIP for the last arrange.</summary>
    public ViewportRegion CanvasRegion
        => _layout?.Canvas ?? new ViewportRegion(ViewportGridSpec.CanvasRegionId, 0d, 0d, 0d, 0d);

    /// <summary>Render scaling of the hosting window (1.0 when detached).</summary>
    public double RenderScaling => _renderScaling;

    /// <summary>Physical framebuffer size for the current canvas.</summary>
    public ViewportPixelSize FramebufferSize
        => ViewportGridSpec.ToPixels(CanvasRegion, _renderScaling);

    /// <summary>Raised whenever the solved layout or the render scaling changes.</summary>
    public event EventHandler? ViewportLayoutChanged;

    /// <summary>Finds the child assigned to a region id, or null.</summary>
    public Control? FindRegion(string id)
    {
        foreach (var child in Children)
        {
            if (string.Equals(GetRegion(child), id, StringComparison.Ordinal))
                return child;
        }

        return null;
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        _topLevel = TopLevel.GetTopLevel(this);
        if (_topLevel is not null)
        {
            _topLevel.ScalingChanged += OnTopLevelScalingChanged;
            SetScaling(_topLevel.RenderScaling);
        }
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        if (_topLevel is not null)
        {
            _topLevel.ScalingChanged -= OnTopLevelScalingChanged;
            _topLevel = null;
        }

        base.OnDetachedFromVisualTree(e);
    }

    protected override Size MeasureOverride(Size availableSize)
    {
        var spec = ResolveSpec();
        var toolbar = ShowToolbar
            ? FindRegion(ViewportGridSpec.ToolbarRegionId)
            : null;
        var canvas = FindRegion(ViewportGridSpec.CanvasRegionId);
        var status = ShowStatus
            ? FindRegion(ViewportGridSpec.StatusRegionId)
            : null;

        var availableWidth = availableSize.Width;
        var availableHeight = availableSize.Height;
        var unconstrainedWidth = !double.IsFinite(availableWidth);
        var unconstrainedHeight = !double.IsFinite(availableHeight);

        if (toolbar is not null)
        {
            toolbar.Measure(unconstrainedWidth
                ? new Size(double.PositiveInfinity, spec.ToolbarHeight)
                : new Size(availableWidth, spec.ToolbarHeight));
        }

        if (status is not null)
        {
            status.Measure(unconstrainedWidth
                ? new Size(double.PositiveInfinity, spec.StatusHeight)
                : new Size(availableWidth, spec.StatusHeight));
        }

        var chromeHeight = (toolbar is null ? 0d : spec.ToolbarHeight)
                           + (status is null ? 0d : spec.StatusHeight);

        var canvasWidth = unconstrainedWidth ? double.PositiveInfinity : availableWidth;
        var canvasHeight = unconstrainedHeight
            ? double.PositiveInfinity
            : Math.Max(0d, availableHeight - chromeHeight);

        canvas?.Measure(new Size(canvasWidth, canvasHeight));

        var desiredWidth = unconstrainedWidth
            ? MaxOf(canvas?.DesiredSize.Width ?? 0d, spec.MinCanvasWidth)
            : availableWidth;

        var desiredHeight = unconstrainedHeight
            ? chromeHeight + MaxOf(canvas?.DesiredSize.Height ?? 0d, spec.MinCanvasHeight)
            : availableHeight;

        return new Size(desiredWidth, desiredHeight);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        var toolbar = ShowToolbar ? FindRegion(ViewportGridSpec.ToolbarRegionId) : null;
        var canvas = FindRegion(ViewportGridSpec.CanvasRegionId);
        var status = ShowStatus ? FindRegion(ViewportGridSpec.StatusRegionId) : null;

        var layout = SolveLayout(finalSize);

        ArrangeRegion(toolbar, layout.Toolbar);
        ArrangeRegion(canvas, layout.Canvas);
        ArrangeRegion(status, layout.Status);

        ViewportLayoutChanged?.Invoke(this, EventArgs.Empty);
        return finalSize;
    }

    /// <summary>
    /// Solves the layout for a container size without measuring or arranging any
    /// child. A host that knows its target surface size before the visual pass
    /// (an offscreen render target, a frame transport) can use this to obtain the
    /// framebuffer size early; the result is the same one <see cref="ArrangeOverride"/>
    /// produces for that size.
    /// </summary>
    public ViewportGridLayout SolveLayout(Size containerDip)
    {
        var layoutSpec = ResolveSpec() with
        {
            ShowToolbar = ShowToolbar && FindRegion(ViewportGridSpec.ToolbarRegionId) is not null,
            ShowStatus = ShowStatus && FindRegion(ViewportGridSpec.StatusRegionId) is not null,
        };

        _layout = ViewportGridSpec.Solve(containerDip.Width, containerDip.Height, layoutSpec);
        return _layout;
    }

    private ViewportGridSpec ResolveSpec() => Spec ?? ViewportGridSpec.Default;

    private static void ArrangeRegion(Control? child, ViewportRegion region)
    {
        if (child is null)
            return;

        if (region.IsEmpty)
        {
            // A collapsed chrome row keeps its DIP rectangle at zero size rather
            // than inheriting the previous frame's stale rectangle.
            child.Arrange(new Rect(0d, 0d, 0d, 0d));
            return;
        }

        child.Arrange(new Rect(region.X, region.Y, region.Width, region.Height));
    }

    private void OnTopLevelScalingChanged(object? sender, EventArgs e)
    {
        if (_topLevel is not null)
            SetScaling(_topLevel.RenderScaling);
    }

    private void SetScaling(double scaling)
    {
        var resolved = double.IsFinite(scaling) && scaling > 0d ? scaling : 1d;
        if (Math.Abs(_renderScaling - resolved) < 0.0001d)
            return;

        _renderScaling = resolved;
        ViewportLayoutChanged?.Invoke(this, EventArgs.Empty);
    }

    private static double MaxOf(double a, double b)
        => double.IsFinite(a) ? (a > b ? a : b) : b;
}
