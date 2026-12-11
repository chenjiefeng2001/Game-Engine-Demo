using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Layout;

/// <summary>
/// Normalizes untrusted layout data (old config, hand-edited JSON, failed restore).
/// Never throws: invalid fields fall back to defaults and the layout remains usable.
/// </summary>
public static class LayoutValidator
{
    private const int MaxViewportBookmarks = 64;
    private const int MaxViewportMeasurements = 64;
    private const int ViewportSlotCount = 4;
    private const float MaxViewportCoordinate = 1_000_000f;
    private const int MaxOverlayMask = (1 << 15) - 1;
    private const float DefaultGridCellSize = 1f;
    private const float DefaultGridOpacity = 0.5f;
    private const int DefaultOverlayMask = (1 << 0) | (1 << 3) | (1 << 4);
    private const float MinQuadSplit = 0.1f;
    private const float MaxQuadSplit = 0.9f;
    private const float DefaultSnapStep = 0.25f;
    private const float DefaultRotationSnapDegrees = 15f;
    private const float DefaultScaleSnapStep = 0.1f;
    private const int MaxSnapMode = 5;

    public static WorkspaceLayout Normalize(WorkspaceLayout? candidate, WorkspaceLayout? defaults = null)
    {
        var fallback = defaults ?? WorkspaceLayout.Default;
        if (candidate is null) return fallback;

        var windowWidth = Finite(candidate.WindowWidth, fallback.WindowWidth, WorkspaceLayout.MinWindowWidth, 10000);
        var windowHeight = Finite(candidate.WindowHeight, fallback.WindowHeight, WorkspaceLayout.MinWindowHeight, 10000);

        var left = Finite(candidate.HierarchyWidth, fallback.HierarchyWidth,
            WorkspaceLayout.MinPanelWidth, Math.Max(WorkspaceLayout.MinPanelWidth, windowWidth - 360));
        var right = Finite(candidate.InspectorWidth, fallback.InspectorWidth,
            WorkspaceLayout.MinPanelWidth, Math.Max(WorkspaceLayout.MinPanelWidth, windowWidth - 360));

        // Preserve a usable center column even if a hand-edited layout is greedy.
        const double centerMinimum = 320;
        var available = Math.Max(2 * WorkspaceLayout.MinPanelWidth, windowWidth - centerMinimum);
        if (left + right > available && left + right > 0)
        {
            var scale = available / (left + right);
            left = Math.Max(WorkspaceLayout.MinPanelWidth, Math.Floor(left * scale));
            right = Math.Max(WorkspaceLayout.MinPanelWidth, Math.Floor(right * scale));
        }

        var console = Finite(candidate.ConsoleHeight, fallback.ConsoleHeight,
            WorkspaceLayout.MinConsoleHeight, WorkspaceLayout.MaxConsoleHeight);
        console = Math.Min(console, Math.Max(WorkspaceLayout.MinConsoleHeight, windowHeight - 220));

        var theme = string.IsNullOrWhiteSpace(candidate.ThemeId) ? fallback.ThemeId : candidate.ThemeId.Trim();

        return new WorkspaceLayout
        {
            SchemaVersion = WorkspaceLayout.CurrentSchemaVersion,
            WindowWidth = windowWidth,
            WindowHeight = windowHeight,
            HierarchyWidth = left,
            InspectorWidth = right,
            ConsoleHeight = console,
            ShowHierarchy = candidate.ShowHierarchy,
            ShowInspector = candidate.ShowInspector,
            ShowConsole = candidate.ShowConsole,
            ThemeId = theme,
            Console = NormalizeConsole(candidate.Console),
            AssetBrowser = NormalizeAssetBrowser(candidate.AssetBrowser),
            Viewport = NormalizeViewport(candidate.Viewport),
            Dock = candidate.Dock,
        };
    }

    private static AssetBrowserState? NormalizeAssetBrowser(AssetBrowserState? candidate)
    {
        if (candidate is null)
            return null;

        return candidate with
        {
            SearchText = Truncate(candidate.SearchText, 512),
            FolderPath = Truncate(candidate.FolderPath, 512),
            Zoom = Finite(candidate.Zoom, 1d, 0.75d, 1.6d),
            SortMode = string.IsNullOrWhiteSpace(candidate.SortMode)
                ? "Name"
                : candidate.SortMode.Trim(),
        };
    }

