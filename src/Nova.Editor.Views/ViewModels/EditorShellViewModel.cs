using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Globalization;
using System.Text;
using Avalonia.Threading;
using Nova.Editor.Native;
using Nova.Editor.Services;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Services.Layout;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Projects;
using Nova.Editor.Services.Viewport;
using Nova.UI;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Capabilities;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;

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

/// <summary>
/// Shell projection. Structural changes rebuild the hierarchy; property edits
/// update only the affected rows and state slots.
/// </summary>
public sealed class EditorShellViewModel : ObservableObject, IDisposable
{
    private readonly EditorWorkspace _workspace;
    private readonly Func<Task<UnsavedSceneDecision>> _confirmUnsavedScene;
    private SceneDocument? _document;
    private NodeViewModel? _selectedNode;
    private readonly Dictionary<string, bool> _componentExpansion = new(StringComparer.Ordinal);
    private string _inspectorSearchText = string.Empty;
    private string _addComponentSearchText = string.Empty;
    private bool _selectionLocked;
    private (UiId Node, string Key)? _pendingAssetTarget;
    private bool _hasAnyAddableComponents;
    private (string Type, Dictionary<string, object?> Values)? _componentClipboard;
    private bool _syncingSelection;
    private bool _disposed;
    private int _topologyRefreshGeneration;
    private int _uiDispatchGeneration;
    private string _inspectorSchemaSignature = string.Empty;
    private string _selectionSignature = string.Empty;
    private DispatcherTimer? _engineLogTimer;
    private ulong _engineLogSequence;
    private string? _engineLogFault;
    private NativeViewportFrameSource? _engineLogSource;
    private readonly LocalEngineLogSource _localLogSource;
    private readonly Dictionary<string, RemoteEngineLogSource> _remoteLogSources =
        new(StringComparer.Ordinal);
    private LogSourceOption? _localLogSourceOption;
    private bool _localSourceAvailable;
    private bool _logSourceInitialized;
    private string? _remoteLogFault;
    private int _engineLogPollInFlight;
    private int _logGeneration;
    private ulong _engineLogNewestSequence;
    private Nova.UI.Core.Viewport.TransportState? _lastTransportState;
    private bool _logBatchActive;
    private readonly List<EditorLogEntry> _pendingLogEntries = new();
    private readonly object _logBatchGate = new();

    /// <summary>
    /// Defers console dispatch until <see cref="EndLogBatch"/> so one native
    /// poll tick produces one list notification instead of up to 32.
    /// </summary>
    private void BeginLogBatch()
    {
        lock (_logBatchGate)
            _logBatchActive = true;
    }

    private void EndLogBatch()
    {
        EditorLogEntry[]? batch = null;
        lock (_logBatchGate)
        {
            _logBatchActive = false;
            if (_pendingLogEntries.Count > 0)
            {
                batch = _pendingLogEntries.ToArray();
                _pendingLogEntries.Clear();
            }
        }

        if (batch is not null)
            AppendLogBatch(batch);
    }

    private string _statusText = NovaStrings.Get("shell.status.starting");
    private string _activeTheme;
    private string _errorMessage = string.Empty;

    public EditorShellViewModel(EditorWorkspace workspace)
        : this(workspace, static () => Task.FromResult(UnsavedSceneDecision.Cancel))
    {
    }

