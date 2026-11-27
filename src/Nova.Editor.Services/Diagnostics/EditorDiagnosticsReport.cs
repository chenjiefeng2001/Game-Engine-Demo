using System.Globalization;
using System.Text;

namespace Nova.Editor.Services.Diagnostics;

/// <summary>
/// A point-in-time, immutable view of editor health. DevTools and the status bar
/// both read this instead of reaching into live objects, so a diagnostic line is
/// reproducible from the values that produced it.
///
/// All fields are primitives: the report never holds a control, a dock tree or a
/// workspace, which keeps it safe to log, serialize, or assert on in tests.
/// </summary>
public sealed record EditorDiagnosticsReport
{
    public required long DockRevision { get; init; }

    public required string DockDigest { get; init; }

    public required long ProjectionGeneration { get; init; }

    /// <summary>Projection status name, e.g. <c>Healthy</c> or <c>Degraded</c>.</summary>
    public required string ProjectionStatus { get; init; }

    public required bool IsProjectionCurrent { get; init; }

    public required int DegradedHostCount { get; init; }

    public required int UnresolvedPanelCount { get; init; }

    public required int HiddenPanelCount { get; init; }

    public required int FloatRootCount { get; init; }

    public required string ThemeId { get; init; }

    public required bool PersistenceSuppressed { get; init; }

    public required bool HasUnsavedLayout { get; init; }

    public required int UndoDepth { get; init; }

    public required int RedoDepth { get; init; }

    public required int LogEntryCount { get; init; }

    /// <summary>True when any host or the main projection failed to render.</summary>
    public bool IsDegraded => DegradedHostCount > 0
                              || string.Equals(
                                  ProjectionStatus,
                                  DegradedStatus,
                                  StringComparison.Ordinal);

    /// <summary>
    /// The projection status name the dock host reports for a failed projection.
    /// Spelled out here because <c>Nova.Editor.Services</c> deliberately has no
    /// reference to the Avalonia dock assembly.
    /// </summary>
    public const string DegradedStatus = "Degraded";

    /// <summary>
    /// The stable key/value block DevTools prints. Ordering is fixed so two
    /// reports can be diffed line by line.
    /// </summary>
    public string ToText()
    {
        var builder = new StringBuilder(256);
        builder.AppendLine("editor.diagnostics");
        Append(builder, "dock.revision", DockRevision);
        Append(builder, "dock.digest", DockDigest);
        Append(builder, "projection.generation", ProjectionGeneration);
        Append(builder, "projection.status", ProjectionStatus);
        Append(builder, "projection.current", IsProjectionCurrent);
        Append(builder, "hosts.degraded", DegradedHostCount);
        Append(builder, "panels.unresolved", UnresolvedPanelCount);
        Append(builder, "panels.hidden", HiddenPanelCount);
        Append(builder, "float.roots", FloatRootCount);
        Append(builder, "theme.id", ThemeId);
        Append(builder, "layout.persistence-suppressed", PersistenceSuppressed);
        Append(builder, "layout.unsaved", HasUnsavedLayout);
        Append(builder, "history.undo-depth", UndoDepth);
        Append(builder, "history.redo-depth", RedoDepth);
        Append(builder, "log.entries", LogEntryCount);
        return builder.ToString();
    }

    /// <summary>One-line summary for the status bar and log headers.</summary>
    public string ToSummary()
        => string.Format(
            CultureInfo.InvariantCulture,
            "{0} · rev {1} · gen {2} · {3} host(s) degraded · {4} panel(s) unresolved",
            ProjectionStatus,
            DockRevision,
            ProjectionGeneration,
            DegradedHostCount,
            UnresolvedPanelCount);

    public IReadOnlyList<string> ToLines()
        => ToText().Split(
            Environment.NewLine,
            StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);

    private static void Append(StringBuilder builder, string key, long value)
        => builder.AppendLine(string.Format(
            CultureInfo.InvariantCulture,
            "  {0} = {1}",
            key,
            value));

    private static void Append(StringBuilder builder, string key, string value)
        => builder.AppendLine(string.Format(
            CultureInfo.InvariantCulture,
            "  {0} = {1}",
            key,
            value));

    private static void Append(StringBuilder builder, string key, bool value)
        => builder.AppendLine(string.Format(
            CultureInfo.InvariantCulture,
            "  {0} = {1}",
            key,
            value ? "true" : "false"));
}
