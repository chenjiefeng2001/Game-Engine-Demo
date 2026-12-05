using Nova.UI.Core.Docking;
namespace Nova.Editor.Services.Diagnostics;

/// <summary>
/// Builds an <see cref="EditorDiagnosticsReport"/> from a workspace and, when one
/// is attached, its dock projection health.
///
/// This is the DevTools data source. It is deliberately a *pull* API: nothing is
/// computed unless a user opens DevTools or a test asks, so the diagnostics cost
/// is zero on the interaction path.
/// </summary>
public static class EditorDiagnostics
{
    /// <summary>
    /// Snapshot of the workspace alone (no dock yet). Used before the shell has
    /// initialised its dock, and by headless tests.
    /// </summary>
    public static EditorDiagnosticsReport Capture(EditorWorkspace workspace)
        => Capture(workspace, dock: null);

    public static EditorDiagnosticsReport Capture(
        EditorWorkspace workspace,
        IEditorDockHealth? dock)
    {
        ArgumentNullException.ThrowIfNull(workspace);

        var logCount = workspace.Log.Snapshot().Count;

        if (dock is null)
        {
            return new EditorDiagnosticsReport
            {
                DockRevision = 0,
                DockDigest = string.Empty,
                ProjectionGeneration = 0,
                ProjectionStatus = "Unavailable",
                IsProjectionCurrent = false,
                DegradedHostCount = 0,
                UnresolvedPanelCount = 0,
                HiddenPanelCount = 0,
                FloatRootCount = 0,
                ThemeId = workspace.Theme.Current.Id,
                PersistenceSuppressed = workspace.IsPersistenceSuppressed,
                HasUnsavedLayout = workspace.HasUnsavedDockLayout,
                UndoDepth = workspace.History.UndoCount,
                RedoDepth = workspace.History.RedoCount,
                LogEntryCount = logCount,
            };
        }

        var current = dock.Current;

        return new EditorDiagnosticsReport
        {
            DockRevision = dock.Revision,
            DockDigest = dock.Digest,
            ProjectionGeneration = current?.Generation ?? 0,
            ProjectionStatus = current is { } value ? value.Status : "Pending",
            IsProjectionCurrent = current?.IsCurrent ?? false,
            DegradedHostCount = dock.DegradedHostCount,
            UnresolvedPanelCount = dock.UnresolvedPanelCount,
            HiddenPanelCount = dock.HiddenPanelCount,
            FloatRootCount = dock.FloatRootCount,
            ThemeId = workspace.Theme.Current.Id,
            PersistenceSuppressed = workspace.IsPersistenceSuppressed,
            HasUnsavedLayout = workspace.HasUnsavedDockLayout,
            UndoDepth = workspace.History.UndoCount,
            RedoDepth = workspace.History.RedoCount,
            LogEntryCount = logCount,
        };
    }

    /// <summary>
    /// Writes the report to the console as one entry per line, which is what a
    /// user asked for when they opened DevTools. Returns the line count so the
    /// caller can report "N line(s) copied to the console".
    /// </summary>
    public static int Publish(
        EditorWorkspace workspace,
        IEditorDockHealth? dock,
        EditorLogService log)
    {
        ArgumentNullException.ThrowIfNull(workspace);
        ArgumentNullException.ThrowIfNull(log);

        var report = Capture(workspace, dock);
        var lines = report.ToLines();
        foreach (var line in lines)
        {
            log.Write(new EditorLogEntry(
                DateTimeOffset.Now,
                EditorLogLevel.Info,
                line,
                Category: "Diagnostics",
                Source: "Editor"));
        }

        return lines.Count;
    }
}

/// <summary>
/// The dock health surface DevTools needs. Kept as an interface so
/// <c>Nova.Editor.Services</c> stays free of Avalonia while the shell (which owns
/// the real dock) implements it.
/// </summary>
public interface IEditorDockHealth
{
    long Revision { get; }

    string Digest { get; }

    DockApplyResultView? Current { get; }

    int DegradedHostCount { get; }

    int UnresolvedPanelCount { get; }

    int HiddenPanelCount { get; }

    int FloatRootCount { get; }
}

/// <summary>
/// Framework-neutral copy of the dock's apply result. Only the fields DevTools
/// shows are carried over.
/// </summary>
public readonly record struct DockApplyResultView(
    string Status,
    long Generation,
    bool IsCurrent)
{
    public bool IsDegraded => string.Equals(
        Status,
        EditorDiagnosticsReport.DegradedStatus,
        StringComparison.Ordinal);
}
