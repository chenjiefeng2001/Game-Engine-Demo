using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Hierarchy;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Services.Layout;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.Editor.Services.Projects;
using Nova.Editor.Services.Selection;
using Nova.Editor.Services.Viewport;
using Nova.UI;
using Nova.UI.Core.Commands;
using Nova.UI.Core.Capabilities;
using Nova.UI.Core.Docking;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;
using Nova.UI.Core.State;
using Nova.UI.Core.Viewport;
using Nova.UI.Theme;

namespace Nova.Editor.Services;

public sealed class LayoutChangedEventArgs : EventArgs
{
    public LayoutChangedEventArgs(WorkspaceLayout layout) => Layout = layout;
    public WorkspaceLayout Layout { get; }
}

public sealed class LayoutSaveCompletedEventArgs(
    LayoutSaveResult result,
    bool userInitiated,
    bool shutdown) : EventArgs
{
    public LayoutSaveResult Result { get; } = result;

    public bool UserInitiated { get; } = userInitiated;

    public bool Shutdown { get; } = shutdown;
}

public enum LifecycleOutcome
{
    Success,
    Cancelled,
    Failed,
}

public sealed record LifecycleResult(LifecycleOutcome Outcome, string? Message = null)
{
    public bool Success => Outcome == LifecycleOutcome.Success;

    public static LifecycleResult Ok(string? message = null)
        => new(LifecycleOutcome.Success, message);

    public static LifecycleResult Cancelled(string? message = null)
        => new(LifecycleOutcome.Cancelled, message);

    public static LifecycleResult Failed(string message)
        => new(LifecycleOutcome.Failed, message);
}

public sealed class SessionChangedEventArgs : EventArgs
{
    public SessionChangedEventArgs(
        bool isOpen,
        Guid previousSessionId,
        Guid sessionId,
        Guid previousProjectId,
        Guid projectId,
        UiId previousSceneId,
        UiId sceneId)
    {
        IsOpen = isOpen;
        PreviousSessionId = previousSessionId;
        SessionId = sessionId;
        PreviousProjectId = previousProjectId;
        ProjectId = projectId;
        PreviousSceneId = previousSceneId;
        SceneId = sceneId;
    }

    public bool IsOpen { get; }
    public Guid PreviousSessionId { get; }
    public Guid SessionId { get; }
    public Guid PreviousProjectId { get; }
    public Guid ProjectId { get; }
    public UiId PreviousSceneId { get; }
    public UiId SceneId { get; }
}

/// <summary>
/// Composition root for one editor workspace. Owns the active project/scene
/// session, selection, command history/router, layout persistence, theme, and
/// UI projection. Nothing here is static, and nothing depends on Avalonia.
///
/// Lifecycle rule: a new scene document is created successfully *before* the
/// current session is invalidated. A failed load therefore leaves the previous
/// model, history, selection and draft context untouched.
/// </summary>
public sealed class EditorWorkspace
{
    private readonly SemaphoreSlim _saveGate = new(1, 1);
    private readonly LayoutSaveScheduler _saveScheduler;

    private WorkspaceLayout _layout;
    private int _newNodeCounter = 1;
    private bool _applyingLayout;
    private IDockPersistenceSource? _dockPersistence;
    private string? _lastSavedContent;
    private long _lastDockRevision;
    private long _layoutVersion;
    private bool _dockDirty;
    private bool _autoSaveEnabled;
    private bool _shuttingDown;
    private bool _persistenceSuppressed;
    private string? _persistenceSuppressionReason;
    private HashSet<PanelInstanceId> _acceptedUnresolvedPanels = new();
    private readonly HierarchyStatePublisher _hierarchyPublisher;
    private ManagedSceneStore? _sceneStore;
    private long? _lastSavedSceneRevision;
    private bool _hasUnsavedScene;
    private bool _isSavingScene;
    private ViewportCameraSnapshot? _restoredCamera;
    private float? _restoredFlySpeed;

    private EditorWorkspace(
        EditorProject project,
        UiId sceneId,
        SceneDocument document,
        SelectionService selection,
        CommandHistory history,
        CommandRouter router,
        EditorLogService log,
        InMemoryUiStateStore uiState,
        ThemeManager theme,
        LayoutPersistenceService layoutStore,
        PlaceholderViewportHost viewport,
        PrefabCatalog prefabs,
        WorkspaceLayout initialLayout,
        Func<TimeSpan, CancellationToken, Task>? autoSaveDelay = null)
    {
        Project = project;
        SceneId = sceneId;
        Document = document;
        SessionId = document.ContextId;
        IsOpen = true;
        Selection = selection;
        History = history;
        Router = router;
        Log = log;
        UiState = uiState;
        Theme = theme;
        LayoutStore = layoutStore;
        Viewport = viewport;
        Prefabs = prefabs;
        Prefabs.Rebuild();
        _layout = LayoutValidator.Normalize(initialLayout);
        _saveScheduler = new LayoutSaveScheduler(autoSaveDelay);
        _saveScheduler.Elapsed += OnAutoSaveElapsed;
        _hierarchyPublisher = new HierarchyStatePublisher(uiState);
        Capabilities = new EditorCapabilityRegistry(() => ViewportFrameSource?.Capabilities);

        Selection.Changed += (_, _) => PublishSelection();
        Document.Changed += OnDocumentChanged;
        History.Executed += OnHistoryExecuted;
        History.Undone += OnHistoryUndone;
        History.Redone += OnHistoryRedone;
        Theme.Changed += OnThemeChanged;
        Log.EntryAdded += (_, entry) => UiState.Set(EditorUiIds.ConsoleLast, "text", entry.Message);

        RegisterCommands();
        PublishSelection();
    }

    public SceneDocument Document { get; private set; }
    public EditorProject Project { get; private set; }
    public Guid ProjectId => Project.ProjectId;
    public UiId SceneId { get; private set; }
    public Guid SessionId { get; private set; }
    public bool IsOpen { get; private set; }

    public SelectionService Selection { get; }
    public CommandHistory History { get; }
    public CommandRouter Router { get; }
    public EditorLogService Log { get; }
    public InMemoryUiStateStore UiState { get; }
    public HierarchyStatePublisher HierarchyPublisher => _hierarchyPublisher;
    public ThemeManager Theme { get; }
    public LayoutPersistenceService LayoutStore { get; }

    /// <summary>
    /// EC-00 single source of truth for feature availability. Viewport facts are
    /// read live from the attached frame source, so attaching the engine after
    /// startup cannot leave the registry stale.
    /// </summary>
    public EditorCapabilityRegistry Capabilities { get; }
    public PlaceholderViewportHost Viewport { get; }

    /// <summary>
    /// EC-03 managed prefab store. The app attaches the real project root after
    /// startup; headless tests use a temporary/in-memory catalog.
    /// </summary>
    public PrefabCatalog Prefabs { get; private set; }

    private IViewportFrameSource? _viewportFrameSource;
    private SceneProjectionBridge? _projectionBridge;

    /// <summary>
    /// Live engine frame source, attached by the app when EditorBridge is
    /// available. Null keeps the offline placeholder path (tests/CI).
    /// </summary>
    public IViewportFrameSource? ViewportFrameSource
    {
        get => _viewportFrameSource;
        set
        {
            if (ReferenceEquals(_viewportFrameSource, value)) return;
            if (IsRuntimeActive || IsSavingScene)
                throw new InvalidOperationException("viewport source cannot be replaced while runtime or save is active");
            _projectionBridge?.Dispose();
            _projectionBridge = null;
            _viewportFrameSource = value;
            if (value is not null)
            {
                _projectionBridge = new SceneProjectionBridge(
                    Document, value, Selection, Log);
                _projectionBridge.PollCompleted += (_, _) => RaiseSceneProjectionChanged();
                RaiseSceneProjectionChanged();
                RestorePendingViewportState();
            }
            RaiseSceneSaveStateChanged();
        }
    }

    /// <summary>Native edit-scene projection for the current managed document.</summary>
    public SceneProjectionBridge? SceneProjection => _projectionBridge;

    public bool SupportsSceneSelectionMapping => _projectionBridge is not null;

    public ManagedSceneStore? SceneStore
    {
        get => _sceneStore;
        private set => _sceneStore = value;
    }

    public bool HasUnsavedScene
    {
        get => _hasUnsavedScene;
        private set
        {
            if (_hasUnsavedScene == value) return;
            _hasUnsavedScene = value;
            RaiseSceneSaveStateChanged();
        }
    }

    public bool IsSavingScene
    {
        get => _isSavingScene;
        private set
        {
            if (_isSavingScene == value) return;
            _isSavingScene = value;
            RaiseSceneSaveStateChanged();
        }
    }

    public bool CanSaveScene => IsOpen && CanEditScene && !IsSavingScene &&
        SceneStore is not null && SceneId == new UiId("scene.main") &&
        ViewportFrameSource?.Capabilities.SupportsSceneSave == true &&
        _projectionBridge is not null;

