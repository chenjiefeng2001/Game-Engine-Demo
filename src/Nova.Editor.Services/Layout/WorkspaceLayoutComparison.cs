using Nova.UI.Core.Layout;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Layout;

/// <summary>
/// Pure structural comparisons for persisted workspace layout sections. Kept
/// separate from <see cref="EditorWorkspace"/> so viewport/bookmark/console
/// equality can be versioned and tested without constructing the editor shell.
/// </summary>
public static class WorkspaceLayoutComparison
{
    public static bool SameAssetBrowserState(
        AssetBrowserState? left,
        AssetBrowserState? right)
    {
        if (ReferenceEquals(left, right))
            return true;
        if (left is null || right is null)
            return false;

        return string.Equals(left.SearchText, right.SearchText, StringComparison.Ordinal)
               && string.Equals(left.FolderPath, right.FolderPath, StringComparison.Ordinal)
               && string.Equals(left.SortMode, right.SortMode, StringComparison.Ordinal)
               && left.Zoom.Equals(right.Zoom);
    }

    public static bool SameViewportState(
        ViewportWorkspaceState? left,
        ViewportWorkspaceState? right)
    {
        if (ReferenceEquals(left, right))
            return true;
        if (left is null || right is null)
            return false;

        var leftBookmarks = left.Bookmarks ?? Array.Empty<ViewportCameraBookmark>();
        var rightBookmarks = right.Bookmarks ?? Array.Empty<ViewportCameraBookmark>();
        if (leftBookmarks.Count != rightBookmarks.Count)
            return false;
        for (var i = 0; i < leftBookmarks.Count; i++)
        {
            if (!string.Equals(
                    leftBookmarks[i].Name,
                    rightBookmarks[i].Name,
                    StringComparison.Ordinal)
                || leftBookmarks[i].Snapshot != rightBookmarks[i].Snapshot)
            {
                return false;
            }
        }

        return left.MeasureStart == right.MeasureStart
            && left.MeasureEnd == right.MeasureEnd
            && SameMeasurements(left.Measurements, right.Measurements)
            && left.TurntableOrbit == right.TurntableOrbit
            && left.GridVisible == right.GridVisible
            && left.GridCellSize == right.GridCellSize
            && left.GridOpacity == right.GridOpacity
            && left.GridPlane == right.GridPlane
            && left.OverlayMask == right.OverlayMask
            && left.OverlayOpacity == right.OverlayOpacity
            && string.Equals(left.OverlayTint, right.OverlayTint,
                StringComparison.Ordinal)
            && left.OverlayMarkerScale == right.OverlayMarkerScale
            && left.OverlayLineWidth == right.OverlayLineWidth
            && string.Equals(left.RenderMode, right.RenderMode,
                StringComparison.Ordinal)
            && left.SsaoEnabled == right.SsaoEnabled
            && left.SsaoStrength == right.SsaoStrength
            && left.ShowNavigationHints == right.ShowNavigationHints
            && left.CursorX == right.CursorX
            && left.CursorY == right.CursorY
            && left.CursorZ == right.CursorZ
            && left.SnapEnabled == right.SnapEnabled
            && left.SnapMode == right.SnapMode
            && left.SnapStep == right.SnapStep
            && left.RotationSnapDegrees == right.RotationSnapDegrees
            && left.ScaleSnapStep == right.ScaleSnapStep
            && left.LayoutMode == right.LayoutMode
            && left.QuadView == right.QuadView
            && left.ActiveViewportSlot == right.ActiveViewportSlot
            && left.QuadSplitX == right.QuadSplitX
            && left.QuadSplitY == right.QuadSplitY
            && SameSlotCameras(left.SlotCameras, right.SlotCameras);
    }

    public static bool SameMeasurements(
        IReadOnlyList<ViewportMeasureSegment>? left,
        IReadOnlyList<ViewportMeasureSegment>? right)
    {
        var leftSegments = left ?? Array.Empty<ViewportMeasureSegment>();
        var rightSegments = right ?? Array.Empty<ViewportMeasureSegment>();
        if (leftSegments.Count != rightSegments.Count)
            return false;
        for (var i = 0; i < leftSegments.Count; i++)
        {
            if (leftSegments[i] != rightSegments[i])
                return false;
        }
        return true;
    }

    public static bool SameSlotCameras(
        IReadOnlyList<ViewportSlotCamera>? left,
        IReadOnlyList<ViewportSlotCamera>? right)
    {
        var leftCameras = left ?? Array.Empty<ViewportSlotCamera>();
        var rightCameras = right ?? Array.Empty<ViewportSlotCamera>();
        if (leftCameras.Count != rightCameras.Count)
            return false;
        for (var i = 0; i < leftCameras.Count; i++)
        {
            if (leftCameras[i].Slot != rightCameras[i].Slot ||
                leftCameras[i].Snapshot != rightCameras[i].Snapshot)
            {
                return false;
            }
        }
        return true;
    }

    public static bool SameConsoleState(ConsoleState? left, ConsoleState? right)
    {
        if (ReferenceEquals(left, right))
            return true;
        if (left is null || right is null)
            return false;

        return left.ShowInfo == right.ShowInfo
            && left.ShowWarning == right.ShowWarning
            && left.ShowError == right.ShowError
            && left.ShowVerbose == right.ShowVerbose
            && left.CollapseRepeats == right.CollapseRepeats
            && left.ErrorPause == right.ErrorPause
            && left.ClearOnPlay == right.ClearOnPlay
            && left.UseRegex == right.UseRegex
            && left.ShowDetail == right.ShowDetail
            && string.Equals(left.SearchText, right.SearchText, StringComparison.Ordinal)
            && string.Equals(left.ExcludeText, right.ExcludeText, StringComparison.Ordinal)
            && string.Equals(left.ContextText, right.ContextText, StringComparison.Ordinal)
            && left.DetailHeight.Equals(right.DetailHeight)
            && left.ScrollOffset.Equals(right.ScrollOffset)
            && left.TimeColumnWidth.Equals(right.TimeColumnWidth)
            && left.CategoryColumnWidth.Equals(right.CategoryColumnWidth)
            && string.Equals(
                left.RemoteLogEndpoint,
                right.RemoteLogEndpoint,
                StringComparison.Ordinal)
            && left.SelectedCategories.SequenceEqual(
                right.SelectedCategories, StringComparer.OrdinalIgnoreCase);
    }
}
