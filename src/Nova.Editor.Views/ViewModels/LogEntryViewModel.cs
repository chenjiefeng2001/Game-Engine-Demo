using System.Globalization;
using Nova.Editor.Native;
using Nova.Editor.Services.Diagnostics;
using Nova.UI;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.ViewModels;

public sealed class LogEntryViewModel : ObservableObject
{
    public LogEntryViewModel(EditorLogEntry entry)
    {
        Timestamp = entry.Timestamp;
        Level = entry.Level;
        Message = entry.Message;
        Category = entry.CategoryKey;
        Source = entry.Source;
        IsVerbose = entry.IsVerbose;
        Flags = entry.Flags;
        FrameId = entry.FrameId;
        ThreadId = entry.ThreadId;
        ContextId = entry.ContextId;
        Stack = entry.Stack ?? string.Empty;
        var timestampDetailed = entry.Timestamp.ToString(
            "yyyy-MM-dd HH:mm:ss.fff", CultureInfo.InvariantCulture);
        var body = string.IsNullOrWhiteSpace(Stack)
            ? entry.Detail
            : entry.Detail + Environment.NewLine + Environment.NewLine + Stack;
        var structured = string.Join(" ", new[] { FrameLabel, ThreadLabel, ContextLabel }
            .Where(label => label.Length > 0));
        var header = string.Format(CultureInfo.InvariantCulture,
            "[{0}] [{1}] [{2}/{3}]{4}",
            timestampDetailed, entry.Level.ToString().ToUpperInvariant(),
            CategoryKey, Source,
            HasTruncation ? " " + NovaStrings.Get("console.truncated") : string.Empty);
        if (structured.Length > 0)
            header += " [" + structured + "]";
        Detail = header + Environment.NewLine + body;
        TimestampText = entry.Timestamp.ToString("HH:mm:ss", CultureInfo.InvariantCulture);
    }

    /// <summary>Legacy three-argument shape used by tests and older call sites.</summary>
    public LogEntryViewModel(DateTimeOffset timestamp, EditorLogLevel level, string message)
        : this(new EditorLogEntry(timestamp, level, message))
    {
    }

    public DateTimeOffset Timestamp { get; }
    public EditorLogLevel Level { get; }
    public string Message { get; }
    public string Category { get; }
    public string CategoryKey => string.IsNullOrWhiteSpace(Category) ? "General" : Category;
    public string Source { get; }
    public bool IsVerbose { get; }
    public EditorLogFlags Flags { get; }
    public ulong FrameId { get; }
    public ulong ThreadId { get; }
    public ulong ContextId { get; }
    public string Stack { get; }

    public bool HasStack => !string.IsNullOrWhiteSpace(Stack);

    public string ContextLabel => ContextId == 0
        ? string.Empty
        : "#" + ContextId.ToString(CultureInfo.InvariantCulture);

    public string FrameLabel => FrameId == 0
        ? string.Empty
        : NovaStrings.Format("console.frame", FrameId);

    public string ThreadLabel => ThreadId == 0
        ? string.Empty
        : NovaStrings.Format("console.thread", ThreadId);

    public bool CanOpenSource => SourceLocation.TryParse(Source, out _);

    public string SourcePath => SourceLocation.TryParse(Source, out var location)
        ? location.Path
        : string.Empty;

    public int SourceLine => SourceLocation.TryParse(Source, out var location)
        ? location.Line
        : 0;

    public string SourceDisplay => CanOpenSource
        ? SourcePath + ":" + SourceLine.ToString(CultureInfo.InvariantCulture)
        : Source;

    public string DetailBody => string.IsNullOrWhiteSpace(Stack)
        ? Message
        : Message + Environment.NewLine + Environment.NewLine + Stack;

    public bool HasTruncation => Flags != EditorLogFlags.None;
    public bool HasCategoryTruncation => Flags.HasFlag(EditorLogFlags.CategoryTruncated);
    public bool HasSourceTruncation => Flags.HasFlag(EditorLogFlags.SourceTruncated);
    public bool HasMessageTruncation => Flags.HasFlag(EditorLogFlags.MessageTruncated);