    public event EventHandler? SceneSaveStateChanged;
    public event EventHandler<SceneSaveResult>? SceneSaveCompleted;

    public event EventHandler? SceneProjectionChanged;

    /// <summary>Transport state mirrored from the attached frame source.</summary>
    public TransportState RuntimeState
        => ViewportFrameSource?.TransportState ?? TransportState.Stopped;

    /// <summary>
    /// EC-04 isolation: while the runtime is active the managed document is the
    /// edit world and must not take authoring mutations. Stop restores editing.
    /// </summary>
    public bool IsRuntimeActive => RuntimeState is not TransportState.Stopped;

    public bool CanEditScene => !IsRuntimeActive && !IsSavingScene;

    public string RuntimeEditReason => IsSavingScene
        ? "Scene save is in progress"
        : NovaStrings.Get("transport.edit-lock");
    public WorkspaceLayout Layout => _layout;

    public bool IsPersistenceSuppressed => _persistenceSuppressed;

    public string? PersistenceSuppressionReason => _persistenceSuppressionReason;

    public bool HasUnsavedDockLayout => _dockDirty;

    /// <summary>
    /// Set by the view so visibility toggles capture the user's current measured
    /// splitter sizes before a panel disappears.
    /// </summary>
    public Func<WorkspaceLayout?>? LayoutMeasurer { get; set; }

    /// <summary>
    /// Optional dock health source for DevTools. The shell installs it after the
    /// dock is created; headless workspaces leave it null and still report
    /// document-level diagnostics.
    /// </summary>
    public IEditorDockHealth? DiagnosticsSource { get; set; }

    /// <summary>
    /// Builds the current health snapshot. A pull call: it reads and never
    /// mutates, so DevTools cannot perturb the state it is describing.
    /// </summary>
    public EditorDiagnosticsReport CaptureDiagnostics()
        => EditorDiagnostics.Capture(this, DiagnosticsSource);

    /// <summary>Raised when the node tree changes shape (add/delete/undo of those).</summary>
    public event EventHandler? StructureChanged;

    /// <summary>Raised after a project/scene/session transition, including close.</summary>
    public event EventHandler<SessionChangedEventArgs>? SessionChanged;

    /// <summary>Raised when panel visibility/size/theme layout values change.</summary>
    public event EventHandler<LayoutChangedEventArgs>? LayoutChanged;

    /// <summary>Raised after an explicit, automatic or shutdown save attempt.</summary>
    public event EventHandler<LayoutSaveCompletedEventArgs>? LayoutSaveCompleted;

    /// <summary>Raised when a layout undo/redo becomes possible or impossible.</summary>
    public event EventHandler? LayoutHistoryStateChanged;

    /// <summary>Raised once per Undo/Redo Layout command, with its outcome.</summary>
    public event EventHandler<DockLayoutHistoryEventArgs>? LayoutHistoryExecuted;

    public static EditorWorkspace CreateSample(
        string? layoutPath = null,
        Func<TimeSpan, CancellationToken, Task>? autoSaveDelay = null,
        string? prefabRoot = null)
    {
        var project = SampleProjectFactory.Create();
        var scene = project.Scenes[0];
        var sessionId = Guid.NewGuid();
        var document = scene.CreateDocument(sessionId);

        var workspace = new EditorWorkspace(
            project,
            scene.Id,
            document,
            new SelectionService(),
            new CommandHistory(contextId: document.ContextId),
            new CommandRouter(),
            new EditorLogService(),
            new InMemoryUiStateStore(),
            new ThemeManager(NovaThemeCatalog.BuiltIn),
            new LayoutPersistenceService(layoutPath),
            new PlaceholderViewportHost(new UiId("viewport.main")),
            new PrefabCatalog(prefabRoot),
            WorkspaceLayout.Default,
            autoSaveDelay);

        workspace._hierarchyPublisher.PublishAll(document);
        workspace.Selection.Select(document.Root.Children.FirstOrDefault()?.Id ?? document.Root.Id);
        workspace.Log.Info("Nova UI v0.2 offline workspace ready");
        workspace.UiState.Set(
            EditorUiIds.ViewportStatus,
            "text",
            Nova.UI.Core.Localization.NovaStrings.Get("viewport.offline.status"));
        return workspace;
    }

    public static EditorWorkspace CreateFromDocument(
        SceneDocument document,
        string projectName = "Nova Project",
        string? layoutPath = null,
        Func<TimeSpan, CancellationToken, Task>? autoSaveDelay = null,
        string? prefabRoot = null)
    {
        ArgumentNullException.ThrowIfNull(document);
        var project = new EditorProject(
            projectName,
            [
                new SceneDescriptor(
                    new UiId("scene.main"),
                    "Main Scene",
                    _ => document),
            ],
            WorkspaceLayout.Default);
        var workspace = new EditorWorkspace(
            project,
            project.Scenes[0].Id,
            document,
            new SelectionService(),
            new CommandHistory(contextId: document.ContextId),
            new CommandRouter(),
            new EditorLogService(),
            new InMemoryUiStateStore(),
            new ThemeManager(NovaThemeCatalog.BuiltIn),
            new LayoutPersistenceService(layoutPath),
            new PlaceholderViewportHost(new UiId("viewport.main")),
            new PrefabCatalog(prefabRoot),
            WorkspaceLayout.Default,
            autoSaveDelay);
        workspace._hierarchyPublisher.PublishAll(document);
        workspace.Selection.Select(document.Root.Children.FirstOrDefault()?.Id ?? document.Root.Id);
        workspace.Log.Info("Nova project document loaded");
        return workspace;
    }

    public LifecycleResult OpenProject(EditorProject project, UiId? sceneId = null)
    {
        ArgumentNullException.ThrowIfNull(project);
        if (!CanEditScene)
            return LifecycleResult.Failed(RuntimeEditReason);
        var scene = sceneId is { } requested
            ? project.FindScene(requested)
            : project.Scenes[0];

        if (scene is null)
            return LifecycleResult.Failed($"scene '{sceneId}' is not part of project '{project.Name}'");

        return Transition(project, scene, project.DefaultLayout ?? WorkspaceLayout.Default);
    }

    public LifecycleResult OpenScene(UiId sceneId)
    {
        if (!CanEditScene)
            return LifecycleResult.Failed(RuntimeEditReason);
        var scene = Project.FindScene(sceneId);
        if (scene is null)
            return LifecycleResult.Failed($"scene '{sceneId}' is not part of project '{Project.Name}'");

        // Scene switch keeps the current workspace layout, but creates a new
        // session/context so old commands cannot touch the new scene.
        return Transition(Project, scene, layoutToApply: null);
    }

    /// <summary>
    /// Closes the active project. The confirmation callback runs before any
    /// destructive change, so a cancelled close preserves history/selection.
    /// </summary>
    public LifecycleResult CloseProject(Func<bool>? confirm = null, bool saveLayout = true)
    {
        if (!IsOpen)
            return LifecycleResult.Ok("project is already closed");
        if (!CanEditScene)
            return LifecycleResult.Failed(RuntimeEditReason);

        if (confirm is not null && !confirm())
            return LifecycleResult.Cancelled("close cancelled by user");

        var previousSession = SessionId;
        var previousProject = ProjectId;
        var previousScene = SceneId;

        IsOpen = false;
        Document.Changed -= OnDocumentChanged;
        SessionId = Guid.NewGuid();
        History.Reset(SessionId);
        Selection.Clear();
        UiState.Clear();

        if (saveLayout)
            _ = SaveLayoutAndReportAsync();

        RaiseSessionChanged(new SessionChangedEventArgs(
            isOpen: false,
            previousSession,
            SessionId,
            previousProject,
            ProjectId,
            previousScene,
            SceneId));

        Log.Info($"Project closed: {Project.Name}");
        return LifecycleResult.Ok();
    }

    /// <summary>Loads layout off the UI critical path. Falls back to defaults on any failure.</summary>
    public async Task<LayoutLoadResult> InitializeLayoutAsync(CancellationToken cancellationToken = default)
    {
        // Resume on the caller's context: layout/theme events are observed by UI
        // subscribers. File I/O itself remains asynchronous inside the store.
        var result = await LayoutStore.LoadAsync(cancellationToken);
        ApplyLayout(result.Layout);

        _persistenceSuppressed = result.PersistenceSuppressed;
        _persistenceSuppressionReason = result.PersistenceSuppressed
            ? DescribeSuppression(result)
            : null;
        _dockDirty = false;

        // A fallback layout was not read from a matching file, and a suppressed
        // load (unresolved panels or unreadable file) must not be treated as
        // already saved: either case would make the dedupe path skip the first
        // explicit save.
        _lastSavedContent = result.UsedFallback || result.PersistenceSuppressed
            ? null
            : TrySerializeLayout(result.Layout);

        if (result.UsedFallback)
            Log.Warning($"Layout fallback: {result.Reason}");
        else
            Log.Info($"Layout restored from {LayoutStore.FilePath}");

        if (result.PersistenceSuppressed)
            Log.Warning($"Layout autosave paused: {_persistenceSuppressionReason}");

        return result;
    }