    private static ConsoleState? NormalizeConsole(ConsoleState? candidate)
    {
        if (candidate is null)
            return null;

        var categories = (candidate.SelectedCategories ?? Array.Empty<string>())
            .Where(category => !string.IsNullOrWhiteSpace(category))
            .Select(category => category.Trim())
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .Take(128)
            .ToArray();

        return candidate with
        {
            SearchText = Truncate(candidate.SearchText, 512),
            ExcludeText = Truncate(candidate.ExcludeText, 512),
            ContextText = Truncate(candidate.ContextText, 512),
            DetailHeight = Finite(candidate.DetailHeight, 64d, 28d, 220d),
            ScrollOffset = Finite(candidate.ScrollOffset, 0d, 0d, 1_000_000d),
            TimeColumnWidth = Finite(
                candidate.TimeColumnWidth,
                ConsoleColumnMetrics.DefaultTimeWidth,
                ConsoleColumnMetrics.MinTimeWidth,
                ConsoleColumnMetrics.MaxTimeWidth),
            CategoryColumnWidth = Finite(
                candidate.CategoryColumnWidth,
                ConsoleColumnMetrics.DefaultCategoryWidth,
                ConsoleColumnMetrics.MinCategoryWidth,
                ConsoleColumnMetrics.MaxCategoryWidth),
            RemoteLogEndpoint = Truncate(candidate.RemoteLogEndpoint, 512),
            SelectedCategories = categories,
        };
    }