    public EditorShellViewModel(
        EditorWorkspace workspace,
        Func<Task<UnsavedSceneDecision>> confirmUnsavedScene)
    {
        _workspace = workspace ?? throw new ArgumentNullException(nameof(workspace));
        _confirmUnsavedScene = confirmUnsavedScene ?? throw new ArgumentNullException(nameof(confirmUnsavedScene));
        _activeTheme = workspace.Theme.Current.DisplayName;
        Hierarchy = new HierarchyPanelViewModel(this);
        Scene = new SceneViewportViewModel(workspace);
        Assets = new AssetBrowserViewModel(
            workspace.AssetRootPath, deferInitialScan: true);
        Assets.MoveHandler = workspace.MoveAsset;
        Assets.MoveGuard = workspace.GetAssetMoveRejection;
        Assets.AssignHandler = AssignAssetFromBrowser;
        Assets.RunScriptHandler = relative => Scene.RunEditorScript(relative);
        Assets.MaterialPreviewHandler = (relative, yaw) =>
            Scene.TryRenderMaterialPreview(relative, out var preview, yaw)
                ? preview
                : null;
        Assets.CanAssignHandler = workspace.CanAssignAsset;
        Assets.RenameHandler = (relative, newName) =>
            workspace.RenameAsset(Assets.Catalog, relative, newName);
        Assets.DeleteHandler = relative =>
            workspace.DeleteAsset(Assets.Catalog, relative);
        Assets.CreateFolderHandler = relative =>
            workspace.CreateAssetFolder(Assets.Catalog, relative);
        workspace.AssetCatalog = Assets.Catalog;
        if (workspace.Layout.AssetBrowser is { } assetBrowserState)
            Assets.ApplyState(assetBrowserState);
        Assets.PropertyChanged += OnAssetBrowserStateChanged;
        Console = new ConsoleViewModel(Logs, ConsoleViewModel.MaximumEntries);
        if (workspace.Layout.Console is { } consoleState)
            Console.ApplyState(consoleState);
        _localLogSource = new LocalEngineLogSource(
            () => _workspace.ViewportFrameSource as NativeViewportFrameSource);
        _localLogSourceOption = new LogSourceOption(
            _localLogSource, NovaStrings.Get("console.source.local"));
        _localLogSourceOption.UpdateFromSource();
        Console.AddLogSource(_localLogSourceOption);
        Console.SelectedLogSource = _localLogSourceOption;
        Console.LogSourceSelectionChanged += OnLogSourceSelectionChanged;
        Console.RemoteLogSourceConnectRequested += OnRemoteLogSourceConnectRequested;
        Console.RemoteLogSourceDisconnectRequested += OnRemoteLogSourceDisconnectRequested;
        Console.PropertyChanged += OnConsoleStateChanged;
        Console.OpenSourceRequested += OnOpenSourceRequested;
        _logSourceInitialized = true;
        CommandPalette = new CommandPaletteViewModel(workspace.Router);
        workspace.Router.Register(new CommandDescriptor(
            NovaCommandIds.ShowDiagnostics,
            NovaStrings.Get("shell.view.diagnostics"),
            () => true,
            PublishDiagnostics));

        UndoCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.Undo),
            () => workspace.Router.CanExecute(NovaCommandIds.Undo));
        RedoCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.Redo),
            () => workspace.Router.CanExecute(NovaCommandIds.Redo));
        AddNodeCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.AddNode),
            () => workspace.Router.CanExecute(NovaCommandIds.AddNode));
        DeleteNodeCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.DeleteNode),
            () => workspace.Router.CanExecute(NovaCommandIds.DeleteNode));
        DuplicateNodeCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.DuplicateNode),
            () => workspace.Router.CanExecute(NovaCommandIds.DuplicateNode));
        CopyNodeCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.CopyNode),
            () => workspace.Router.CanExecute(NovaCommandIds.CopyNode));
        PasteNodeCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.PasteNode),
            () => workspace.Router.CanExecute(NovaCommandIds.PasteNode));
        SaveLayoutCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.SaveLayout),
            () => _workspace.Router.CanExecute(NovaCommandIds.SaveLayout));
        SaveSceneCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.SaveScene),
            () => _workspace.Router.CanExecute(NovaCommandIds.SaveScene));
        ResetLayoutCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ResetLayout));
        UndoLayoutCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.UndoLayout),
            () => workspace.Router.CanExecute(NovaCommandIds.UndoLayout));
        RedoLayoutCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.RedoLayout),
            () => workspace.Router.CanExecute(NovaCommandIds.RedoLayout));
        ToggleThemeCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ToggleTheme));
        ToggleHierarchyCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ToggleHierarchy));
        ToggleInspectorCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ToggleInspector));
        ToggleConsoleCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ToggleConsole));
        AddComponentCommand = new RelayCommand(
            () => AddComponentRequested?.Invoke(),
            () => CanAddComponent);
        CollapseAllComponentsCommand = new RelayCommand(CollapseAllComponents);
        ExpandAllComponentsCommand = new RelayCommand(ExpandAllComponents);
        ClearConsoleCommand = new RelayCommand(() =>
        {
            Interlocked.Increment(ref _logGeneration);
            _remoteLogFault = null;
            // Remote sessions are independent tails; Clear is global, so every
            // connected session skips its already-queued backlog.
            foreach (var option in Console.LogSources)
            {
                if (option.Source is not RemoteEngineLogSource remote)
                    continue;
                remote.DiscardPending();
                option.Cursor = remote.NewestSequence;
                option.NewestSequence = remote.NewestSequence;
            }
            // Skip the native backlog that was already received/decoded; logs
            // after this point continue from the current cursor.
            _engineLogSequence = Math.Max(_engineLogSequence, _engineLogNewestSequence);
            lock (_logBatchGate)
                _pendingLogEntries.Clear();
            _workspace.Log.Clear();
            Logs.Clear();
            Console.ResetOnClear();
        });
        DismissErrorCommand = new RelayCommand(
            () => _workspace.ClearError(),
            () => HasError);
        ToggleGameViewCommand = new RelayCommand(
            () => Scene.TogglePictureInPicture(),
            () => Scene.CanShowPictureInPicture);
        ToggleGameDebugMenuCommand = new RelayCommand(
            () => Scene.ToggleGameDebugMenu(),
            () => Scene.CanOpenGameDebugMenu);
        OpenMainSceneCommand = new RelayCommand(() => _ = OpenSceneAsync(new UiId("scene.main")));
        OpenArenaSceneCommand = new RelayCommand(() => _ = OpenSceneAsync(new UiId("scene.arena")));
        CloseProjectCommand = new RelayCommand(
            () => _ = CloseProjectAsync(),
            () => _workspace.IsOpen);
        ShowDiagnosticsCommand = new RelayCommand(() =>
        {
            var result = _workspace.Router.Execute(NovaCommandIds.ShowDiagnostics);
            if (!result.Success) PublishDiagnostics();
        });
        PlayCommand = new RelayCommand(
            () =>
            {
                var previousError = _workspace.LastError;
                var previousErrorCode = _workspace.LastErrorCode;
                var played = Scene.Play();
                ReportTransport();
                if (played)
                    ClearCommandError();
                var resolvedByPlay = previousErrorCode is "transport.play" or "scene.projection" or "editor.command";
                if (played
                    && previousError is not null
                    && previousErrorCode is not null
                    && !resolvedByPlay
                    && _workspace.LastError is null)
                {
                    // Scene owns the Play result; the shell still protects
                    // unrelated startup/projection/save failures from that success.
                    _workspace.ReportError(previousErrorCode, previousError);
                }
            },
            () => CanPlay);
        PauseCommand = new RelayCommand(
            () => { Scene.Pause(); ReportTransport(); },
            () => CanPause);
        StepCommand = new RelayCommand(
            () => { Scene.Step(); ReportTransport(); },
            () => CanStep);
        StopCommand = new RelayCommand(
            () => { Scene.StopTransport(); ReportTransport(); },
            () => CanStop);
        // View > Viewport entries. Each command mirrors a router descriptor so
        // the menu does not duplicate gesture or availability logic.
        ViewportFrameSelectedCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportFrameSelected),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportFrameSelected));
        ViewportFrameAllCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportFrameAll),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportFrameAll));
        ViewportLookDownXCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportLookDownX),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportLookDownX));
        ViewportLookDownYCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportLookDownY),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportLookDownY));
        ViewportLookDownZCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportLookDownZ),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportLookDownZ));
        ViewportToggleQuadViewCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportToggleQuadView),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportToggleQuadView));
        ViewportCycleShadingCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportCycleShading),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportCycleShading));
        ViewportToggleProjectionCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportToggleProjection),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportToggleProjection));
        ViewportCycleSpaceCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportCycleSpace),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportCycleSpace));
        ViewportToggleMeasureCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportToggleMeasure),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportToggleMeasure));
        ViewportIsolateSelectionCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportIsolateSelection),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportIsolateSelection));
        ViewportSelectSimilarCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportSelectSimilar),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportSelectSimilar));
        ViewportSelectAllCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportSelectAll),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportSelectAll));
        ViewportInvertSelectionCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportInvertSelection),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportInvertSelection));
        ViewportSelectNoneCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportSelectNone),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportSelectNone));
        ViewportToggleCameraViewCommand = new RelayCommand(
            () => ExecuteCommand(NovaCommandIds.ViewportToggleCameraView),
            () => workspace.Router.CanExecute(NovaCommandIds.ViewportToggleCameraView));
        _lastTransportState = Scene.TransportState;
        Scene.TransportChanged += OnTransportChanged;
        Scene.PropertyChanged += OnScenePropertyChanged;

        workspace.SceneSaveStateChanged += OnSceneSaveStateChanged;
        workspace.SceneSaveCompleted += OnSceneSaveCompleted;
        workspace.Selection.Changed += OnSelectionChanged;
        workspace.StructureChanged += OnStructureChanged;
        workspace.SessionChanged += OnSessionChanged;
        workspace.History.Changed += OnHistoryChanged;
        workspace.History.Executed += OnHistoryExecuted;
        workspace.History.Undone += OnHistoryUndone;
        workspace.History.Redone += OnHistoryRedone;
        workspace.Log.EntryAdded += OnLogEntryAdded;
        workspace.LayoutChanged += OnLayoutChanged;
        workspace.Theme.Changed += OnThemeChanged;
        workspace.LayoutSaveCompleted += OnLayoutSaveCompleted;
        workspace.LayoutHistoryStateChanged += OnLayoutHistoryStateChanged;
        workspace.LayoutHistoryExecuted += OnLayoutHistoryExecuted;
        workspace.ErrorOccurred += OnErrorOccurred;
        SyncDocumentSubscription();

        // Startup failures can be recorded before the shell exists, so seed the
        // banner from workspace state instead of waiting for another event.
        ErrorMessage = workspace.LastError ?? string.Empty;

        RegisterShellCommands();
        StartEngineLogPolling();
        RebuildHierarchy();
        SyncSelectionFromWorkspace();
        RebuildInspector();
        // One ranged notification for the startup replay, not one per line.
        AppendLogBatch(workspace.Log.Snapshot());
    }

    /// <summary>
    /// Registers shell-owned actions in the shared router so the command palette,
    /// menus and automation all dispatch through one fail-closed entry point.
    /// Router.Register is idempotent by id; a second shell cannot overwrite the first.
    /// </summary>
    private void StartEngineLogPolling()
    {
        _engineLogTimer = new DispatcherTimer(
            TimeSpan.FromMilliseconds(50),
            DispatcherPriority.Background,
            (_, _) => _ = PollEngineLogsAsync());
        _engineLogTimer.Start();
    }

    /// <summary>
    /// Drains the native ring off the UI thread, then applies the batch on the
    /// UI thread. The decode/string work is the expensive part; keeping the
    /// P/Invoke on the dispatcher made a busy engine compete with layout and
    /// the virtualizer for the same 50ms budget.
    /// </summary>
    private async Task PollEngineLogsAsync()
    {
        if (_disposed)
            return;

        if (Interlocked.CompareExchange(ref _engineLogPollInFlight, 1, 0) != 0)
            return;

        try
        {
            if (Console.SelectedLogSource is { Source: RemoteEngineLogSource remote } remoteOption)
            {
                await PollRemoteLogsAsync(remote, remoteOption);
                return;
            }

            var source = _workspace.ViewportFrameSource as NativeViewportFrameSource;
            var available = source?.IsAvailable == true;
            if (available != _localSourceAvailable)
            {
                _localSourceAvailable = available;
                _localLogSourceOption?.UpdateFromSource();
                Console.NotifyLogSourceStateChanged();
            }
            if (source is not null && !ReferenceEquals(source, _engineLogSource))
            {
                // A new host starts its sequence at 1. Keeping the old cursor
                // would make every poll look empty; reset all host-scoped state.
                _engineLogSource = source;
                _engineLogSequence = 0;
                _engineLogNewestSequence = 0;
                _engineLogFault = null;
            }

            if (source is null)
            {
                ReportBridgeFault(null);
                return;
            }

            var after = _engineLogSequence;
            var generation = Volatile.Read(ref _logGeneration);
            var poll = await Task.Run(() => TryPollOnWorker(source, after));
            if (_disposed)
                return;

            await Dispatcher.UIThread.InvokeAsync(
                () => ApplyEngineLogPoll(source, after, generation, poll));
        }
        catch (Exception ex)
        {
            if (_disposed)
                return;
            if (Dispatcher.UIThread.CheckAccess())
                ReportBridgeFault(ex.Message);
            else
                Dispatcher.UIThread.Post(() =>
                {
                    if (!_disposed)
                        ReportBridgeFault(ex.Message);
                });
        }
        finally
        {
            Interlocked.Exchange(ref _engineLogPollInFlight, 0);
        }
    }

    private static EngineLogPollResult TryPollOnWorker(
        NativeViewportFrameSource source,
        ulong afterSequence)
    {
        try
        {
            return source.TryPollEngineLogs(
                afterSequence,
                out var records,
                out var info,
                out var error)
                ? new EngineLogPollResult(records, info, error)
                : new EngineLogPollResult([], default, error);
        }
        catch (Exception ex)
        {
            return new EngineLogPollResult([], default, ex.Message);
        }
    }

    private async Task PollRemoteLogsAsync(
        RemoteEngineLogSource source,
        LogSourceOption option)
    {
        var after = option.Cursor;
        var generation = Volatile.Read(ref _logGeneration);
        var poll = await Task.Run(() => TryPollSourceOnWorker(source, after));
        if (_disposed)
            return;

        await Dispatcher.UIThread.InvokeAsync(
            () => ApplyRemoteLogPoll(source, option, after, generation, poll));
    }

    private static EngineLogPollResult TryPollSourceOnWorker(
        IEngineLogSource source,
        ulong afterSequence)
    {
        try
        {
            return source.TryPoll(
                afterSequence,
                out var records,
                out var info,
                out var error)
                ? new EngineLogPollResult(records, info, error)
                : new EngineLogPollResult([], default, error);
        }
        catch (Exception ex)
        {
            return new EngineLogPollResult([], default, ex.Message);
        }
    }

    private void ApplyRemoteLogPoll(
        RemoteEngineLogSource source,
        LogSourceOption option,
        ulong afterSequence,
        int generation,
        EngineLogPollResult poll)
    {
        if (_disposed
            || generation != Volatile.Read(ref _logGeneration)
            || !ReferenceEquals(Console.SelectedLogSource, option)
            || !ReferenceEquals(option.Source, source))
        {
            return;
        }

        if (poll.Records.Count > 0)
        {
            var batch = new List<EditorLogEntry>(poll.Records.Count);
            foreach (var record in poll.Records)
            {
                batch.Add(new EditorLogEntry(
                    ToTimestamp(record.TimestampUtcUs),
                    MapEngineLogLevel(record.Level),
                    record.Message,
                    Category: record.Category,
                    Source: record.Source,
                    IsVerbose: record.IsVerbose,
                    Flags: (EditorLogFlags)record.Flags,
                    FrameId: record.FrameId,
                    ThreadId: record.ThreadId,
                    ContextId: record.ContextId,
                    Stack: record.Stack));
            }

            BeginLogBatch();
            try
            {
                foreach (var entry in batch)
                    _workspace.Log.Write(entry);
            }
            finally
            {
                EndLogBatch();
            }
        }

        var lost = LostAfter(afterSequence, poll.Info);
        if (lost > 0)
        {
            _workspace.Log.Write(new EditorLogEntry(
                DateTimeOffset.Now,
                EditorLogLevel.Warning,
                NovaStrings.Format("console.engine.dropped", lost),
                Category: "Player",
                Source: "Player"));
        }

        option.Cursor = Math.Max(option.Cursor, poll.Info.NextSequence);
        option.NewestSequence = Math.Max(option.NewestSequence, poll.Info.NewestSequence);
        source.Commit(option.Cursor);
        var stateBefore = option.StateText;
        var nameBefore = option.DisplayName;
        option.UpdateFromSource();
        if (!string.Equals(stateBefore, option.StateText, StringComparison.Ordinal)
            || !string.Equals(nameBefore, option.DisplayName, StringComparison.Ordinal))
        {
            Console.NotifyLogSourceStateChanged();
        }

        if (poll.Error is not null)
        {
            if (!string.Equals(_remoteLogFault, poll.Error, StringComparison.Ordinal))
            {
                _remoteLogFault = poll.Error;
                var message = NovaStrings.Format("console.source.faulted", poll.Error);
                Console.SetRemoteLogStatus(message);
                _workspace.Log.Write(new EditorLogEntry(
                    DateTimeOffset.Now,
                    EditorLogLevel.Warning,
                    message,
                    Category: "Console",
                    Source: "Player"));
            }
            return;
        }

        if (source.State == EngineLogSourceState.Connected)
        {
            _remoteLogFault = null;
            Console.SetRemoteLogStatus(string.Empty);
        }
    }

    private void ApplyEngineLogPoll(
        NativeViewportFrameSource source,
        ulong afterSequence,
        int generation,
        EngineLogPollResult poll)
    {
        if (_disposed
            || generation != Volatile.Read(ref _logGeneration)
            || !ReferenceEquals(_workspace.ViewportFrameSource, source))
        {
            return;
        }

        if (poll.Error is not null)
        {
            ReportBridgeFault(poll.Error);
            return;
        }

        ReportBridgeFault(null);

        if (poll.Records.Count > 0)
        {
            var batch = new List<EditorLogEntry>(poll.Records.Count);
            foreach (var record in poll.Records)
            {
                batch.Add(new EditorLogEntry(
                    ToTimestamp(record.TimestampUtcUs),
                    MapEngineLogLevel(record.Level),
                    record.Message,
                    Category: record.Category,
                    Source: record.Source,
                    IsVerbose: record.IsVerbose,
                    Flags: (EditorLogFlags)record.Flags,
                    FrameId: record.FrameId,
                    ThreadId: record.ThreadId,
                    ContextId: record.ContextId,
                    Stack: record.Stack));
            }

            // Write through the service so snapshot replay and the dropped-line
            // channel stay authoritative; BeginLogBatch coalesces the whole
            // tick into one UI list notification instead of 32.
            BeginLogBatch();
            try
            {
                foreach (var entry in batch)
                    _workspace.Log.Write(entry);
            }
            finally
            {
                EndLogBatch();
            }
        }

        // droppedTotal is the native ring's cumulative overwrite counter; it
        // increments for every push after the ring first fills, even when the
        // overwritten record was already consumed. Report only the range the
        // cursor actually skipped.
        var lost = LostAfter(afterSequence, poll.Info);
        if (lost > 0)
        {
            _workspace.Log.Write(new EditorLogEntry(
                DateTimeOffset.Now,
                EditorLogLevel.Warning,
                NovaStrings.Format("console.engine.dropped", lost),
                Category: "Bridge",
                Source: "Engine"));
        }

        _engineLogSequence = Math.Max(
            _engineLogSequence,
            poll.Info.NextSequence);
        _engineLogNewestSequence = Math.Max(
            _engineLogNewestSequence,
            poll.Info.NewestSequence);
        foreach (var record in poll.Records)
            _engineLogSequence = Math.Max(_engineLogSequence, record.Sequence);
    }

    private static ulong LostAfter(ulong afterSequence, EngineLogPollInfo info)
    {
        if (afterSequence == 0 || info.OldestSequence == 0)
            return 0;

        var wanted = afterSequence + 1;
        if (wanted == 0 || info.OldestSequence <= wanted)
            return 0;

        return info.OldestSequence - wanted;
    }

    /// <summary>
    /// Edge-triggered bridge fault line: one entry per fault/recovery transition,
    /// never per 50 ms poll, and never through <c>ReportError</c>.
    /// </summary>
    private void ReportBridgeFault(string? error)
    {
        if (string.Equals(error, _engineLogFault, StringComparison.Ordinal))
            return;

        _engineLogFault = error;
        if (error is null)
        {
            _workspace.Log.Write(new EditorLogEntry(
                DateTimeOffset.Now,
                EditorLogLevel.Info,
                NovaStrings.Get("console.engine.recovered"),
                Category: "Bridge",
                Source: "Engine"));
            return;
        }

        _workspace.Log.Write(new EditorLogEntry(
            DateTimeOffset.Now,
            EditorLogLevel.Warning,
            NovaStrings.Format("console.engine.faulted", error),
            Category: "Bridge",
            Source: "Engine"));
    }

    /// <summary>Native microsecond UTC timestamp; display it in local time to match managed logs.</summary>
    private static DateTimeOffset ToTimestamp(long timestampUtcUs)
    {
        if (timestampUtcUs <= 0)
            return DateTimeOffset.Now;
        try
        {
            return DateTimeOffset.UnixEpoch
                .AddTicks(timestampUtcUs * 10L)
                .ToLocalTime();
        }
        catch (ArgumentOutOfRangeException)
        {
            return DateTimeOffset.Now;
        }
    }

    private static EditorLogLevel MapEngineLogLevel(byte level) => level switch
    {
        <= 2 => EditorLogLevel.Info,   // Trace / Debug / Info
        3 => EditorLogLevel.Warning,
        _ => EditorLogLevel.Error,     // Error / Critical / out-of-range
    };

    private void RegisterShellCommands()
    {
        var router = _workspace.Router;
        router.Register(new CommandDescriptor(
            NovaCommandIds.OpenMainScene, NovaStrings.Get("shell.scene.main"),
            () => true,
            () => OpenMainSceneCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.OpenArenaScene, NovaStrings.Get("shell.scene.arena"),
            () => true,
            () => OpenArenaSceneCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.CloseProject, NovaStrings.Get("shell.file.close-project"),
            () => CloseProjectCommand.CanExecute(null),
            () => CloseProjectCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.Play, NovaStrings.Get("shell.toolbar.play"),
            () => PlayCommand.CanExecute(null),
            () => PlayCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.Pause, NovaStrings.Get("shell.toolbar.pause"),
            () => PauseCommand.CanExecute(null),
            () => PauseCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.Step, NovaStrings.Get("shell.toolbar.step"),
            () => StepCommand.CanExecute(null),
            () => StepCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.Stop, NovaStrings.Get("shell.toolbar.stop"),
            () => StopCommand.CanExecute(null),
            () => StopCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ToggleGameView, NovaStrings.Get("shell.view.game-view-pip"),
            () => ToggleGameViewCommand.CanExecute(null),
            () => ToggleGameViewCommand.Execute(null)));
        router.Register(new CommandDescriptor(
            NovaCommandIds.AddComponent, NovaStrings.Get("inspector.add-component"),
            () => AddComponentCommand.CanExecute(null),
            () => AddComponentCommand.Execute(null)));

        // Viewport tools and view operations are exposed through the same router
        // as authoring commands, so the palette, menus and future automation
        // share one descriptor instead of duplicating gesture switch cases.
        var viewportCategory = NovaStrings.Get("viewport.command.category");
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportSelectTool, NovaStrings.Get("viewport.tool.select"),
            () => true,
            () => Scene.SetTool(SceneViewportTool.Select),
            "Q", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportMoveTool, NovaStrings.Get("viewport.tool.move"),
            () => Scene.SupportsGizmoState,
            () => Scene.SetTool(SceneViewportTool.Move),
            "W", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportRotateTool, NovaStrings.Get("viewport.tool.rotate"),
            () => Scene.SupportsGizmoState,
            () => Scene.SetTool(SceneViewportTool.Rotate),
            "E", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportScaleTool, NovaStrings.Get("viewport.tool.scale"),
            () => Scene.SupportsGizmoState,
            () => Scene.SetTool(SceneViewportTool.Scale),
            "R", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportFrameSelected, NovaStrings.Get("viewport.context.focus"),
            () => Scene.SupportsCameraState && _workspace.Selection.SelectedId is not null,
            () => Scene.FocusSelected(),
            "F", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportFrameAll, NovaStrings.Get("viewport.context.frame-all"),
            () => Scene.SupportsCameraState,
            () => Scene.FrameAll(),
            "Home", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportToggleProjection,
            NovaStrings.Get("viewport.command.toggle-projection"),
            () => Scene.SupportsCameraState,
            () => Scene.ToggleProjection(),
            "NumPad5", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCycleSpace, NovaStrings.Get("viewport.command.cycle-space"),
            () => Scene.SupportsGizmoState,
            () => Scene.CycleSpace(),
            "X", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportToggleMeasure, NovaStrings.Get("viewport.command.toggle-measure"),
            () => true,
            () => Scene.ToggleMeasure(),
            "M", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportIsolateSelection,
            NovaStrings.Get("viewport.command.isolate"),
            () => _workspace.Selection.SelectedId is not null,
            () => Scene.ToggleLocalView(),
            null, null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportSelectSimilar,
            NovaStrings.Get("viewport.command.select-similar"),
            () => _workspace.Selection.SelectedId is not null,
            () => _workspace.SelectSimilar(),
            null, null, viewportCategory));

        // Selection set operations were only reachable from the viewport key
        // handler; registering them exposes the palette/automation surfaces and
        // keeps Select All / Invert / Deselect on one descriptor.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportSelectAll,
            NovaStrings.Get("viewport.command.select-all"),
            () => true,
            () => Hierarchy.SelectAll(),
            "A", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportInvertSelection,
            NovaStrings.Get("viewport.command.invert-selection"),
            () => true,
            () => Hierarchy.InvertSelection(),
            "Ctrl+I", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportSelectNone,
            NovaStrings.Get("viewport.command.select-none"),
            () => _workspace.Selection.SelectedId is not null,
            () => _workspace.Selection.Clear(),
            "Alt+A", null, viewportCategory));
        // Ctrl+NumPad0 matches the existing viewport key handler. The scene
        // camera is selected for entry; CameraViewActive keeps exit available.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportToggleCameraView,
            NovaStrings.Get("viewport.command.camera-view"),
            () => Scene.SupportsCameraState
                  && (Scene.CameraViewActive || _selectedNode?.Node.Type == "Camera"),
            () => Scene.ToggleCameraView(),
            "Ctrl+NumPad0", null, viewportCategory));
        // Standard axis views and the quad-view toggle are the last view
        // operations exposed only by the viewport chrome. Registering them
        // keeps the View menu, palette and keyboard on one descriptor.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportLookDownX, NovaStrings.Get("viewport.axis.x"),
            () => Scene.SupportsCameraState,
            () => Scene.SetCameraAxis(0),
            "NumPad3", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportLookDownY, NovaStrings.Get("viewport.axis.y"),
            () => Scene.SupportsCameraState,
            () => Scene.SetCameraAxis(1),
            "NumPad7", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportLookDownZ, NovaStrings.Get("viewport.axis.z"),
            () => Scene.SupportsCameraState,
            () => Scene.SetCameraAxis(2),
            "NumPad1", null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportToggleQuadView,
            NovaStrings.Get("viewport.command.quad-view"),
            () => Scene.SupportsViewportLayout,
            () => Scene.QuadView = !Scene.QuadView,
            null, null, viewportCategory));
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCycleShading,
            NovaStrings.Get("viewport.command.cycle-shading"),
            () => Scene.SupportsViewMode,
            () => Scene.CycleShading(),
            "Shift+Z", null, viewportCategory));

        // Alignment is a managed scene edit, so it goes through the same router
        // as authoring commands. Each axis/mode pair is addressable by id and
        // shares one localized label with the context submenu.
        var alignCommands = new (UiId Id, SelectionAlignAxis Axis,
            SelectionAlignMode Mode, string Label)[]
        {
            (NovaCommandIds.ViewportAlignXMin, SelectionAlignAxis.X,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align.x-min")),
            (NovaCommandIds.ViewportAlignXCenter, SelectionAlignAxis.X,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align.x-center")),
            (NovaCommandIds.ViewportAlignXMax, SelectionAlignAxis.X,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align.x-max")),
            (NovaCommandIds.ViewportAlignYMin, SelectionAlignAxis.Y,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align.y-min")),
            (NovaCommandIds.ViewportAlignYCenter, SelectionAlignAxis.Y,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align.y-center")),
            (NovaCommandIds.ViewportAlignYMax, SelectionAlignAxis.Y,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align.y-max")),
            (NovaCommandIds.ViewportAlignZMin, SelectionAlignAxis.Z,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align.z-min")),
            (NovaCommandIds.ViewportAlignZCenter, SelectionAlignAxis.Z,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align.z-center")),
            (NovaCommandIds.ViewportAlignZMax, SelectionAlignAxis.Z,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align.z-max")),
        };
        foreach (var align in alignCommands)
        {
            router.Register(new CommandDescriptor(
                align.Id, align.Label,
                () => _workspace.CanEditScene
                      && _workspace.SelectedSubtreeRootCount >= 2,
                () => _workspace.AlignSelection(align.Axis, align.Mode, align.Label),
                null, null, viewportCategory));
        }

        // "Align to Active" is the reference-object variant used by Blender
        // and Unity: the last selected object stays fixed and every other root
        // snaps to its bounds instead of to the combined selection box.
        var alignActiveCommands = new (UiId Id, SelectionAlignAxis Axis,
            SelectionAlignMode Mode, string Label)[]
        {
            (NovaCommandIds.ViewportAlignActiveXMin, SelectionAlignAxis.X,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align-active.x-min")),
            (NovaCommandIds.ViewportAlignActiveXCenter, SelectionAlignAxis.X,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align-active.x-center")),
            (NovaCommandIds.ViewportAlignActiveXMax, SelectionAlignAxis.X,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align-active.x-max")),
            (NovaCommandIds.ViewportAlignActiveYMin, SelectionAlignAxis.Y,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align-active.y-min")),
            (NovaCommandIds.ViewportAlignActiveYCenter, SelectionAlignAxis.Y,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align-active.y-center")),
            (NovaCommandIds.ViewportAlignActiveYMax, SelectionAlignAxis.Y,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align-active.y-max")),
            (NovaCommandIds.ViewportAlignActiveZMin, SelectionAlignAxis.Z,
                SelectionAlignMode.Min, NovaStrings.Get("viewport.align-active.z-min")),
            (NovaCommandIds.ViewportAlignActiveZCenter, SelectionAlignAxis.Z,
                SelectionAlignMode.Center, NovaStrings.Get("viewport.align-active.z-center")),
            (NovaCommandIds.ViewportAlignActiveZMax, SelectionAlignAxis.Z,
                SelectionAlignMode.Max, NovaStrings.Get("viewport.align-active.z-max")),
        };
        foreach (var align in alignActiveCommands)
        {
            router.Register(new CommandDescriptor(
                align.Id, align.Label,
                () => _workspace.CanEditScene && _workspace.CanAlignToActive,
                () => _workspace.AlignSelectionToActive(
                    align.Axis, align.Mode, align.Label),
                null, null, viewportCategory));
        }

        // Rotation alignment reuses the active reference but copies only the
        // world rotation, keeping each root's position and scale intact.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportAlignActiveRotation,
            NovaStrings.Get("viewport.align-active.rotation"),
            () => _workspace.CanEditScene && _workspace.CanAlignToActive,
            () => _workspace.AlignSelectionRotationToActive(
                NovaStrings.Get("viewport.align-active.rotation")),
            null, null, viewportCategory));

        // Snap the whole selection to the editable 3D cursor. This is a group
        // translation, so relative layout is preserved and one undo restores it.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportAlignToCursor,
            NovaStrings.Get("viewport.align.cursor"),
            () => _workspace.CanEditScene
                  && _workspace.SelectedSubtreeRootCount >= 1,
            () => _workspace.AlignSelectionToCursor(
                Scene.CursorPosition,
                NovaStrings.Get("viewport.align.cursor")),
            null, null, viewportCategory));

        // The inverse cursor workflow: move the authoring cursor to the
        // selection's AABB center. It does not touch the scene or history.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCursorToSelected,
            NovaStrings.Get("viewport.cursor.to-selected"),
            () => _workspace.SelectedSubtreeRootCount >= 1,
            () => Scene.SnapCursorToSelection(),
            null, null, viewportCategory));

        // Blender's "Cursor to Active": use the primary entity's pivot instead
        // of the selection bounds center so offset-pivot meshes align exactly.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCursorToActive,
            NovaStrings.Get("viewport.cursor.to-active"),
            () => _workspace.SelectedSubtreeRootCount >= 1,
            () => Scene.SnapCursorToActive(),
            null, null, viewportCategory));

        // The median-of-origins origin: the bounds-independent center of the
        // selection pivots, distinct from the AABB center above.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCursorToMedian,
            NovaStrings.Get("viewport.cursor.to-median"),
            () => _workspace.SelectedSubtreeRootCount >= 1,
            () => Scene.SnapCursorToMedianOrigins(),
            null, null, viewportCategory));

        // Blender's "Cursor to Grid": snap the authored cursor to the visible
        // grid base cell without touching the scene or history.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCursorToGrid,
            NovaStrings.Get("viewport.cursor.to-grid"),
            () => true,
            () => Scene.SnapCursorToGrid(),
            null, null, viewportCategory));

        // Completes the cursor workflow with the Blender snap-pie entry. The
        // cursor is authoring state, so resetting it has no undo entry.
        router.Register(new CommandDescriptor(
            NovaCommandIds.ViewportCursorToWorldOrigin,
            NovaStrings.Get("viewport.cursor.to-origin"),
            () => true,
            () => Scene.ResetCursor(),
            null, null, viewportCategory));

        // Distribute matches the second half of the Align/Distribute toolset
        // in Blender/Unity: three or more objects, extremes fixed, intermediate
        // centres or gaps made even.
        var distributeCommands = new (UiId Id, SelectionAlignAxis Axis,
            SelectionDistributeMode Mode, string Label)[]
        {
            (NovaCommandIds.ViewportDistributeXCenters, SelectionAlignAxis.X,
                SelectionDistributeMode.Centers, NovaStrings.Get("viewport.distribute.x-centers")),
            (NovaCommandIds.ViewportDistributeXGaps, SelectionAlignAxis.X,
                SelectionDistributeMode.Gaps, NovaStrings.Get("viewport.distribute.x-gaps")),
            (NovaCommandIds.ViewportDistributeYCenters, SelectionAlignAxis.Y,
                SelectionDistributeMode.Centers, NovaStrings.Get("viewport.distribute.y-centers")),
            (NovaCommandIds.ViewportDistributeYGaps, SelectionAlignAxis.Y,
                SelectionDistributeMode.Gaps, NovaStrings.Get("viewport.distribute.y-gaps")),
            (NovaCommandIds.ViewportDistributeZCenters, SelectionAlignAxis.Z,
                SelectionDistributeMode.Centers, NovaStrings.Get("viewport.distribute.z-centers")),
            (NovaCommandIds.ViewportDistributeZGaps, SelectionAlignAxis.Z,
                SelectionDistributeMode.Gaps, NovaStrings.Get("viewport.distribute.z-gaps")),
        };
        foreach (var distribute in distributeCommands)
        {
            router.Register(new CommandDescriptor(
                distribute.Id, distribute.Label,
                () => _workspace.CanEditScene
                      && _workspace.SelectedSubtreeRootCount >= 3,
                () => _workspace.DistributeSelection(
                    distribute.Axis, distribute.Mode, distribute.Label),
                null, null, viewportCategory));
        }
    }

    public EditorWorkspace Workspace => _workspace;
    /// <summary>Modern outliner projection used by the Hierarchy panel.</summary>
    public HierarchyPanelViewModel Hierarchy { get; }

    /// <summary>Floating chrome state for the Scene viewport.</summary>
    public SceneViewportViewModel Scene { get; }

    /// <summary>Read-only asset browser used by the bottom strip.</summary>
    public AssetBrowserViewModel Assets { get; }
    public ObservableCollection<PropertyRowViewModel> Properties { get; } = new();
    public ObservableCollection<InspectorComponentViewModel> Components { get; } = new();
    public ObservableCollection<AddComponentEntryViewModel> AddableComponents { get; } = new();
    public RangeObservableCollection<LogEntryViewModel> Logs { get; } = new();

    /// <summary>Filtered, counted console projection over <see cref="Logs"/>.</summary>
    public ConsoleViewModel Console { get; }

    /// <summary>Searchable command palette projected from the shared command router.</summary>
    public CommandPaletteViewModel CommandPalette { get; }

    // EC-00 capability projections used by the shell chrome. The registry reads
    // the attached viewport live; these projections stay booleans so bindings do
    // not walk a list.
    public bool CanAddComponent
        => _workspace.IsOpen
           && CanEditScene
           && _workspace.Capabilities.Supports(EditorFeatureIds.AddComponent)
           && SelectedEntityNode is not null
           && _hasAnyAddableComponents;

    public string ComponentEditingReason
    {
        get
        {
            var capability = _workspace.Capabilities.Get(EditorFeatureIds.AddComponent);
            if (!capability.IsSupported)
                return capability.UnavailableReason ?? NovaStrings.Get("inspector.add-component");
            if (!_workspace.IsOpen)
                return NovaStrings.Get("inspector.no-project");
            if (!CanEditScene)
                return RuntimeEditReason;
            if (_selectedNode is null)
                return NovaStrings.Get("inspector.no-selection");
            if (SelectedEntityNode is null)
                return NovaStrings.Get("inspector.add-component.root");
            return !_hasAnyAddableComponents
                ? NovaStrings.Get("inspector.add-component.empty")
                : NovaStrings.Get("inspector.add-component");
        }
    }

    public bool CanPlay
        => _workspace.IsOpen
           && _workspace.Capabilities.Supports(EditorFeatureIds.TransportPlay)
           && Scene.CanPlay;

    public bool CanPause
        => _workspace.IsOpen
           && _workspace.Capabilities.Supports(EditorFeatureIds.TransportPause)
           && Scene.CanPause;

    public bool CanStep
        => _workspace.IsOpen
           && _workspace.Capabilities.Supports(EditorFeatureIds.TransportStep)
           && Scene.CanStep;

    public bool CanStop
        => _workspace.IsOpen
           && _workspace.Capabilities.Supports(EditorFeatureIds.TransportPlay)
           && Scene.TransportState != Nova.UI.Core.Viewport.TransportState.Stopped;

    public string TransportLabel => Scene.TransportState switch
    {
        Nova.UI.Core.Viewport.TransportState.Playing => NovaStrings.Get("transport.playing"),
        Nova.UI.Core.Viewport.TransportState.Paused => NovaStrings.Get("transport.paused"),
        Nova.UI.Core.Viewport.TransportState.Starting => NovaStrings.Get("transport.starting"),
        Nova.UI.Core.Viewport.TransportState.Pausing => NovaStrings.Get("transport.pausing"),
        Nova.UI.Core.Viewport.TransportState.Stopping => NovaStrings.Get("transport.stopping"),
        _ => NovaStrings.Get("transport.stopped"),
    };

    /// <summary>
    /// EC-04 isolation: authoring is locked while the runtime world is active.
    /// The Inspector and hierarchy actions bind to these, and the workspace
    /// rejects the same operations even if a caller bypasses the UI.
    /// </summary>
    public bool IsRuntimeActive => _workspace.IsRuntimeActive;

    public bool CanEditScene => _workspace.CanEditScene;

    public bool CanSaveScene => _workspace.CanSaveScene;

    public bool HasUnsavedScene => _workspace.HasUnsavedScene;

    public bool IsSavingScene => _workspace.IsSavingScene;

    public bool CanShowGameView => Scene.CanShowPictureInPicture;

    public bool CanToggleGameDebug => Scene.CanOpenGameDebugMenu;

    public bool ShowGameView => Scene.ShowPictureInPicture;

    public string RuntimeEditReason => _workspace.RuntimeEditReason;

    public string RuntimeEditBanner => NovaStrings.Get("transport.edit-lock.banner");

    private void ReportTransport()
    {
        StatusText = Scene.TransportError is { Length: > 0 } error
            ? error
            : TransportLabel;
        Raise(nameof(TransportLabel));
    }

    public string TransportReason
    {
        get
        {
            var capability = _workspace.Capabilities.Get(EditorFeatureIds.TransportPlay);
            if (!capability.IsSupported)
                return capability.UnavailableReason ?? NovaStrings.Get("shell.toolbar.play");
            return Scene.TransportError is { Length: > 0 } error ? error : TransportLabel;
        }
    }

    public bool HasAddableComponents => AddableComponents.Count > 0;

    public bool HasNoAddableComponents => !HasAddableComponents;

    /// <summary>Property search terms; filters rows and hides empty cards.</summary>
    public string InspectorSearchText
    {
        get => _inspectorSearchText;
        set
        {
            if (!Set(ref _inspectorSearchText, value))
                return;
            ApplyInspectorSearch();
        }
    }

    /// <summary>Search terms for the Add Component popover.</summary>
    public string AddComponentSearchText
    {
        get => _addComponentSearchText;
        set
        {
            if (!Set(ref _addComponentSearchText, value))
                return;
            RebuildAddableComponents();
            Raise(nameof(HasAddableComponents));
            Raise(nameof(HasNoAddableComponents));
            Raise(nameof(CanAddComponent));
            Raise(nameof(ComponentEditingReason));
        }
    }

    /// <summary>Pins the Inspector to the current primary selection.</summary>
    public bool IsSelectionLocked
    {
        get => _selectionLocked;
        set
        {
            if (!Set(ref _selectionLocked, value))
                return;

            Raise(nameof(SelectionLockAutomationName));
            if (!value)
                SyncSelectionFromWorkspace();
            else
                StatusText = NovaStrings.Get("inspector.lock.selection.done");
        }
    }

    public string SelectionLockAutomationName => IsSelectionLocked
        ? NovaStrings.Get("inspector.lock.selection.release")
        : NovaStrings.Get("inspector.lock.selection.enable");

    public bool CanRenameSelection
        => _selectedNode is not null
           && !HasMultipleSelection
           && CanEditScene
           && !ReferenceEquals(_workspace.Document.Root, _selectedNode.Node);

    public bool HasComponentClipboard => _componentClipboard is not null;

    private SceneNode? SelectedEntityNode
        => _selectedNode is not null
           && _workspace.IsOpen
           && !ReferenceEquals(_workspace.Document.Root, _selectedNode.Node)
            ? _selectedNode.Node
            : null;

    private SceneNode? SelectedPrefabRoot
        => _selectedNode is not null && _workspace.IsOpen
            ? _workspace.FindPrefabRoot(_selectedNode.Node)
            : null;

    public bool CanPrefabAction => SelectedPrefabRoot is not null && CanEditScene;

    public bool CanApplyPrefab
        => CanPrefabAction
           && _workspace.SelectedPrefabFor(SelectedPrefabRoot) is { MissingSource: false }
           && PrefabOverrideCount > 0;

    public bool CanRevertPrefab
        => CanPrefabAction
           && _workspace.SelectedPrefabFor(SelectedPrefabRoot) is { MissingSource: false }
           && PrefabOverrideCount > 0;

    public bool CanUnpackPrefab => CanPrefabAction;

    public int SelectedCount
        => _workspace.Selection.SelectedIds.Count(id =>
            _workspace.IsOpen && _workspace.Document.Find(id) is not null);

    public bool HasMultipleSelection => SelectedCount > 1;

    public bool HasSingleSelection => _selectedNode is not null && !HasMultipleSelection;

    public string SelectionSummary
        => HasMultipleSelection
            ? NovaStrings.Format("inspector.selection.multiple", SelectedCount)
            : InspectorTitle;

    /// <summary>
    /// Native payloads that have no matching managed component contract are
    /// preserved by the projection but cannot be edited through the schema. Show
    /// them explicitly so imported components do not become invisible.
    /// </summary>
    public bool HasNativeOnlyComponents
        => NativeOnlyComponentNames(_selectedNode?.Node).Count > 0;

    public string NativeComponentSummary
        => NovaStrings.Format(
            "inspector.native-components",
            string.Join(", ", NativeOnlyComponentNames(_selectedNode?.Node)));

    private static IReadOnlyList<string> NativeOnlyComponentNames(SceneNode? node)
    {
        if (node is null || node.NativeComponents.Count == 0)
            return [];

        // The legacy MeshRenderer alias projects to the native Mesh component;
        // it must not make an otherwise-managed Mesh look native-only.
        var managed = node.Components
            .Select(type => string.Equals(type, SceneComponentTypes.MeshRenderer, StringComparison.Ordinal)
                ? SceneComponentTypes.Mesh
                : type)
            .ToHashSet(StringComparer.Ordinal);
        return node.NativeComponents.Keys
            .Where(type => !managed.Contains(type))
            .Order(StringComparer.Ordinal)
            .ToArray();
    }

    public bool HasNoSelection => _workspace.IsOpen && _selectedNode is null;

    public bool HasInspectorLock => _workspace.IsOpen && !CanEditScene;

    public string InspectorLockReason
        => NovaStrings.Format("inspector.lock.banner", RuntimeEditReason);

    public bool IsPrefabInstance => SelectedPrefabRoot is not null;

    public string PrefabLabel
    {
        get
        {
            if (_selectedNode is null)
                return string.Empty;
            var asset = _workspace.SelectedPrefabFor(_selectedNode.Node);
            return asset is null
                ? NovaStrings.Get("prefab.instance")
                : asset.Name + (asset.MissingSource ? " (" + NovaStrings.Get("prefab.missing") + ")" : string.Empty);
        }
    }

    public int PrefabOverrideCount
    {
        get
        {
            var root = _selectedNode is null
                ? null
                : _workspace.FindPrefabRoot(_selectedNode.Node);
            return root is null
                ? 0
                : root.PrefabOverrideCount + root.Descendants().Sum(node => node.PrefabOverrideCount);
        }
    }

    public string PrefabOverrideSummary
        => NovaStrings.Format("prefab.overrides", PrefabOverrideCount);

    public bool HasPrefabConflict
        => _selectedNode is not null
           && _workspace.HasPrefabRevisionConflict(_selectedNode.Node);

    public string PrefabConflictText => NovaStrings.Get("prefab.conflict");

    public void ApplyPrefab()
    {
        if (_selectedNode is null)
            return;
        var result = _workspace.ApplyPrefabOverrides(_selectedNode.Id);
        StatusText = result.Success
            ? NovaStrings.Get("prefab.apply.done")
            : result.Message ?? NovaStrings.Get("status.command.failed");
    }

    public void RevertPrefab()
    {
        if (_selectedNode is null)
            return;
        var result = _workspace.RevertPrefabOverrides(_selectedNode.Id);
        StatusText = result.Success
            ? NovaStrings.Get("prefab.revert.done")
            : result.Message ?? NovaStrings.Get("status.command.failed");
    }

    public void UnpackPrefab()
    {
        if (_selectedNode is null)
            return;
        var result = _workspace.UnpackPrefab(_selectedNode.Id);
        StatusText = result.Success
            ? NovaStrings.Get("prefab.unpack.done")
            : result.Message ?? NovaStrings.Get("status.command.failed");
    }

    /// <summary>Adds a component by contract id; the Inspector re-projects on success.</summary>
    /// <summary>Commits an entity rename through the workspace command history.</summary>
    public bool RenameSelected(string name)
    {
        if (_selectedNode is null)
            return false;

        var result = _workspace.RenameNode(_selectedNode.Id, name);
        StatusText = result.Success
            ? NovaStrings.Get("inspector.rename.done")
            : result.Message ?? NovaStrings.Get("status.command.failed");
        return result.Success;
    }

    /// <summary>
    /// Starts a property-targeted asset pick. The Assets panel owns selection;
    /// its Assign action routes back to this exact property.
    /// </summary>
    public void BeginAssetPick(string key)
    {
        if (_selectedNode is null)
            return;

        _pendingAssetTarget = (_selectedNode.Id, key);
        AssetPickRequested?.Invoke();
        StatusText = NovaStrings.Get("inspector.asset.pick");
    }

    private CommandResult AssignAssetFromBrowser(string relativePath)
    {
        var target = _pendingAssetTarget;
        _pendingAssetTarget = null;
        var result = target is { } value
            ? _workspace.AssignAssetToProperty(value.Node, value.Key, relativePath)
            : _workspace.AssignAssetToSelection(relativePath);
        StatusText = result.Success
            ? NovaStrings.Format("inspector.asset.assigned", relativePath)
            : result.Message ?? NovaStrings.Get("status.command.failed");
        return result;
    }

    private void CopyComponent(string componentType)
    {
        if (_selectedNode is null
            || !_selectedNode.Node.HasComponent(componentType))
        {
            return;
        }

        var values = new Dictionary<string, object?>(StringComparer.Ordinal);
        foreach (var definition in SceneNodeSchema.DefinitionsFor(componentType))
            values[definition.Key] = _selectedNode.Node.GetProperty(definition.Key);
        _componentClipboard = (componentType, values);
        Raise(nameof(HasComponentClipboard));
        RefreshComponentCommandStates();
        StatusText = NovaStrings.Format(
            "inspector.component.copied",
            ComponentRegistry.Find(componentType)?.DisplayName ?? componentType);
    }

    private void PasteComponent(string componentType)
    {
        if (_selectedNode is null)
            return;
        if (_componentClipboard is not { } clipboard
            || !string.Equals(clipboard.Type, componentType, StringComparison.Ordinal))
        {
            StatusText = NovaStrings.Get("inspector.component.paste.empty");
            return;
        }

        var result = _workspace.ApplyComponentValues(
            _selectedNode.Id, componentType, clipboard.Values);
        StatusText = result.Success
            ? NovaStrings.Format(
                "inspector.component.pasted",
                ComponentRegistry.Find(componentType)?.DisplayName ?? componentType)
            : result.Message ?? NovaStrings.Get("status.command.failed");
    }

    private bool CanPasteComponent(string componentType)
        => _componentClipboard is { } clipboard
           && string.Equals(clipboard.Type, componentType, StringComparison.Ordinal);

    private void RefreshComponentCommandStates()
    {
        foreach (var component in Components)
            component.RefreshCommands();
    }

    public void CollapseAllComponents()
    {
        foreach (var component in Components)
            component.IsExpanded = false;
    }

    public void ExpandAllComponents()
    {
        foreach (var component in Components)
            component.IsExpanded = true;
    }

    public void AddComponent(string typeId)
    {
        if (_selectedNode is null)
            return;

        var result = _workspace.TryAddComponent(_selectedNode.Id, typeId);
        StatusText = result.Success
            ? NovaStrings.Format("inspector.add-component.added",
                ComponentRegistry.Find(typeId)?.DisplayName ?? typeId)
            : result.Message ?? NovaStrings.Get("status.command.failed");
    }

    /// <summary>Removes a component by contract id; the Inspector re-projects on success.</summary>
    public void RemoveComponent(string typeId)
    {
        if (_selectedNode is null)
            return;

        var result = _workspace.TryRemoveComponent(_selectedNode.Id, typeId);
        StatusText = result.Success
            ? NovaStrings.Format("inspector.component.removed",
                ComponentRegistry.Find(typeId)?.DisplayName ?? typeId)
            : result.Message ?? NovaStrings.Get("status.command.failed");
    }

    private void ResetComponent(string componentType)
    {
        if (_selectedNode is null)
            return;

        var result = _workspace.ResetComponent(_selectedNode.Id, componentType);
        StatusText = result.Success
            ? NovaStrings.Format("inspector.component.reset.done",
                ComponentRegistry.Find(componentType)?.DisplayName ?? componentType)
            : result.Message ?? NovaStrings.Get("status.command.failed");
        RaiseCommandStates();
    }

    /// <summary>Active toggle for an entity header; null for types without one.</summary>
    public PropertyRowViewModel? ActiveRow => Properties.FirstOrDefault(
        row => string.Equals(row.Key, "entity.activeSelf", StringComparison.Ordinal));

    /// <summary>Tag source for the entity header.</summary>
    public PropertyRowViewModel? TagRow => Properties.FirstOrDefault(
        row => string.Equals(row.Key, "entity.tag", StringComparison.Ordinal));

    /// <summary>Layer chip source; null when the selected type has no layer.</summary>
    public PropertyRowViewModel? LayerRow => Properties.FirstOrDefault(
        row => string.Equals(row.Key, "sprite.layer", StringComparison.Ordinal));

    public bool HasEntityHeader => ActiveRow is not null;

    public bool HasTag => TagRow is not null;

    public bool HasLayer => LayerRow is not null;

    public NodeViewModel? SelectedNode
    {
        get => _selectedNode;
        set
        {
            if (!Set(ref _selectedNode, value)) return;
            if (!_syncingSelection && _workspace.IsOpen)
                _workspace.Selection.Select(value?.Id);

            RebuildInspector();
            Raise(nameof(InspectorTitle));
            Raise(nameof(InspectorSubtitle));
            RaiseCommandStates();
        }
    }

    public string InspectorTitle
        => !_workspace.IsOpen
            ? NovaStrings.Get("inspector.no-project")
            : _selectedNode?.Name ?? NovaStrings.Get("inspector.no-selection");

    public string InspectorSubtitle
        => _workspace.IsOpen ? _selectedNode?.Type ?? string.Empty : string.Empty;

    /// <summary>The breadcrumb shows a star while the dock layout is unsaved.</summary>
    public bool HasUnsavedLayout => _workspace.HasUnsavedDockLayout;

    public string StatusText
    {
        get => _statusText;
        internal set => Set(ref _statusText, value);
    }

    public string ErrorMessage
    {
        get => _errorMessage;
        private set
        {
            if (!Set(ref _errorMessage, value))
                return;

            Raise(nameof(HasError));
            Raise(nameof(ErrorDetail));
            DismissErrorCommand.RaiseCanExecuteChanged();
        }
    }

    public bool HasError => !string.IsNullOrWhiteSpace(ErrorMessage);

    public string ErrorDetail => NovaStrings.Format("editor.error.detail", ErrorMessage);

    public string ActiveTheme
    {
        get => _activeTheme;
        private set => Set(ref _activeTheme, value);
    }

    public WorkspaceLayout Layout => _workspace.Layout;
    public string SceneLabel => _workspace.IsOpen
        ? $"{_workspace.Project.Name} / {_workspace.Project.FindScene(_workspace.SceneId)?.Name ?? _workspace.SceneId.Value}"
        : NovaStrings.Get("status.no-project");

    public RelayCommand UndoCommand { get; }
    public RelayCommand RedoCommand { get; }
    public RelayCommand PlayCommand { get; }
    public RelayCommand PauseCommand { get; }
    public RelayCommand StepCommand { get; }
    public RelayCommand StopCommand { get; }
    public RelayCommand AddNodeCommand { get; }
    public RelayCommand DeleteNodeCommand { get; }
    public RelayCommand DuplicateNodeCommand { get; }
    public RelayCommand CopyNodeCommand { get; }
    public RelayCommand PasteNodeCommand { get; }
    public RelayCommand SaveSceneCommand { get; }
    public RelayCommand SaveLayoutCommand { get; }
    public RelayCommand ResetLayoutCommand { get; }
    public RelayCommand UndoLayoutCommand { get; }
    public RelayCommand RedoLayoutCommand { get; }
    public RelayCommand ViewportFrameSelectedCommand { get; }
    public RelayCommand ViewportFrameAllCommand { get; }
    public RelayCommand ViewportLookDownXCommand { get; }
    public RelayCommand ViewportLookDownYCommand { get; }
    public RelayCommand ViewportLookDownZCommand { get; }
    public RelayCommand ViewportToggleQuadViewCommand { get; }
    public RelayCommand ViewportCycleShadingCommand { get; }
    public RelayCommand ViewportToggleProjectionCommand { get; }
    public RelayCommand ViewportCycleSpaceCommand { get; }
    public RelayCommand ViewportToggleMeasureCommand { get; }
    public RelayCommand ViewportIsolateSelectionCommand { get; }
    public RelayCommand ViewportSelectSimilarCommand { get; }
    public RelayCommand ViewportSelectAllCommand { get; }
    public RelayCommand ViewportInvertSelectionCommand { get; }
    public RelayCommand ViewportSelectNoneCommand { get; }
    public RelayCommand ViewportToggleCameraViewCommand { get; }

    /// <summary>
    /// Menu availability for the layout history. Avalonia does not derive a
    /// <see cref="Avalonia.Controls.MenuItem"/>'s IsEnabled from ICommand.CanExecute,
    /// so the shell publishes the router's answer as a bindable property.
    /// </summary>
    /// <summary>
    /// Avalonia does not derive MenuItem.IsEnabled from ICommand.CanExecute, so
    /// every router-backed menu entry publishes a bindable availability flag.
    /// </summary>
    public bool CanUndo => _workspace.Router.CanExecute(NovaCommandIds.Undo);
    public bool CanRedo => _workspace.Router.CanExecute(NovaCommandIds.Redo);
    public bool CanAddNode => _workspace.Router.CanExecute(NovaCommandIds.AddNode);
    public bool CanDeleteNode => _workspace.Router.CanExecute(NovaCommandIds.DeleteNode);
    public bool CanDuplicateNode => _workspace.Router.CanExecute(NovaCommandIds.DuplicateNode);
    public bool CanCopyNode => _workspace.Router.CanExecute(NovaCommandIds.CopyNode);
    public bool CanPasteNode => _workspace.Router.CanExecute(NovaCommandIds.PasteNode);
    public bool CanSaveSceneRouter => _workspace.Router.CanExecute(NovaCommandIds.SaveScene);
    public bool CanSaveLayoutRouter => _workspace.Router.CanExecute(NovaCommandIds.SaveLayout);
    public bool CanResetLayout => _workspace.Router.CanExecute(NovaCommandIds.ResetLayout);
    public bool CanToggleTheme => _workspace.Router.CanExecute(NovaCommandIds.ToggleTheme);
    public bool CanToggleHierarchy => _workspace.Router.CanExecute(NovaCommandIds.ToggleHierarchy);
    public bool CanToggleInspector => _workspace.Router.CanExecute(NovaCommandIds.ToggleInspector);
    public bool CanToggleConsole => _workspace.Router.CanExecute(NovaCommandIds.ToggleConsole);
    public bool CanShowDiagnostics => _workspace.Router.CanExecute(NovaCommandIds.ShowDiagnostics);
    public bool CanViewportFrameSelected
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportFrameSelected);
    public bool CanViewportFrameAll
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportFrameAll);
    public bool CanViewportLookDownX
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportLookDownX);
    public bool CanViewportLookDownY
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportLookDownY);
    public bool CanViewportLookDownZ
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportLookDownZ);
    public bool CanViewportQuadView
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportToggleQuadView);
    public bool CanViewportCycleShading
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportCycleShading);
    public bool CanViewportToggleProjection
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportToggleProjection);
    public bool CanViewportCycleSpace
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportCycleSpace);
    public bool CanViewportToggleMeasure
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportToggleMeasure);
    public bool CanViewportIsolateSelection
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportIsolateSelection);
    public bool CanViewportSelectSimilar
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportSelectSimilar);
    public bool CanViewportSelectAll
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportSelectAll);
    public bool CanViewportInvertSelection
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportInvertSelection);
    public bool CanViewportSelectNone
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportSelectNone);
    public bool CanViewportToggleCameraView
        => _workspace.Router.CanExecute(NovaCommandIds.ViewportToggleCameraView);
    /// <summary>Mirrors <see cref="SceneViewportViewModel.QuadView"/> for the
    /// checkable View menu entry.</summary>
    public bool ViewportQuadViewEnabled => Scene.QuadView;

    public bool CanUndoLayout => _workspace.Router.CanExecute(NovaCommandIds.UndoLayout);

    public bool CanRedoLayout => _workspace.Router.CanExecute(NovaCommandIds.RedoLayout);
    public RelayCommand ToggleThemeCommand { get; }
    public RelayCommand ToggleHierarchyCommand { get; }
    public RelayCommand ToggleInspectorCommand { get; }
    public RelayCommand ToggleConsoleCommand { get; }
    /// <summary>Requests the Add Component flyout; the Inspector view owns the UI.</summary>
    public RelayCommand AddComponentCommand { get; }

    public RelayCommand CollapseAllComponentsCommand { get; }
    public RelayCommand ExpandAllComponentsCommand { get; }

    /// <summary>Raised when a router/palette Add Component action needs the flyout opened.</summary>
    public event Action? AddComponentRequested;

    /// <summary>Raised when the Inspector asset slot asks the shell to reveal Assets.</summary>
    public event Action? AssetPickRequested;

    public RelayCommand ClearConsoleCommand { get; }
    public RelayCommand DismissErrorCommand { get; }
    public RelayCommand ToggleGameViewCommand { get; }
    public RelayCommand ToggleGameDebugMenuCommand { get; }
    public RelayCommand OpenMainSceneCommand { get; }
    public RelayCommand OpenArenaSceneCommand { get; }
    public RelayCommand CloseProjectCommand { get; }

    /// <summary>
    /// Writes the diagnostics snapshot to the console. Owned here rather than by
    /// the workspace because only the shell knows which dock is on screen.
    /// </summary>
    public RelayCommand ShowDiagnosticsCommand { get; }

    /// <summary>
    /// Raised after DevTools wrote its report, with the number of lines. The
    /// shell uses it for a status message; tests assert on the console instead.
    /// </summary>
    public event EventHandler<int>? DiagnosticsPublished;

    public async Task<LayoutLoadResult> InitializeLayoutAsync(CancellationToken cancellationToken = default)
    {
        var result = await _workspace.InitializeLayoutAsync(cancellationToken);
        ActiveTheme = _workspace.Theme.Current.DisplayName;
        StatusText = result.PersistenceSuppressed
            ? NovaStrings.Format(
                "status.offline.autosave-paused",
                _workspace.PersistenceSuppressionReason ?? result.Reason)
            : result.UsedFallback
                ? NovaStrings.Format("status.offline.default-layout", result.Reason)
                : NovaStrings.Get("status.offline.restored");
        return result;
    }

    public async Task<LayoutSaveResult> SaveCurrentLayoutAsync(WorkspaceLayout? measured = null)
    {
        var result = await _workspace.SaveCurrentLayoutAsync(measured, userInitiated: true);
        if (result.Status == LayoutSaveStatus.Failed)
            StatusText = NovaStrings.Format("layout.save.failed", result.Error);
        else if (result.Status == LayoutSaveStatus.Skipped)
            StatusText = NovaStrings.Format("layout.not-saved", result.Error);
        else
        {
            StatusText = NovaStrings.Get("status.layout.saved");
            ClearCommandError();
        }
        return result;
    }

    public async Task<SceneSaveResult> SaveSceneAsync()
    {
        var result = await _workspace.SaveSceneAsync();
        if (result.Success)
        {
            StatusText = NovaStrings.Get("status.scene.saved");
            ClearSceneSaveError();
        }
        else
        {
            var error = result.Error ?? NovaStrings.Get("status.command.failed");
            StatusText = NovaStrings.Format("status.scene.save-failed", error);
            _workspace.ReportError("scene.save", error);
        }
        Raise(nameof(CanSaveScene));
        Raise(nameof(HasUnsavedScene));
        Raise(nameof(IsSavingScene));
        RaiseCommandStates();
        return result;
    }

    /// <summary>
    /// Gates scene/project teardown on the host's unsaved-scene decision. A save
    /// only authorizes continuation when the workspace reports a full success.
    /// </summary>
    public async Task<bool> ConfirmUnsavedSceneAsync()
    {
        if (!_workspace.IsOpen)
            return true;

        // A clean scene can still have a save in flight. Teardown must wait for
        // its result before deciding whether confirmation is required.
        await _workspace.WaitForSceneSaveAsync();
        if (!HasUnsavedScene)
            return true;

        var decision = await _confirmUnsavedScene();
        if (decision == UnsavedSceneDecision.Save)
            return (await SaveSceneAsync()).Success;

        return decision == UnsavedSceneDecision.Discard;
    }

    public CommandResult ExecuteCommand(UiId id)
    {
        var result = _workspace.Execute(id);
        if (result.Success)
            ClearCommandError();
        else
            StatusText = result.Message ?? NovaStrings.Get("status.command.failed");
        RaiseCommandStates();
        return result;
    }

    public void RefreshInspectorValues()
    {
        if (!_workspace.IsOpen)
        {
            ClearProjection();
            return;
        }

        if (_selectedNode is null || _workspace.Selection.SelectedId != _selectedNode.Id)
        {
            SyncSelectionFromWorkspace();
            return;
        }

        var node = _workspace.Document.Find(_selectedNode.Id);
        if (node is null || !ReferenceEquals(node, _selectedNode.Node))
        {
            if (_workspace.Selection.SelectedId is not null)
                _workspace.Selection.Clear();
            ClearProjection();
            return;
        }

        // NodeViewModel is a chrome snapshot. External renames still arrive via
        // Document.Changed, so renew only that snapshot and keep the live rows.
        if (!string.Equals(_selectedNode.Name, node.Name, StringComparison.Ordinal)
            || !string.Equals(_selectedNode.Type, node.Type, StringComparison.Ordinal))
        {
            _selectedNode = new NodeViewModel(node, _selectedNode.IsExpanded);
            Raise(nameof(SelectedNode));
        }

        var schemaSignature = InspectorSchemaSignature(node);
        if (!string.Equals(schemaSignature, _inspectorSchemaSignature, StringComparison.Ordinal))
        {
            // Directly attached/detached components publish only Document.Changed.
            // The projection must rebuild cards, not just refresh existing rows.
            RebuildInspector();
            return;
        }

        foreach (var row in Properties)
            row.RefreshFromModel();
        foreach (var component in Components)
            component.Refresh();
        RaiseInspectorState();
    }

    public async Task<bool> OpenSceneAsync(UiId sceneId)
    {
        if (!await ConfirmUnsavedSceneAsync())
        {
            RaiseCommandStates();
            return false;
        }

        var result = _workspace.OpenScene(sceneId);
        if (!result.Success)
        {
            var error = result.Message ?? NovaStrings.Get("status.scene-switch.failed");
            StatusText = error;
            _workspace.ReportError("scene.lifecycle", error);
        }
        else
        {
            ClearLifecycleError();
        }
        RaiseCommandStates();
        return result.Success;
    }

    public async Task<bool> CloseProjectAsync()
    {
        if (!await ConfirmUnsavedSceneAsync())
        {
            RaiseCommandStates();
            return false;
        }

        var result = _workspace.CloseProject();
        if (!result.Success)
        {
            var error = result.Message ?? NovaStrings.Get("status.close.failed");
            StatusText = error;
            _workspace.ReportError("scene.lifecycle", error);
        }
        else
        {
            ClearLifecycleError();
        }
        RaiseCommandStates();
        return result.Success;
    }

    private void PublishDiagnostics()
    {
        int count;
        BeginLogBatch();
        try
        {
            count = EditorDiagnostics.Publish(
                _workspace,
                _workspace.DiagnosticsSource,
                _workspace.Log);
        }
        finally
        {
            EndLogBatch();
        }

        StatusText = NovaStrings.Format("devtools.lines", count);
        DiagnosticsPublished?.Invoke(this, count);
    }

    private void ClearProjection()
    {
        Properties.Clear();
        Components.Clear();
        AddableComponents.Clear();
        _inspectorSchemaSignature = string.Empty;
        _selectionSignature = string.Empty;
        _inspectorCommonTypes = null;
        _selectedNode = null;
        _pendingAssetTarget = null;
        Raise(nameof(SelectedNode));
        Raise(nameof(SceneLabel));
        RaiseInspectorState();
        RaiseCommandStates();
    }

    private void RebuildHierarchy()
    {
        if (!_workspace.IsOpen)
        {
            ClearProjection();
            return;
        }

        // The outliner keeps its own incrementally updated projection; the shell
        // only needs a snapshot of the selected node for its chrome.
        SyncSelectionFromWorkspace();
    }

    private void SyncSelectionFromWorkspace()
    {
        if (!_workspace.IsOpen)
        {
            ClearProjection();
            StatusText = NovaStrings.Get("status.no-project");
            return;
        }

        if (_selectionLocked && _selectedNode is not null)
        {
            if (_workspace.Document.Find(_selectedNode.Id) is not null)
            {
                StatusText = NovaStrings.Get("inspector.lock.selection.active");
                RaiseInspectorState();
                return;
            }

            // The pinned node was deleted underneath the Inspector; release the
            // lock so the user is not stranded on a dead selection.
            IsSelectionLocked = false;
        }

        var id = _workspace.Selection.SelectedId;
        var sceneNode = id is { } selected ? _workspace.Document.Find(selected) : null;
        if (id is not null && sceneNode is null)
            _workspace.Selection.Clear();

        var signature = sceneNode is null
            ? _workspace.SessionId.ToString("N")
            : _workspace.SessionId.ToString("N") + "|" + sceneNode.Id.Value
              + "|" + sceneNode.Name + "|" + sceneNode.Type
              + "|sel=" + string.Join(",",
                  _workspace.Selection.SelectedIds
                      .Select(id => id.Value)
                      .OrderBy(value => value, StringComparer.Ordinal));
        if (string.Equals(signature, _selectionSignature, StringComparison.Ordinal)
            && (_selectedNode is null) == (sceneNode is null))
        {
            // A secondary selection change only updates the count/summary. Do not
            // rebuild cards and lose expansion/focus for an unchanged primary.
            RaiseInspectorState();
            RaiseSceneLabel();
            return;
        }

        _selectionSignature = signature;
        var node = sceneNode is null ? null : new NodeViewModel(sceneNode, expanded: true);
        _syncingSelection = true;
        try
        {
            SelectedNode = node;
        }
        finally
        {
            _syncingSelection = false;
        }

        StatusText = node is null
            ? NovaStrings.Get("inspector.no-selection")
            : $"{node.Name} · {node.Type}";
        RaiseSceneLabel();
    }

    private void RebuildInspector()
    {
        if (!_workspace.IsOpen || _selectedNode is null
            || !ReferenceEquals(_workspace.Document.Find(_selectedNode.Id), _selectedNode.Node))
        {
            ClearProjection();
            return;
        }

        Properties.Clear();
        Components.Clear();
        AddableComponents.Clear();
        var node = _selectedNode.Node;
        var selectedNodes = GetLiveSelectedNodes(node);
        var multi = selectedNodes.Count > 1;
        _inspectorCommonTypes = multi
            ? CommonComponentTypes(selectedNodes)
            : null;
        var definitions = multi
            ? IntersectDefinitions(selectedNodes)
            : SceneNodeSchema.ForNode(node);
        foreach (var definition in definitions)
        {
            Properties.Add(new PropertyRowViewModel(_workspace, node, definition,
                multi ? selectedNodes : null));
        }

        BuildComponents();
        if (!multi)
            RebuildAddableComponents();
        _inspectorSchemaSignature = InspectorSchemaSignature(node);
        RaiseInspectorState();
    }

    private void RaiseInspectorState()
    {
        Raise(nameof(InspectorTitle));
        Raise(nameof(InspectorSubtitle));
        Raise(nameof(ActiveRow));
        Raise(nameof(TagRow));
        Raise(nameof(LayerRow));
        Raise(nameof(HasEntityHeader));
        Raise(nameof(HasTag));
        Raise(nameof(HasLayer));
        Raise(nameof(CanRenameSelection));
        Raise(nameof(IsSelectionLocked));
        Raise(nameof(SelectionLockAutomationName));
        Raise(nameof(HasComponentClipboard));
        Raise(nameof(CanAddComponent));
        Raise(nameof(ComponentEditingReason));
        Raise(nameof(HasAddableComponents));
        Raise(nameof(HasNoAddableComponents));
        Raise(nameof(CanPrefabAction));
        Raise(nameof(CanApplyPrefab));
        Raise(nameof(CanRevertPrefab));
        Raise(nameof(CanUnpackPrefab));
        Raise(nameof(SelectedCount));
        Raise(nameof(HasMultipleSelection));
        Raise(nameof(HasSingleSelection));
        Raise(nameof(SelectionSummary));
        Raise(nameof(HasNoSelection));
        Raise(nameof(HasNativeOnlyComponents));
        Raise(nameof(NativeComponentSummary));
        Raise(nameof(HasInspectorLock));
        Raise(nameof(InspectorLockReason));
        Raise(nameof(IsPrefabInstance));
        Raise(nameof(PrefabLabel));
        Raise(nameof(PrefabOverrideCount));
        Raise(nameof(PrefabOverrideSummary));
        Raise(nameof(HasPrefabConflict));
        Raise(nameof(PrefabConflictText));
    }

    private HashSet<string>? _inspectorCommonTypes;

    /// <summary>Live selected nodes with the primary first (dead ids dropped).</summary>
    private List<SceneNode> GetLiveSelectedNodes(SceneNode primary)
    {
        var result = new List<SceneNode> { primary };
        foreach (var id in _workspace.Selection.SelectedIds)
        {
            if (id.Equals(primary.Id))
                continue;
            if (_workspace.Document.Find(id) is { } node)
                result.Add(node);
        }
        return result;
    }

    /// <summary>Schema definitions present on every selected node (multi-edit).</summary>
    private static IReadOnlyList<PropertyDefinition> IntersectDefinitions(
        IReadOnlyList<SceneNode> nodes)
    {
        var common = new HashSet<string>(
            SceneNodeSchema.ForNode(nodes[0]).Select(definition => definition.Key),
            StringComparer.Ordinal);
        for (var i = 1; i < nodes.Count; i++)
        {
            var keys = new HashSet<string>(
                SceneNodeSchema.ForNode(nodes[i])
                    .Select(definition => definition.Key),
                StringComparer.Ordinal);
            common.IntersectWith(keys);
        }
        return SceneNodeSchema.ForNode(nodes[0])
            .Where(definition => common.Contains(definition.Key))
            .ToArray();
    }

    /// <summary>Component types attached (or defaulted) on every selected node.</summary>
    private static HashSet<string> CommonComponentTypes(
        IReadOnlyList<SceneNode> nodes)
    {
        static IReadOnlyList<string> TypesOf(SceneNode node)
            => node.Components.Count > 0
                ? node.Components
                : SceneNodeSchema.DefaultComponentsFor(node.Type);
        var common = new HashSet<string>(TypesOf(nodes[0]), StringComparer.Ordinal);
        for (var i = 1; i < nodes.Count; i++)
            common.IntersectWith(TypesOf(nodes[i]));
        return common;
    }

    /// <summary>
    /// Projects the node's attached component contracts into inspector cards.
    /// Card order is the node's component order (Transform first), and each card
    /// only receives rows backed by the real schema.
    /// </summary>
    private void BuildComponents()
    {
        if (_selectedNode is null)
            return;

        var node = _selectedNode.Node;
        var byKey = Properties.ToDictionary(row => row.Key, StringComparer.Ordinal);
        PropertyRowViewModel? Row(string key)
            => byKey.TryGetValue(key, out var row) ? row : null;

        // Imported nodes may have no explicit contract list but still carry the
        // default schema for their type. Project the same fallback the property
        // schema uses, otherwise the header would have rows but no cards.
        var componentTypes = node.Components.Count > 0
            ? node.Components
            : SceneNodeSchema.DefaultComponentsFor(node.Type);
        foreach (var componentType in componentTypes)
        {
            if (_inspectorCommonTypes is not null &&
                !_inspectorCommonTypes.Contains(componentType))
                continue;
            var descriptor = ComponentRegistry.Find(componentType);
            var rows = new List<object>();

            if (string.Equals(componentType, SceneComponentTypes.Transform, StringComparison.Ordinal))
            {
                var x = Row("position.x");
                var y = Row("position.y");
                var z = Row("position.z");
                if (x is not null && y is not null && z is not null)
                {
                    rows.Add(new Vector3RowViewModel(
                        NovaStrings.Get("inspector.transform.position"), x, y, z));
                }

                var rx = Row("rotation.x");
                var ry = Row("rotation.y");
                var rz = Row("rotation.z");
                if (rx is not null && ry is not null && rz is not null)
                {
                    rows.Add(new Vector3RowViewModel(
                        NovaStrings.Get("inspector.transform.rotation"), rx, ry, rz));
                }

                var sx = Row("scale.x");
                var sy = Row("scale.y");
                var sz = Row("scale.z");
                if (sx is not null && sy is not null && sz is not null)
                {
                    rows.Add(new Vector3RowViewModel(
                        NovaStrings.Get("inspector.transform.scale"),
                        sx,
                        sy,
                        sz));
                }
            }
            else
            {
                var enabledKey = EnabledKeyFor(componentType);
                var enabledRow = enabledKey is null || !node.HasComponent(componentType)
                    ? null
                    : Row(enabledKey);
                foreach (var definition in SceneNodeSchema.DefinitionsFor(componentType))
                {
                    if (string.Equals(definition.Key, enabledKey, StringComparison.Ordinal))
                        continue;

                    if (string.Equals(componentType, SceneComponentTypes.Collider, StringComparison.Ordinal)
                        && string.Equals(definition.Key, "collider.halfX", StringComparison.Ordinal))
                    {
                        var halfX = Row("collider.halfX");
                        var halfY = Row("collider.halfY");
                        if (halfX is not null && halfY is not null)
                        {
                            rows.Add(new Vector2RowViewModel(
                                NovaStrings.Get("inspector.collider.half-extents"),
                                halfX,
                                halfY));
                        }
                        continue;
                    }

                    if (string.Equals(componentType, SceneComponentTypes.Collider, StringComparison.Ordinal)
                        && string.Equals(definition.Key, "collider.halfY", StringComparison.Ordinal))
                    {
                        continue;
                    }

                    if (Row(definition.Key) is { } row)
                        rows.Add(row);
                }

                if (rows.Count == 0 && enabledRow is null)
                    continue;

                var canRemove = descriptor is { CanRemove: true }
                                && node.HasComponent(componentType)
                                && _workspace.Capabilities.Supports(
                                    EditorFeatureIds.RemoveComponent);
                var expansionKey = ComponentExpansionKey(node, componentType);
                var isExpanded = !_componentExpansion.TryGetValue(expansionKey, out var stored)
                                 || stored;
                var card = new InspectorComponentViewModel(
                    componentType,
                    descriptor?.DisplayName ?? componentType,
                    IconFor(componentType),
                    rows,
                    canRemove,
                    RemoveComponent,
                    node.HasComponent(componentType) ? ResetComponent : null,
                    isExpanded,
                    enabledRow,
                    CopyComponent,
                    PasteComponent,
                    CanPasteComponent);
                card.ApplySearch(InspectorSearchText);
                card.PropertyChanged += (_, e) =>
                {
                    if (e.PropertyName == nameof(InspectorComponentViewModel.IsExpanded))
                        RememberComponentExpansion(expansionKey, card.IsExpanded);
                };
                Components.Add(card);
                continue;
            }

            if (rows.Count == 0)
                continue;

            var transformCanRemove = descriptor is { CanRemove: true }
                                     && node.HasComponent(componentType)
                                     && _workspace.Capabilities.Supports(
                                         EditorFeatureIds.RemoveComponent);
            var transformExpansionKey = ComponentExpansionKey(node, componentType);
            var transformExpanded =
                !_componentExpansion.TryGetValue(transformExpansionKey, out var transformStored)
                || transformStored;
            var transformCard = new InspectorComponentViewModel(
                componentType,
                descriptor?.DisplayName ?? componentType,
                IconFor(componentType),
                rows,
                transformCanRemove,
                RemoveComponent,
                node.HasComponent(componentType) ? ResetComponent : null,
                transformExpanded,
                copy: CopyComponent,
                paste: PasteComponent,
                canPaste: CanPasteComponent);
            transformCard.ApplySearch(InspectorSearchText);
            transformCard.PropertyChanged += (_, e) =>
            {
                if (e.PropertyName == nameof(InspectorComponentViewModel.IsExpanded))
                    RememberComponentExpansion(transformExpansionKey, transformCard.IsExpanded);
            };
            Components.Add(transformCard);
        }
    }

    private static string? EnabledKeyFor(string componentType) => componentType switch
    {
        SceneComponentTypes.Camera => "camera.enabled",
        SceneComponentTypes.Collider => "collider.enabled",
        SceneComponentTypes.Sprite => "sprite.visible",
        SceneComponentTypes.Mesh => "mesh.visible",
        SceneComponentTypes.MeshRenderer => "meshRenderer.visible",
        SceneComponentTypes.LightProbe => "lightProbe.enabled",
        _ => null,
    };

    private void ApplyInspectorSearch()
    {
        foreach (var component in Components)
            component.ApplySearch(InspectorSearchText);
    }

    private string ComponentExpansionKey(SceneNode node, string componentType)
        => _workspace.Document.Root.Id.Value
           + "|" + node.Id.Value
           + "|" + componentType;

    private void RememberComponentExpansion(string key, bool isExpanded)
    {
        // Long editing sessions visit many nodes; keep the memory bounded while
        // still preserving the common case of toggling cards on one entity.
        if (_componentExpansion.Count >= 1024)
            _componentExpansion.Clear();
        _componentExpansion[key] = isExpanded;
    }

    private void RebuildAddableComponents()
    {
        AddableComponents.Clear();
        _hasAnyAddableComponents = false;
        if (SelectedEntityNode is not { } node)
            return;

        var candidates = ComponentRegistry.AddableFor(node);
        _hasAnyAddableComponents = candidates.Count > 0;
        var term = AddComponentSearchText.Trim();
        foreach (var descriptor in candidates)
        {
            if (term.Length > 0
                && !descriptor.DisplayName.Contains(term, StringComparison.OrdinalIgnoreCase)
                && !descriptor.Category.ToString().Contains(term, StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }

            AddableComponents.Add(new AddComponentEntryViewModel(descriptor));
        }
    }

    private static string InspectorSchemaSignature(SceneNode node)
        => string.Join('|', node.Components)
           + ";"
           + string.Join('|', SceneNodeSchema.ForNode(node).Select(property => property.Key));

    private static NovaIconKind IconFor(string componentType) => componentType switch
    {
        SceneComponentTypes.Transform => NovaIconKind.Move,
        SceneComponentTypes.Sprite => NovaIconKind.Image,
        SceneComponentTypes.Script => NovaIconKind.Script,
        SceneComponentTypes.Camera => NovaIconKind.Camera,
        SceneComponentTypes.Light => NovaIconKind.Light,
        SceneComponentTypes.Mesh => NovaIconKind.Mesh,
        SceneComponentTypes.MeshRenderer => NovaIconKind.Mesh,
        SceneComponentTypes.Collider => NovaIconKind.Collider,
        SceneComponentTypes.RigidBody => NovaIconKind.Physics,
        _ => NovaIconKind.Entity,
    };

    /// <summary>One trim + one ranged notification for a poll batch.</summary>
    private void AppendLogBatch(IReadOnlyList<EditorLogEntry> entries)
    {
        if (_disposed || entries.Count == 0)
            return;

        var rows = new List<LogEntryViewModel>(entries.Count);
        foreach (var entry in entries)
            rows.Add(new LogEntryViewModel(entry));

        Logs.AddRange(rows);
        TrimLogs();
    }

    private void TrimLogs()
    {
        var excess = Logs.Count - ConsoleViewModel.StoreMaximumEntries;
        if (excess > 0)
            Logs.RemoveHeadRange(excess);
    }

    private void OnScenePropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(SceneViewportViewModel.QuadView))
        {
            Raise(nameof(ViewportQuadViewEnabled));
            return;
        }
        if (e.PropertyName != nameof(SceneViewportViewModel.CanOpenGameDebugMenu))
            return;
        Raise(nameof(CanToggleGameDebug));
        ToggleGameDebugMenuCommand.RaiseCanExecuteChanged();
    }

    private void OnTransportChanged(object? sender, EventArgs e)
        => RunOnUI(() =>
        {
            var state = Scene.TransportState;
            if (_lastTransportState != state)
            {
                _lastTransportState = state;
                if (state == Nova.UI.Core.Viewport.TransportState.Playing
                    && Console.ClearOnPlay)
                {
                    ClearConsoleCommand.Execute(null);
                }

                if (state is Nova.UI.Core.Viewport.TransportState.Playing
                    or Nova.UI.Core.Viewport.TransportState.Paused
                    or Nova.UI.Core.Viewport.TransportState.Stopped)
                {
                    var message = state switch
                    {
                        Nova.UI.Core.Viewport.TransportState.Playing => NovaStrings.Get("console.transport.started"),
                        Nova.UI.Core.Viewport.TransportState.Paused => NovaStrings.Get("console.transport.paused"),
                        _ => NovaStrings.Get("console.transport.stopped"),
                    };
                    _workspace.Log.Write(new EditorLogEntry(
                        DateTimeOffset.Now,
                        EditorLogLevel.Info,
                        message,
                        Category: "Runtime",
                        Source: "Engine"));
                }
            }

            Raise(nameof(CanPlay));
            Raise(nameof(CanPause));
            Raise(nameof(CanStep));
            Raise(nameof(CanStop));
            Raise(nameof(TransportLabel));
            Raise(nameof(TransportReason));
            Raise(nameof(IsRuntimeActive));
            Raise(nameof(CanEditScene));
            Raise(nameof(RuntimeEditReason));
            Raise(nameof(HasInspectorLock));
            Raise(nameof(InspectorLockReason));
            Raise(nameof(CanAddComponent));
            Raise(nameof(ComponentEditingReason));
            Raise(nameof(CanSaveScene));
            Raise(nameof(CanShowGameView));
            RaiseCommandStates();
        });

    private void OnSceneSaveStateChanged(object? sender, EventArgs e)
        => RunOnUI(() =>
        {
            Raise(nameof(CanEditScene));
            Raise(nameof(RuntimeEditReason));
            Raise(nameof(HasInspectorLock));
            Raise(nameof(InspectorLockReason));
            Raise(nameof(CanAddComponent));
            Raise(nameof(ComponentEditingReason));
            Raise(nameof(CanSaveScene));
            Raise(nameof(HasUnsavedScene));
            Raise(nameof(IsSavingScene));
            RaiseCommandStates();
        });

    private void OnSceneSaveCompleted(object? sender, SceneSaveResult result)
        => RunOnUI(() =>
        {
            if (result.Success)
            {
                ClearSceneSaveError();
            }
            else
            {
                var error = result.Error ?? NovaStrings.Get("status.command.failed");
                _workspace.ReportError("scene.save", error);
            }
            StatusText = result.Success
                ? NovaStrings.Get("status.scene.saved")
                : NovaStrings.Format("status.scene.save-failed", result.Error);
            Raise(nameof(CanSaveScene));
            Raise(nameof(HasUnsavedScene));
            Raise(nameof(IsSavingScene));
            RaiseCommandStates();
        });

    private void OnSelectionChanged(object? sender, Nova.Editor.Services.Selection.SelectionChangedEventArgs e)
        => RunOnUI(SyncSelectionFromWorkspace);

    private void OnStructureChanged(object? sender, EventArgs e)
        => RunOnUI(() =>
        {
            if (!_workspace.IsOpen)
            {
                ClearProjection();
                return;
            }

            var signatureBefore = _selectionSignature;
            RebuildHierarchy();
            if (string.Equals(signatureBefore, _selectionSignature, StringComparison.Ordinal))
            {
                // Same primary selection: the hierarchy did not replace the card
                // projection, so a component/topology change must rebuild it once.
                RebuildInspector();
            }
        });

    private void OnSessionChanged(object? sender, SessionChangedEventArgs e)
    {
        if (_disposed)
            return;

        var generation = ++_uiDispatchGeneration;
        // Switch before posting the projection work so a mutation on the new
        // document cannot be missed while the UI dispatcher is catching up.
        SyncDocumentSubscription();
        RunOnUI(() =>
        {
            if (generation != _uiDispatchGeneration)
                return;

            if (!e.IsOpen)
            {
                ClearProjection();
                StatusText = NovaStrings.Get("status.no-project");
                Raise(nameof(CanSaveScene));
                Raise(nameof(HasUnsavedScene));
                RaiseCommandStates();
                return;
            }

            RebuildHierarchy();
            StatusText = SceneLabel;
            Raise(nameof(CanSaveScene));
            Raise(nameof(HasUnsavedScene));
            RaiseCommandStates();
        });
    }

    private void OnDocumentChanged(object? sender, EventArgs e)
    {
        var changedDocument = sender as SceneDocument;
        RunOnUI(() =>
        {
            if (changedDocument is null
                || !ReferenceEquals(_document, changedDocument)
                || !ReferenceEquals(_workspace.Document, changedDocument))
                return;

            RefreshInspectorValues();
        });
    }

    private void OnTopologyChanged(object? sender, EventArgs e)
    {
        var changedDocument = sender as SceneDocument;
        if (changedDocument is null
            || !ReferenceEquals(_document, changedDocument)
            || !ReferenceEquals(_workspace.Document, changedDocument))
            return;

        // Coalesce topology notifications into one post-command validation. A
        // generation also invalidates work queued by a previous session.
        var generation = ++_topologyRefreshGeneration;
        Dispatcher.UIThread.Post(() =>
        {
            if (generation != _topologyRefreshGeneration
                || _disposed
                || !ReferenceEquals(_document, changedDocument)
                || !ReferenceEquals(_workspace.Document, changedDocument))
                return;

            if (!_workspace.IsOpen)
            {
                ClearProjection();
                return;
            }

            if (_selectedNode is null
                || _workspace.Selection.SelectedId != _selectedNode.Id
                || _workspace.Document.Find(_selectedNode.Id) is null)
                SyncSelectionFromWorkspace();
            else
                RefreshInspectorValues();
        });
    }

    private void OnHistoryChanged(object? sender, EventArgs e)
        => RunOnUI(RaiseCommandStates);

    private void OnHistoryExecuted(object? sender, UndoableCommandEventArgs e)
        => ClearCommandError();

    private void OnHistoryUndone(object? sender, UndoableCommandEventArgs e)
        => ClearCommandError();

    private void OnHistoryRedone(object? sender, UndoableCommandEventArgs e)
        => ClearCommandError();

    private void OnErrorOccurred(object? sender, EditorErrorEventArgs e)
        => RunOnUI(() => ErrorMessage = string.IsNullOrWhiteSpace(e.Message) ? string.Empty : e.Message);

    private void OnLogEntryAdded(object? sender, EditorLogEntry entry)
    {
        lock (_logBatchGate)
        {
            _pendingLogEntries.Add(entry);
            if (_logBatchActive)
                return;
            _logBatchActive = true;
        }

        RunOnUI(FlushPendingLogs);
    }

    private void FlushPendingLogs()
    {
        EditorLogEntry[] batch;
        lock (_logBatchGate)
        {
            _logBatchActive = false;
            if (_pendingLogEntries.Count == 0)
                return;
            batch = _pendingLogEntries.ToArray();
            _pendingLogEntries.Clear();
        }

        AppendLogBatch(batch);
    }

    private void OnLayoutChanged(object? sender, LayoutChangedEventArgs e)
        => RunOnUI(() =>
        {
            Scene.ApplyWorkspaceViewportState(e.Layout.Viewport);
            Raise(nameof(Layout));
            RaiseCommandStates();
        });

    private void OnAssetBrowserStateChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is not (
            nameof(AssetBrowserViewModel.SearchText)
            or nameof(AssetBrowserViewModel.Zoom)
            or nameof(AssetBrowserViewModel.SelectedSortOption)
            or nameof(AssetBrowserViewModel.SelectedFolder)))
        {
            return;
        }

        _workspace.UpdateAssetBrowserState(Assets.CaptureState());
    }

    private void OnConsoleStateChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is not (
            nameof(ConsoleViewModel.ShowInfo)
            or nameof(ConsoleViewModel.ShowWarning)
            or nameof(ConsoleViewModel.ShowError)
            or nameof(ConsoleViewModel.ShowVerbose)
            or nameof(ConsoleViewModel.CollapseRepeats)
            or nameof(ConsoleViewModel.ErrorPause)
            or nameof(ConsoleViewModel.ClearOnPlay)
            or nameof(ConsoleViewModel.UseRegex)
            or nameof(ConsoleViewModel.ShowDetail)
            or nameof(ConsoleViewModel.SearchText)
            or nameof(ConsoleViewModel.ExcludeText)
            or nameof(ConsoleViewModel.ContextText)
            or nameof(ConsoleViewModel.DetailHeight)
            or nameof(ConsoleViewModel.ScrollOffset)
            or nameof(ConsoleViewModel.TimeColumnWidth)
            or nameof(ConsoleViewModel.CategoryColumnWidth)
            or nameof(ConsoleViewModel.RemoteLogEndpoint)
            or nameof(ConsoleViewModel.SelectedCategory)
            or nameof(ConsoleViewModel.CategorySummary)
            or nameof(ConsoleViewModel.SelectedCategoryCount)))
        {
            return;
        }

        _workspace.UpdateConsoleState(Console.CaptureState());
    }

    private void OnLogSourceSelectionChanged(object? sender, EventArgs e)
    {
        if (!_logSourceInitialized || _disposed)
            return;

        _remoteLogFault = null;
        if (Console.SelectedLogSource is not { } option)
            return;

        if (!option.IsRemote)
        {
            _localLogSourceOption?.UpdateFromSource();
            Console.NotifyLogSourceStateChanged();
            Console.SetRemoteLogStatus(string.Empty);
        }

        _workspace.Log.Write(new EditorLogEntry(
            DateTimeOffset.Now,
            EditorLogLevel.Info,
            NovaStrings.Format("console.source.switched", option.DisplayName),
            Category: "Console",
            Source: "Source"));
    }

    private async void OnRemoteLogSourceConnectRequested(string endpoint)
    {
        try
        {
            await ConnectRemoteLogSourceAsync(endpoint);
        }
        catch (Exception ex)
        {
            if (!_disposed)
                Console.SetRemoteLogStatus(NovaStrings.Format("console.source.failed", ex.Message));
        }
    }

    private async Task ConnectRemoteLogSourceAsync(string endpoint)
    {
        if (_disposed)
            return;

        if (!PlayerLogEndpoint.TryParse(endpoint, out var parsed, out var parseError))
        {
            Console.SetRemoteLogStatus(NovaStrings.Format(
                "console.source.invalid-endpoint",
                parseError ?? endpoint));
            return;
        }

        var existing = _remoteLogSources.Values.FirstOrDefault(
            source => source.Endpoint == parsed);
        if (existing is not null
            && FindLogSourceOption(existing.Id) is { } existingOption)
        {
            if (existing.State == EngineLogSourceState.Connected)
            {
                Console.SelectedLogSource = existingOption;
                return;
            }

            // A faulted/disconnected session cannot be selected back into a
            // live tail; replace it instead of silently leaving a dead option.
            existing.StateChanged -= OnRemoteLogSourceStateChanged;
            _remoteLogSources.Remove(existing.Id);
            Console.RemoveLogSource(existingOption);
            existing.Dispose();
        }

        Console.SetRemoteLogStatus(NovaStrings.Get("console.source.connecting"));
        var source = new RemoteEngineLogSource(parsed);
        source.StateChanged += OnRemoteLogSourceStateChanged;
        var connected = await source.ConnectAsync();
        if (_disposed)
        {
            source.StateChanged -= OnRemoteLogSourceStateChanged;
            source.Dispose();
            return;
        }
        if (!connected)
        {
            source.StateChanged -= OnRemoteLogSourceStateChanged;
            var error = source.LastError ?? NovaStrings.Get("console.source.unknown-error");
            Console.SetRemoteLogStatus(NovaStrings.Format("console.source.failed", error));
            source.Dispose();
            return;
        }

        _remoteLogSources[source.Id] = source;
        var option = new LogSourceOption(source, source.DisplayName);
        option.UpdateFromSource();
        Console.AddLogSource(option);
        Console.SelectedLogSource = option;
        Console.SetRemoteLogStatus(string.Empty);
    }

    private void OnRemoteLogSourceStateChanged(object? sender, EventArgs e)
    {
        if (sender is not RemoteEngineLogSource source || _disposed)
            return;

        Dispatcher.UIThread.Post(() =>
        {
            if (_disposed)
                return;

            var option = FindLogSourceOption(source.Id);
            if (option is null)
                return;

            var stateBefore = option.StateText;
            var nameBefore = option.DisplayName;
            option.UpdateFromSource();
            if (!string.Equals(stateBefore, option.StateText, StringComparison.Ordinal)
                || !string.Equals(nameBefore, option.DisplayName, StringComparison.Ordinal))
            {
                Console.NotifyLogSourceStateChanged();
            }

            if (!ReferenceEquals(Console.SelectedLogSource, option))
                return;

            if (source.State == EngineLogSourceState.Faulted)
            {
                var error = source.LastError
                    ?? NovaStrings.Get("console.source.unknown-error");
                if (string.Equals(_remoteLogFault, error, StringComparison.Ordinal))
                    return;

                _remoteLogFault = error;
                var message = NovaStrings.Format("console.source.faulted", error);
                Console.SetRemoteLogStatus(message);
                _workspace.Log.Write(new EditorLogEntry(
                    DateTimeOffset.Now,
                    EditorLogLevel.Warning,
                    message,
                    Category: "Console",
                    Source: "Player"));
            }
            else if (source.State == EngineLogSourceState.Connected)
            {
                if (_remoteLogFault is not null)
                    _remoteLogFault = null;
                Console.SetRemoteLogStatus(string.Empty);
            }
        });
    }

    private void OnRemoteLogSourceDisconnectRequested()
    {
        if (_disposed
            || Console.SelectedLogSource is not { Source: RemoteEngineLogSource source } option)
        {
            return;
        }

        source.StateChanged -= OnRemoteLogSourceStateChanged;
        _remoteLogSources.Remove(source.Id);
        Console.RemoveLogSource(option);
        source.Dispose();
        Console.SetRemoteLogStatus(string.Empty);
        _remoteLogFault = null;
    }

    private LogSourceOption? FindLogSourceOption(string id)
        => Console.LogSources.FirstOrDefault(
            option => string.Equals(option.Id, id, StringComparison.Ordinal));

    private void OnOpenSourceRequested(string source)
    {
        if (SourceNavigator.TryOpen(source, out var error))
            return;
        if (!string.IsNullOrWhiteSpace(error))
            _workspace.Log.Warning($"console source: {error}");
    }

    private void OnLayoutHistoryStateChanged(object? sender, EventArgs e)
        => RunOnUI(() =>
        {
            RaiseCommandStates();
            Raise(nameof(HasUnsavedLayout));
        });

    private void RaiseSceneLabel()
    {
        Raise(nameof(SceneLabel));
    }

    private void OnThemeChanged(object? sender, Nova.UI.Theme.ThemeChangedEventArgs e)
        => RunOnUI(() => ActiveTheme = e.Current.DisplayName);

    private void OnLayoutSaveCompleted(object? sender, LayoutSaveCompletedEventArgs e)
        => RunOnUI(() =>
        {
            if (e.Shutdown)
                return;

            if (e.Result.Status == LayoutSaveStatus.Failed)
            {
                StatusText = NovaStrings.Format("layout.save.failed", e.Result.Error);
                return;
            }

            if (e.Result.Status == LayoutSaveStatus.Skipped)
            {
                if (e.UserInitiated)
                    StatusText = NovaStrings.Format("layout.not-saved", e.Result.Error);
                return;
            }

            if (e.UserInitiated)
                StatusText = NovaStrings.Get("status.layout.saved");
        });

    private void OnLayoutHistoryExecuted(object? sender, DockLayoutHistoryEventArgs e)
        => RunOnUI(() =>
        {
            // O-6 in ADR-010: a layout replay restores the arrangement, never what a
            // panel had inside it, so the limitation is stated at the moment it applies.
            StatusText = e.Result.Success
                ? e.Undone
                    ? NovaStrings.Get("status.layout.undo")
                    : NovaStrings.Get("status.layout.redo")
                : e.Undone
                    ? NovaStrings.Format("layout.undo.failed", e.Result.Diagnostic)
                    : NovaStrings.Format("layout.redo.failed", e.Result.Diagnostic);
        });

    private void ClearCommandError()
    {
        if (string.Equals(_workspace.LastErrorCode, "editor.command", StringComparison.Ordinal))
            _workspace.ClearError();
    }

    private void ClearSceneSaveError()
    {
        if (_workspace.LastErrorCode is "editor.command" or "scene.save" or "scene.projection")
            _workspace.ClearError();
    }

    private void ClearLifecycleError()
    {
        if (string.Equals(_workspace.LastErrorCode, "scene.lifecycle", StringComparison.Ordinal))
            _workspace.ClearError();
    }

    private void SyncDocumentSubscription()
    {
        _topologyRefreshGeneration++;
        if (_document is not null)
        {
            _document.Changed -= OnDocumentChanged;
            _document.TopologyChanged -= OnTopologyChanged;
            _document = null;
        }

        if (_disposed || !_workspace.IsOpen)
            return;

        _document = _workspace.Document;
        _document.Changed += OnDocumentChanged;
        _document.TopologyChanged += OnTopologyChanged;
    }

    private void RunOnUI(Action action)
    {
        if (_disposed)
            return;

        var generation = _uiDispatchGeneration;

        void Invoke()
        {
            if (_disposed || generation != _uiDispatchGeneration)
                return;
            action();
        }

        if (Dispatcher.UIThread.CheckAccess())
            Invoke();
        else
            Dispatcher.UIThread.Post(Invoke);
    }

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        _engineLogTimer?.Stop();
        _engineLogTimer = null;
        _uiDispatchGeneration++;
        SyncDocumentSubscription();
        Scene.TransportChanged -= OnTransportChanged;
        Scene.PropertyChanged -= OnScenePropertyChanged;
        _workspace.SceneSaveStateChanged -= OnSceneSaveStateChanged;
        _workspace.SceneSaveCompleted -= OnSceneSaveCompleted;
        _workspace.Selection.Changed -= OnSelectionChanged;
        _workspace.StructureChanged -= OnStructureChanged;
        _workspace.SessionChanged -= OnSessionChanged;
        _workspace.History.Changed -= OnHistoryChanged;
        _workspace.History.Executed -= OnHistoryExecuted;
        _workspace.History.Undone -= OnHistoryUndone;
        _workspace.History.Redone -= OnHistoryRedone;
        _workspace.Log.EntryAdded -= OnLogEntryAdded;
        Console.PropertyChanged -= OnConsoleStateChanged;
        Console.OpenSourceRequested -= OnOpenSourceRequested;
        Console.LogSourceSelectionChanged -= OnLogSourceSelectionChanged;
        Console.RemoteLogSourceConnectRequested -= OnRemoteLogSourceConnectRequested;
        Console.RemoteLogSourceDisconnectRequested -= OnRemoteLogSourceDisconnectRequested;
        foreach (var source in _remoteLogSources.Values.ToArray())
        {
            source.StateChanged -= OnRemoteLogSourceStateChanged;
            source.Dispose();
        }
        _remoteLogSources.Clear();
        // Any entries queued by the last batch are dropped with the shell; the
        // list itself is being torn down, so a late flush must not run.
        lock (_logBatchGate)
        {
            _pendingLogEntries.Clear();
            _logBatchActive = true;
        }
        _workspace.LayoutChanged -= OnLayoutChanged;
        _workspace.Theme.Changed -= OnThemeChanged;
        _workspace.LayoutSaveCompleted -= OnLayoutSaveCompleted;
        _workspace.LayoutHistoryStateChanged -= OnLayoutHistoryStateChanged;
        _workspace.LayoutHistoryExecuted -= OnLayoutHistoryExecuted;
        _workspace.ErrorOccurred -= OnErrorOccurred;
        Assets.MoveHandler = null;
        Assets.MoveGuard = null;
        Assets.AssignHandler = null;
        Assets.CanAssignHandler = null;
        Assets.RenameHandler = null;
        Assets.DeleteHandler = null;
        Assets.CreateFolderHandler = null;
        Assets.PropertyChanged -= OnAssetBrowserStateChanged;
        Scene.Dispose();
        Hierarchy.Dispose();
    }

    private void RaiseCommandStates()
    {
        UndoCommand.RaiseCanExecuteChanged();
        RedoCommand.RaiseCanExecuteChanged();
        UndoLayoutCommand.RaiseCanExecuteChanged();
        RedoLayoutCommand.RaiseCanExecuteChanged();
        Raise(nameof(CanUndoLayout));
        Raise(nameof(CanRedoLayout));
        Raise(nameof(CanUndo));
        Raise(nameof(CanRedo));
        Raise(nameof(CanAddNode));
        Raise(nameof(CanDeleteNode));
        Raise(nameof(CanDuplicateNode));
        Raise(nameof(CanCopyNode));
        Raise(nameof(CanPasteNode));
        Raise(nameof(CanSaveSceneRouter));
        Raise(nameof(CanSaveLayoutRouter));
        Raise(nameof(CanResetLayout));
        Raise(nameof(CanToggleTheme));
        Raise(nameof(CanToggleHierarchy));
        Raise(nameof(CanToggleInspector));
        Raise(nameof(CanToggleConsole));
        Raise(nameof(CanShowDiagnostics));
        Raise(nameof(CanViewportFrameSelected));
        Raise(nameof(CanViewportFrameAll));
        Raise(nameof(CanViewportLookDownX));
        Raise(nameof(CanViewportLookDownY));
        Raise(nameof(CanViewportLookDownZ));
        Raise(nameof(CanViewportQuadView));
        Raise(nameof(CanViewportCycleShading));
        Raise(nameof(CanViewportToggleProjection));
        Raise(nameof(CanViewportCycleSpace));
        Raise(nameof(CanViewportToggleMeasure));
        Raise(nameof(CanViewportIsolateSelection));
        Raise(nameof(CanViewportSelectSimilar));
        Raise(nameof(CanViewportSelectAll));
        Raise(nameof(CanViewportInvertSelection));
        Raise(nameof(CanViewportSelectNone));
        Raise(nameof(CanViewportToggleCameraView));
        CommandPalette.RefreshPreservingSelection();
        AddNodeCommand.RaiseCanExecuteChanged();
        DeleteNodeCommand.RaiseCanExecuteChanged();
        DuplicateNodeCommand.RaiseCanExecuteChanged();
        CopyNodeCommand.RaiseCanExecuteChanged();
        PasteNodeCommand.RaiseCanExecuteChanged();
        SaveSceneCommand.RaiseCanExecuteChanged();
        SaveLayoutCommand.RaiseCanExecuteChanged();
        AddComponentCommand.RaiseCanExecuteChanged();
        PlayCommand.RaiseCanExecuteChanged();
        PauseCommand.RaiseCanExecuteChanged();
        StepCommand.RaiseCanExecuteChanged();
        StopCommand.RaiseCanExecuteChanged();
        CloseProjectCommand.RaiseCanExecuteChanged();
        ToggleGameViewCommand.RaiseCanExecuteChanged();
        ToggleGameDebugMenuCommand.RaiseCanExecuteChanged();
        ViewportFrameSelectedCommand.RaiseCanExecuteChanged();
        ViewportFrameAllCommand.RaiseCanExecuteChanged();
        ViewportLookDownXCommand.RaiseCanExecuteChanged();
        ViewportLookDownYCommand.RaiseCanExecuteChanged();
        ViewportLookDownZCommand.RaiseCanExecuteChanged();
        ViewportToggleQuadViewCommand.RaiseCanExecuteChanged();
        ViewportCycleShadingCommand.RaiseCanExecuteChanged();
        ViewportToggleProjectionCommand.RaiseCanExecuteChanged();
        ViewportCycleSpaceCommand.RaiseCanExecuteChanged();
        ViewportToggleMeasureCommand.RaiseCanExecuteChanged();
        ViewportIsolateSelectionCommand.RaiseCanExecuteChanged();
        ViewportSelectSimilarCommand.RaiseCanExecuteChanged();
        ViewportSelectAllCommand.RaiseCanExecuteChanged();
        ViewportInvertSelectionCommand.RaiseCanExecuteChanged();
        ViewportSelectNoneCommand.RaiseCanExecuteChanged();
        ViewportToggleCameraViewCommand.RaiseCanExecuteChanged();
        Raise(nameof(CanShowGameView));
        Raise(nameof(ShowGameView));
    }
}
