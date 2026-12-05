namespace Nova.UI.Core.Viewport;

/// <summary>
/// Right-button disambiguation shared by the viewport and its tests. A small
/// movement is a context click; anything beyond the threshold belongs to the
/// fly-camera gesture.
/// </summary>
public static class ViewportPointerGesture
{
    public const double ContextClickThreshold = 4d;

    public static bool IsContextClick(double dx, double dy, double threshold = ContextClickThreshold)
    {
        var limit = Math.Max(0d, threshold);
        return dx * dx + dy * dy <= limit * limit;
    }
}