    private static ViewportWorkspaceState? NormalizeViewport(
        ViewportWorkspaceState? candidate)
    {
        if (candidate is null)
            return null;

        var bookmarks = (candidate.Bookmarks ?? Array.Empty<ViewportCameraBookmark>())
            .Where(bookmark => bookmark is not null
                && !string.IsNullOrWhiteSpace(bookmark.Name))
            .Select(bookmark => bookmark with
            {
                Name = Truncate(bookmark.Name.Trim(), 96),
                Snapshot = NormalizeCameraSnapshot(bookmark.Snapshot),
            })
            .Take(MaxViewportBookmarks)
            .ToArray();

        var measurements = NormalizeMeasurements(candidate.Measurements);
        var legacyStart = NormalizeMeasurePoint(candidate.MeasureStart);
        var legacyEnd = NormalizeMeasurePoint(candidate.MeasureEnd);
        // v7 stored exactly one completed segment in MeasureStart/MeasureEnd.
        // Migrate it into the v8 list only when the list is absent; when both
        // are present the list wins so a re-normalized layout cannot duplicate
        // the mirrored last segment.
        if (measurements.Count == 0 && legacyStart is { } start
            && legacyEnd is { } end)
        {
            measurements.Add(new ViewportMeasureSegment(start, end));
        }
        var lastMeasurement = measurements.Count == 0
            ? null
            : measurements[^1];
        var measureStart = lastMeasurement?.Start;
        var measureEnd = lastMeasurement?.End;
        // Default-valued display preferences are stored as null so the block
        // stays empty when the user never changed them. This also keeps the
        // view-model's idempotent apply check stable for hand-edited layouts
        // that spell out a default explicitly.
        var gridVisible = candidate.GridVisible == true
            ? (bool?)null
            : candidate.GridVisible;
        float? gridCellSize = null;
        if (candidate.GridCellSize is { } cell)
        {
            var normalizedCell = FiniteFloat(
                cell, DefaultGridCellSize, 0.01f, 1000f);
            gridCellSize = normalizedCell == DefaultGridCellSize
                ? null
                : normalizedCell;
        }
        float? gridOpacity = null;
        if (candidate.GridOpacity is { } opacity)
        {
            var normalizedOpacity = FiniteFloat(
                opacity, DefaultGridOpacity, 0f, 1f);
            gridOpacity = normalizedOpacity == DefaultGridOpacity
                ? null
                : normalizedOpacity;
        }
        int? gridPlane = null;
        if (candidate.GridPlane is { } plane)
        {
            var normalizedPlane = Math.Clamp(plane, 0, 2);
            gridPlane = normalizedPlane == 0 ? null : normalizedPlane;
        }
        int? overlayMask = null;
        if (candidate.OverlayMask is { } mask)
        {
            var normalizedMask = Math.Clamp(mask, 0, MaxOverlayMask);
            overlayMask = normalizedMask == DefaultOverlayMask
                ? null
                : normalizedMask;
        }
        float? overlayOpacity = null;
        if (candidate.OverlayOpacity is { } overlayOpacityValue)
        {
            var normalizedOpacity = FiniteFloat(
                overlayOpacityValue, ViewportOverlayStyle.DefaultOpacity,
                ViewportOverlayStyle.MinOpacity,
                ViewportOverlayStyle.MaxOpacity);
            overlayOpacity =
                normalizedOpacity == ViewportOverlayStyle.DefaultOpacity
                    ? null
                    : normalizedOpacity;
        }
        string? overlayTint = null;
        if (candidate.OverlayTint is { } tint &&
            ViewportOverlayStyle.IsKnownTint(tint) &&
            !string.Equals(tint, ViewportOverlayStyle.DefaultTintName,
                StringComparison.Ordinal))
        {
            overlayTint = tint;
        }
        float? overlayMarkerScale = null;
        if (candidate.OverlayMarkerScale is { } markerScale)
        {
            var normalizedScale = FiniteFloat(
                markerScale, ViewportOverlayStyle.DefaultMarkerScale,
                ViewportOverlayStyle.MinMarkerScale,
                ViewportOverlayStyle.MaxMarkerScale);
            overlayMarkerScale =
                normalizedScale == ViewportOverlayStyle.DefaultMarkerScale
                    ? null
                    : normalizedScale;
        }
        float? overlayLineWidth = null;
        if (candidate.OverlayLineWidth is { } lineWidth)
        {
            var normalizedWidth = FiniteFloat(
                lineWidth, ViewportOverlayStyle.DefaultLineWidth,
                ViewportOverlayStyle.MinLineWidth,
                ViewportOverlayStyle.MaxLineWidth);
            overlayLineWidth =
                normalizedWidth == ViewportOverlayStyle.DefaultLineWidth
                    ? null
                    : normalizedWidth;
        }
        var renderMode = SceneViewportRenderMode.IsKnown(candidate.RenderMode)
            && !string.Equals(candidate.RenderMode, "Shaded",
                StringComparison.Ordinal)
            ? candidate.RenderMode
            : null;
        var ssaoEnabled = candidate.SsaoEnabled == true ? true : (bool?)null;
        float? ssaoStrength = null;
        if (candidate.SsaoStrength is { } strength)
        {
            var normalizedStrength = FiniteFloat(strength, 1f, 0f, 1f);
            ssaoStrength = normalizedStrength == 1f ? null : normalizedStrength;
        }
        var showNavigationHints = candidate.ShowNavigationHints == true
            ? (bool?)null
            : candidate.ShowNavigationHints;
        // The cursor is omitted at the origin so an untouched layout keeps no
        // redundant block; non-finite coordinates fall back to the origin.
        float? cursorX = null;
        if (candidate.CursorX is { } x)
        {
            var normalizedX = FiniteFloat(
                x, 0f, -MaxViewportCoordinate, MaxViewportCoordinate);
            cursorX = normalizedX == 0f ? null : normalizedX;
        }
        float? cursorY = null;
        if (candidate.CursorY is { } y)
        {
            var normalizedY = FiniteFloat(
                y, 0f, -MaxViewportCoordinate, MaxViewportCoordinate);
            cursorY = normalizedY == 0f ? null : normalizedY;
        }
        float? cursorZ = null;
        if (candidate.CursorZ is { } z)
        {
            var normalizedZ = FiniteFloat(
                z, 0f, -MaxViewportCoordinate, MaxViewportCoordinate);
            cursorZ = normalizedZ == 0f ? null : normalizedZ;
        }
        var snapEnabled = candidate.SnapEnabled == true ? true : (bool?)null;
        int? snapMode = null;
        if (candidate.SnapMode is { } mode)
        {
            var normalizedMode = Math.Clamp(mode, 0, MaxSnapMode);
            snapMode = normalizedMode == 0 ? null : normalizedMode;
        }
        float? snapStep = null;
        if (candidate.SnapStep is { } translationStep)
        {
            var normalizedStep = FiniteFloat(
                translationStep, DefaultSnapStep, 0.01f, 10f);
            snapStep = normalizedStep == DefaultSnapStep
                ? null
                : normalizedStep;
        }
        float? rotationSnapDegrees = null;
        if (candidate.RotationSnapDegrees is { } rotation)
        {
            var normalizedRotation = FiniteFloat(
                rotation, DefaultRotationSnapDegrees, 1f, 90f);
            rotationSnapDegrees = normalizedRotation == DefaultRotationSnapDegrees
                ? null
                : normalizedRotation;
        }
        float? scaleSnapStep = null;
        if (candidate.ScaleSnapStep is { } scale)
        {
            var normalizedScale = FiniteFloat(
                scale, DefaultScaleSnapStep, 0.01f, 2f);
            scaleSnapStep = normalizedScale == DefaultScaleSnapStep
                ? null
                : normalizedScale;
        }
        int? layoutMode = null;
        if (candidate.LayoutMode is { } layoutCandidate)
        {
            var normalizedMode = Math.Clamp(layoutCandidate,
                ViewportPaneLayout.LayoutSingle,
                ViewportPaneLayout.LayoutRows);
            layoutMode = normalizedMode == ViewportPaneLayout.LayoutSingle
                ? null
                : normalizedMode;
        }
        else if (candidate.QuadView == true)
        {
            // Pre-v1.40 layouts only stored the quad bool.
            layoutMode = ViewportPaneLayout.LayoutQuad;
        }
        var quadView = layoutMode == ViewportPaneLayout.LayoutQuad
            ? true
            : (bool?)null;
        int? activeViewportSlot = null;
        if (candidate.ActiveViewportSlot is { } slot)
        {
            var maxSlot = layoutMode is ViewportPaneLayout.LayoutColumns
                or ViewportPaneLayout.LayoutRows
                ? 2 : ViewportSlotCount;
            var normalizedSlot = Math.Clamp(slot, 1, maxSlot);
            activeViewportSlot = normalizedSlot == 1 ? null : normalizedSlot;
        }
        float? quadSplitX = null;
        if (candidate.QuadSplitX is { } splitX)
        {
            var normalizedSplit = FiniteFloat(splitX, 0.5f, MinQuadSplit, MaxQuadSplit);
            quadSplitX = normalizedSplit == 0.5f ? null : normalizedSplit;
        }
        float? quadSplitY = null;
        if (candidate.QuadSplitY is { } splitY)
        {
            var normalizedSplit = FiniteFloat(splitY, 0.5f, MinQuadSplit, MaxQuadSplit);
            quadSplitY = normalizedSplit == 0.5f ? null : normalizedSplit;
        }
        var slotCameras = (candidate.SlotCameras ?? Array.Empty<ViewportSlotCamera>())
            .Where(camera => camera is not null
                && camera.Slot >= 2
                && camera.Slot <= ViewportSlotCount)
            .Select(camera => camera with
            {
                Snapshot = NormalizeCameraSnapshot(camera.Snapshot),
            })
            .GroupBy(camera => camera.Slot)
            .Select(group => group.First())
            .OrderBy(camera => camera.Slot)
            .ToArray();

        if (bookmarks.Length == 0
            && measurements.Count == 0
            && measureStart is null
            && measureEnd is null
            && candidate.TurntableOrbit
            && gridVisible is null
            && gridCellSize is null
            && gridOpacity is null
            && gridPlane is null
            && overlayMask is null
            && overlayOpacity is null
            && overlayTint is null
            && overlayMarkerScale is null
            && overlayLineWidth is null
            && renderMode is null
            && ssaoEnabled is null
            && ssaoStrength is null
            && showNavigationHints is null
            && cursorX is null && cursorY is null && cursorZ is null
            && snapEnabled is null
            && snapMode is null
            && snapStep is null
            && rotationSnapDegrees is null
            && scaleSnapStep is null
            && layoutMode is null
            && quadView is null
            && activeViewportSlot is null
            && quadSplitX is null
            && quadSplitY is null
            && slotCameras.Length == 0)
        {
            return null;
        }

        return new ViewportWorkspaceState
        {
            Bookmarks = bookmarks.Length == 0 ? null : bookmarks,
            Measurements = measurements.Count == 0
                ? null
                : measurements.ToArray(),
            MeasureStart = measureStart,
            MeasureEnd = measureEnd,
            TurntableOrbit = candidate.TurntableOrbit,
            GridVisible = gridVisible,
            GridCellSize = gridCellSize,
            GridOpacity = gridOpacity,
            GridPlane = gridPlane,
            OverlayMask = overlayMask,
            OverlayOpacity = overlayOpacity,
            OverlayTint = overlayTint,
            OverlayMarkerScale = overlayMarkerScale,
            OverlayLineWidth = overlayLineWidth,
            RenderMode = renderMode,
            SsaoEnabled = ssaoEnabled,
            SsaoStrength = ssaoStrength,
            ShowNavigationHints = showNavigationHints,
            CursorX = cursorX,
            CursorY = cursorY,
            CursorZ = cursorZ,
            SnapEnabled = snapEnabled,
            SnapMode = snapMode,
            SnapStep = snapStep,
            RotationSnapDegrees = rotationSnapDegrees,
            ScaleSnapStep = scaleSnapStep,
            LayoutMode = layoutMode,
            QuadView = quadView,
            ActiveViewportSlot = activeViewportSlot,
            QuadSplitX = quadSplitX,
            QuadSplitY = quadSplitY,
            SlotCameras = slotCameras.Length == 0 ? null : slotCameras,
        };
    }

