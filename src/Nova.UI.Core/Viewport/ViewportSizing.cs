namespace Nova.UI.Core.Viewport;

/// <summary>
/// Physical presentation size derived from a DIP canvas and the window's render
/// scaling. The only reason this type exists is to compare before dispatching
/// <c>SET_VIEWPORT_SIZE</c>: sending the same size every frame forces the native
/// FBO to rebuild, which is exactly what the viewport must not do.
/// </summary>
public readonly record struct ViewportResizeRequest(int Width, int Height, double Scale)
{
    public bool IsEmpty => Width <= 0 || Height <= 0;
}

public static class ViewportSizing
{
    /// <summary>Native presentation target maximum (ABI constant, not a new op).</summary>
    public const int MaxWidth = 3840;
    public const int MaxHeight = 2160;

    /// <summary>Below this the canvas is treated as collapsed (no resize sent).</summary>
    public const int MinDimension = 8;

    /// <summary>
    /// <c>ceil(dip × scale)</c>, clamped to the packet capacity. Returns an empty
    /// request when the canvas is collapsed so callers never dispatch 0×0.
    /// </summary>
    public static ViewportResizeRequest ToPhysical(double canvasWidthDip, double canvasHeightDip, double renderScaling)
    {
        var scale = double.IsFinite(renderScaling) && renderScaling > 0d ? renderScaling : 1d;
        if (!double.IsFinite(canvasWidthDip) || !double.IsFinite(canvasHeightDip)
            || canvasWidthDip < MinDimension || canvasHeightDip < MinDimension)
        {
            return new ViewportResizeRequest(0, 0, scale);
        }

        var width = (int)Math.Ceiling(canvasWidthDip * scale);
        var height = (int)Math.Ceiling(canvasHeightDip * scale);
        width = Math.Clamp(width, MinDimension, MaxWidth);
        height = Math.Clamp(height, MinDimension, MaxHeight);
        return new ViewportResizeRequest(width, height, scale);
    }

    /// <summary>True only when a dispatch is actually needed.</summary>
    public static bool NeedsResize(ViewportResizeRequest current, ViewportResizeRequest next)
        => !next.IsEmpty && (current.Width != next.Width || current.Height != next.Height);

    /// <summary>DPI change alone also requires a bitmap rebuild (its Dpi is fixed).</summary>
    public static bool NeedsScaleChange(ViewportResizeRequest current, ViewportResizeRequest next)
        => !next.IsEmpty && Math.Abs(current.Scale - next.Scale) > 0.0001d;

    /// <summary>
    /// A resize may only be dispatched for a real canvas. An empty request
    /// (theme detach, zero bounds, collapsed layout) must never overwrite the
    /// last valid native size with a default.
    /// </summary>
    public static bool ShouldSend(
        ViewportResizeRequest lastSent,
        ViewportResizeRequest next,
        bool force = false)
        => !next.IsEmpty &&
           (force || NeedsResize(lastSent, next) || NeedsScaleChange(lastSent, next));
}
