using System.Collections.ObjectModel;
using Avalonia.Threading;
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

namespace Nova.Editor.Views.ViewModels;

public sealed class LogEntryViewModel : ObservableObject
{
    public LogEntryViewModel(EditorLogEntry entry)
    {
        Timestamp = entry.Timestamp;
        Level = entry.Level;
        Message = entry.Message;
        Text = $"{entry.Timestamp:HH:mm:ss}  {entry.Level.ToString().ToUpperInvariant(),-7}  {entry.Message}";
        Detail = $"{entry.Timestamp:HH:mm:ss.fff}  {entry.Level.ToString().ToUpperInvariant()}{Environment.NewLine}{entry.Message}";
    }

    public DateTimeOffset Timestamp { get; }
    public EditorLogLevel Level { get; }
    public string Message { get; }
    public string Text { get; }
    public string Detail { get; }

    private int _repeatCount = 1;

    /// <summary>Consecutive-duplicate count while the Collapse filter is on.</summary>
    public int RepeatCount => _repeatCount;

    public string DisplayText => _repeatCount > 1 ? $"{Text}  (x{_repeatCount})" : Text;

    internal void IncrementRepeat()
    {
        _repeatCount++;
        Raise(nameof(RepeatCount));
        Raise(nameof(DisplayText));
    }

    internal void ResetRepeat()
    {
        if (_repeatCount == 1)
            return;
        _repeatCount = 1;
        Raise(nameof(RepeatCount));
        Raise(nameof(DisplayText));
    }
}

/// <summary>
/// Shell projection. Structural changes rebuild the hierarchy; property edits
/// update only the affected rows and state slots.
/// </summary>
public sealed class EditorShellViewModel : ObservableObject
{
    private readonly EditorWorkspace _workspace;
    private NodeViewModel? _selectedNode;
    private bool _syncingSelection;
    private string _statusText = NovaStrings.Get("shell.status.starting");
    private string _activeTheme;
    private int _consoleCount;

