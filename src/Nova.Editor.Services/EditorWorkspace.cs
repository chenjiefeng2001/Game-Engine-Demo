using System.Globalization;
using System.Numerics;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Collaboration;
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

public sealed class EditorErrorEventArgs(string code, string message) : EventArgs
{
    public string Code { get; } = code;
    public string Message { get; } = message;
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
    /// <summary>Stable message for inspector writes aimed at a replaced model.</summary>
    private static readonly string StaleEditMessage =
        NovaStrings.Get("inspector.edit.stale");

    private readonly SemaphoreSlim _saveGate = new(1, 1);
    private readonly LayoutSaveScheduler _saveScheduler;

    private WorkspaceLayout _layout;
    private int _newNodeCounter = 1;
    // Detached subtree snapshots survive scene switches and structural edits;
    // paste re-clones them so one copy can be pasted repeatedly.
    private readonly List<SceneNode> _nodeClipboard = [];
    private bool _applyingLayout;
    private IDockPersistenceSource? _dockPersistence;
    private string? _lastSavedContent;
    private long _lastDockRevision;
    private long _layoutVersion;
    private bool _dockDirty;
    private bool _autoSaveEnabled;
    private bool _shuttingDown;
    private bool _authoringShutdown;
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
        CoPilot = new AgentCoPilotCoordinator(
            history, authoringGate: () => CanEditScene);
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
        Capabilities = new EditorCapabilityRegistry(
            () => ViewportFrameSource?.Capabilities,
            () => CapabilityBackend.Current with
            {
                AssetImport = HasAssetRoot,
                AssetPreview = HasAssetRoot,
                AssetDragDrop = HasAssetRoot,
            });

        Selection.Changed += (_, _) => PublishSelection();
        Document.Changed += OnDocumentChanged;
        History.Executed += OnHistoryExecuted;
        History.Undone += OnHistoryUndone;
        History.Redone += OnHistoryRedone;
        Theme.Changed += OnThemeChanged;
        // The console is projected from Log.EntryAdded by the shell view model.
        // It must not also fan out into InMemoryUiStateStore: high-frequency
        // engine lines would flush the real hierarchy/inspector slots out of
        // the bounded 4096-entry store without any consumer reading them.