    public Task<LayoutSaveResult> SaveLayoutAsync(CancellationToken cancellationToken = default)
        => SaveLifecycleAsync(userInitiated: true, cancellationToken);

    /// <summary>
    /// Explicit save used by the shell. The measured layout is applied first so
    /// window geometry is part of the snapshot; the health gate still applies.
    /// </summary>
    public async Task<LayoutSaveResult> SaveCurrentLayoutAsync(
        WorkspaceLayout? measured = null,
        bool userInitiated = true,
        CancellationToken cancellationToken = default)
    {
        if (measured is not null && !_shuttingDown)
            ApplyLayout(measured);

        return await SaveLifecycleAsync(userInitiated, cancellationToken);
    }

    /// <summary>
    /// Connects the live dock coordinator. Auto-save is deliberately not
    /// scheduled here: load-stage merges are dirty but must not be written
    /// immediately on startup.
    /// </summary>
    public void AttachDockPersistence(IDockPersistenceSource source, bool dirty = false)
    {
        ArgumentNullException.ThrowIfNull(source);
        DetachDockPersistence();

        _dockPersistence = source;
        _lastDockRevision = source.Revision;
        _dockDirty = dirty;
        source.PersistenceStateChanged += OnDockPersistenceStateChanged;
        RaiseLayoutHistoryStateChanged();
    }

    public void DetachDockPersistence()
    {
        if (_dockPersistence is { } source)
            source.PersistenceStateChanged -= OnDockPersistenceStateChanged;

        _dockPersistence = null;
        _autoSaveEnabled = false;
        _saveScheduler.Cancel();
        RaiseLayoutHistoryStateChanged();
    }

    public void EnableAutoSave() => _autoSaveEnabled = true;