    public EditorShellViewModel(EditorWorkspace workspace)
    {
        _workspace = workspace ?? throw new ArgumentNullException(nameof(workspace));
        _activeTheme = workspace.Theme.Current.DisplayName;
        Hierarchy = new HierarchyPanelViewModel(this);
        Scene = new SceneViewportViewModel(workspace);
        Assets = new AssetBrowserViewModel();
        Assets.MoveHandler = workspace.MoveAsset;
        Console = new ConsoleViewModel(Logs);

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
        SaveLayoutCommand = new RelayCommand(
            () => _ = SaveCurrentLayoutAsync(_workspace.LayoutMeasurer?.Invoke()));
        SaveSceneCommand = new RelayCommand(
            () => _ = SaveSceneAsync(),
            () => _workspace.CanSaveScene);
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
        ClearConsoleCommand = new RelayCommand(() =>
        {
            Logs.Clear();
            ConsoleCount = 0;
        });
        ToggleGameViewCommand = new RelayCommand(
            () => Scene.TogglePictureInPicture(),
            () => Scene.CanShowPictureInPicture);
        OpenMainSceneCommand = new RelayCommand(() => OpenScene(new UiId("scene.main")));
        OpenArenaSceneCommand = new RelayCommand(() => OpenScene(new UiId("scene.arena")));
        CloseProjectCommand = new RelayCommand(
            () => CloseProject(),
            () => _workspace.IsOpen);
        ShowDiagnosticsCommand = new RelayCommand(PublishDiagnostics);
        PlayCommand = new RelayCommand(
            () => { Scene.Play(); ReportTransport(); },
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
        Scene.TransportChanged += (_, _) =>
        {
            Raise(nameof(CanPlay));
            Raise(nameof(CanPause));
            Raise(nameof(CanStep));
            Raise(nameof(CanStop));
            Raise(nameof(TransportLabel));
            Raise(nameof(TransportReason));
            Raise(nameof(IsRuntimeActive));
            Raise(nameof(CanEditScene));
            Raise(nameof(RuntimeEditReason));
            Raise(nameof(CanSaveScene));
            Raise(nameof(CanShowGameView));
            RaiseCommandStates();
        };

        workspace.SceneSaveStateChanged += (_, _) =>
        {
            Raise(nameof(CanEditScene));
            Raise(nameof(RuntimeEditReason));
            Raise(nameof(CanSaveScene));
            Raise(nameof(HasUnsavedScene));
            Raise(nameof(IsSavingScene));
            RaiseCommandStates();
        };
        workspace.SceneSaveCompleted += (_, result) =>
        {
            StatusText = result.Success
                ? NovaStrings.Get("status.scene.saved")
                : NovaStrings.Format("status.scene.save-failed", result.Error);
            Raise(nameof(CanSaveScene));
            Raise(nameof(HasUnsavedScene));
            Raise(nameof(IsSavingScene));
            RaiseCommandStates();
        };

        workspace.Selection.Changed += OnSelectionChanged;
        workspace.StructureChanged += OnStructureChanged;
        workspace.SessionChanged += OnSessionChanged;
        workspace.History.Changed += OnHistoryChanged;
        workspace.History.Undone += OnHistoryUndone;
        workspace.History.Redone += OnHistoryRedone;
        workspace.Log.EntryAdded += OnLogEntryAdded;
        workspace.LayoutChanged += OnLayoutChanged;
        workspace.Theme.Changed += OnThemeChanged;
        workspace.LayoutSaveCompleted += OnLayoutSaveCompleted;
        workspace.LayoutHistoryStateChanged += (_, _) =>
        {
            RaiseCommandStates();
            Raise(nameof(HasUnsavedLayout));
        };
        workspace.LayoutHistoryExecuted += OnLayoutHistoryExecuted;

        RebuildHierarchy();
        SyncSelectionFromWorkspace();
        RebuildInspector();
        foreach (var entry in workspace.Log.Snapshot())
            AppendLog(entry);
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
    public ObservableCollection<LogEntryViewModel> Logs { get; } = new();

    /// <summary>Filtered, counted console projection over <see cref="Logs"/>.</summary>
    public ConsoleViewModel Console { get; }

    // EC-00 capability projections used by the shell chrome. The registry reads
    // the attached viewport live; these projections stay booleans so bindings do
    // not walk a list.
    public bool CanAddComponent => _workspace.Capabilities.Supports(EditorFeatureIds.AddComponent);

    public string ComponentEditingReason
        => _workspace.Capabilities.Get(EditorFeatureIds.AddComponent).UnavailableReason
           ?? NovaStrings.Get("inspector.add-component");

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

    public bool IsPrefabInstance
        => _selectedNode is not null
           && _workspace.FindPrefabRoot(_selectedNode.Node) is not null;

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

    /// <summary>Active toggle for an entity header; null for types without one.</summary>
    public PropertyRowViewModel? ActiveRow => Properties.FirstOrDefault(
        row => string.Equals(row.Key, "sprite.visible", StringComparison.Ordinal));

    /// <summary>Layer chip source; null when the selected type has no layer.</summary>
    public PropertyRowViewModel? LayerRow => Properties.FirstOrDefault(
        row => string.Equals(row.Key, "sprite.layer", StringComparison.Ordinal));

    public bool HasEntityHeader => ActiveRow is not null;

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

    public string InspectorTitle => _selectedNode?.Name ?? NovaStrings.Get("inspector.no-selection");
    public string InspectorSubtitle => _selectedNode?.Type ?? string.Empty;

    /// <summary>The breadcrumb shows a star while the dock layout is unsaved.</summary>
    public bool HasUnsavedLayout => _workspace.HasUnsavedDockLayout;

    public string StatusText
    {
        get => _statusText;
        internal set => Set(ref _statusText, value);
    }

    public string ActiveTheme
    {
        get => _activeTheme;
        private set => Set(ref _activeTheme, value);
    }

    public int ConsoleCount
    {
        get => _consoleCount;
        private set => Set(ref _consoleCount, value);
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
    public RelayCommand SaveSceneCommand { get; }
    public RelayCommand SaveLayoutCommand { get; }
    public RelayCommand ResetLayoutCommand { get; }
    public RelayCommand UndoLayoutCommand { get; }
    public RelayCommand RedoLayoutCommand { get; }

    /// <summary>
    /// Menu availability for the layout history. Avalonia does not derive a
    /// <see cref="Avalonia.Controls.MenuItem"/>'s IsEnabled from ICommand.CanExecute,
    /// so the shell publishes the router's answer as a bindable property.
    /// </summary>
    public bool CanUndoLayout => _workspace.Router.CanExecute(NovaCommandIds.UndoLayout);

    public bool CanRedoLayout => _workspace.Router.CanExecute(NovaCommandIds.RedoLayout);
    public RelayCommand ToggleThemeCommand { get; }
    public RelayCommand ToggleHierarchyCommand { get; }
    public RelayCommand ToggleInspectorCommand { get; }
    public RelayCommand ToggleConsoleCommand { get; }
    public RelayCommand ClearConsoleCommand { get; }
    public RelayCommand ToggleGameViewCommand { get; }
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
            StatusText = NovaStrings.Get("status.layout.saved");
        return result;
    }

    public async Task<SceneSaveResult> SaveSceneAsync()
    {
        var result = await _workspace.SaveSceneAsync();
        if (result.Success)
            StatusText = NovaStrings.Get("status.scene.saved");
        else
            StatusText = NovaStrings.Format("status.scene.save-failed", result.Error);
        Raise(nameof(CanSaveScene));
        Raise(nameof(HasUnsavedScene));
        Raise(nameof(IsSavingScene));
        RaiseCommandStates();
        return result;
    }

    public CommandResult ExecuteCommand(UiId id)
    {
        var result = _workspace.Execute(id);
        if (!result.Success)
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

        foreach (var row in Properties)
            row.RefreshFromModel();
        foreach (var component in Components)
            component.Refresh();
        Raise(nameof(InspectorTitle));
        Raise(nameof(InspectorSubtitle));
        Raise(nameof(IsPrefabInstance));
        Raise(nameof(PrefabLabel));
        Raise(nameof(PrefabOverrideCount));
        Raise(nameof(PrefabOverrideSummary));
        Raise(nameof(HasPrefabConflict));
        Raise(nameof(PrefabConflictText));
    }

    private void OpenScene(UiId sceneId)
    {
        var result = _workspace.OpenScene(sceneId);
        if (!result.Success)
            StatusText = result.Message ?? NovaStrings.Get("status.scene-switch.failed");
        RaiseCommandStates();
    }

    private void CloseProject()
    {
        // Lifecycle v0.1 has no save/discard dialog yet. The command layer is the
        // single place to add confirmation later; View code does not reset state.
        var result = _workspace.CloseProject(confirm: () => true);
        if (!result.Success)
            StatusText = result.Message ?? NovaStrings.Get("status.close.failed");
        RaiseCommandStates();
    }

    private void PublishDiagnostics()
    {
        var count = EditorDiagnostics.Publish(
            _workspace,
            _workspace.DiagnosticsSource,
            _workspace.Log);

        StatusText = NovaStrings.Format("devtools.lines", count);
        DiagnosticsPublished?.Invoke(this, count);
    }

    private void ClearProjection()
    {
        Properties.Clear();
        Components.Clear();
        AddableComponents.Clear();
        _selectedNode = null;
        Raise(nameof(SelectedNode));
        Raise(nameof(InspectorTitle));
        Raise(nameof(InspectorSubtitle));
        Raise(nameof(SceneLabel));
        Raise(nameof(HasAddableComponents));
        Raise(nameof(IsPrefabInstance));
        Raise(nameof(PrefabLabel));
        Raise(nameof(PrefabOverrideCount));
        Raise(nameof(PrefabOverrideSummary));
        Raise(nameof(HasPrefabConflict));
        Raise(nameof(PrefabConflictText));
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

        var id = _workspace.Selection.SelectedId;
        var sceneNode = id is { } selected ? _workspace.Document.Find(selected) : null;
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
        Properties.Clear();
        Components.Clear();
        if (!_workspace.IsOpen || _selectedNode is null)
        {
            Raise(nameof(InspectorTitle));
            Raise(nameof(InspectorSubtitle));
            return;
        }

        var node = _selectedNode.Node;
        var definitions = SceneNodeSchema.ForNode(node);
        foreach (var definition in definitions)
            Properties.Add(new PropertyRowViewModel(_workspace, node, definition));

        BuildComponents();
        RebuildAddableComponents();

        Raise(nameof(InspectorTitle));
        Raise(nameof(InspectorSubtitle));
        Raise(nameof(ActiveRow));
        Raise(nameof(LayerRow));
        Raise(nameof(HasEntityHeader));
        Raise(nameof(HasLayer));
        Raise(nameof(HasAddableComponents));
        Raise(nameof(IsPrefabInstance));
        Raise(nameof(PrefabLabel));
        Raise(nameof(PrefabOverrideCount));
        Raise(nameof(PrefabOverrideSummary));
        Raise(nameof(HasPrefabConflict));
        Raise(nameof(PrefabConflictText));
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

        foreach (var componentType in node.Components)
        {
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

                if (Row("rotation.z") is { } rotation)
                    rows.Add(rotation);

                var sx = Row("scale.x");
                var sy = Row("scale.y");
                if (sx is not null && sy is not null)
                {
                    rows.Add(new Vector3RowViewModel(
                        NovaStrings.Get("inspector.transform.scale"),
                        sx,
                        sy,
                        Row("scale.z")));
                }
            }
            else
            {
                foreach (var definition in SceneNodeSchema.DefinitionsFor(componentType))
                {
                    if (Row(definition.Key) is { } row)
                        rows.Add(row);
                }
            }

            if (rows.Count == 0)
                continue;

            var canRemove = descriptor is { CanRemove: true } && node.HasComponent(componentType);
            Components.Add(new InspectorComponentViewModel(
                componentType,
                descriptor?.DisplayName ?? componentType,
                IconFor(componentType),
                rows,
                canRemove,
                RemoveComponent));
        }
    }

    private void RebuildAddableComponents()
    {
        AddableComponents.Clear();
        if (_selectedNode is null)
            return;

        foreach (var descriptor in ComponentRegistry.AddableFor(_selectedNode.Node))
            AddableComponents.Add(new AddComponentEntryViewModel(descriptor));
    }

    private static NovaIconKind IconFor(string componentType) => componentType switch
    {
        SceneComponentTypes.Transform => NovaIconKind.Move,
        SceneComponentTypes.Sprite => NovaIconKind.Grid,
        SceneComponentTypes.Camera => NovaIconKind.Camera,
        SceneComponentTypes.Light => NovaIconKind.Light,
        SceneComponentTypes.Mesh => NovaIconKind.Scene,
        SceneComponentTypes.MeshRenderer => NovaIconKind.Scene,
        SceneComponentTypes.Collider => NovaIconKind.Select,
        SceneComponentTypes.RigidBody => NovaIconKind.Move,
        _ => NovaIconKind.Entity,
    };

    private void AppendLog(EditorLogEntry entry)
    {
        Logs.Add(new LogEntryViewModel(entry));
        while (Logs.Count > 400)
            Logs.RemoveAt(0);
        ConsoleCount = Logs.Count;
    }

    private void OnSelectionChanged(object? sender, Nova.Editor.Services.Selection.SelectionChangedEventArgs e)
        => SyncSelectionFromWorkspace();

    private void OnStructureChanged(object? sender, EventArgs e)
    {
        if (!_workspace.IsOpen)
        {
            ClearProjection();
            return;
        }

        RebuildHierarchy();
        SyncSelectionFromWorkspace();
        RebuildInspector();
    }

    private void OnSessionChanged(object? sender, SessionChangedEventArgs e)
    {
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
        SyncSelectionFromWorkspace();
        RebuildInspector();
        StatusText = SceneLabel;
        Raise(nameof(CanSaveScene));
        Raise(nameof(HasUnsavedScene));
        RaiseCommandStates();
    }

    private void OnHistoryChanged(object? sender, EventArgs e) => RaiseCommandStates();

    private void OnHistoryUndone(object? sender, UndoableCommandEventArgs e)
    {
        if (e.Command is EditPropertyCommand)
            RefreshInspectorValues();
    }

    private void OnHistoryRedone(object? sender, UndoableCommandEventArgs e)
    {
        if (e.Command is EditPropertyCommand)
            RefreshInspectorValues();
    }

    private void OnLogEntryAdded(object? sender, EditorLogEntry entry)
    {
        if (Dispatcher.UIThread.CheckAccess())
            AppendLog(entry);
        else
            Dispatcher.UIThread.Post(() => AppendLog(entry));
    }

    private void OnLayoutChanged(object? sender, LayoutChangedEventArgs e)
    {
        Raise(nameof(Layout));
        RaiseCommandStates();
    }

    private void RaiseSceneLabel()
    {
        Raise(nameof(SceneLabel));
    }

    private void OnThemeChanged(object? sender, Nova.UI.Theme.ThemeChangedEventArgs e)
        => ActiveTheme = e.Current.DisplayName;

    private void OnLayoutSaveCompleted(object? sender, LayoutSaveCompletedEventArgs e)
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
    }

    private void OnLayoutHistoryExecuted(object? sender, DockLayoutHistoryEventArgs e)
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
    }

    private void RaiseCommandStates()
    {
        UndoCommand.RaiseCanExecuteChanged();
        RedoCommand.RaiseCanExecuteChanged();
        UndoLayoutCommand.RaiseCanExecuteChanged();
        RedoLayoutCommand.RaiseCanExecuteChanged();
        Raise(nameof(CanUndoLayout));
        Raise(nameof(CanRedoLayout));
        AddNodeCommand.RaiseCanExecuteChanged();
        DeleteNodeCommand.RaiseCanExecuteChanged();
        DuplicateNodeCommand.RaiseCanExecuteChanged();
        SaveSceneCommand.RaiseCanExecuteChanged();
        PlayCommand.RaiseCanExecuteChanged();
        PauseCommand.RaiseCanExecuteChanged();
        StepCommand.RaiseCanExecuteChanged();
        StopCommand.RaiseCanExecuteChanged();
        CloseProjectCommand.RaiseCanExecuteChanged();
        ToggleGameViewCommand.RaiseCanExecuteChanged();
        Raise(nameof(CanShowGameView));
        Raise(nameof(ShowGameView));
    }
}
