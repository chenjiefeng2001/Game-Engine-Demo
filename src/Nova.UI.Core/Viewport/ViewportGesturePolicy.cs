namespace Nova.UI.Core.Viewport;

/// <summary>
/// Pure gesture thresholds shared by the viewport view and its regression
/// tests. A press that moves less than the marquee threshold in either axis is
/// a click, not a box selection; callers fall back to point picking.
/// </summary>
public enum ViewportLeftReleaseAction
{
    None,
    RegionPick,
    PointPick,
}

public static class ViewportGesturePolicy
{
    public const double MinimumMarqueePixels = 3d;

    public static bool IsMarquee(double deltaX, double deltaY)
        => Math.Abs(deltaX) >= MinimumMarqueePixels
           && Math.Abs(deltaY) >= MinimumMarqueePixels;

    /// <summary>
    /// The region backend owns the press path. A small release must still
    /// produce a point pick, otherwise single-click selection is unreachable.
    /// </summary>
    public static ViewportLeftReleaseAction ResolveLeftRelease(
        bool supportsRegionPick,
        bool supportsPick,
        double deltaX,
        double deltaY)
    {
        if (supportsRegionPick && IsMarquee(deltaX, deltaY))
            return ViewportLeftReleaseAction.RegionPick;
        return supportsPick
            ? ViewportLeftReleaseAction.PointPick
            : ViewportLeftReleaseAction.None;
    }

    /// <summary>
    /// Blender-style double-click focus. A double click frames the picked
    /// selection only when the pointers stayed inside the click threshold;
    /// a second-click drag is a transform/marquee gesture, not a focus request.
    /// </summary>
    public static bool ShouldFocusAfterClick(
        int clickCount, double deltaX, double deltaY)
        => clickCount >= 2 &&
           ViewportPointerGesture.IsContextClick(deltaX, deltaY);
}