    /// <summary>
    /// Blocks ordinary automatic writes until an explicit save/reset succeeds.
    /// Used when the dock candidate cannot be restored at all, so a fallback
    /// default must not silently replace a structurally valid file.
    /// </summary>
    public void SuppressPersistence(string reason)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(reason);
        _persistenceSuppressed = true;
        _persistenceSuppressionReason = reason;
        _saveScheduler.Cancel();
    }

    /// <summary>
    /// Cancels pending timers/interactions, stops normal scheduling and returns
    /// the immutable snapshot to write after BeginShutdown. Null means the
    /// current state must not replace the previous valid file.
    /// </summary>
    public WorkspaceLayout? CaptureShutdownSnapshot(out string? reason)
    {
        if (_shuttingDown)
        {
            reason = "the layout shutdown snapshot was already captured";
            return null;
        }

        _shuttingDown = true;
        _saveScheduler.Cancel();
        _dockPersistence?.CancelPendingInteraction();

        if (LayoutMeasurer?.Invoke() is { } measured)
        {
            _layout = LayoutValidator.Normalize(
                measured with { ThemeId = Theme.Current.Id });
        }

        if (_persistenceSuppressed)
        {
            reason = $"layout autosave is paused: {_persistenceSuppressionReason}";
            return null;
        }

        if (_dockPersistence is { } source)
        {
            var capture = source.Capture();
            _lastDockRevision = capture.Revision;
            if (!capture.CanPersist)
            {
                reason = capture.Reason ?? "the dock workspace is not persistable";
                return null;
            }

            reason = null;
            return LayoutValidator.Normalize(
                _layout with
                {
                    Dock = capture.Snapshot,
                    ThemeId = Theme.Current.Id,
                });
        }

        reason = null;
        return LayoutValidator.Normalize(_layout);
    }

    /// <summary>
    /// Writes a previously captured shutdown snapshot. Hosts are already shut
    /// down; this does not re-check health, re-dock floats, or retry.
    /// </summary>
    public async Task<LayoutSaveResult> SaveShutdownSnapshotAsync(
        WorkspaceLayout snapshot,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(snapshot);
        await _saveGate.WaitAsync(cancellationToken);
        try
        {
            var result = await LayoutStore.SaveAsync(snapshot, cancellationToken);
            if (result.Success)
            {
                _lastSavedContent = null;
                _dockDirty = false;
                _persistenceSuppressed = false;
                _persistenceSuppressionReason = null;
            }
            else
            {
                Log.Warning($"Final layout save failed: {result.Error}");
            }

            RaiseLayoutSaveCompleted(result, userInitiated: false, shutdown: true);
            return result;
        }
        finally
        {
            _saveGate.Release();
        }
    }

    private async Task<LayoutSaveResult> SaveLifecycleAsync(
        bool userInitiated,
        CancellationToken cancellationToken)
    {
        if (_shuttingDown)
            return LayoutSaveResult.Skip("the shutdown snapshot is already captured");

        if (userInitiated)
            _saveScheduler.Cancel();

        // Capture the visible geometry before waiting behind another write so the
        // snapshot is the one the user is looking at, not a later animation frame.
        if (LayoutMeasurer?.Invoke() is { } measured)
            _layout = LayoutValidator.Normalize(measured with { ThemeId = Theme.Current.Id });

        var source = _dockPersistence;
        var layoutVersion = _layoutVersion;
        var capturedRevision = source?.Revision ?? _lastDockRevision;

        await _saveGate.WaitAsync(cancellationToken);
        try
        {
            if (_shuttingDown)
                return LayoutSaveResult.Skip("the shutdown snapshot is already captured");

            if (_persistenceSuppressed && !userInitiated)
            {
                var suppressed = LayoutSaveResult.Skip(
                    _persistenceSuppressionReason ?? "layout persistence is suppressed");
                RaiseLayoutSaveCompleted(suppressed, userInitiated, shutdown: false);
                return suppressed;
            }

            DockWorkspaceSnapshot? dock = null;
            if (source is not null)
            {
                var capture = source.Capture();
                capturedRevision = capture.Revision;
                if (!capture.CanPersist)
                {
                    var unhealthy = LayoutSaveResult.Skip(
                        capture.Reason ?? "the dock workspace is not persistable");
                    RaiseLayoutSaveCompleted(unhealthy, userInitiated, shutdown: false);
                    return unhealthy;
                }

                dock = capture.Snapshot;
            }

            var candidate = LayoutValidator.Normalize(
                _layout with { ThemeId = Theme.Current.Id, Dock = dock ?? _layout.Dock });

            string json;
            try
            {
                // Canonical bytes are the dedupe key and are produced before any
                // file is created or replaced.
                json = WorkspaceLayoutSerializer.Serialize(candidate);
            }
            catch (Exception ex) when (ex is not OperationCanceledException)
            {
                var failure = LayoutSaveResult.Fail($"layout could not be serialized: {ex.Message}");
                RaiseLayoutSaveCompleted(failure, userInitiated, shutdown: false);
                return failure;
            }

            if (string.Equals(json, _lastSavedContent, StringComparison.Ordinal))
            {
                if (source is null || source.Revision == capturedRevision)
                {
                    _lastDockRevision = capturedRevision;
                    _dockDirty = false;
                }

                var unchanged = LayoutSaveResult.Skip("the layout is unchanged");
                RaiseLayoutSaveCompleted(unchanged, userInitiated, shutdown: false);
                return unchanged;
            }

            LayoutSaveResult result;
            try
            {
                result = await LayoutStore.SaveAsync(candidate, cancellationToken);
            }
            catch (OperationCanceledException)
            {
                throw;
            }
            catch (Exception ex)
            {
                result = LayoutSaveResult.Fail(ex.Message);
            }

            if (result.Success)
            {
                _lastSavedContent = json;
                // The file now holds exactly the unresolved identities this write
                // saw, so their continued presence is no longer a reappearance.
                AcceptUnresolvedPanels();
                if (userInitiated)
                {
                    _persistenceSuppressed = false;
                    _persistenceSuppressionReason = null;
                }

                var revisionUnchanged = source is null || source.Revision == capturedRevision;
                if (revisionUnchanged)
                {
                    _lastDockRevision = capturedRevision;
                    _dockDirty = false;
                }
                else
                {
                    _dockDirty = true;
                }

                if (_layoutVersion != layoutVersion || !revisionUnchanged)
                    ScheduleAutoSave();
            }

            RaiseLayoutSaveCompleted(result, userInitiated, shutdown: false);
            return result;
        }
        finally
        {
            _saveGate.Release();
        }
    }

    private void OnDockPersistenceStateChanged(object? sender, EventArgs e)
    {
        if (_shuttingDown || _dockPersistence is not { } source)
            return;

        if (source.Revision != _lastDockRevision)
            _dockDirty = true;

        PausePersistenceForUnresolvedPanels(source);
        RaiseLayoutHistoryStateChanged();

        if (_dockDirty)
            ScheduleAutoSave();
    }

    /// <summary>
    /// Re-arms the unresolved-panel protection when an identity this build never
    /// wrote back into the live workspace — undoing a layout change can bring a
    /// panel back that an explicit reset had already cleared. An identity an
    /// explicit save already accepted stays accepted, so ordinary interaction
    /// with a placeholder panel cannot pause persistence again.
    /// </summary>
    private void PausePersistenceForUnresolvedPanels(IDockPersistenceSource source)
    {
        if (_persistenceSuppressed
            || source is not IDockUnresolvedPanelSource unresolved)
        {
            return;
        }

        var reappeared = unresolved.UnresolvedPanels
            .Where(panel => !_acceptedUnresolvedPanels.Contains(panel))
            .ToArray();
        if (reappeared.Length == 0)
            return;

        _persistenceSuppressed = true;
        _persistenceSuppressionReason = DescribeUnresolvedPanels(reappeared);
        _saveScheduler.Cancel();
        Log.Warning($"Layout autosave paused: {_persistenceSuppressionReason}");
    }

    /// <summary>
    /// Records that the current write accepted the unresolved identities it just
    /// saw, so their continued presence is no longer treated as a reappearance.
    /// </summary>
    private void AcceptUnresolvedPanels()
        => _acceptedUnresolvedPanels = _dockPersistence is IDockUnresolvedPanelSource source
            ? new HashSet<PanelInstanceId>(source.UnresolvedPanels)
            : new HashSet<PanelInstanceId>();

    private IDockLayoutHistorySource? LayoutHistory
        => _dockPersistence as IDockLayoutHistorySource;

    /// <summary>
    /// Runs one layout replay through the attached dock source and reports the
    /// outcome, so the shell can state a rejection instead of swallowing it.
    /// </summary>
    private void ReplayLayoutHistory(bool undo)
    {
        var result = LayoutHistory is { } history
            ? (undo ? history.UndoLayout() : history.RedoLayout())
            : DockOperationResult.Fail(DockError.InvalidModel, "no dock workspace is attached");

        LayoutHistoryExecuted?.Invoke(this, new DockLayoutHistoryEventArgs(undo, result));
        Log.Info(undo
            ? $"Layout undo: {result.Diagnostic}"
            : $"Layout redo: {result.Diagnostic}");
        RaiseLayoutHistoryStateChanged();
    }

    private void RaiseLayoutHistoryStateChanged()
        => LayoutHistoryStateChanged?.Invoke(this, EventArgs.Empty);

    private async void OnAutoSaveElapsed(object? sender, EventArgs e)
    {
        try
        {
            var result = await SaveLifecycleAsync(userInitiated: false, CancellationToken.None);
            if (result.Status == LayoutSaveStatus.Failed)
                Log.Warning($"Automatic layout save failed: {result.Error}");
        }
        catch (Exception ex)
        {
            Log.Warning($"Automatic layout save failed: {ex.Message}");
        }
    }

    private void ScheduleAutoSave()
    {
        if (!_autoSaveEnabled || _shuttingDown || _persistenceSuppressed)
            return;

        _saveScheduler.Schedule();
    }

    private void RaiseLayoutSaveCompleted(
        LayoutSaveResult result,
        bool userInitiated,
        bool shutdown)
    {
        var handlers = LayoutSaveCompleted;
        if (handlers is null) return;

        var args = new LayoutSaveCompletedEventArgs(result, userInitiated, shutdown);
        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler<LayoutSaveCompletedEventArgs>)handler)(this, args);
            }
            catch
            {
                // Status observers cannot roll back or block a completed write.
            }
        }
    }

    private static string? TrySerializeLayout(WorkspaceLayout layout)
    {
        try
        {
            return WorkspaceLayoutSerializer.Serialize(layout);
        }
        catch
        {
            return null;
        }
    }

    private static string DescribeSuppression(LayoutLoadResult result)
    {
        if (result.FallbackKind == LayoutFallbackKind.ReadFailed)
            return $"the layout file could not be read and was left untouched ({result.Reason})";

        if (result.UnresolvedPanels is { Count: > 0 } unresolved)
            return DescribeUnresolvedPanels(unresolved);

        return result.Reason ?? "layout persistence is suppressed";
    }

    private static string DescribeUnresolvedPanels(
        IReadOnlyList<PanelInstanceId> panels)
        => "the layout contains panels this build cannot resolve ("
           + string.Join(", ", panels.Select(panel => panel.ToString()))
           + "); automatic writes are paused until an explicit Save Layout";

    public void ApplyLayout(WorkspaceLayout layout)
    {
        _layout = LayoutValidator.Normalize(layout);
        _layoutVersion++;
        var requestedTheme = _layout.ThemeId;
        _applyingLayout = true;
        try
        {
            Theme.TrySwitch(requestedTheme);
        }
        finally
        {
            _applyingLayout = false;
        }

        if (!string.Equals(Theme.Current.Id, requestedTheme, StringComparison.Ordinal))
            _layout = _layout with { ThemeId = Theme.Current.Id };

        RaiseLayoutChanged(new LayoutChangedEventArgs(_layout));
    }

    public CommandResult TryEditProperty(UiId nodeId, string key, object? input)
    {
        if (!IsOpen)
            return Fail("edit rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var node = Document.Find(nodeId);
        if (node is null)
        {
            // External deletion: never let the Inspector keep writing to a dead
            // target. Clear selection so the projection also drops the stale row.
            if (Selection.SelectedId == nodeId)
                Selection.Clear();

            return Fail($"edit {key}: node '{nodeId}' no longer exists");
        }

        var definition = SceneNodeSchema.Find(node, key);
        if (definition is null)
            return Fail($"edit {key}: property is not in the {node.Type} schema");

        if (!definition.TryCoerce(input, out var value, out var error))
            return Fail(error ?? "invalid value");

        var command = new EditPropertyCommand(
            Document,
            node,
            key,
            value,
            (id, propertyKey, applied) =>
                UiState.Set(id, $"property.{propertyKey}", applied),
            ex => LogProjectionFailure(ex));

        if (!command.CanExecute())
        {
            PublishProperty(node, key, node.GetProperty(key));
            return CommandResult.Ok("unchanged");
        }

        History.Execute(command);
        Log.Info($"{node.Name}.{key} = {Format(value)}");
        return CommandResult.Ok();
    }

    public CommandResult Execute(UiId commandId) => Router.Execute(commandId);

    /// <summary>
    /// EC-01 attaches a component contract through the undo stack. Validation is
    /// registry-driven, so unavailable or non-addable types fail with a reason
    /// instead of producing a partial entity.
    /// </summary>
    public CommandResult TryAddComponent(UiId nodeId, string componentType)
    {
        if (!IsOpen)
            return Fail("add component rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var node = Document.Find(nodeId);
        if (node is null)
            return Fail($"add component: node '{nodeId}' no longer exists");

        if (ReferenceEquals(node, Document.Root))
            return Fail("add component rejected: the scene root is not an entity");

        var descriptor = ComponentRegistry.Find(componentType);
        if (descriptor is null)
            return Fail($"add component: unknown component type '{componentType}'");
        if (!descriptor.CanAdd)
            return Fail(descriptor.UnavailableReason
                        ?? $"add component: '{descriptor.DisplayName}' is not addable");
        if (!descriptor.IsAvailable)
            return Fail(descriptor.UnavailableReason
                        ?? $"add component: '{descriptor.DisplayName}' backend is unavailable");
        if (node.HasComponent(componentType) && !descriptor.AllowMultiple)
            return Fail($"add component: '{descriptor.DisplayName}' already exists on this entity");

        if (descriptor.Dependencies is { } dependencies)
        {
            var missing = dependencies.Where(dependency => !node.HasComponent(dependency)).ToArray();
            if (missing.Length > 0)
                return Fail($"add component: '{descriptor.DisplayName}' requires "
                            + string.Join(", ", missing));
        }

        var capability = Capabilities.Get(EditorFeatureIds.AddComponent);
        if (!capability.IsSupported)
            return Fail(capability.UnavailableReason ?? "add component backend is unavailable");

        var command = new AddComponentCommand(Document, node, componentType);
        if (!command.CanExecute())
            return CommandResult.Ok("unchanged");

        History.Execute(command);
        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"{node.Name}: added {descriptor.DisplayName}");
        return CommandResult.Ok();
    }

    /// <summary>EC-01 removes a component contract through the undo stack.</summary>
    public CommandResult TryRemoveComponent(UiId nodeId, string componentType)
    {
        if (!IsOpen)
            return Fail("remove component rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var node = Document.Find(nodeId);
        if (node is null)
            return Fail($"remove component: node '{nodeId}' no longer exists");

        var descriptor = ComponentRegistry.Find(componentType);
        if (descriptor is null)
            return Fail($"remove component: unknown component type '{componentType}'");
        if (!descriptor.CanRemove)
            return Fail(descriptor.UnavailableReason
                        ?? $"remove component: '{descriptor.DisplayName}' cannot be removed");
        if (!node.HasComponent(componentType))
            return Fail($"remove component: '{descriptor.DisplayName}' is not attached");

        var capability = Capabilities.Get(EditorFeatureIds.RemoveComponent);
        if (!capability.IsSupported)
            return Fail(capability.UnavailableReason ?? "remove component backend is unavailable");

        var command = new RemoveComponentCommand(Document, node, componentType);
        if (!command.CanExecute())
            return CommandResult.Ok("unchanged");

        History.Execute(command);
        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"{node.Name}: removed {descriptor.DisplayName}");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Attaches the project prefab root (the app knows the repository path;
    /// services stay path-agnostic). Existing instances keep their ids; the
    /// catalog rebinds source files.
    /// </summary>
    public void AttachPrefabRoot(string root)
    {
        Prefabs = new PrefabCatalog(root);
        Prefabs.Rebuild();
        Log.Info($"Prefabs: {Prefabs.Prefabs.Count} source(s) loaded");
    }

    public PrefabAsset? SelectedPrefab
        => Selection.SelectedId is { } id
            ? SelectedPrefabFor(Document.Find(id))
            : null;

    public bool SelectedPrefabConflict
        => Selection.SelectedId is { } id
           && HasPrefabRevisionConflict(Document.Find(id));

    /// <summary>True when the instance was created from a different prefab revision.</summary>
    public bool HasPrefabRevisionConflict(SceneNode? node)
    {
        var root = FindPrefabRoot(node);
        if (root?.PrefabSourceId is not { } prefabId)
            return false;
        var asset = Prefabs.Find(prefabId);
        return asset is null || root.PrefabSourceRevision is null
               || root.PrefabSourceRevision != asset.Revision;
    }

    /// <summary>Finds the prefab root for a node anywhere inside an instance.</summary>
    public SceneNode? FindPrefabRoot(SceneNode? node)
    {
        var current = node;
        while (current is not null && !current.IsPrefabRoot)
            current = current.Parent;
        return current is { IsPrefabRoot: true } ? current : null;
    }

    public PrefabAsset? SelectedPrefabFor(SceneNode? node)
    {
        var root = FindPrefabRoot(node);
        return root?.PrefabSourceId is { } prefabId ? Prefabs.Find(prefabId) : null;
    }

    /// <summary>One prefab root whose source revision moved past the instance.</summary>
    public sealed record PrefabConflict(
        UiId NodeId,
        string InstanceName,
        Guid PrefabId,
        string PrefabName,
        long? InstanceRevision,
        long SourceRevision);

    /// <summary>
    /// Every prefab instance root that no longer matches its source revision.
    /// Missing sources are included with the stored revision so the UI can show
    /// why they cannot be reconciled.
    /// </summary>
    public IReadOnlyList<PrefabConflict> PrefabConflicts()
    {
        if (!IsOpen)
            return Array.Empty<PrefabConflict>();

        var rows = new List<PrefabConflict>();
        foreach (var root in Document.Root.Descendants())
        {
            if (!root.IsPrefabRoot
                || root.PrefabSourceId is not { } prefabId
                || !HasPrefabRevisionConflict(root))
            {
                continue;
            }

            var asset = Prefabs.Find(prefabId);
            rows.Add(new PrefabConflict(
                root.Id,
                root.Name,
                prefabId,
                asset?.Name ?? prefabId.ToString("N"),
                root.PrefabSourceRevision,
                asset?.Revision ?? -1));
        }

        return rows;
    }

    /// <summary>
    /// Pulls the current template into every stale instance in one undo entry.
    /// Apply is deliberately not offered in bulk: pushing several instances into
    /// the same template is order-dependent and would silently win by sequence.
    /// </summary>
    public CommandResult RevertAllPrefabConflicts()
    {
        if (!IsOpen)
            return Fail("revert prefab conflicts rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var commands = new List<IUndoableCommand>();
        var skipped = new List<string>();
        foreach (var conflict in PrefabConflicts())
        {
            var root = Document.Find(conflict.NodeId);
            var asset = Prefabs.Find(conflict.PrefabId);
            if (root is null || asset is null || asset.MissingSource)
            {
                skipped.Add(conflict.PrefabName);
                continue;
            }

            var command = new PrefabStateCommand(
                Document, root, asset, Prefabs, PrefabStateAction.Revert);
            if (command.CanExecute())
                commands.Add(command);
            else
                skipped.Add(conflict.PrefabName);
        }

        if (commands.Count == 0)
        {
            return Fail(skipped.Count == 0
                ? "revert prefab conflicts: no stale instances"
                : $"revert prefab conflicts: no source is available for {string.Join(", ", skipped)}");
        }

        History.Execute(new CompositeCommand(
            $"Revert {commands.Count} stale prefab instance(s)",
            Document.ContextId,
            commands));
        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"Reverted {commands.Count} stale prefab instance(s)");
        return CommandResult.Ok();
    }

    /// <summary>Selects the next stale instance, cycling from the current selection.</summary>
    public CommandResult SelectNextPrefabConflict()
    {
        var conflicts = PrefabConflicts();
        if (conflicts.Count == 0)
            return CommandResult.Ok("no prefab conflicts");

        var index = Selection.SelectedId is { } current
            ? conflicts.ToList().FindIndex(conflict => conflict.NodeId == current)
            : -1;
        var next = conflicts[(index + 1) % conflicts.Count];
        Selection.Select(next.NodeId);
        return CommandResult.Ok(next.InstanceName);
    }

    /// <summary>Creates a prefab from the selected subtree and links it as instance 0.</summary>
    public CommandResult CreatePrefab(UiId nodeId, string? name = null)
    {
        if (!IsOpen)
            return Fail("create prefab rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var source = Document.Find(nodeId);
        if (source is null)
            return Fail($"create prefab: node '{nodeId}' no longer exists");
        if (ReferenceEquals(source, Document.Root))
            return Fail("create prefab: the scene root cannot become a prefab");
        if (source.PrefabSourceId is not null)
            return Fail("create prefab: the node is already a prefab instance");
        if (source.Descendants().Any(node => node.PrefabSourceId is not null))
            return Fail("create prefab: nested prefab instances are not supported yet");

        var capability = Capabilities.Get(EditorFeatureIds.Prefab);
        if (!capability.IsSupported)
            return Fail(capability.UnavailableReason ?? "prefab backend is unavailable");

        var command = new CreatePrefabCommand(Document, source, Prefabs, name);
        if (!command.CanExecute())
            return Fail("create prefab: the node cannot be converted");

        History.Execute(command);
        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"Created prefab '{command.Asset?.Name}' from {source.Name}");
        return CommandResult.Ok();
    }

    /// <summary>Instantiates a prefab as a new subtree through the undo stack.</summary>
    public CommandResult InstantiatePrefab(Guid prefabId, UiId? parentId = null)
    {
        if (!IsOpen)
            return Fail("instantiate prefab rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var asset = Prefabs.Find(prefabId);
        if (asset is null)
            return Fail($"instantiate prefab: source '{prefabId}' is missing");
        if (asset.MissingSource)
            return Fail($"instantiate prefab: '{asset.Name}' has no source file");

        var parent = parentId is { } requested
            ? Document.Find(requested)
            : Document.Root;
        parent ??= Document.Root;
        if (parent is null)
            return Fail("instantiate prefab: the parent is unavailable");

        SceneNode instance;
        try
        {
            instance = Prefabs.Instantiate(asset);
        }
        catch (InvalidOperationException ex)
        {
            return Fail($"instantiate prefab: {ex.Message}");
        }

        History.Execute(new AddNodeCommand(Document, parent, instance));
        Selection.Select(instance.Id);
        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"Instantiated prefab '{asset.Name}' under {parent.Name}");
        return CommandResult.Ok();
    }

    public CommandResult ApplyPrefabOverrides(UiId nodeId)
    {
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (!TryFindPrefabInstance(nodeId, out var root, out var asset, out var error))
            return Fail(error!);

        try
        {
            var command = new PrefabStateCommand(
                Document, root, asset, Prefabs, PrefabStateAction.Apply);
            if (!command.CanExecute())
                return Fail("apply prefab: the instance cannot be applied");
            History.Execute(command);
        }
        catch (InvalidOperationException ex)
        {
            return Fail($"apply prefab: {ex.Message}");
        }

        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"Applied prefab overrides for '{asset.Name}'");
        return CommandResult.Ok();
    }

    public CommandResult RevertPrefabOverrides(UiId nodeId)
    {
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (!TryFindPrefabInstance(nodeId, out var root, out var asset, out var error))
            return Fail(error!);

        try
        {
            var command = new PrefabStateCommand(
                Document, root, asset, Prefabs, PrefabStateAction.Revert);
            if (!command.CanExecute())
                return Fail("revert prefab: the instance cannot be reverted");
            History.Execute(command);
        }
        catch (InvalidOperationException ex)
        {
            return Fail($"revert prefab: {ex.Message}");
        }

        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"Reverted prefab overrides for '{asset.Name}'");
        return CommandResult.Ok();
    }

    public CommandResult UnpackPrefab(UiId nodeId)
    {
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (!TryFindPrefabInstance(nodeId, out var root, out var asset, out var error))
            return Fail(error!);

        try
        {
            var command = new PrefabStateCommand(
                Document, root, asset, Prefabs, PrefabStateAction.Unpack);
            if (!command.CanExecute())
                return Fail("unpack prefab: the instance cannot be unpacked");
            History.Execute(command);
        }
        catch (InvalidOperationException ex)
        {
            return Fail($"unpack prefab: {ex.Message}");
        }

        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"Unpacked prefab instance '{asset.Name}'");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Moves/renames one catalog asset and rewrites every managed scene reference
    /// in the same undo entry. The asset GUID is preserved by the catalog, so the
    /// rewrite only fixes the authoring paths the projection resolves by path.
    /// </summary>
    public CommandResult MoveAsset(
        AssetCatalog catalog,
        string relativePath,
        string newRelativePath)
    {
        ArgumentNullException.ThrowIfNull(catalog);
        ArgumentException.ThrowIfNullOrWhiteSpace(relativePath);
        ArgumentException.ThrowIfNullOrWhiteSpace(newRelativePath);
        if (!IsOpen)
            return Fail("move asset rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("move asset rejected: scene save is in progress") : RejectRuntimeEdit();
        if (!catalog.HasRoot)
            return Fail("move asset rejected: the asset root is unavailable");
        if (catalog.FindByRelativePath(relativePath) is null)
            return Fail($"move asset: '{relativePath}' is not in the catalog");

        MoveAssetCommand command;
        try
        {
            command = new MoveAssetCommand(
                Document, catalog, catalog.FindByRelativePath(relativePath)!, newRelativePath);
        }
        catch (ArgumentException ex)
        {
            return Fail($"move asset: {ex.Message}");
        }

        if (command.NewRelativePath == command.OldRelativePath)
            return CommandResult.Ok("unchanged");
        if (!command.CanExecute())
            return Fail($"move asset: '{newRelativePath}' is not a usable target");

        try
        {
            History.Execute(command);
        }
        catch (InvalidOperationException ex)
        {
            return Fail($"move asset: {ex.Message}");
        }

        foreach (var change in command.Changes)
        {
            var node = Document.Find(change.NodeId);
            if (node is null || change.IsPrefabOverride) continue;
            PublishProperty(node, change.Key, change.NewValue);
        }

        if (command.Changes.Count > 0)
            Log.Info($"Moved asset {command.OldRelativePath} -> {command.NewRelativePath} " +
                     $"({command.Changes.Count} reference(s) rewritten)");
        else
            Log.Info($"Moved asset {command.OldRelativePath} -> {command.NewRelativePath}");

        return CommandResult.Ok(command.NewRelativePath);
    }

    private bool TryFindPrefabInstance(
        UiId nodeId,
        out SceneNode root,
        out PrefabAsset asset,
        out string? error)
    {
        root = null!;
        asset = null!;
        error = null;

        if (!IsOpen)
        {
            error = "prefab action rejected: no project is open";
            return false;
        }

        var node = Document.Find(nodeId);
        if (node is null)
        {
            error = $"prefab action: node '{nodeId}' no longer exists";
            return false;
        }

        var found = FindPrefabRoot(node);
        if (found?.PrefabSourceId is not { } prefabId)
        {
            error = "prefab action: the selection is not inside a prefab instance";
            return false;
        }

        var source = Prefabs.Find(prefabId);
        if (source is null)
        {
            error = "prefab action: the source file is missing";
            return false;
        }

        root = found;
        asset = source;
        return true;
    }

    public void PublishProperty(SceneNode node, string key, object? value)
        => UiState.Set(node.Id, $"property.{key}", value);

    public void PublishSelection()
    {
        if (!IsOpen)
        {
            UiState.Set(EditorUiIds.InspectorHeader, "text",
                NovaStrings.Get("inspector.no-project"));
            UiState.Set(EditorUiIds.InspectorType, "text", string.Empty);
            UiState.Set(EditorUiIds.SelectionStatus, "text",
                NovaStrings.Get("status.no-project"));
            UiState.Set(EditorUiIds.HierarchyCount, "count", 0);
            UiState.Set(EditorUiIds.HierarchyCount, "text", "0");
            return;
        }

        var node = Selection.SelectedId is { } id ? Document.Find(id) : null;
        if (node is null)
        {
            UiState.Set(EditorUiIds.InspectorHeader, "text",
                NovaStrings.Get("inspector.no-selection"));
            UiState.Set(EditorUiIds.InspectorType, "text", string.Empty);
            UiState.Set(EditorUiIds.SelectionStatus, "text",
                NovaStrings.Get("inspector.no-selection"));
        }
        else
        {
            UiState.Set(EditorUiIds.InspectorHeader, "text", node.Name);
            UiState.Set(EditorUiIds.InspectorType, "text", node.Type);
            UiState.Set(EditorUiIds.SelectionStatus, "text", $"{node.Name} · {node.Type}");
        }

        var count = Document.AllNodes().Count();
        UiState.Set(EditorUiIds.HierarchyCount, "count", count);
        UiState.Set(EditorUiIds.HierarchyCount, "text", count.ToString(System.Globalization.CultureInfo.InvariantCulture));
    }

    private LifecycleResult Transition(
        EditorProject project,
        SceneDescriptor scene,
        WorkspaceLayout? layoutToApply)
    {
        var candidateSession = Guid.NewGuid();
        SceneDocument candidate;
        try
        {
            candidate = scene.CreateDocument(candidateSession);
        }
        catch (Exception ex)
        {
            // Fail before invalidating the current session.
            Log.Warning($"Scene load failed for '{scene.Name}': {ex.Message}");
            return LifecycleResult.Failed($"scene load failed: {ex.Message}");
        }

        var previousSession = SessionId;
        var previousProject = ProjectId;
        var previousScene = SceneId;

        Project = project;
        SceneId = scene.Id;
        Document.Changed -= OnDocumentChanged;
        Document = candidate;
        Document.Changed += OnDocumentChanged;
        SessionId = candidate.ContextId;
        IsOpen = true;
        _lastSavedSceneRevision = null;
        _restoredCamera = null;
        _restoredFlySpeed = null;
        HasUnsavedScene = true;

        if (_viewportFrameSource is not null)
        {
            _projectionBridge?.Dispose();
            _projectionBridge = new SceneProjectionBridge(
                candidate, _viewportFrameSource, Selection, Log);
            _projectionBridge.PollCompleted += (_, _) => RaiseSceneProjectionChanged();
        }

        History.Reset(SessionId);
        Selection.Clear();
        UiState.Clear();

        _hierarchyPublisher.PublishAll(candidate);

        if (layoutToApply is not null)
            ApplyLayout(layoutToApply);

        var defaultSelection = candidate.Root.Children.FirstOrDefault()?.Id ?? candidate.Root.Id;
        Selection.Select(defaultSelection);

        RaiseSessionChanged(new SessionChangedEventArgs(
            isOpen: true,
            previousSession,
            SessionId,
            previousProject,
            ProjectId,
            previousScene,
            SceneId));
        RaiseSceneProjectionChanged();

        Log.Info($"Opened scene '{scene.Name}' in project '{project.Name}'");
        return LifecycleResult.Ok();
    }

    private void RegisterCommands()
    {
        Router.Register(new CommandDescriptor(
            NovaCommandIds.Undo, "Undo", () => IsOpen && CanEditScene && History.CanUndo,
            () =>
            {
                History.Undo();
                Log.Info("Undo");
            }, "Ctrl+Z"));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.Redo, "Redo", () => IsOpen && CanEditScene && History.CanRedo,
            () =>
            {
                History.Redo();
                Log.Info("Redo");
            }, "Ctrl+Y"));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.AddNode, "Add Entity", () => IsOpen && CanEditScene,
            () => AddEntity(), "Ctrl+Shift+N"));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.DeleteNode, "Delete Entity",
            () => IsOpen
                  && CanEditScene
                  && Selection.SelectedId is { } id
                  && Document.Find(id) is { } node
                  && !ReferenceEquals(node, Document.Root),
            () => DeleteSelected(), "Delete"));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.DuplicateNode, "Duplicate Entity",
            () => IsOpen
                  && CanEditScene
                  && Selection.SelectedId is { } id
                  && Document.Find(id) is { } node
                  && !ReferenceEquals(node, Document.Root),
            () => DuplicateSelected(), "Ctrl+D"));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.SaveLayout, "Save Layout", () => true,
            () => _ = SaveLayoutAndReportAsync(userInitiated: true), "Ctrl+Shift+S"));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.SaveScene, "Save Scene", () => CanSaveScene,
            () => _ = SaveSceneAndReportAsync(), "Ctrl+S"));

        // The paired save is contractual: discarding identities writes nothing,
        // and only a user-requested write ends the persistence pause.
        Router.Register(new CommandDescriptor(
            NovaCommandIds.ResetLayout, "Reset Layout", () => true,
            () =>
            {
                ApplyLayout(WorkspaceLayout.Default);
                _ = SaveLayoutAndReportAsync(userInitiated: true);
                Log.Info("Layout reset to defaults");
            }));

        // No gesture: Ctrl+Z and Ctrl+Y stay the scene history. Layout replay is
        // a menu command because its undo stack is a different one.
        Router.Register(new CommandDescriptor(
            NovaCommandIds.UndoLayout, "Undo Layout",
            () => LayoutHistory is { CanUndoLayout: true },
            () => ReplayLayoutHistory(undo: true)));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.RedoLayout, "Redo Layout",
            () => LayoutHistory is { CanRedoLayout: true },
            () => ReplayLayoutHistory(undo: false)));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.ToggleHierarchy, "Toggle Hierarchy", () => true,
            () => ToggleLayout(layout => layout with { ShowHierarchy = !layout.ShowHierarchy })));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.ToggleInspector, "Toggle Inspector", () => true,
            () => ToggleLayout(layout => layout with { ShowInspector = !layout.ShowInspector })));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.ToggleConsole, "Toggle Console", () => true,
            () => ToggleLayout(layout => layout with { ShowConsole = !layout.ShowConsole })));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.ToggleTheme, "Toggle Theme", () => true,
            () =>
            {
                var theme = Theme.Toggle();
                Log.Info($"Theme: {theme.DisplayName}");
            }, "Ctrl+Shift+T"));
    }

    /// <summary>
    /// Reparents/reorders a node through the undo stack. The panel validates the
    /// 3-zone drop first; this is the last line of defence against cycles.
    /// </summary>
    public CommandResult MoveNode(UiId nodeId, UiId? newParentId, int index)
    {
        if (!IsOpen)
            return CommandResult.Fail("No open scene.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node || ReferenceEquals(node, Document.Root))
            return CommandResult.Fail("The node cannot be moved.");
        if (node.Parent is null)
            return CommandResult.Fail("The node is not attached.");

        var parent = newParentId is { } parentId
            ? Document.Find(parentId)
            : Document.Root;
        if (parent is null)
            return CommandResult.Fail("The target parent is unavailable.");
        if (ReferenceEquals(node, parent) || node.IsAncestorOf(parent))
            return CommandResult.Fail("A node cannot be moved into its own subtree.");

        History.Execute(new MoveNodeCommand(Document, node, parent, index));
        Selection.Select(node.Id);
        RaiseStructureChanged();
        PublishSelection();
        return CommandResult.Ok();
    }

    /// <summary>Deletes a node (and its subtree) through the undo stack.</summary>
    public CommandResult DeleteNode(UiId nodeId)
    {
        if (!IsOpen)
            return CommandResult.Fail("No open scene.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node || ReferenceEquals(node, Document.Root))
            return CommandResult.Fail("The node cannot be deleted.");
        if (node.Parent is not { } parent)
            return CommandResult.Fail("The node is not attached.");

        History.Execute(new DeleteNodeCommand(Document, node));
        Selection.Select(parent.Id);
        RaiseStructureChanged();
        PublishSelection();
        return CommandResult.Ok();
    }

    /// <summary>Duplicates a subtree through the undo stack.</summary>
    public CommandResult DuplicateNode(UiId nodeId)
    {
        if (!IsOpen)
            return CommandResult.Fail("No open scene.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node || ReferenceEquals(node, Document.Root))
            return CommandResult.Fail("The node cannot be duplicated.");
        if (node.Parent is not { } parent)
            return CommandResult.Fail("The node is not attached.");

        var clone = SceneNodeCloner.CloneWithNewIds(node);
        var index = parent.IndexOf(node) + 1;
        History.Execute(new AddNodeCommand(Document, parent, clone, index));
        Selection.Select(clone.Id);
        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"Duplicated {node.Name}");
        return CommandResult.Ok();
    }

    private void DuplicateSelected()
    {
        if (!IsOpen || !CanEditScene || Selection.SelectedId is not { } id)
            return;
        DuplicateNode(id);
    }

    /// <summary>Renames a node through the undo stack (F2 / context menu).</summary>
    public CommandResult RenameNode(UiId nodeId, string name)
    {
        if (!IsOpen)
            return CommandResult.Fail("No open scene.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node)
            return CommandResult.Fail("The node is unavailable.");
        if (string.IsNullOrWhiteSpace(name))
            return CommandResult.Fail("A name is required.");
        if (string.Equals(node.Name, name.Trim(), StringComparison.Ordinal))
            return CommandResult.Ok();

        History.Execute(new RenameNodeCommand(Document, node, name));
        RaiseStructureChanged();
        PublishSelection();
        return CommandResult.Ok();
    }

    /// <summary>
    /// Adds an entity through the undo stack. An optional sprite path seeds the
    /// asset reference so an asset drop is one real scene transaction.
    /// </summary>
    public CommandResult AddEntity(string? spriteAsset = null)
    {
        if (!IsOpen)
            return CommandResult.Fail("Add entity rejected: no project is open.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var selected = Selection.SelectedId is { } id ? Document.Find(id) : null;
        var parent = selected ?? Document.Root;

        var name = $"Entity {_newNodeCounter++:D2}";
        var node = SceneNodeSchema.CreateNode(
            new UiId($"entity.{Guid.NewGuid():N}"),
            name,
            "Entity");
        if (!string.IsNullOrWhiteSpace(spriteAsset))
            node.SetProperty("sprite.asset", spriteAsset);

        var command = new AddNodeCommand(Document, parent, node);
        History.Execute(command);
        Selection.Select(node.Id);
        RaiseStructureChanged();
        Log.Info($"Added {name} under {parent.Name}");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Applies an asset drop to an entity: adds the Sprite contract when needed,
    /// then commits the asset reference through the normal edit path. Both steps
    /// are undoable and validated; a failure leaves no half-applied sprite.
    /// </summary>
    public CommandResult AssignSpriteAsset(UiId nodeId, string relativePath)
    {
        if (!IsOpen)
            return CommandResult.Fail("Assign sprite rejected: no project is open.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (string.IsNullOrWhiteSpace(relativePath))
            return CommandResult.Fail("Assign sprite rejected: the asset path is empty.");

        var node = Document.Find(nodeId);
        if (node is null)
            return CommandResult.Fail($"Assign sprite: node '{nodeId}' no longer exists.");
        if (ReferenceEquals(node, Document.Root))
            return AddEntity(relativePath);

        if (!node.HasComponent(SceneComponentTypes.Sprite))
        {
            var added = TryAddComponent(nodeId, SceneComponentTypes.Sprite);
            if (!added.Success)
                return added;
        }

        return TryEditProperty(nodeId, "sprite.asset", relativePath);
    }

    private void AddEntity()
    {
        _ = AddEntity(null);
    }

    private void DeleteSelected()
    {
        if (!IsOpen || !CanEditScene || Selection.SelectedId is not { } id) return;
        var node = Document.Find(id);
        if (node is null || ReferenceEquals(node, Document.Root)) return;

        var parent = node.Parent ?? Document.Root;
        var command = new DeleteNodeCommand(Document, node);
        History.Execute(command);
        Selection.Select(parent.Id);
        RaiseStructureChanged();
        Log.Info($"Deleted {node.Name}");
    }

    private void ToggleLayout(Func<WorkspaceLayout, WorkspaceLayout> mutate)
    {
        var current = LayoutMeasurer?.Invoke() ?? _layout;
        ApplyLayout(mutate(current with { ThemeId = Theme.Current.Id }));
        ScheduleAutoSave();
    }

    public void AttachSceneStore(ManagedSceneStore store)
    {
        ArgumentNullException.ThrowIfNull(store);
        SceneStore = store;
        RaiseSceneSaveStateChanged();
    }

    /// <summary>Restores managed durability/camera state after startup load.</summary>
    public void RestoreSceneState(ManagedSceneSnapshot? snapshot)
    {
        _restoredCamera = snapshot?.Camera;
        _restoredFlySpeed = snapshot?.FlySpeed;
        _lastSavedSceneRevision = snapshot is { NeedsNativeResync: false }
            ? snapshot.DocumentRevision : null;
        HasUnsavedScene = _lastSavedSceneRevision != Document.Revision;
        RestorePendingViewportState();
        RaiseSceneSaveStateChanged();
    }

    private void RestorePendingViewportState()
    {
        if (_viewportFrameSource is not { } source) return;
        if (_restoredCamera is { } camera && source.TrySetCameraSnapshot(camera))
            _restoredCamera = null;
        if (_restoredFlySpeed is { } speed && source.SetFlySpeed(speed))
            _restoredFlySpeed = null;
    }

    /// <summary>
    /// Saves the authoritative managed document and its acknowledged native v2
    /// projection. The managed pending write happens first so a native failure
    /// never loses authoring-only state.
    /// </summary>
    public async Task<SceneSaveResult> SaveSceneAsync(
        CancellationToken cancellationToken = default)
    {
        var revision = Document.Revision;
        if (!IsOpen)
            return SceneSaveResult.Failed(revision, "save rejected: no project is open");
        if (IsRuntimeActive)
            return SceneSaveResult.Failed(revision, RuntimeEditReason);
        if (IsSavingScene)
            return SceneSaveResult.Failed(revision, "save rejected: a scene save is already running");
        if (!CanSaveScene || _viewportFrameSource is not { } source ||
            _sceneStore is not { } store || _projectionBridge is not { } projection)
        {
            return SceneSaveResult.Failed(revision, "save rejected: scene persistence backend is unavailable");
        }

        IsSavingScene = true;
        var managedCommitted = false;
        var nativeCommitted = false;
        try
        {
            source.ReleaseCameraInput();
            if (!projection.TrySynchronize(delta => source.TryPump(delta), 120, out var syncError))
                return SceneSaveResult.Failed(revision, syncError ?? "scene projection synchronization failed");
            if (Document.Revision != revision)
                return SceneSaveResult.Failed(revision, "scene document changed during save");

            ViewportCameraSnapshot? camera =
                source.TryGetCameraSnapshot(out var cameraValue) ? cameraValue : null;
            float? flySpeed = source.TryGetFlySpeed(out var flySpeedValue)
                ? flySpeedValue : null;
            var previousNative = store.ReadNativeRevision();
            await store.SavePendingAsync(Document, revision, camera, flySpeed,
                    previousNative, cancellationToken)
                .ConfigureAwait(true);
            managedCommitted = true;

            if (!source.TrySaveProject(out var saveError))
                return new SceneSaveResult(false, true, false, revision, null,
                    saveError ?? "native scene save failed");

            var native = store.ReadNativeRevision()
                ?? throw new InvalidDataException("native save did not publish a content revision");
            if (Document.Revision != revision)
            {
                await store.SavePendingAsync(Document, Document.Revision, camera,
                        flySpeed, native, cancellationToken)
                    .ConfigureAwait(true);
                HasUnsavedScene = true;
                return new SceneSaveResult(false, true, true, revision, native.Revision,
                    "scene document changed during save; managed state remains pending");
            }
            await store.FinalizeAsync(Document, revision, camera, flySpeed,
                    native, cancellationToken)
                .ConfigureAwait(true);
            nativeCommitted = true;
            _lastSavedSceneRevision = revision;
            HasUnsavedScene = Document.Revision != revision;
            return new SceneSaveResult(true, true, true, revision, native.Revision);
        }
        catch (Exception ex)
        {
            return new SceneSaveResult(false, managedCommitted, nativeCommitted,
                revision, null, ex.Message);
        }
        finally
        {
            IsSavingScene = false;
        }
    }

    private async Task SaveSceneAndReportAsync()
    {
        var result = await SaveSceneAsync();
        if (result.Success)
            Log.Info($"Scene saved: document revision {result.DocumentRevision}, native revision {result.NativeRevision}");
        else
            Log.Error($"Scene save failed: {result.Error}");
        var handlers = SceneSaveCompleted;
        if (handlers is null) return;
        foreach (var handler in handlers.GetInvocationList())
        {
            try { ((EventHandler<SceneSaveResult>)handler)(this, result); }
            catch { /* save observers cannot change the commit outcome */ }
        }
    }

    private async Task SaveLayoutAndReportAsync(bool userInitiated = false)
    {
        try
        {
            var result = await SaveLifecycleAsync(userInitiated, CancellationToken.None);
            if (result.Status == LayoutSaveStatus.Failed)
                Log.Warning($"Layout save failed: {result.Error}");
        }
        catch (Exception ex)
        {
            Log.Warning($"Layout save failed: {ex.Message}");
        }
    }

    private void LogProjectionFailure(Exception exception)
    {
        try { Log.Error($"UI projection failed: {exception.Message}"); }
        catch { /* diagnostics must never break the command path */ }
    }

    private void OnDocumentChanged(object? sender, EventArgs e)
    {
        if (!IsSavingScene)
            HasUnsavedScene = _lastSavedSceneRevision != Document.Revision;
    }

    private void RaiseSceneSaveStateChanged()
    {
        var handlers = SceneSaveStateChanged;
        if (handlers is null) return;
        foreach (var handler in handlers.GetInvocationList())
        {
            try { ((EventHandler)handler)(this, EventArgs.Empty); }
            catch { /* state observers cannot break document commits */ }
        }
    }

    private void OnHistoryExecuted(object? sender, UndoableCommandEventArgs e)
    {
        Document.MarkChanged();
        PublishHierarchyFromCommand(e.Command);
    }

    private void OnHistoryUndone(object? sender, UndoableCommandEventArgs e)
    {
        Document.MarkChanged();
        if (e.Command is AddNodeCommand or DeleteNodeCommand
            or AddComponentCommand or RemoveComponentCommand
            or CreatePrefabCommand or PrefabStateCommand)
        {
            EnsureSelectionValid();
            RaiseStructureChanged();
            PublishSelection();
        }

        PublishFromCommand(e.Command);
        PublishHierarchyFromCommand(e.Command);
    }

    private void OnHistoryRedone(object? sender, UndoableCommandEventArgs e)
    {
        Document.MarkChanged();
        if (e.Command is AddNodeCommand or DeleteNodeCommand
            or AddComponentCommand or RemoveComponentCommand
            or CreatePrefabCommand or PrefabStateCommand)
        {
            RaiseStructureChanged();
            PublishSelection();
        }

        PublishFromCommand(e.Command);
        PublishHierarchyFromCommand(e.Command);
    }

    private void PublishFromCommand(IUndoableCommand command)
    {
        if (command is EditPropertyCommand edit)
        {
            var node = Document.Find(edit.NodeId);
            if (node is not null)
                PublishProperty(node, edit.Key, node.GetProperty(edit.Key));
        }
        else if (command is MoveAssetCommand move)
        {
            foreach (var change in move.Changes)
            {
                if (change.IsPrefabOverride) continue;
                var node = Document.Find(change.NodeId);
                if (node is not null)
                    PublishProperty(node, change.Key, node.GetProperty(change.Key));
            }
        }
    }

    /// <summary>
    /// Incremental hierarchy projection: after any structural command (execute,
    /// undo or redo) publish the affected node(s) or remove the subtree.
    /// </summary>
    private void PublishHierarchyFromCommand(IUndoableCommand command)
    {
        var node = command switch
        {
            AddNodeCommand add => add.Node,
            DeleteNodeCommand delete => delete.Node,
            MoveNodeCommand move => move.Node,
            RenameNodeCommand rename => rename.Node,
            _ => null,
        };

        if (node is null)
            return;

        if (Document.Contains(node.Id))
            _hierarchyPublisher.PublishSubtree(node, Document);
        else
            _hierarchyPublisher.RemoveSubtree(node.Id);
    }

    private void OnThemeChanged(object? sender, ThemeChangedEventArgs e)
    {
        _layout = LayoutValidator.Normalize(_layout with { ThemeId = e.Current.Id });
        _layoutVersion++;
        if (!_applyingLayout)
        {
            RaiseLayoutChanged(new LayoutChangedEventArgs(_layout));
            ScheduleAutoSave();
        }
    }

    private void EnsureSelectionValid()
    {
        if (!IsOpen)
        {
            Selection.Clear();
            return;
        }

        if (Selection.SelectedId is { } id && Document.Contains(id))
            return;
        Selection.Select(Document.Root.Id);
    }

    private void RaiseSceneProjectionChanged()
    {
        var handlers = SceneProjectionChanged;
        if (handlers is null) return;
        foreach (var handler in handlers.GetInvocationList())
        {
            try { ((EventHandler)handler)(this, EventArgs.Empty); }
            catch { /* projection observers cannot break command paths */ }
        }
    }

    private void RaiseStructureChanged()
    {
        var handlers = StructureChanged;
        if (handlers is null) return;

        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler)handler)(this, EventArgs.Empty);
            }
            catch
            {
                // A projection subscriber must not break a recorded command.
            }
        }
    }

    private void RaiseLayoutChanged(LayoutChangedEventArgs args)
    {
        var handlers = LayoutChanged;
        if (handlers is null) return;

        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler<LayoutChangedEventArgs>)handler)(this, args);
            }
            catch
            {
                // Layout observers are projections; they cannot abort a transition.
            }
        }
    }

    private void RaiseSessionChanged(SessionChangedEventArgs args)
    {
        var handlers = SessionChanged;
        if (handlers is null) return;

        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler<SessionChangedEventArgs>)handler)(this, args);
            }
            catch
            {
                // Lifecycle observers cannot roll back a completed transition.
            }
        }
    }

    private CommandResult Fail(string message)
    {
        Log.Error(message);
        return CommandResult.Fail(message);
    }

    /// <summary>Rejects authoring mutations while the runtime world is active.</summary>
    private CommandResult RejectRuntimeEdit() => Fail(RuntimeEditReason);

    private static string Format(object? value) => value switch
    {
        null => "null",
        IFormattable formattable => formattable.ToString(null, System.Globalization.CultureInfo.InvariantCulture),
        _ => value.ToString() ?? string.Empty,
    };
}