    private static ViewportCameraSnapshot NormalizeCameraSnapshot(
        ViewportCameraSnapshot snapshot)
    {
        var near = FiniteFloat(snapshot.NearPlane, 0.1f, 0.001f, MaxViewportCoordinate);
        var far = FiniteFloat(snapshot.FarPlane, 1000f, near + 0.001f, MaxViewportCoordinate);
        return new ViewportCameraSnapshot(
            snapshot.Projection == ViewportCameraState.ProjectionOrthographic
                ? ViewportCameraState.ProjectionOrthographic
                : ViewportCameraState.ProjectionPerspective,
            FiniteFloat(snapshot.FocusX, 0f, -MaxViewportCoordinate, MaxViewportCoordinate),
            FiniteFloat(snapshot.FocusY, 0f, -MaxViewportCoordinate, MaxViewportCoordinate),
            FiniteFloat(snapshot.FocusZ, 0f, -MaxViewportCoordinate, MaxViewportCoordinate),
            FiniteFloat(snapshot.Yaw, 0f, -3600f, 3600f),
            FiniteFloat(snapshot.Pitch, 0f, -89.9f, 89.9f),
            FiniteFloat(snapshot.Distance, 10f, 0.1f, 10000f),
            FiniteFloat(snapshot.FieldOfView, 60f, 20f, 120f),
            FiniteFloat(snapshot.OrthographicSize, 5f, 0.1f, 500f),
            near,
            far,
            FiniteFloat(snapshot.Roll, 0f, -3600f, 3600f));
    }