        RegisterCommands();
        PublishSelection();
    }

    public SceneDocument Document { get; private set; }
    public EditorProject Project { get; private set; }
    public Guid ProjectId => Project.ProjectId;
    public UiId SceneId { get; private set; }
    public Guid SessionId { get; private set; }
    public bool IsOpen { get; private set; }
    public string? LastError { get; private set; }
    public string? LastErrorCode { get; private set; }
    public event EventHandler<EditorErrorEventArgs>? ErrorOccurred;

    public SelectionService Selection { get; }
    public CommandHistory History { get; }
    /// <summary>Human-first agent co-pilot arbitration for this workspace.</summary>
    public AgentCoPilotCoordinator CoPilot { get; }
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

    /// <summary>
    /// Optional managed asset catalog. The shell attaches it after startup;
    /// headless workspaces leave it null and keep path-only validation. When a
    /// root is available the inspector also verifies existence and asset kind.
    /// </summary>
    /// <summary>Project asset root used by the inspector validator and browser.</summary>
    public string AssetRootPath { get; set; } = string.Empty;

    public bool HasAssetRoot
        => AssetCatalog?.HasRoot == true
           || (!string.IsNullOrWhiteSpace(AssetRootPath)
               && Directory.Exists(AssetRootPath));

    public AssetCatalog? AssetCatalog { get; set; }

    private IViewportFrameSource? _viewportFrameSource;
    private SceneProjectionBridge? _projectionBridge;
    private AssetCatalog? _selectionMeshBoundsCatalog;
    private AssetMeshBoundsProvider? _selectionMeshBounds;

    /// <summary>
    /// Lazily-built real mesh AABB source for align/distribute. It follows the
    /// attached <see cref="AssetCatalog"/>; with no catalog the operations fall
    /// back to the conservative component metadata in SelectionBounds.
    /// </summary>
    private IMeshBoundsProvider? SelectionMeshBoundsProvider
    {
        get
        {
            var catalog = AssetCatalog;
            if (catalog is null)
            {
                _selectionMeshBoundsCatalog = null;
                _selectionMeshBounds = null;
                return null;
            }
            if (_selectionMeshBounds is null ||
                !ReferenceEquals(_selectionMeshBoundsCatalog, catalog))
            {
                _selectionMeshBoundsCatalog = catalog;
                _selectionMeshBounds = new AssetMeshBoundsProvider(catalog);
            }
            return _selectionMeshBounds;
        }
    }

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
                    Document, value, Selection, Log, ReportError);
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

    /// <summary>
    /// Waits for an in-flight scene save before lifecycle code inspects dirty
    /// state. Subscribing before rechecking closes the save-completed race.
    /// </summary>
    public async Task WaitForSceneSaveAsync()
    {
        while (IsSavingScene)
        {
            var completed = new TaskCompletionSource(
                TaskCreationOptions.RunContinuationsAsynchronously);
            void OnStateChanged(object? sender, EventArgs e)
            {
                if (!IsSavingScene)
                    completed.TrySetResult();
            }

            SceneSaveStateChanged += OnStateChanged;
            try
            {
                if (!IsSavingScene)
                    break;
                await completed.Task;
            }
            finally
            {
                SceneSaveStateChanged -= OnStateChanged;
            }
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

    public bool CanEditScene => !IsRuntimeActive && !IsSavingScene && !_authoringShutdown;

    public string RuntimeEditReason => IsSavingScene
        ? NovaStrings.Get("transport.edit-lock.save")
        : _authoringShutdown
            ? NovaStrings.Get("transport.edit-lock.shutdown")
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

        EditorWorkspace? workspace = null;
        var history = new CommandHistory(contextId: document.ContextId,
            authoringGate: () => workspace is { IsOpen: true, CanEditScene: true });
        workspace = new EditorWorkspace(
            project,
            scene.Id,
            document,
            new SelectionService(),
            history,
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
                    contextId => EditorSceneSerializer.Deserialize(
                        EditorSceneSerializer.Serialize(document), contextId)),
            ],
            WorkspaceLayout.Default);
        EditorWorkspace? workspace = null;
        var history = new CommandHistory(contextId: document.ContextId,
            authoringGate: () => workspace is { IsOpen: true, CanEditScene: true });
        workspace = new EditorWorkspace(
            project,
            project.Scenes[0].Id,
            document,
            new SelectionService(),
            history,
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
    /// Irreversibly locks authoring after the host has approved shutdown. This
    /// closes the asynchronous gap between unsaved confirmation and final layout
    /// persistence so later user edits cannot be silently discarded.
    /// </summary>
    public void BeginShutdownAuthoring()
    {
        if (_authoringShutdown)
            return;
        _authoringShutdown = true;
        RaiseSceneSaveStateChanged();
    }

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
        BeginShutdownAuthoring();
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

    /// <summary>
    /// Persists Console filter/detail state without re-applying the dock layout.
    /// The normal autosave scheduler coalesces rapid typing into one write.
    /// </summary>
    public void UpdateConsoleState(ConsoleState state)
    {
        ArgumentNullException.ThrowIfNull(state);
        var normalized = LayoutValidator.Normalize(_layout with { Console = state });
        if (SameConsoleState(_layout.Console, normalized.Console))
            return;

        _layout = normalized;
        _layoutVersion++;
        ScheduleAutoSave();
    }

    /// <summary>
    /// Persists the Assets panel's last folder/search/zoom/sort without
    /// re-applying the dock layout.
    /// </summary>
    public void UpdateAssetBrowserState(AssetBrowserState state)
    {
        ArgumentNullException.ThrowIfNull(state);
        var normalized = LayoutValidator.Normalize(_layout with { AssetBrowser = state });
        if (SameAssetBrowserState(_layout.AssetBrowser, normalized.AssetBrowser))
            return;

        _layout = normalized;
        _layoutVersion++;
        ScheduleAutoSave();
    }

    /// <summary>
    /// Persists viewport bookmarks, completed ruler segments and the
    /// viewport display preferences without re-applying the dock layout.
    /// Passing null clears the stored state.
    /// </summary>
    public void UpdateViewportState(ViewportWorkspaceState? state)
    {
        var normalized = LayoutValidator.Normalize(_layout with { Viewport = state });
        if (SameViewportState(_layout.Viewport, normalized.Viewport))
            return;

        _layout = normalized;
        _layoutVersion++;
        ScheduleAutoSave();
    }

    private static bool SameAssetBrowserState(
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

    private static bool SameViewportState(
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

    private static bool SameMeasurements(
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

    private static bool SameSlotCameras(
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

    private static bool SameConsoleState(ConsoleState? left, ConsoleState? right)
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

    /// <summary>
    /// Validates and coerces one property edit into an undoable command.
    /// Returns null on success (with <paramref name="command"/> null when
    /// the value is unchanged), or the failure to surface verbatim.
    /// </summary>
    private CommandResult? TryBuildEditCommand(
        SceneNode node,
        string key,
        object? input,
        out IUndoableCommand? command)
    {
        command = null;
        var definition = SceneNodeSchema.Find(node, key);
        if (definition is null)
            return Fail($"edit {key}: property is not in the {node.Type} schema");

        // Shared path validation runs before coercion so every writer applies
        // the same rule (and the catalog, when attached, can reject a wrong kind).
        // An imported sprite with an unresolved native GUID carries an explicit
        // managed flag; clearing that path must be possible although ordinary
        // sprite references reject empty values.
        var explicitSpriteClear = string.Equals(key, "sprite.asset", StringComparison.Ordinal)
            && input is string spriteText && spriteText.Length == 0
            && node.GetProperty("native.spriteAssetManaged") is true;

        if (AssetReferenceRewriter.IsReferenceKey(key) && !explicitSpriteClear)
        {
            if (!AssetReferenceValidator.TryValidate(
                    key, input, AssetCatalog, out var normalized, out var assetError))
            {
                return Fail(assetError ?? $"edit {key}: invalid asset path");
            }

            input = normalized;
        }
        else if (string.Equals(key, "light.color", StringComparison.Ordinal)
                 && !IsHexColor(input))
        {
            return Fail(NovaStrings.Format("inspector.color.invalid", definition.Label));
        }
        else if (string.Equals(key, "camera.viewport", StringComparison.Ordinal)
                 && !IsViewport(input))
        {
            return Fail(NovaStrings.Format("inspector.viewport.invalid", definition.Label));
        }
        else if (string.Equals(key, "camera.bounds", StringComparison.Ordinal))
        {
            if (!IsBounds(input))
                return Fail(NovaStrings.Format("inspector.bounds.invalid", definition.Label));
            if (input is string boundsText && string.IsNullOrWhiteSpace(boundsText))
                input = string.Empty;
        }

        if (!definition.TryCoerce(input, out var value, out var error))
            return Fail(error ?? "invalid value");

        var built = new EditPropertyCommand(
            Document,
            node,
            key,
            value,
            (id, propertyKey, applied) =>
                UiState.Set(id, $"property.{propertyKey}", applied),
            ex => LogProjectionFailure(ex));
        if (!built.CanExecute())
            return null; // unchanged: success with no command to run
        command = built;
        return null;
    }

    public CommandResult TryEditProperty(
        UiId nodeId,
        string key,
        object? input,
        SceneDocument? expectedDocument = null,
        SceneNode? expectedNode = null)
    {
        if (!IsOpen)
            return Fail("edit rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        // H1: a row captured before a scene switch/undo must never write into
        // the replacement document or a recycled node id.
        if (expectedDocument is not null &&
            (!ReferenceEquals(Document, expectedDocument)
             || SessionId != expectedDocument.ContextId
             || Document.ContextId != expectedDocument.ContextId))
        {
            return Fail(StaleEditMessage);
        }
        if (expectedNode is not null &&
            (expectedNode.Id != nodeId
             || !ReferenceEquals(Document.Find(expectedNode.Id), expectedNode)))
        {
            return Fail(StaleEditMessage);
        }

        var node = Document.Find(nodeId);
        if (node is null)
        {
            // External deletion: never let the Inspector keep writing to a dead
            // target. Clear selection so the projection also drops the stale row.
            if (Selection.SelectedId == nodeId)
                Selection.Clear();

            return Fail($"edit {key}: node '{nodeId}' no longer exists");
        }

        CoPilot.NotifyTyping(key);
        var failure = TryBuildEditCommand(node, key, input, out var command);
        if (failure.HasValue)
            return failure.Value;
        if (command is null)
        {
            PublishProperty(node, key, node.GetProperty(key));
            return CommandResult.Ok("unchanged");
        }

        History.Execute(command);
        Log.Info($"{node.Name}.{key} edit applied");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Multi-select inspector editing: validates and coerces the same key
    /// for every target first; any failure aborts the whole batch without
    /// executing. Success runs one composite undo entry.
    /// </summary>
    public CommandResult TryEditProperties(
        IReadOnlyList<SceneNode> nodes,
        string key,
        object? input,
        SceneDocument expectedDocument)
    {
        ArgumentNullException.ThrowIfNull(nodes);
        ArgumentNullException.ThrowIfNull(expectedDocument);
        if (!IsOpen)
            return Fail("edit rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (!ReferenceEquals(Document, expectedDocument)
            || SessionId != expectedDocument.ContextId
            || Document.ContextId != expectedDocument.ContextId)
        {
            return Fail(StaleEditMessage);
        }
        if (nodes.Count == 0)
            return CommandResult.Ok("unchanged");
        CoPilot.NotifyTyping(key);

        var commands = new List<IUndoableCommand>();
        foreach (var node in nodes)
        {
            if (!ReferenceEquals(Document.Find(node.Id), node))
                return Fail(StaleEditMessage);
            var failure = TryBuildEditCommand(node, key, input, out var command);
            if (failure.HasValue)
                return failure.Value;
            if (command is not null)
                commands.Add(command);
        }
        if (commands.Count == 0)
            return CommandResult.Ok("unchanged");

        History.Execute(new CompositeCommand(
            "Edit properties", Document.ContextId, commands));
        Log.Info($"batch edit {key} applied to {commands.Count} node(s)");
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

        // Mesh and its legacy MeshRenderer alias must never both be authored.
        // Imported nodes may contain both; the serializer canonicalizes Mesh.
        if (string.Equals(componentType, SceneComponentTypes.Mesh, StringComparison.Ordinal)
            && node.HasComponent(SceneComponentTypes.MeshRenderer))
        {
            return Fail("add component: 'Mesh' cannot be added while the legacy "
                        + "'Mesh Renderer' is attached; remove it first");
        }
        if (string.Equals(componentType, SceneComponentTypes.MeshRenderer, StringComparison.Ordinal)
            && node.HasComponent(SceneComponentTypes.Mesh))
        {
            return Fail("add component: 'Mesh Renderer' is a legacy alias of 'Mesh'");
        }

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
    /// Resets one component's authored properties to their schema defaults in a
    /// single undo entry. Only properties whose current value differs from the
    /// default are restored; a no-op never opens a history entry.
    /// </summary>
    public CommandResult ResetComponent(UiId nodeId, string componentType)
    {
        if (!IsOpen)
            return Fail("reset component rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var node = Document.Find(nodeId);
        if (node is null)
            return Fail($"reset component: node '{nodeId}' no longer exists");

        var descriptor = ComponentRegistry.Find(componentType);
        if (descriptor is null)
            return Fail($"reset component: unknown component type '{componentType}'");
        if (!node.HasComponent(componentType))
            return Fail($"reset component: '{descriptor.DisplayName}' is not attached");

        var commands = new List<IUndoableCommand>();
        foreach (var definition in SceneNodeSchema.DefinitionsFor(componentType))
        {
            var current = node.GetProperty(definition.Key);
            if (Equals(current, definition.DefaultValue))
                continue;
            commands.Add(new EditPropertyCommand(
                Document,
                node,
                definition.Key,
                definition.DefaultValue,
                (id, key, value) => UiState.Set(id, $"property.{key}", value),
                LogProjectionFailure,
                allowMissing: true));
        }

        if (commands.Count == 0)
            return CommandResult.Ok("unchanged");

        var label = NovaStrings.TryGet("inspector.component.reset", out var localized)
            ? localized
            : $"Reset {descriptor.DisplayName}";
        History.Execute(new CompositeCommand(label, Document.ContextId, commands));
        Log.Info($"{node.Name}: reset {descriptor.DisplayName}");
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
        // A native prefab whose source is not a managed *.prefab has no managed
        // asset to compare revisions with. Missing on disk is not a conflict.
        if (HasNativeOnlyPrefabSource(root))
            return false;
        var asset = Prefabs.Find(prefabId);
        return asset is null || root.PrefabSourceRevision is null
               || root.PrefabSourceRevision != asset.Revision;
    }

    private static bool HasNativeOnlyPrefabSource(SceneNode root)
    {
        if (root.NativePrefab is not { } native)
            return false;
        var sourcePath = native.SourcePath;
        return string.IsNullOrWhiteSpace(sourcePath)
               || !sourcePath.EndsWith(".prefab", StringComparison.OrdinalIgnoreCase);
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

        try
        {
            History.Execute(command);
        }
        catch (Exception ex) when (ex is InvalidOperationException or IOException or UnauthorizedAccessException)
        {
            return Fail($"create prefab: {ex.Message}");
        }

        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"Created prefab '{command.Asset?.Name}' from {source.Name}");
        return CommandResult.Ok();
    }

    /// <summary>Instantiates a prefab as a new subtree through the undo stack.</summary>
    public CommandResult InstantiatePrefab(Guid prefabId, UiId? parentId = null,
        Vector3? position = null, Vector3? rotation = null)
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

        if (position is { } placement)
        {
            instance.SetProperty("position.x", (double)placement.X);
            instance.SetProperty("position.y", (double)placement.Y);
            instance.SetProperty("position.z", (double)placement.Z);
        }
        if (rotation is { } orientation)
        {
            instance.SetProperty("rotation.x", (double)orientation.X);
            instance.SetProperty("rotation.y", (double)orientation.Y);
            instance.SetProperty("rotation.z", (double)orientation.Z);
        }

        History.Execute(new AddNodeCommand(Document, parent, instance));
        Selection.Select(instance.Id);
        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"Instantiated prefab '{asset.Name}' under {parent.Name}");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Instantiates the prefab named by an Asset Browser path. The path is
    /// resolved through the same full-file identity the prefab catalog used, so
    /// a stale or unrelated asset with a .prefab extension cannot be presented
    /// as this prefab source.
    /// </summary>
    public CommandResult InstantiatePrefabFromAsset(string relativePath,
        UiId? parentId = null, Vector3? position = null,
        Vector3? rotation = null)
    {
        var asset = FindPrefabForAsset(relativePath);
        if (asset is null)
            return Fail($"instantiate prefab: '{relativePath}' is not a loaded prefab source");
        return InstantiatePrefab(asset.Id, parentId, position, rotation);
    }

    public CommandResult ApplyPrefabOverrides(UiId nodeId)
    {
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (!TryFindPrefabInstance(nodeId, out var root, out var asset, out var error))
            return Fail(error!);
        if (asset is null)
            return Fail("prefab action: the source file is missing");

        try
        {
            var command = new PrefabStateCommand(
                Document, root, asset, Prefabs, PrefabStateAction.Apply);
            if (!command.CanExecute())
                return Fail("apply prefab: the instance cannot be applied");
            History.Execute(command);
        }
        catch (Exception ex) when (ex is InvalidOperationException or IOException or UnauthorizedAccessException)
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
        if (asset is null)
            return Fail("prefab action: the source file is missing");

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
        // Unpack only strips identity: a native prefab without a managed
        // *.prefab asset must still be unpackable.
        if (!TryFindPrefabInstance(
                nodeId, out var root, out var asset, out var error,
                allowMissingSource: true))
        {
            return Fail(error!);
        }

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
        Log.Info($"Unpacked prefab instance '{asset?.Name ?? root.Name}'");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Returns a localized rejection reason when a normal asset move would break
    /// the active project contract. The scene, its manifest and prefab sources
    /// have dedicated owners; they must not be moved by a generic drag/drop.
    /// </summary>
    public string? GetAssetMoveRejection(string relativePath)
    {
        if (!AssetPathPolicy.TryNormalize(relativePath, out var normalized, out var pathError))
            return NovaStrings.Format(
                "assets.move.invalid", AssetPathPolicy.Describe(pathError));

        if (_sceneStore is { } store)
        {
            if (string.Equals(normalized, store.SceneRelativePath, StringComparison.OrdinalIgnoreCase))
                return NovaStrings.Get("assets.move.protected.scene");
            if (string.Equals(normalized, store.ManifestRelativePath, StringComparison.OrdinalIgnoreCase))
                return NovaStrings.Get("assets.move.protected.manifest");
        }

        if (string.Equals(
                Path.GetExtension(normalized),
                ".prefab",
                StringComparison.OrdinalIgnoreCase))
        {
            return NovaStrings.Get("assets.move.protected.prefab");
        }

        return null;
    }

    public CommandResult RenameAsset(
        AssetCatalog catalog,
        string relativePath,
        string newName)
    {
        ArgumentNullException.ThrowIfNull(catalog);
        ArgumentException.ThrowIfNullOrWhiteSpace(relativePath);
        ArgumentException.ThrowIfNullOrWhiteSpace(newName);
        var record = catalog.FindByRelativePath(relativePath);
        if (record is null)
            return Fail(NovaStrings.Format(
                "assets.operation.not-in-catalog", relativePath));

        var directory = Path.GetDirectoryName(record.RelativePath)?
            .Replace('\\', '/') ?? string.Empty;
        var destination = string.IsNullOrEmpty(directory)
            ? newName.Trim()
            : directory + "/" + newName.Trim();
        return MoveAsset(catalog, relativePath, destination);
    }

    public CommandResult CreateAssetFolder(AssetCatalog catalog, string relativePath)
    {
        ArgumentNullException.ThrowIfNull(catalog);
        ArgumentException.ThrowIfNullOrWhiteSpace(relativePath);
        if (!IsOpen)
            return Fail(NovaStrings.Get("assets.operation.no-project"));
        if (!CanEditScene)
        {
            return IsSavingScene
                ? Fail(NovaStrings.Get("assets.operation.scene-busy"))
                : RejectRuntimeEdit();
        }
        if (!catalog.HasRoot)
            return Fail(NovaStrings.Get("assets.operation.root-unavailable"));

        var command = new CreateAssetFolderCommand(
            catalog, relativePath, Document.ContextId);
        if (!command.CanExecute())
            return Fail(NovaStrings.Format(
                "assets.operation.invalid-target", relativePath));

        try
        {
            History.Execute(command);
        }
        catch (InvalidOperationException ex)
        {
            return Fail(NovaStrings.Format(
                "assets.error.create-folder-failed", ex.Message));
        }

        return CommandResult.Ok(command.RelativePath);
    }

    /// <summary>
    /// Undoable delete through the hidden .nova trash. Assets referenced by the
    /// open document, a prefab source or a scene dependency are rejected.
    /// </summary>
    public CommandResult DeleteAsset(AssetCatalog catalog, string relativePath)
    {
        ArgumentNullException.ThrowIfNull(catalog);
        ArgumentException.ThrowIfNullOrWhiteSpace(relativePath);
        if (GetAssetMoveRejection(relativePath) is { } protectedReason)
            return Fail(protectedReason);
        if (!IsOpen)
            return Fail(NovaStrings.Get("assets.operation.no-project"));
        if (!CanEditScene)
        {
            return IsSavingScene
                ? Fail(NovaStrings.Get("assets.operation.scene-busy"))
                : RejectRuntimeEdit();
        }
        if (!catalog.HasRoot)
            return Fail(NovaStrings.Get("assets.operation.root-unavailable"));

        var record = catalog.FindByRelativePath(relativePath);
        if (record is null)
            return Fail(NovaStrings.Format(
                "assets.operation.not-in-catalog", relativePath));

        var referenced = catalog.Assets.Any(asset =>
            asset.Id != record.Id && asset.Dependencies.Contains(record.Id));
        if (!referenced)
        {
            foreach (var node in Document.AllNodes())
            {
                foreach (var key in AssetReferenceRewriter.ReferenceKeys)
                {
                    if (node.GetProperty(key) is string value
                        && AssetReferenceRewriter.References(value, relativePath))
                    {
                        referenced = true;
                        break;
                    }
                }

                if (referenced)
                    break;
            }
        }

        if (referenced)
            return Fail(NovaStrings.Get("assets.delete.referenced"));

        try
        {
            History.Execute(new DeleteAssetCommand(catalog, record, Document.ContextId));
        }
        catch (InvalidOperationException ex)
        {
            return Fail(NovaStrings.Format("assets.error.delete-failed", ex.Message));
        }

        if (catalog.LastIndexError is { Length: > 0 } indexWarning)
            Log.Warning(NovaStrings.Format("assets.index.warning", indexWarning));
        Log.Info($"Deleted asset {relativePath}");
        return CommandResult.Ok(relativePath);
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
        if (GetAssetMoveRejection(relativePath) is { } protectedReason)
            return Fail(protectedReason);
        if (!IsOpen)
            return Fail(NovaStrings.Get("assets.operation.no-project"));
        if (!CanEditScene)
        {
            return IsSavingScene
                ? Fail(NovaStrings.Get("assets.operation.scene-busy"))
                : RejectRuntimeEdit();
        }
        if (!catalog.HasRoot)
            return Fail(NovaStrings.Get("assets.operation.root-unavailable"));
        var record = catalog.FindByRelativePath(relativePath);
        if (record is null)
            return Fail(NovaStrings.Format(
                "assets.operation.not-in-catalog", relativePath));
        if (!AssetMovePolicy.IsMovableKind(record.Kind))
        {
            return Fail(NovaStrings.Format(
                "assets.move.unsupported-type", record.Kind.ToString()));
        }

        MoveAssetCommand command;
        try
        {
            command = new MoveAssetCommand(
                Document, catalog, record, newRelativePath,
                new IAssetReferenceConsumer[] { new PrefabReferenceConsumer(Prefabs) });
        }
        catch (ArgumentException ex)
        {
            return Fail(NovaStrings.Format("assets.error.move-failed", ex.Message));
        }

        if (command.NewRelativePath == command.OldRelativePath)
            return CommandResult.Ok("unchanged");
        if (!command.CanExecute())
            return Fail(NovaStrings.Format(
                "assets.operation.invalid-target", newRelativePath));

        try
        {
            History.Execute(command);
        }
        catch (InvalidOperationException ex)
        {
            return Fail(NovaStrings.Format("assets.error.move-failed", ex.Message));
        }

        foreach (var change in command.Changes)
        {
            var node = Document.Find(change.NodeId);
            if (node is null || change.IsPrefabOverride) continue;
            PublishProperty(node, change.Key, change.NewValue);
        }

        if (catalog.LastIndexError is { Length: > 0 } indexWarning)
        {
            Log.Warning(NovaStrings.Format("assets.index.warning", indexWarning));
        }

        var rewritten = command.Changes.Count + command.ConsumerChangedCount;
        if (rewritten > 0)
            Log.Info($"Moved asset {command.OldRelativePath} -> {command.NewRelativePath} " +
                     $"({rewritten} reference(s) rewritten)");
        else
            Log.Info($"Moved asset {command.OldRelativePath} -> {command.NewRelativePath}");

        return CommandResult.Ok(command.NewRelativePath);
    }

    private bool TryFindPrefabInstance(
        UiId nodeId,
        out SceneNode root,
        out PrefabAsset? asset,
        out string? error,
        bool allowMissingSource = false)
    {
        root = null!;
        asset = null;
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
        if (source is null && !allowMissingSource)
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
            if (candidate.ContextId != candidateSession)
                throw new InvalidOperationException(
                    "scene factory returned a document with a foreign session context");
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
                candidate, _viewportFrameSource, Selection, Log, ReportError);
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

        // Copy/paste operate on detached subtree snapshots so the clipboard
        // survives selection changes and scene switches. Paste is one undoable
        // composite, matching Duplicate's history granularity.
        Router.Register(new CommandDescriptor(
            NovaCommandIds.CopyNode, "Copy Entity",
            () => IsOpen && Selection.SelectedIds.Count > 0,
            () => CopySelectedNodes(), "Ctrl+C"));

        Router.Register(new CommandDescriptor(
            NovaCommandIds.PasteNode, "Paste Entity",
            () => IsOpen && CanEditScene && _nodeClipboard.Count > 0,
            () => PasteNodes(), "Ctrl+V"));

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
            return Fail("No open scene.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node || ReferenceEquals(node, Document.Root))
            return Fail("The node cannot be moved.");
        if (node.Parent is null)
            return Fail("The node is not attached.");

        var parent = newParentId is { } parentId
            ? Document.Find(parentId)
            : Document.Root;
        if (parent is null)
            return Fail("The target parent is unavailable.");
        if (ReferenceEquals(node, parent) || node.IsAncestorOf(parent))
            return Fail("A node cannot be moved into its own subtree.");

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
            return Fail("No open scene.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node || ReferenceEquals(node, Document.Root))
            return Fail("The node cannot be deleted.");
        if (node.Parent is not { } parent)
            return Fail("The node is not attached.");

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
            return Fail("No open scene.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node || ReferenceEquals(node, Document.Root))
            return Fail("The node cannot be duplicated.");
        if (node.Parent is not { } parent)
            return Fail("The node is not attached.");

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

    /// <summary>
    /// Copies the selected subtree roots into a detached clipboard. A child
    /// whose ancestor is also selected is skipped so a multi-selection of a
    /// hierarchy is not duplicated twice.
    /// </summary>
    public CommandResult CopySelectedNodes()
    {
        if (!IsOpen)
            return Fail("No open scene.");

        var roots = SelectedSubtreeRoots();
        if (roots.Count == 0)
            return Fail("No entity is selected.");

        _nodeClipboard.Clear();
        foreach (var node in roots)
            _nodeClipboard.Add(SceneNodeCloner.CloneWithNewIds(node));
        var noun = roots.Count == 1 ? "entity" : "entities";
        Log.Info($"Copied {roots.Count} {noun}");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Pastes the clipboard as siblings after the active node (or under the
    /// root when nothing is selected). All pasted roots are one undo entry.
    /// </summary>
    public CommandResult PasteNodes()
    {
        if (!IsOpen)
            return Fail("No open scene.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (_nodeClipboard.Count == 0)
            return Fail("The clipboard is empty.");

        var active = Selection.SelectedId is { } id ? Document.Find(id) : null;
        var parent = active?.Parent ?? Document.Root;
        var index = active is not null && !ReferenceEquals(active, Document.Root)
            ? parent.IndexOf(active) + 1
            : parent.Children.Count;

        var commands = new List<IUndoableCommand>(_nodeClipboard.Count);
        var pasted = new List<UiId>(_nodeClipboard.Count);
        foreach (var snapshot in _nodeClipboard)
        {
            var clone = SceneNodeCloner.CloneWithNewIds(snapshot);
            commands.Add(new AddNodeCommand(Document, parent, clone, index++));
            pasted.Add(clone.Id);
        }

        var label = pasted.Count == 1 ? "Paste Entity" : "Paste Entities";
        History.Execute(new CompositeCommand(label, Document.ContextId, commands));
        Selection.SetSelection(pasted, pasted[0]);
        RaiseStructureChanged();
        PublishSelection();
        Log.Info($"Pasted {pasted.Count} {(pasted.Count == 1 ? "entity" : "entities")}");
        return CommandResult.Ok();
    }

    private List<SceneNode> SelectedSubtreeRoots()
    {
        var selected = new HashSet<UiId>(Selection.SelectedIds);
        selected.Remove(Document.Root.Id);
        var roots = new List<SceneNode>();
        foreach (var id in Selection.SelectedIds)
        {
            if (Document.Find(id) is not { } node || ReferenceEquals(node, Document.Root))
                continue;
            var nested = false;
            for (var ancestor = node.Parent; ancestor is not null; ancestor = ancestor.Parent)
            {
                if (selected.Contains(ancestor.Id))
                {
                    nested = true;
                    break;
                }
            }
            if (!nested)
                roots.Add(node);
        }
        return roots;
    }

    /// <summary>
    /// Number of independent subtree roots in the current selection. Nested
    /// children collapse into their selected ancestor, so this is the count the
    /// align/distribute gates must use instead of raw selected-id count.
    /// </summary>
    public int SelectedSubtreeRootCount => SelectedSubtreeRoots().Count;

    /// <summary>
    /// True when the selection has at least two subtree roots and the active
    /// node resolves to one of them. Align-to-active commands use this so menus
    /// and the palette never advertise an operation that must reject.
    /// </summary>
    public bool CanAlignToActive
    {
        get
        {
            var roots = SelectedSubtreeRoots();
            return roots.Count >= 2 && ActiveSubtreeRoot(roots) is not null;
        }
    }

    /// <summary>
    /// Aligns the selected subtree roots along one world axis using their world
    /// AABB edges/centres (falling back to pivots when bounds are unavailable).
    /// Only position properties that actually differ are committed, and every
    /// node shares a single undo entry so align/undo is one history step.
    /// </summary>
    public CommandResult AlignSelection(
        SelectionAlignAxis axis,
        SelectionAlignMode mode,
        string label)
    {
        if (!TryValidateSelectionTransformEdit(out var rejection))
            return rejection;

        var roots = SelectedSubtreeRoots();
        if (roots.Count < 2)
            return Fail(NovaStrings.Get("viewport.align.requires-two"));

        return ApplySelectionTransforms(
            SelectionAlignment.Plan(roots, axis, mode,
                SelectionMeshBoundsProvider),
            label,
            NovaStrings.Get("viewport.align.unchanged"));
    }

    /// <summary>
    /// Aligns every selected subtree root to the active object's world AABB
    /// edge/centre instead of to the combined selection box. The active object
    /// stays fixed, matching Blender's "Align Objects" and Unity's "Align
    /// Selected Objects to Active". When the active node is a descendant of a
    /// selected root that root is used, because moving the parent is what
    /// actually moves the active object.
    /// </summary>
    public CommandResult AlignSelectionToActive(
        SelectionAlignAxis axis,
        SelectionAlignMode mode,
        string label)
    {
        if (!TryValidateSelectionTransformEdit(out var rejection))
            return rejection;

        var roots = SelectedSubtreeRoots();
        if (roots.Count < 2)
            return Fail(NovaStrings.Get("viewport.align.requires-two"));

        var active = ActiveSubtreeRoot(roots);
        if (active is null)
            return Fail(NovaStrings.Get("viewport.align.requires-active"));

        var targets = SelectionAlignment.Plan(roots, axis, mode,
            SelectionMeshBoundsProvider, active);
        if (targets.Count == 0)
            return Fail(NovaStrings.Get("viewport.align.requires-active"));

        return ApplySelectionTransforms(
            targets, label, NovaStrings.Get("viewport.align.unchanged"));
    }

    /// <summary>
    /// Aligns every selected subtree root's world rotation to the active object's
    /// world rotation while keeping its position and scale. The active object
    /// stays fixed, mirroring Unity's "Align Rotation to Active" and Unreal's
    /// rotation snap. Nodes without rotation properties are left untouched so
    /// the operation never fabricates transform data.
    /// </summary>
    public CommandResult AlignSelectionRotationToActive(string label)
    {
        if (!TryValidateSelectionTransformEdit(out var rejection))
            return rejection;

        var roots = SelectedSubtreeRoots();
        if (roots.Count < 2)
            return Fail(NovaStrings.Get("viewport.align.requires-two"));

        var active = ActiveSubtreeRoot(roots);
        if (active is null)
            return Fail(NovaStrings.Get("viewport.align.requires-active"));

        var targets = SelectionRotationAlignment.Plan(roots, active);
        if (targets.Count == 0)
            return Fail(NovaStrings.Get("viewport.align.requires-active"));

        return ApplySelectionTransforms(
            targets, label,
            NovaStrings.Get("viewport.align.rotation-unchanged"),
            RotationKeys, 3);
    }

    /// <summary>
    /// Moves the whole selection so its combined world AABB centre lands on the
    /// viewport 3D cursor, preserving relative layout as one undo entry. Bounds
    /// come from real meshes when available and fall back to component metadata
    /// or pivots, matching the rest of the align toolset.
    /// </summary>
    public CommandResult AlignSelectionToCursor(Vector3 cursor, string label)
    {
        if (!TryValidateSelectionTransformEdit(out var rejection))
            return rejection;

        var roots = SelectedSubtreeRoots();
        if (roots.Count == 0)
            return Fail(NovaStrings.Get("viewport.align.cursor.requires-selection"));

        return ApplySelectionTransforms(
            SelectionCursorAlignment.Plan(
                roots, cursor, SelectionMeshBoundsProvider),
            label,
            NovaStrings.Get("viewport.align.cursor.unchanged"));
    }

    /// <summary>
    /// Resolves the active selection to the supplied subtree root that owns it.
    /// Returns null when nothing usable is selected, so callers can reject the
    /// command instead of silently aligning to an arbitrary object.
    /// </summary>
    private SceneNode? ActiveSubtreeRoot(IReadOnlyList<SceneNode> roots)
    {
        if (Selection.SelectedId is not { } activeId)
            return null;
        for (var node = Document.Find(activeId); node is not null;
             node = node.Parent)
        {
            foreach (var root in roots)
            {
                if (root.Id == node.Id)
                    return root;
            }
        }
        return null;
    }

    /// <summary>
    /// Distributes three or more subtree roots along one world axis. The
    /// extreme objects stay fixed and the intermediate ones are moved so their
    /// centres are evenly spaced or the gaps between bounds are equal, matching
    /// the Align/Distribute toolset of mainstream DCC editors.
    /// </summary>
    public CommandResult DistributeSelection(
        SelectionAlignAxis axis,
        SelectionDistributeMode mode,
        string label)
    {
        if (!TryValidateSelectionTransformEdit(out var rejection))
            return rejection;

        var roots = SelectedSubtreeRoots();
        if (roots.Count < 3)
            return Fail(NovaStrings.Get("viewport.distribute.requires-three"));

        return ApplySelectionTransforms(
            SelectionDistribution.Plan(roots, axis, mode,
                SelectionMeshBoundsProvider),
            label,
            NovaStrings.Get("viewport.distribute.unchanged"));
    }

    private bool TryValidateSelectionTransformEdit(out CommandResult rejection)
    {
        if (!IsOpen)
        {
            rejection = Fail("No open scene.");
            return false;
        }
        if (!CanEditScene)
        {
            rejection = IsSavingScene
                ? Fail("edit rejected: scene save is in progress")
                : RejectRuntimeEdit();
            return false;
        }
        rejection = default;
        return true;
    }

    private static readonly string[] PositionKeys =
        ["position.x", "position.y", "position.z"];
    private static readonly string[] RotationKeys =
        ["rotation.x", "rotation.y", "rotation.z"];

    /// <summary>
    /// Applies a planned set of world translations as one composite undo entry.
    /// The plan already contains world-transformed snapshots, so unchanged or
    /// missing position properties are skipped instead of writing stale data.
    /// </summary>
    private CommandResult ApplySelectionTransforms(
        IReadOnlyList<SelectionAlignTarget> targets,
        string label,
        string unchangedMessage)
        => ApplySelectionTransforms(
            targets, label, unchangedMessage, PositionKeys, 0);

    private CommandResult ApplySelectionTransforms(
        IReadOnlyList<SelectionAlignTarget> targets,
        string label,
        string unchangedMessage,
        IReadOnlyList<string> keys,
        int firstIndex)
    {
        var commands = new List<IUndoableCommand>();
        foreach (var target in targets)
        {
            for (var index = 0; index < keys.Count; index++)
            {
                var transformIndex = firstIndex + index;
                if (!target.Transform.HasProperty(transformIndex))
                    continue;
                var key = keys[index];
                var oldValue = target.Node.GetProperty(key);
                var newValue = target.Transform[transformIndex];
                if (Equals(oldValue, newValue))
                    continue;
                commands.Add(new EditPropertyCommand(
                    Document, target.Node, key, newValue,
                    (id, propertyKey, applied) =>
                        UiState.Set(id, $"property.{propertyKey}", applied),
                    LogProjectionFailure));
            }
        }

        if (commands.Count == 0)
            return CommandResult.Ok(unchangedMessage);

        History.Execute(new CompositeCommand(label, Document.ContextId, commands));
        return CommandResult.Ok();
    }

    private static readonly string[] SimilarAssetKeys = ["sprite.asset", "mesh.asset"];

    /// <summary>
    /// Selects every entity that shares the active entity's type, component
    /// contract set and primary asset reference. This is intentionally a
    /// structural match: it never guesses at visual similarity or material
    /// equivalence that the managed model cannot prove.
    /// </summary>
    public CommandResult SelectSimilar()
    {
        if (!IsOpen)
            return Fail("No open scene.");
        if (Selection.SelectedId is not { } activeId
            || Document.Find(activeId) is not { } active
            || ReferenceEquals(active, Document.Root))
        {
            return Fail(NovaStrings.Get("viewport.select-similar.requires-selection"));
        }

        var matched = Document.Root.Descendants()
            .Where(node => ReferenceEquals(node, active) || IsSimilar(active, node))
            .Select(node => node.Id)
            .ToList();
        if (!matched.Contains(activeId))
            matched.Insert(0, activeId);

        Selection.SetSelection(matched, activeId);
        PublishSelection();
        Log.Info(matched.Count == 1
            ? "Select Similar: no matching entity"
            : $"Select Similar: {matched.Count} entities");
        return CommandResult.Ok();
    }

    private static bool IsSimilar(SceneNode active, SceneNode candidate)
    {
        if (candidate.Id == active.Id)
            return true;
        if (!string.Equals(active.Type, candidate.Type, StringComparison.Ordinal))
            return false;
        if (active.Components.Count != candidate.Components.Count)
            return false;
        var components = new HashSet<string>(active.Components, StringComparer.Ordinal);
        if (candidate.Components.Any(component => !components.Contains(component)))
            return false;

        foreach (var key in SimilarAssetKeys)
        {
            var hasActive = active.HasProperty(key);
            var hasCandidate = candidate.HasProperty(key);
            if (hasActive != hasCandidate)
                return false;
            if (!hasActive)
                continue;
            var activeValue = active.GetProperty(key) as string;
            var candidateValue = candidate.GetProperty(key) as string;
            if (!string.Equals(activeValue, candidateValue, StringComparison.Ordinal))
                return false;
        }

        return true;
    }

    /// <summary>Renames a node through the undo stack (F2 / context menu).</summary>
    public CommandResult RenameNode(UiId nodeId, string name)
    {
        if (!IsOpen)
            return Fail("No open scene.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node)
            return Fail("The node is unavailable.");
        if (string.IsNullOrWhiteSpace(name))
            return Fail("A name is required.");
        if (string.Equals(node.Name, name.Trim(), StringComparison.Ordinal))
            return CommandResult.Ok();

        History.Execute(new RenameNodeCommand(Document, node, name));
        RaiseStructureChanged();
        PublishSelection();
        return CommandResult.Ok();
    }

    /// <summary>
    /// Adds an entity through the undo stack. An optional sprite path seeds the
    /// asset reference so an asset drop is one real scene transaction. A
    /// position/rotation seeds the managed transform (surface placement), and
    /// an explicit parent overrides the current selection for root-level
    /// creation.
    /// </summary>
    public CommandResult AddEntity(string? spriteAsset = null,
        Vector3? position = null, Vector3? rotation = null,
        UiId? parentId = null)
    {
        if (!IsOpen)
            return Fail("Add entity rejected: no project is open.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        string? normalizedSpriteAsset = null;
        if (spriteAsset is not null &&
            !TryNormalizeSpriteAssetPath(spriteAsset, out normalizedSpriteAsset, out var pathError))
        {
            return Fail(pathError ?? NovaStrings.Get("sprite.asset.invalid"));
        }

        SceneNode parent;
        if (parentId is { } explicitParentId)
        {
            if (Document.Find(explicitParentId) is not { } explicitParent)
                return Fail($"add entity: parent '{explicitParentId}' no longer exists");
            parent = explicitParent;
        }
        else
        {
            var selected = Selection.SelectedId is { } id ? Document.Find(id) : null;
            parent = selected ?? Document.Root;
        }

        var name = $"Entity {_newNodeCounter++:D2}";
        var node = SceneNodeSchema.CreateNode(
            new UiId($"entity.{Guid.NewGuid():N}"),
            name,
            "Entity");
        if (!string.IsNullOrWhiteSpace(normalizedSpriteAsset))
            node.SetProperty("sprite.asset", normalizedSpriteAsset);
        if (position is { } placement)
        {
            // The scene projection carries position/rotation/scale, so a picked
            // surface point can seed the entity without a second edit.
            node.SetProperty("position.x", (double)placement.X);
            node.SetProperty("position.y", (double)placement.Y);
            node.SetProperty("position.z", (double)placement.Z);
        }
        if (rotation is { } orientation)
        {
            node.SetProperty("rotation.x", (double)orientation.X);
            node.SetProperty("rotation.y", (double)orientation.Y);
            node.SetProperty("rotation.z", (double)orientation.Z);
        }

        IUndoableCommand command = new AddNodeCommand(Document, parent, node);
        if (spriteAsset is not null)
            command = new CompositeCommand("Add Entity", Document.ContextId, [command]);
        History.Execute(command);
        Selection.Select(node.Id);
        RaiseStructureChanged();
        Log.Info($"Added {name} under {parent.Name}");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Assigns the browser selection to the current hierarchy selection using the
    /// same validated/undoable property path as a drag/drop. This is the
    /// keyboard-accessible alternative to pointer-only asset consumption.
    /// </summary>
    public CommandResult AssignAssetToSelection(string relativePath)
    {
        if (Selection.SelectedId is not { } selectedId)
            return Fail(NovaStrings.Get("assets.assign.no-selection"));
        return AssignAsset(selectedId, relativePath);
    }

    /// <summary>
    /// True when an asset kind has an entity binding in the native scene
    /// contract. The asset browser and the hierarchy drag cursor use this so
    /// they never offer an assignment that <see cref="AssignAsset"/> would only
    /// reject after the click.
    /// </summary>
    public bool CanAssignAsset(string relativePath)
    {
        var record = AssetCatalog?.FindByRelativePath(relativePath);
        var kind = record?.Kind ?? AssetCatalog.Classify(relativePath);
        return TryRouteAssetKind(kind, out _, out _);
    }

    /// <summary>
    /// True when a dropped asset can seed a new entity. Material overrides bind
    /// to an existing Mesh contract, so they are assign-only and never create a
    /// standalone entity; the viewport drop cursor reflects that distinction.
    /// </summary>
    public bool CanCreateEntityFromAsset(string relativePath)
    {
        var record = AssetCatalog?.FindByRelativePath(relativePath);
        var kind = record?.Kind ?? AssetCatalog.Classify(relativePath);
        return TryRouteAssetKind(kind, out _, out var key)
            && !string.Equals(key, "mesh.material", StringComparison.Ordinal);
    }

    /// <summary>
    /// Resolves an Asset Browser path to the loaded prefab source it names.
    /// Prefabs live in <see cref="Prefabs"/>, keyed by full source path, so the
    /// drop path and the prefab catalog must agree on the file identity rather
    /// than trusting the asset kind alone.
    /// </summary>
    public PrefabAsset? FindPrefabForAsset(string relativePath)
    {
        if (string.IsNullOrWhiteSpace(relativePath) || AssetCatalog is not { } catalog)
            return null;

        var record = catalog.FindByRelativePath(relativePath);
        var fullPath = record?.FullPath
            ?? Path.Combine(catalog.RootPath, relativePath.Replace('\\', '/').TrimStart('/'));
        string target;
        try
        {
            target = Path.GetFullPath(fullPath);
        }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException
                                       or PathTooLongException)
        {
            return null;
        }

        return Prefabs.Prefabs.FirstOrDefault(prefab =>
            !string.IsNullOrEmpty(prefab.FullPath)
            && string.Equals(
                SafeFullPath(prefab.FullPath), target,
                StringComparison.OrdinalIgnoreCase));
    }

    /// <summary>True when an asset drop would instantiate a prefab subtree.</summary>
    public bool CanInstantiatePrefabAsset(string relativePath)
        => FindPrefabForAsset(relativePath) is { MissingSource: false };

    /// <summary>
    /// True when a dropped asset can land in the scene as a new root entity:
    /// component-bearing assets create one entity, prefab assets instantiate
    /// their subtree, and material overrides remain assign-only.
    /// </summary>
    public bool CanPlaceAsset(string relativePath)
        => CanInstantiatePrefabAsset(relativePath)
           || CanCreateEntityFromAsset(relativePath);

    private static string SafeFullPath(string path)
    {
        try
        {
            return Path.GetFullPath(path);
        }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException
                                       or PathTooLongException)
        {
            return path;
        }
    }

    /// <summary>
    /// Single source of truth for "this asset kind maps to an entity
    /// component". Both the capability query and the assign/add paths use it so
    /// the UI gate cannot drift from the transaction routing.
    /// </summary>
    private static bool TryRouteAssetKind(
        AssetKind kind,
        out string componentType,
        out string key)
    {
        switch (kind)
        {
            case AssetKind.Image:
                componentType = SceneComponentTypes.Sprite;
                key = "sprite.asset";
                return true;
            case AssetKind.Mesh:
                componentType = SceneComponentTypes.Mesh;
                key = "mesh.asset";
                return true;
            case AssetKind.Script:
                componentType = SceneComponentTypes.Script;
                key = "script.asset";
                return true;
            case AssetKind.Material:
                // Material binds to the entity's Mesh contract; it does not
                // create a standalone entity and cannot replace mesh.asset.
                componentType = SceneComponentTypes.Mesh;
                key = "mesh.material";
                return true;
            default:
                componentType = string.Empty;
                key = string.Empty;
                return false;
        }
    }

    /// <summary>
    /// Applies an asset drop to one explicit node, choosing the component
    /// contract and property from the asset kind. The hierarchy drop and the
    /// keyboard assign path share this routing so a mesh can never land in the
    /// sprite slot just because the pointer targeted an entity.
    /// </summary>
    public CommandResult AssignAsset(UiId nodeId, string relativePath)
    {
        if (!IsOpen)
            return Fail("Assign asset rejected: no project is open.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node)
            return Fail($"assign asset: node '{nodeId}' no longer exists");

        var record = AssetCatalog?.FindByRelativePath(relativePath);
        var kind = record?.Kind ?? AssetCatalog.Classify(relativePath);
        if (!TryRouteAssetKind(kind, out var componentType, out var key))
        {
            return Fail(NovaStrings.Format(
                "assets.assign.unsupported", kind.ToString()));
        }

        // Dropping an asset on the scene root means "add this to the scene",
        // the same outcome as dropping on empty hierarchy space. Creating the
        // entity here keeps root-row drops consistent for every assignable
        // kind instead of failing only for mesh and script.
        if (ReferenceEquals(node, Document.Root))
            return AddEntityFromAsset(relativePath, node.Id);

        if (string.Equals(componentType, SceneComponentTypes.Sprite, StringComparison.Ordinal))
            return AssignSpriteAsset(nodeId, relativePath);
        if (string.Equals(key, "mesh.material", StringComparison.Ordinal))
            return AssignMaterialAsset(nodeId, relativePath);
        if (string.Equals(componentType, SceneComponentTypes.Mesh, StringComparison.Ordinal))
            return AssignMeshAsset(nodeId, relativePath);
        return AssignComponentAsset(nodeId, componentType, key, relativePath);
    }

    /// <summary>
    /// Creates one entity from a dropped asset, using the contract that matches
    /// the asset kind. Image drops keep the Sprite default; script and mesh
    /// drops replace it so the new entity never carries an unrequested, empty
    /// sprite card. Without an explicit parent the new entity is added under
    /// the current selection, matching the keyboard Add Entity path.
    /// </summary>
    public CommandResult AddEntityFromAsset(string relativePath,
        UiId? parentId = null, Vector3? position = null,
        Vector3? rotation = null)
    {
        if (!IsOpen)
            return Fail("Add entity rejected: no project is open.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var record = AssetCatalog?.FindByRelativePath(relativePath);
        var kind = record?.Kind ?? AssetCatalog.Classify(relativePath);
        if (!TryRouteAssetKind(kind, out var componentType, out var key))
        {
            return Fail(NovaStrings.Format(
                "assets.assign.unsupported", kind.ToString()));
        }

        if (string.Equals(key, "mesh.material", StringComparison.Ordinal))
        {
            // A Material override needs an existing Mesh contract to bind to;
            // fabricating a Mesh here would invent a placeholder mesh path.
            return Fail(NovaStrings.Get("assets.assign.material-requires-mesh"));
        }

        if (!AssetReferenceValidator.TryValidate(
                key, relativePath, AssetCatalog, out var normalized, out var error))
        {
            return Fail(error ?? $"add entity: invalid path for '{key}'");
        }

        SceneNode parent;
        if (parentId is { } explicitParentId)
        {
            if (Document.Find(explicitParentId) is not { } explicitParent)
                return Fail($"add entity: parent '{explicitParentId}' no longer exists");
            parent = explicitParent;
        }
        else
        {
            var selected = Selection.SelectedId is { } id ? Document.Find(id) : null;
            parent = selected ?? Document.Root;
        }
        var name = $"Entity {_newNodeCounter++:D2}";
        var node = SceneNodeSchema.CreateNode(
            new UiId($"entity.{Guid.NewGuid():N}"),
            name,
            "Entity");
        if (!string.Equals(componentType, SceneComponentTypes.Sprite, StringComparison.Ordinal))
        {
            node.DetachComponent(SceneComponentTypes.Sprite);
            foreach (var definition in SceneNodeSchema.DefinitionsFor(SceneComponentTypes.Sprite))
                node.RemoveProperty(definition.Key);
            node.AttachComponent(componentType);
            SceneNodeSchema.ApplyDefaults(node, componentType);
        }
        node.SetProperty(key, normalized);
        if (position is { } placement)
        {
            node.SetProperty("position.x", (double)placement.X);
            node.SetProperty("position.y", (double)placement.Y);
            node.SetProperty("position.z", (double)placement.Z);
        }
        if (rotation is { } orientation)
        {
            node.SetProperty("rotation.x", (double)orientation.X);
            node.SetProperty("rotation.y", (double)orientation.Y);
            node.SetProperty("rotation.z", (double)orientation.Z);
        }

        History.Execute(new AddNodeCommand(Document, parent, node));
        Selection.Select(node.Id);
        RaiseStructureChanged();
        Log.Info($"Added {name} from {normalized}");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Assigns an asset to one component property, adding the owning component
    /// in the same undo entry when the node does not carry it yet.
    /// </summary>
    private CommandResult AssignComponentAsset(
        UiId nodeId,
        string componentType,
        string key,
        string relativePath)
    {
        if (!AssetReferenceValidator.TryValidate(
                key, relativePath, AssetCatalog, out var normalized, out var error))
        {
            return Fail(error ?? $"assign asset: invalid path for '{key}'");
        }

        var node = Document.Find(nodeId);
        if (node is null)
            return Fail($"assign asset: node '{nodeId}' no longer exists");

        var added = !node.HasComponent(componentType);
        var commands = new List<IUndoableCommand>();
        if (added)
            commands.Add(new AddComponentCommand(Document, node, componentType));
        commands.Add(new EditPropertyCommand(
            Document, node, key, normalized,
            (id, propertyKey, value) => UiState.Set(id, $"property.{propertyKey}", value),
            LogProjectionFailure,
            allowMissing: added));

        var composite = new CompositeCommand(
            added ? $"Assign {componentType}" : $"Assign {componentType} Asset",
            Document.ContextId,
            commands);
        if (!composite.CanExecute())
            return CommandResult.Ok("unchanged");
        try
        {
            History.Execute(composite);
        }
        catch (InvalidOperationException ex)
        {
            return Fail($"assign asset: {ex.Message}");
        }

        if (added)
            RaiseStructureChanged();
        PublishSelection();
        Log.Info($"{node.Name}.{key} = {normalized}");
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
            return Fail("Assign sprite rejected: no project is open.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (!TryNormalizeSpriteAssetPath(relativePath, out var normalized, out var pathError))
            return Fail(pathError ?? NovaStrings.Get("sprite.asset.invalid"));

        var node = Document.Find(nodeId);
        if (node is null)
            return Fail($"assign sprite: node '{nodeId}' no longer exists");
        if (ReferenceEquals(node, Document.Root))
            return AddEntity(normalized);

        var commands = new List<IUndoableCommand>();
        var addedSprite = !node.HasComponent(SceneComponentTypes.Sprite);
        if (addedSprite)
            commands.Add(new AddComponentCommand(Document, node, SceneComponentTypes.Sprite));
        commands.Add(new EditPropertyCommand(
            Document, node, "sprite.asset", normalized,
            (id, key, value) => UiState.Set(id, $"property.{key}", value),
            LogProjectionFailure,
            allowMissing: addedSprite));

        var composite = new CompositeCommand("Assign Sprite", Document.ContextId, commands);
        if (!composite.CanExecute())
            return CommandResult.Ok("unchanged");
        try
        {
            History.Execute(composite);
        }
        catch (InvalidOperationException ex)
        {
            return Fail($"assign sprite: {ex.Message}");
        }

        if (addedSprite)
            RaiseStructureChanged();
        PublishSelection();
        Log.Info($"{node.Name}.sprite.asset = {normalized}");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Assigns a mesh asset to an entity through the canonical Mesh contract.
    /// A plain entity gets a Mesh component as part of the same undo entry;
    /// legacy nodes that still carry the MeshRenderer alias keep their single
    /// authoring key instead of growing a second mesh component.
    /// </summary>
    public CommandResult AssignMeshAsset(UiId nodeId, string relativePath)
    {
        if (!IsOpen)
            return Fail("Assign mesh rejected: no project is open.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var node = Document.Find(nodeId);
        if (node is null)
            return Fail($"assign mesh: node '{nodeId}' no longer exists");
        if (ReferenceEquals(node, Document.Root))
            return Fail("assign mesh: the scene root cannot own a mesh component");

        var hasMesh = node.HasComponent(SceneComponentTypes.Mesh);
        var hasRenderer = node.HasComponent(SceneComponentTypes.MeshRenderer);
        // Mesh is canonical whenever it is attached; the legacy renderer alias
        // is only used when it is the sole mesh contract on the node.
        var key = hasMesh
            ? "mesh.asset"
            : hasRenderer ? "meshRenderer.mesh" : "mesh.asset";
        if (!AssetReferenceValidator.TryValidate(
                key, relativePath, AssetCatalog, out var normalized, out var error))
        {
            return Fail(error ?? $"assign mesh: invalid path for '{key}'");
        }

        var addedMesh = !hasMesh && !hasRenderer;
        var commands = new List<IUndoableCommand>();
        if (addedMesh)
            commands.Add(new AddComponentCommand(Document, node, SceneComponentTypes.Mesh));
        commands.Add(new EditPropertyCommand(
            Document, node, key, normalized,
            (id, propertyKey, value) => UiState.Set(id, $"property.{propertyKey}", value),
            LogProjectionFailure,
            allowMissing: addedMesh));

        var composite = new CompositeCommand(
            addedMesh ? "Assign Mesh" : "Assign Mesh Asset",
            Document.ContextId,
            commands);
        if (!composite.CanExecute())
            return CommandResult.Ok("unchanged");
        try
        {
            History.Execute(composite);
        }
        catch (InvalidOperationException ex)
        {
            return Fail($"assign mesh: {ex.Message}");
        }

        if (addedMesh)
            RaiseStructureChanged();
        PublishSelection();
        Log.Info($"{node.Name}.{key} = {normalized}");
        return CommandResult.Ok();
    }

    /// <summary>
    /// Assigns a Material asset as a per-entity override on an existing Mesh
    /// contract. The runtime resolves the committed material and binds it to
    /// every span of the entity's mesh; the mesh's imported slots remain the
    /// fallback when the override is cleared.
    /// </summary>
    public CommandResult AssignMaterialAsset(UiId nodeId, string relativePath)
    {
        if (!IsOpen)
            return Fail("Assign material rejected: no project is open.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();

        var node = Document.Find(nodeId);
        if (node is null)
            return Fail($"assign material: node '{nodeId}' no longer exists");
        if (ReferenceEquals(node, Document.Root))
            return Fail(NovaStrings.Get("assets.assign.material-requires-mesh"));

        // Only the canonical Mesh contract owns the material row; the legacy
        // MeshRenderer alias has no native material projection. Fabricating or
        // implicitly upgrading a Mesh here would invent authoring state.
        if (!node.HasComponent(SceneComponentTypes.Mesh))
            return Fail(NovaStrings.Get("assets.assign.material-requires-mesh"));

        var key = "mesh.material";
        if (!AssetReferenceValidator.TryValidate(
                key, relativePath, AssetCatalog, out var normalized, out var error))
        {
            return Fail(error ?? $"assign material: invalid path for '{key}'");
        }

        return TryEditProperty(nodeId, key, normalized, Document, node);
    }

    /// <summary>
    /// Assigns an asset to one explicit property instead of inferring the target
    /// from the asset kind. Inspector asset slots use this so Browse on a Script
    /// row can never overwrite a Sprite reference.
    /// </summary>
    public CommandResult AssignAssetToProperty(UiId nodeId, string key, string relativePath)
    {
        if (!IsOpen)
            return Fail("Assign asset rejected: no project is open.");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node)
            return Fail($"assign asset: node '{nodeId}' no longer exists");
        if (string.Equals(key, "sprite.asset", StringComparison.Ordinal))
            return AssignSpriteAsset(nodeId, relativePath);
        if (!AssetReferenceRewriter.IsReferenceKey(key))
            return Fail($"assign asset: '{key}' is not an asset reference property");

        if (!AssetReferenceValidator.TryValidate(
                key, relativePath, AssetCatalog, out var normalized, out var error))
        {
            return Fail(error ?? $"assign asset: invalid path for '{key}'");
        }

        return TryEditProperty(nodeId, key, normalized, Document, node);
    }

    /// <summary>
    /// Applies copied component values as one composite undo entry. Values are
    /// validated against the same asset/reference rules as a normal edit before
    /// the command is recorded.
    /// </summary>
    public CommandResult ApplyComponentValues(
        UiId nodeId,
        string componentType,
        IReadOnlyDictionary<string, object?> values)
    {
        if (!IsOpen)
            return Fail("paste component rejected: no project is open");
        if (!CanEditScene)
            return IsSavingScene ? Fail("edit rejected: scene save is in progress") : RejectRuntimeEdit();
        if (Document.Find(nodeId) is not { } node)
            return Fail($"paste component: node '{nodeId}' no longer exists");
        if (!node.HasComponent(componentType))
            return Fail($"paste component: '{componentType}' is not attached");

        var commands = new List<IUndoableCommand>();
        foreach (var definition in SceneNodeSchema.DefinitionsFor(componentType))
        {
            if (!values.TryGetValue(definition.Key, out var input))
                continue;

            if (AssetReferenceRewriter.IsReferenceKey(definition.Key))
            {
                if (!AssetReferenceValidator.TryValidate(
                        definition.Key, input, AssetCatalog, out var normalized, out var error))
                {
                    return Fail(error ?? $"paste component: invalid asset for '{definition.Key}'");
                }
                input = normalized;
            }

            if (Equals(node.GetProperty(definition.Key), input))
                continue;

            commands.Add(new EditPropertyCommand(
                Document,
                node,
                definition.Key,
                input,
                (id, key, applied) => UiState.Set(id, $"property.{key}", applied),
                LogProjectionFailure,
                allowMissing: false));
        }

        if (commands.Count == 0)
            return CommandResult.Ok("unchanged");

        var label = NovaStrings.TryGet("inspector.component.paste", out var localized)
            ? localized
            : $"Paste {componentType}";
        History.Execute(new CompositeCommand(label, Document.ContextId, commands));
        Log.Info($"{node.Name}: pasted {componentType}");
        return CommandResult.Ok();
    }

    private bool TryNormalizeSpriteAssetPath(string input, out string normalized, out string? error)
    {
        if (!AssetReferenceValidator.TryValidate(
                "sprite.asset", input, AssetCatalog, out normalized, out error))
        {
            return false;
        }

        var definition = SceneNodeSchema.DefinitionsFor(SceneComponentTypes.Sprite)
            .Single(property => property.Key == "sprite.asset");
        if (!definition.TryCoerce(normalized, out var value, out error))
            return false;

        normalized = value as string ?? string.Empty;
        return true;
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
        // Deserialization starts a fresh document revision counter. A clean
        // sidecar establishes a new baseline at that counter instead of comparing
        // it with the previous session's persisted revision.
        _lastSavedSceneRevision = snapshot is { NeedsNativeResync: false }
            ? Document.Revision : null;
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
        long? nativeRevision = null;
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

            nativeCommitted = true;
            var native = store.ReadNativeRevision()
                ?? throw new InvalidDataException("native save did not publish a content revision");
            nativeRevision = native.Revision;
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
            _lastSavedSceneRevision = revision;
            HasUnsavedScene = Document.Revision != revision;
            return new SceneSaveResult(true, true, true, revision, native.Revision);
        }
        catch (Exception ex)
        {
            return new SceneSaveResult(false, managedCommitted, nativeCommitted,
                revision, nativeRevision, ex.Message);
        }
        finally
        {
            // Publish the final dirty state before notifying waiters that the save
            // ended. A concurrent model edit must never leave a clean badge on a
            // document that changed mid-save.
            HasUnsavedScene = _lastSavedSceneRevision != Document.Revision;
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
        if (AffectsStructure(e.Command))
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
        if (AffectsStructure(e.Command))
        {
            RaiseStructureChanged();
            PublishSelection();
        }

        PublishFromCommand(e.Command);
        PublishHierarchyFromCommand(e.Command);
    }

    private static bool AffectsStructure(IUndoableCommand command)
        => command is AddNodeCommand or DeleteNodeCommand
                      or AddComponentCommand or RemoveComponentCommand
                      or CreatePrefabCommand or PrefabStateCommand
                      || (command is CompositeCommand composite &&
                          composite.Commands.Any(AffectsStructure));

    private void PublishFromCommand(IUndoableCommand command)
    {
        if (command is CompositeCommand composite)
        {
            foreach (var child in composite.Commands)
                PublishFromCommand(child);
            return;
        }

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
        if (command is CompositeCommand composite)
        {
            foreach (var child in composite.Commands)
                PublishHierarchyFromCommand(child);
            return;
        }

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

        // Prune every stale secondary id, not just the primary. Compute the
        // entire next state first and publish it with one SetSelection call so
        // observers never see a half-pruned selection (or a recursive change).
        var live = Selection.SelectedIds.Where(Document.Contains).ToArray();
        var primary = Selection.SelectedId;
        var nextPrimary = primary is { } id && live.Contains(id)
            ? id
            : live.Length > 0 ? live[0] : Document.Root.Id;

        var next = new List<UiId>(live);
        if (!next.Contains(nextPrimary))
            next.Insert(0, nextPrimary);
        Selection.SetSelection(next, nextPrimary);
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

    public void ReportError(string code, string message)
    {
        if (string.IsNullOrWhiteSpace(message))
            message = code;
        LastError = message;
        LastErrorCode = code;
        Log.Write(new EditorLogEntry(
            DateTimeOffset.Now,
            EditorLogLevel.Error,
            message,
            Category: "Command",
            Source: "Editor"));
        var handlers = ErrorOccurred;
        if (handlers is null) return;
        foreach (var handler in handlers.GetInvocationList())
        {
            try { ((EventHandler<EditorErrorEventArgs>)handler)(this, new EditorErrorEventArgs(code, message)); }
            catch { /* error observers cannot change the failed operation */ }
        }
    }

    public void ClearError()
    {
        if (LastError is null) return;
        LastError = null;
        LastErrorCode = null;
        var handlers = ErrorOccurred;
        if (handlers is null) return;
        foreach (var handler in handlers.GetInvocationList())
        {
            try { ((EventHandler<EditorErrorEventArgs>)handler)(this, new EditorErrorEventArgs(string.Empty, string.Empty)); }
            catch { /* error observers cannot change the successful operation */ }
        }
    }

    private CommandResult Fail(string message)
    {
        ReportError("editor.command", message);
        return CommandResult.Fail(message);
    }

    /// <summary>Rejects authoring mutations while the runtime world is active.</summary>
    private CommandResult RejectRuntimeEdit() => Fail(RuntimeEditReason);

    private static bool IsHexColor(object? input)
    {
        if (input is not string text || text.Length is not (7 or 9) || text[0] != '#')
            return false;
        for (var index = 1; index < text.Length; index++)
        {
            if (!Uri.IsHexDigit(text[index]))
                return false;
        }
        return true;
    }

    /// <summary>Native CameraComponent viewport is "x y width height".</summary>
    private static bool IsViewport(object? input)
        => TryParseNumberList(input, 4, out var values)
           && values[2] > 0d
           && values[3] > 0d;

    /// <summary>Native CameraComponent bounds is "x0 y0 x1 y1" or empty.</summary>
    private static bool IsBounds(object? input)
    {
        if (input is string text && string.IsNullOrWhiteSpace(text))
            return true;

        return TryParseNumberList(input, 4, out var values)
               && values[2] >= values[0]
               && values[3] >= values[1];
    }

    private static bool TryParseNumberList(object? input, int count, out double[] values)
    {
        values = [];
        if (input is not string text)
            return false;

        var parts = text.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length != count)
            return false;

        var parsed = new double[count];
        for (var index = 0; index < count; index++)
        {
            if (!double.TryParse(
                    parts[index],
                    NumberStyles.Float,
                    CultureInfo.InvariantCulture,
                    out parsed[index])
                || !double.IsFinite(parsed[index]))
            {
                return false;
            }
        }

        values = parsed;
        return true;
    }

    private static string Format(object? value) => value switch
    {
        null => "null",
        IFormattable formattable => formattable.ToString(null, System.Globalization.CultureInfo.InvariantCulture),
        _ => value.ToString() ?? string.Empty,
    };
}
