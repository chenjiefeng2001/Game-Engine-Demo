namespace Nova.UI.Core.Viewport;

/// <summary>One shaded strip outside the camera frame.</summary>
public readonly record struct ViewportPassepartoutBand(
    double X, double Y, double Width, double Height)
{
    public bool IsEmpty => Width <= 0d || Height <= 0d;
}

/// <summary>
/// Passepartout geometry (no ABI change): in camera view the area outside the scene
/// camera's film frame is darkened. The frame is the largest rectangle with
/// the camera's aspect that fits inside an optional symmetric padding, so a
/// 16:9 camera inside a square viewport yields side bands while a 16:9 camera
/// inside an ultrawide viewport yields top/bottom bands.
/// </summary>
public readonly record struct ViewportPassepartout(
    double Left, double Top, double Width, double Height,
    ViewportPassepartoutBand TopBand,
    ViewportPassepartoutBand BottomBand,
    ViewportPassepartoutBand LeftBand,
    ViewportPassepartoutBand RightBand)
{
    /// <summary>
    /// Computes the camera frame and the four outside bands. Returns false for
    /// non-finite or non-positive sizes/aspect so the view keeps the previous
    /// overlay instead of drawing a degenerate frame.
    /// </summary>
    public static bool TryCompute(
        double viewportWidth, double viewportHeight, double frameAspect,
        double padding, out ViewportPassepartout result)
    {
        result = default;
        if (!double.IsFinite(viewportWidth) || !double.IsFinite(viewportHeight) ||
            viewportWidth <= 0d || viewportHeight <= 0d ||
            !double.IsFinite(frameAspect) || frameAspect <= 0d)
        {
            return false;
        }

        // Keep the padding finite and leave a usable frame even on tiny panes.
        var inset = double.IsFinite(padding) ? Math.Max(0d, padding) : 0d;
        inset = Math.Min(inset, Math.Max(0d, Math.Min(viewportWidth, viewportHeight) * 0.5d - 1d));
        var availableWidth = Math.Max(0d, viewportWidth - inset * 2d);
        var availableHeight = Math.Max(0d, viewportHeight - inset * 2d);

        double frameWidth;
        double frameHeight;
        var availableAspect = availableWidth / availableHeight;
        if (availableAspect > frameAspect)
        {
            // Pillarbox: the frame is height-limited and side bands appear.
            frameHeight = availableHeight;
            frameWidth = frameHeight * frameAspect;
        }
        else
        {
            // Letterbox: the frame is width-limited and top/bottom bands appear.
            frameWidth = availableWidth;
            frameHeight = frameWidth / frameAspect;
        }

        var left = (viewportWidth - frameWidth) * 0.5d;
        var top = (viewportHeight - frameHeight) * 0.5d;
        var right = left + frameWidth;
        var bottom = top + frameHeight;

        // Top/bottom bands span the full width; left/right bands only fill the
        // frame's vertical span, so every point outside the frame is shaded
        // exactly once and the corners never double-blend.
        result = new ViewportPassepartout(
            left, top, frameWidth, frameHeight,
            new ViewportPassepartoutBand(0d, 0d, viewportWidth, top),
            new ViewportPassepartoutBand(0d, bottom, viewportWidth,
                viewportHeight - bottom),
            new ViewportPassepartoutBand(0d, top, left, frameHeight),
            new ViewportPassepartoutBand(right, top, viewportWidth - right,
                frameHeight));
        return true;
    }

    /// <summary>True when the frame covers the whole viewport and nothing is shaded.</summary>
    public bool IsFrameFullViewport =>
        TopBand.IsEmpty && BottomBand.IsEmpty &&
        LeftBand.IsEmpty && RightBand.IsEmpty;
}