    private static ViewportMeasurePoint? NormalizeMeasurePoint(
        ViewportMeasurePoint? candidate)
    {
        if (candidate is not { } point)
            return null;
        if (!IsFinite(point.X) || !IsFinite(point.Y) || !IsFinite(point.Z))
            return null;

        return new ViewportMeasurePoint(
            Math.Clamp(point.X, -MaxViewportCoordinate, MaxViewportCoordinate),
            Math.Clamp(point.Y, -MaxViewportCoordinate, MaxViewportCoordinate),
            Math.Clamp(point.Z, -MaxViewportCoordinate, MaxViewportCoordinate));
    }

    private static List<ViewportMeasureSegment> NormalizeMeasurements(
        IReadOnlyList<ViewportMeasureSegment>? candidate)
    {
        var result = new List<ViewportMeasureSegment>();
        if (candidate is null)
            return result;
        foreach (var segment in candidate)
        {
            if (segment is null)
                continue;
            var start = NormalizeMeasurePoint(segment.Start);
            var end = NormalizeMeasurePoint(segment.End);
            if (start is not { } normalizedStart || end is not { } normalizedEnd)
                continue;
            var vertex = NormalizeMeasurePoint(segment.Vertex);
            // A segment that declared a vertex but lost it to normalization is
            // an angle with a corrupt ray; drop it instead of silently
            // degrading to a distance between the two ray ends.
            if (segment.Vertex is not null && vertex is null)
                continue;
            result.Add(new ViewportMeasureSegment(
                normalizedStart, normalizedEnd, vertex));
        }
        if (result.Count > MaxViewportMeasurements)
        {
            result.RemoveRange(
                0, result.Count - MaxViewportMeasurements);
        }
        return result;
    }

    private static bool IsFinite(float value)
        => !float.IsNaN(value) && !float.IsInfinity(value);

    private static float FiniteFloat(
        float value,
        float fallback,
        float minimum,
        float maximum)
    {
        if (!IsFinite(value))
            value = fallback;
        return Math.Clamp(value, minimum, Math.Max(minimum, maximum));
    }

    private static string Truncate(string? value, int max)
    {
        if (string.IsNullOrEmpty(value))
            return string.Empty;
        return value.Length <= max ? value : value[..max];
    }

    private static double Finite(double value, double fallback, double minimum, double maximum)
    {
        if (double.IsNaN(value) || double.IsInfinity(value))
            value = fallback;
        return Math.Clamp(value, minimum, Math.Max(minimum, maximum));
    }
}
