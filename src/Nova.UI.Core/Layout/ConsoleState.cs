namespace Nova.UI.Core.Layout;

/// <summary>
/// Single source of truth for the Console's resizable column budget. The header
/// splitters and every virtualized row read the same VM values, so a drag can
/// never leave the header and rows on different grids.
/// </summary>
public static class ConsoleColumnMetrics
{
    public const double DefaultTimeWidth = 60d;
    public const double DefaultCategoryWidth = 84d;
    public const double SplitterWidth = 4d;
    public const double MinTimeWidth = 44d;
    public const double MaxTimeWidth = 180d;
    public const double MinCategoryWidth = 56d;
    public const double MaxCategoryWidth = 260d;

    public static double ClampTimeWidth(double value)
        => double.IsFinite(value)
            ? Math.Clamp(value, MinTimeWidth, MaxTimeWidth)
            : DefaultTimeWidth;

    public static double ClampCategoryWidth(double value)
        => double.IsFinite(value)
            ? Math.Clamp(value, MinCategoryWidth, MaxCategoryWidth)
            : DefaultCategoryWidth;
}

/// <summary>
/// Persisted filter/detail state of the Console panel. This is intentionally
/// view-independent so the layout serializer can round-trip it without a
/// reference to the Views assembly.
/// </summary>
public sealed record ConsoleState
{
    public bool ShowInfo { get; init; } = true;
    public bool ShowWarning { get; init; } = true;
    public bool ShowError { get; init; } = true;
    public bool ShowVerbose { get; init; } = true;
    public bool CollapseRepeats { get; init; }
    public bool ErrorPause { get; init; } = true;
    public bool ClearOnPlay { get; init; }
    public bool UseRegex { get; init; }
    public bool ShowDetail { get; init; }
    public string SearchText { get; init; } = string.Empty;
    public string ExcludeText { get; init; } = string.Empty;
    public string ContextText { get; init; } = string.Empty;
    public double DetailHeight { get; init; } = 64d;
    public double ScrollOffset { get; init; }
    public double TimeColumnWidth { get; init; } = ConsoleColumnMetrics.DefaultTimeWidth;
    public double CategoryColumnWidth { get; init; } = ConsoleColumnMetrics.DefaultCategoryWidth;
    public string RemoteLogEndpoint { get; init; } = "tcp://127.0.0.1:45123";
    public string[] SelectedCategories { get; init; } = Array.Empty<string>();
}