    public string TruncationText => HasTruncation
        ? NovaStrings.Get("console.truncated.tip")
        : string.Empty;

    /// <summary>Full entry: timestamp/level/category header plus the raw body.</summary>
    public string Detail { get; }

    public string TimestampText { get; }

    /// <summary>Legacy single-line text; computed only when tests/tools ask for it.</summary>
    public string Text => string.Format(CultureInfo.InvariantCulture,
        "{0}  {1,-7}  {2}  {3}",
        TimestampText, Level.ToString().ToUpperInvariant(),
        CategoryDisplay, Message);

    /// <summary>Column 3 badge text, ellipsized by the template.</summary>
    public string CategoryDisplay => Category;

    /// <summary>Row-level accessible name: time, level, category, source, message.</summary>
    public string AccessibleText =>
        $"{TimestampText} {Level} {CategoryKey} {Source} {Message}"
        + (string.IsNullOrWhiteSpace(FrameLabel) ? string.Empty : " " + FrameLabel)
        + (string.IsNullOrWhiteSpace(ThreadLabel) ? string.Empty : " " + ThreadLabel)
        + (string.IsNullOrWhiteSpace(ContextLabel) ? string.Empty : " " + ContextLabel)
        + (HasTruncation ? " " + NovaStrings.Get("console.truncated") : string.Empty);

    public bool IsInfo => Level == EditorLogLevel.Info;
    public bool IsWarning => Level == EditorLogLevel.Warning;
    public bool IsError => Level == EditorLogLevel.Error;

    /// <summary>
    /// Row marker geometry. Info keeps a neutral chevron so the severity bar,
    /// not a decorative glyph, carries the level for ordinary output.
    /// </summary>
    public NovaIconKind LevelIcon => Level switch
    {
        EditorLogLevel.Warning => NovaIconKind.Warning,
        EditorLogLevel.Error => NovaIconKind.Error,
        _ => NovaIconKind.ChevronRight,
    };

    /// <summary>Row text: first line of the body, with repeats folded separately.</summary>
    public string Summary
    {
        get
        {
            var newline = Message.IndexOf('\n');
            var carriage = Message.IndexOf('\r');
            var cut = newline < 0
                ? carriage
                : carriage >= 0 && carriage < newline ? carriage : newline;
            return cut < 0 ? Message : Message[..cut];
        }
    }

    private int _repeatCount = 1;

    /// <summary>Consecutive-duplicate count while the Collapse filter is on.</summary>
    public int RepeatCount => _repeatCount;

    public bool HasRepeatBadge => _repeatCount > 1;

    public string RepeatBadgeText => NovaStrings.Format("console.repeat", _repeatCount);

    public string DisplayText => _repeatCount > 1
        ? Text + "  (" + NovaStrings.Format("console.repeat", _repeatCount) + ")"
        : Text;

    /// <summary>Copy line that the structured console writes to the clipboard.</summary>
    public string CopyText => Detail;

    internal void IncrementRepeat()
    {
        SetRepeatCount(_repeatCount + 1);
    }

    internal void ResetRepeat()
    {
        if (_repeatCount == 1)
            return;
        SetRepeatCount(1);
    }

    /// <summary>
    /// Makes a row the representative of a new fold after its old representative
    /// was trimmed from the store. Keeps the incremental collapse path exact.
    /// </summary>
    internal void SetRepeatCount(int repeatCount)
    {
        var clamped = Math.Max(1, repeatCount);
        if (_repeatCount == clamped)
            return;
        _repeatCount = clamped;
        Raise(nameof(RepeatCount));
        Raise(nameof(HasRepeatBadge));
        Raise(nameof(RepeatBadgeText));
        Raise(nameof(DisplayText));
    }
}

/// <summary>
/// Worker result for one native log poll. Kept outside the shell's UI methods so
/// the P/Invoke + UTF-8 decode can run on the thread pool.
/// </summary>
internal readonly record struct EngineLogPollResult(
    IReadOnlyList<EngineLogRecordView> Records,
    EngineLogPollInfo Info,
    string? Error);
