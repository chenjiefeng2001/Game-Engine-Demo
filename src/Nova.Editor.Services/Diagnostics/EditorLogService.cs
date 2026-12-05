namespace Nova.Editor.Services.Diagnostics;

public enum EditorLogLevel
{
    Info,
    Warning,
    Error,
}

/// <summary>
/// Native truncation bits mirrored from <c>EngineLogRecordV1.flags</c>.
/// Managed-only sinks can set the same bits through <see cref="EditorLogService"/>.
/// </summary>
[Flags]
public enum EditorLogFlags : byte
{
    None = 0,
    CategoryTruncated = 0x01,
    SourceTruncated = 0x02,
    MessageTruncated = 0x04,
    StackTruncated = 0x08,
}

/// <summary>
/// One console line. The three positional parameters are the original shape
/// every managed call site uses; the trailing ones carry the native engine
/// record's structure so the console can filter by category and hide
/// Trace/Debug noise without re-parsing a flattened string.
/// </summary>
public sealed record EditorLogEntry(
    DateTimeOffset Timestamp,
    EditorLogLevel Level,
    string Message,
    string Category = "Editor",
    string Source = "",
    bool IsVerbose = false,
    EditorLogFlags Flags = EditorLogFlags.None,
    ulong FrameId = 0,
    ulong ThreadId = 0,
    ulong ContextId = 0,
    string Stack = "")
{
    /// <summary>Full multi-line text, including the raw body a row truncates.</summary>
    public string Detail => Message;

    /// <summary>Stable key used by search and the category filter.</summary>
    public string CategoryKey => string.IsNullOrWhiteSpace(Category) ? "General" : Category;

    public bool HasTruncation => Flags != EditorLogFlags.None;
}

/// <summary>Small in-memory log used by the shell console. Thread-safe and bounded.</summary>
public sealed class EditorLogService
{
    /// <summary>
    /// Deep enough that a native burst cannot evict the managed history the
    /// shell still shows; the console list applies its own, smaller, view cap.
    /// </summary>
    public const int DefaultCapacity = 4000;

    /// <summary>Managed sinks get the same field budget as the native ring.</summary>
    public const int MaxCategoryChars = 64;

    /// <summary>Managed sinks get the same field budget as the native ring.</summary>
    public const int MaxSourceChars = 256;

    /// <summary>Keep a single managed message from becoming a multi-megabyte copy.</summary>
    public const int MaxMessageChars = 8192;

    /// <summary>Managed sinks get the same stack budget as the native ring.</summary>
    public const int MaxStackChars = 4096;

    private readonly object _gate = new();
    private readonly Queue<EditorLogEntry> _entries = new();
    private readonly int _capacity;

    public EditorLogService(int capacity = DefaultCapacity)
    {
        if (capacity <= 0) throw new ArgumentOutOfRangeException(nameof(capacity));
        _capacity = capacity;
    }

    public event EventHandler<EditorLogEntry>? EntryAdded;

    public void Write(EditorLogLevel level, string message)
        => WriteCore(new EditorLogEntry(DateTimeOffset.Now, level, message));

    public void Write(EditorLogEntry entry) => WriteCore(entry);

    public void Info(string message) => Write(EditorLogLevel.Info, message);
    public void Warning(string message) => Write(EditorLogLevel.Warning, message);
    public void Error(string message) => Write(EditorLogLevel.Error, message);

    /// <summary>Drops every retained entry; the Console clear button uses this.</summary>
    public void Clear()
    {
        lock (_gate)
            _entries.Clear();
    }

    public IReadOnlyList<EditorLogEntry> Snapshot()
    {
        lock (_gate) return _entries.ToArray();
    }

    private void WriteCore(EditorLogEntry entry)
    {
        entry = Normalize(entry);

        lock (_gate)
        {
            _entries.Enqueue(entry);
            while (_entries.Count > _capacity)
                _entries.Dequeue();
        }

        RaiseEntryAdded(entry);
    }

    /// <summary>
    /// Applies the native field budgets to managed logs as well. A single huge
    /// exception string must not become three multi-megabyte copies in the
    /// store, the row and the detail pane.
    /// </summary>
    private static EditorLogEntry Normalize(EditorLogEntry entry)
    {
        var flags = entry.Flags;
        var category = Truncate(entry.Category, MaxCategoryChars, ref flags, EditorLogFlags.CategoryTruncated);
        var source = Truncate(entry.Source, MaxSourceChars, ref flags, EditorLogFlags.SourceTruncated);
        var message = Truncate(entry.Message, MaxMessageChars, ref flags, EditorLogFlags.MessageTruncated);
        var stack = Truncate(entry.Stack, MaxStackChars, ref flags, EditorLogFlags.StackTruncated);
        if (ReferenceEquals(category, entry.Category)
            && ReferenceEquals(source, entry.Source)
            && ReferenceEquals(message, entry.Message)
            && ReferenceEquals(stack, entry.Stack)
            && flags == entry.Flags)
        {
            return entry;
        }

        return entry with
        {
            Category = category,
            Source = source,
            Message = message,
            Stack = stack,
            Flags = flags,
        };
    }

    private static string Truncate(string value, int max, ref EditorLogFlags flags, EditorLogFlags bit)
    {
        if (string.IsNullOrEmpty(value))
            return value ?? string.Empty;
        if (value.Length <= max)
            return value;

        flags |= bit;
        return value[..max];
    }

    private void RaiseEntryAdded(EditorLogEntry entry)
    {
        var handlers = EntryAdded;
        if (handlers is null) return;

        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler<EditorLogEntry>)handler)(this, entry);
            }
            catch
            {
                // Diagnostics sinks must not be able to break a command or the
                // editor shell. A broken console subscriber is logged nowhere,
                // but the model/history invariant remains intact.
            }
        }
    }
}
