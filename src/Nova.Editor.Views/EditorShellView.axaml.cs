using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Presenters;
using Avalonia.Interactivity;
using Avalonia.Input;
using Avalonia.Threading;
using Avalonia.VisualTree;
using Nova.Editor.Services;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Docking;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;
using Nova.UI.Theme;

namespace Nova.Editor.Views;

public partial class EditorShellView : UserControl, IDisposable
{
    private readonly List<IDisposable> _stateBindings = [];
    private readonly object _initializationGate = new();
    private readonly IDockNodeApplyInterceptor? _interceptor;
    private readonly IDockPanelViewFactory? _panelFactory;
    private Task? _initialization;
    private bool _subscribed;
    private bool _detached;

    public EditorShellView()
    {
        InitializeComponent();
    }

    public EditorShellView(EditorShellViewModel viewModel)
        : this(viewModel, interceptor: null, panelFactory: null)
    {
    }

    public EditorShellView(
        EditorShellViewModel viewModel,
        IDockNodeApplyInterceptor? interceptor,
        IDockPanelViewFactory? panelFactory) : this()
    {
        ArgumentNullException.ThrowIfNull(viewModel);
        ViewModel = viewModel;
        _interceptor = interceptor;
        _panelFactory = panelFactory;
        viewModel.Workspace.LayoutMeasurer = CollectLayout;
        DataContext = viewModel;

        ApplyAutomationMetadata();
        Subscribe(viewModel.Workspace);
        viewModel.AddComponentRequested += OnAddComponentRequested;
        viewModel.AssetPickRequested += OnAssetPickRequested;
        BindState();
        Loaded += OnLoaded;
        DetachedFromVisualTree += OnDetached;
    }

    public EditorShellViewModel? ViewModel { get; }

    /// <summary>
    /// Opens the command palette from a global shortcut and keeps editing gestures
    /// away from the shell while the user is typing in a text field.
    /// </summary>
    private void OnShellKeyDown(object? sender, KeyEventArgs e)
    {
        var viewModel = ViewModel;
        if (viewModel is null) return;

        var control = e.KeyModifiers.HasFlag(KeyModifiers.Control);
        var shift = e.KeyModifiers.HasFlag(KeyModifiers.Shift);
        if (control && shift && e.Key == Key.P)
        {
            viewModel.CommandPalette.Open();
            e.Handled = true;
            return;
        }
        if (e.Key == Key.F1)
        {
            viewModel.CommandPalette.Open();
            e.Handled = true;
            return;
        }
        if (e.Key == Key.Escape && viewModel.CommandPalette.IsOpen)
        {
            viewModel.CommandPalette.Close();
            e.Handled = true;
            return;
        }
        if (viewModel.CommandPalette.IsOpen) return;

        if (e.Key == Key.F3 && viewModel.Scene.CanOpenGameDebugMenu)
        {
            viewModel.Scene.ToggleGameDebugMenu();
            e.Handled = true;
            return;
        }

        if (IsTextEntry(e.Source) && IsShellEditingGesture(e.Key, control, shift))
            e.Handled = true;
    }

    private static bool IsTextEntry(object? source)
        => source is TextBox or TextPresenter;

    private static bool IsShellEditingGesture(Key key, bool control, bool shift)
        => key == Key.Delete
           || (control && key == Key.Z)
           || (control && key == Key.Y)
           || (control && shift && key == Key.N)
           || (control && key == Key.D);

    public EditorDockWorkspace? DockWorkspace { get; private set; }

    /// <summary>
    /// Loads and validates the layout before creating any dock host. Idempotent;
    /// repeat calls (Loaded, window close, tests) share the same task.
    /// </summary>
    public Task InitializeAsync()
    {
        if (ViewModel is null)
            return Task.CompletedTask;

        lock (_initializationGate)
            return _initialization ??= InitializeCoreAsync();
    }

    public WorkspaceLayout CollectLayout()
    {
        var workspace = ViewModel?.Workspace;
        var layout = workspace?.Layout ?? WorkspaceLayout.Default;
        var top = TopLevel.GetTopLevel(this);

        var width = top?.ClientSize.Width ?? Bounds.Width;
        var height = top?.ClientSize.Height ?? Bounds.Height;

        return LayoutValidator.Normalize(layout with
        {
            WindowWidth = width > 0 ? width : layout.WindowWidth,
            WindowHeight = height > 0 ? height : layout.WindowHeight,
            ThemeId = workspace?.Theme.Current.Id ?? layout.ThemeId,
        });
    }

    private void StartProjectionPump()
    {
        if (_detached || ViewModel is null) return;
        TopLevel.GetTopLevel(this)?.RequestAnimationFrame(OnProjectionFrame);
    }

    private void OnProjectionFrame(TimeSpan _)
    {
        if (_detached || ViewModel is null) return;
        // Inspector edits must reach the native scene even when the Scene panel
        // is hidden and its own frame schedule is stopped.
        ViewModel.Workspace.SceneProjection?.Poll();
        StartProjectionPump();
    }

    private async void OnLoaded(object? sender, RoutedEventArgs e)
    {
        StartProjectionPump();
        try
        {
            await InitializeAsync();
        }
        catch (Exception ex)
        {
            if (ViewModel is not null)
                ViewModel.StatusText = NovaStrings.Format("layout.init.failed", ex.Message);
        }
    }

    private async Task InitializeCoreAsync()
    {
        var viewModel = ViewModel!;
        var loaded = await viewModel.InitializeLayoutAsync();
        if (_detached)
            return;

        var candidate = loaded.DockWorkspace
                        ?? Nova.UI.Core.Docking.DockWorkspace.CreateDefault();
        var dock = new EditorDockWorkspace(
            viewModel,
            _interceptor,
            _panelFactory,
            floatHostFactory: null,
            restoreWorkspace: candidate);

        if (_detached)
        {
            dock.Dispose();
            return;
        }

        DockWorkspace = dock;
        DockRoot.Content = dock.Root;
        dock.StateChanged += OnDockStateChanged;

        var workspace = viewModel.Workspace;
        foreach (var diagnostic in dock.RestoreDiagnostics)
            workspace.Log.Warning(diagnostic);

        // DevTools reads dock health through this seam; the workspace never sees
        // an Avalonia type.
        workspace.DiagnosticsSource = dock;

        workspace.AttachDockPersistence(
            dock,
            dirty: dock.RestoreFailure is not null || dock.RestoreMergedFloatRoots.Count > 0);
        workspace.EnableAutoSave();
        workspace.LayoutSaveCompleted += OnLayoutSaveCompleted;

        if (dock.RestoreFailure is { } failure)
        {
            workspace.Log.Warning(NovaStrings.Format("dock.restore.failed-log", failure));
            workspace.SuppressPersistence("the dock workspace could not be restored");
            viewModel.StatusText = NovaStrings.Format("dock.restore.failed", failure);
        }
        else if (dock.RestoreMergedFloatRoots.Count > 0)
        {
            workspace.Log.Warning(NovaStrings.Format(
                "dock.restore.merged", dock.RestoreMergedFloatRoots.Count));
        }

        UpdateDockState();
    }

    private void Subscribe(EditorWorkspace workspace)
    {
        if (_subscribed) return;
        _subscribed = true;
        workspace.Theme.Changed += OnThemeChanged;
    }

    /// <summary>
    /// Screen readers need a name for every non-text control and live regions
    /// for status rows and error detail. Automation ids are stable and never
    /// translated; names and help text come from the catalog so they follow the language.
    /// </summary>
    private void ApplyAutomationMetadata()
    {
        if (ViewModel is null)
            return;

        AutomationProperties.SetAutomationId(SaveStatusText, "nova.status.message");
        AutomationProperties.SetLiveSetting(SaveStatusText, AutomationLiveSetting.Polite);
        AutomationProperties.SetAutomationId(StatusText, "nova.status.selection");
        AutomationProperties.SetLiveSetting(StatusText, AutomationLiveSetting.Polite);
        AutomationProperties.SetAutomationId(DockDiagnosticText, "nova.status.dock");
        AutomationProperties.SetLiveSetting(DockDiagnosticText, AutomationLiveSetting.Polite);
        AutomationProperties.SetName(SaveStatusText, NovaStrings.Get("shell.status.name"));
        AutomationProperties.SetName(HierarchyCountText, NovaStrings.Get("shell.status.hierarchy"));
        AutomationProperties.SetAutomationId(DockRoot, "nova.dock.root");
        AutomationProperties.SetAutomationId(DockRetryButton, "nova.dock.retry");
        AutomationProperties.SetName(DockRetryButton, NovaStrings.Get("shell.degraded.retry"));
        AutomationProperties.SetAutomationId(DockDegradedTitle, "nova.dock.degraded.title");
        AutomationProperties.SetAutomationId(ShellErrorBanner, "nova.editor.error.banner");
        AutomationProperties.SetAutomationId(ShellErrorText, "nova.editor.error.text");
        AutomationProperties.SetLiveSetting(ShellErrorText, AutomationLiveSetting.Polite);
        AutomationProperties.SetAutomationId(DismissErrorButton, "nova.editor.error.dismiss");
        AutomationProperties.SetName(DismissErrorButton, NovaStrings.Get("editor.error.dismiss"));

        // Toolbar buttons are content-bearing or icon-only, but the automation
        // name is what a screen reader announces; keeping it explicit prevents
        // the "Button" name an icon-only control would otherwise expose.
        ApplyToolbarAutomation(
            UndoToolbarButton,
            NovaStrings.Get("shell.toolbar.undo"),
            "nova.toolbar.undo");
        ApplyToolbarAutomation(
            RedoToolbarButton,
            NovaStrings.Get("shell.toolbar.redo"),
            "nova.toolbar.redo");
        ApplyToolbarAutomation(
            CommandPaletteToolbarButton,
            NovaStrings.Get("shell.toolbar.command-palette"),
            "nova.toolbar.command-palette");
        ApplyToolbarAutomation(
            AddEntityToolbarButton,
            NovaStrings.Get("shell.toolbar.add-entity"),
            "nova.toolbar.add-entity");
        ApplyToolbarAutomation(
            PlayToolbarButton,
            NovaStrings.Get("shell.toolbar.play"),
            "nova.toolbar.play");
        ApplyToolbarAutomation(
            PauseToolbarButton,
            NovaStrings.Get("shell.toolbar.pause"),
            "nova.toolbar.pause");
        ApplyToolbarAutomation(
            StepToolbarButton,
            NovaStrings.Get("shell.toolbar.step"),
            "nova.toolbar.step");
        ApplyToolbarAutomation(
            StopToolbarButton,
            NovaStrings.Get("shell.toolbar.stop"),
            "nova.toolbar.stop");
        ApplyToolbarAutomation(
            LayoutMenuButton,
            NovaStrings.Get("shell.toolbar.layout"),
            "nova.toolbar.layout");
    }

    private static void ApplyToolbarAutomation(Button button, string name, string id)
    {
        AutomationProperties.SetName(button, name);
        AutomationProperties.SetAutomationId(button, id);
    }

    private void BindState()
    {
        if (ViewModel is null) return;
        var store = ViewModel.Workspace.UiState;

        _stateBindings.Add(NovaUiBinding.Bind(
            StatusText, TextBlock.TextProperty, store, EditorUiIds.SelectionStatus, "text"));
        _stateBindings.Add(NovaUiBinding.Bind(
            HierarchyCountText, TextBlock.TextProperty, store, EditorUiIds.HierarchyCount, "text"));

        ViewModel.DiagnosticsPublished += OnDiagnosticsPublished;
    }

    private void OnAddComponentRequested()
    {
        if (DockWorkspace is not { IsDisposed: false } dock)
            return;

        // A visible Inspector handles the request itself. Otherwise reveal it
        // first: the command palette must not silently no-op when the panel is
        // hidden or sitting in a background tab.
        if (dock.FindPanel(DockPanelIds.Inspector) is InspectorPanelView { IsEffectivelyVisible: true })
            return;

        if (dock.Workspace.TryLocatePanel(DockPanelIds.Inspector, out var location))
        {
            dock.ShowPanel(DockPanelIds.Inspector);
            if (location.IsMain)
                dock.ActivateTab(location.GroupId, DockPanelIds.Inspector);
        }
        else if (ViewModel?.Layout.ShowInspector != true)
        {
            ViewModel?.ToggleInspectorCommand.Execute(null);
        }

        UpdateDockState();
        Dispatcher.UIThread.Post(() =>
        {
            if (DockWorkspace?.FindPanel(DockPanelIds.Inspector) is InspectorPanelView inspector
                && inspector.TryShowAddComponentFlyout())
            {
                return;
            }

            if (ViewModel is not null)
            {
                ViewModel.StatusText = ViewModel.CanAddComponent
                    ? NovaStrings.Get("inspector.add-component.empty")
                    : ViewModel.ComponentEditingReason;
            }
        }, DispatcherPriority.Loaded);
    }

    private void OnAssetPickRequested()
    {
        if (DockWorkspace is not { IsDisposed: false } dock)
            return;

        if (dock.FindPanel(DockPanelIds.Assets) is AssetsPanelView { IsEffectivelyVisible: true } visible)
        {
            visible.FocusSearch();
            return;
        }

        if (dock.Workspace.TryLocatePanel(DockPanelIds.Assets, out var location))
        {
            dock.ShowPanel(DockPanelIds.Assets);
            if (location.IsMain)
                dock.ActivateTab(location.GroupId, DockPanelIds.Assets);
            UpdateDockState();
        }

        Dispatcher.UIThread.Post(() =>
        {
            if (DockWorkspace?.FindPanel(DockPanelIds.Assets) is AssetsPanelView assets
                && assets.IsEffectivelyVisible)
            {
                assets.FocusSearch();
            }
        }, DispatcherPriority.Loaded);
    }

    private void OnDiagnosticsPublished(object? sender, int lines)
    {
        // DevTools is a diagnostic, not a state change: the console already holds
        // the report, and the status row only says how much was written.
        if (_detached)
            return;

        DockDiagnosticText.Text = NovaStrings.Format("devtools.reported", lines);
        DockDiagnosticText.IsVisible = true;
    }

    private void OnThemeChanged(object? sender, ThemeChangedEventArgs e)
    {
        void Apply()
        {
            if (Application.Current is { } app)
                NovaThemeAdapter.Apply(app, e.Current);
        }

        if (Dispatcher.UIThread.CheckAccess()) Apply();
        else Dispatcher.UIThread.Post(Apply);
    }

    private void OnSaveLayoutClick(object? sender, RoutedEventArgs e)
        => ViewModel?.SaveLayoutCommand.Execute(null);

    private void OnToggleThemeClick(object? sender, RoutedEventArgs e)
        => ViewModel?.ToggleThemeCommand.Execute(null);

    private void OnResetLayout(object? sender, RoutedEventArgs e)
    {
        if (ViewModel is null) return;

        // Reset the dock first: the command's explicit save captures the
        // post-reset workspace, never the old float roots.
        if (DockWorkspace is { IsDisposed: false } dock)
            dock.ResetToDefault();

        ViewModel.ExecuteCommand(NovaCommandIds.ResetLayout);
    }

    private void OnRetryDockProjection(object? sender, RoutedEventArgs e)
    {
        if (DockWorkspace is not { IsDisposed: false } dock)
            return;

        DockRetryButton.IsEnabled = false;
        try
        {
            dock.Retry();
        }
        finally
        {
            UpdateDockState();
        }
    }

    private void OnDockStateChanged(object? sender, EventArgs e)
    {
        if (Dispatcher.UIThread.CheckAccess())
            UpdateDockState();
        else
            Dispatcher.UIThread.Post(UpdateDockState);
    }

    private void OnLayoutSaveCompleted(object? sender, LayoutSaveCompletedEventArgs e)
    {
        if (Dispatcher.UIThread.CheckAccess())
            UpdateDockState();
        else
            Dispatcher.UIThread.Post(UpdateDockState);
    }

    private void UpdateDockState()
    {
        var dock = DockWorkspace;
        var mainDegraded = dock is { IsDegraded: true };
        var anyDegraded = dock is { HasDegradedHosts: true };

        UpdateHiddenPanelsMenu(dock);
        UpdateDockDiagnostic(dock);

        DockDegradedBanner.IsVisible = anyDegraded;
        DockRetryButton.IsEnabled = anyDegraded && dock is { IsRetrying: false };

        if (!anyDegraded)
        {
            DockDegradedText.Text = string.Empty;
            return;
        }

        if (!mainDegraded)
        {
            var count = dock!.DegradedFloatCount;
            DockDegradedText.Text = count == 1
                ? NovaStrings.Get("dock.degraded.float-one")
                : NovaStrings.Format("dock.degraded.float-many", count);
            return;
        }

        var diagnostic = dock!.Current?.Diagnostic;
        DockDegradedText.Text = string.IsNullOrWhiteSpace(diagnostic)
            ? NovaStrings.Get("dock.degraded.main")
            : NovaStrings.Format("dock.degraded.main-with-diagnostic", diagnostic);
    }

    private void UpdateHiddenPanelsMenu(EditorDockWorkspace? dock)
    {
        var items = HiddenPanelsMenu.Items;
        items.Clear();

        if (dock is null || dock.IsDisposed)
        {
            items.Add(new MenuItem { Header = NovaStrings.Get("dock.menu.no-workspace"), IsEnabled = false });
            return;
        }

        var hidden = dock.HiddenPanels;
        if (hidden.Count == 0)
        {
            items.Add(new MenuItem { Header = NovaStrings.Get("dock.menu.no-hidden"), IsEnabled = false });
            return;
        }

        foreach (var panel in hidden)
        {
            var item = new MenuItem { Header = panel.ToString() };
            item.Click += (_, _) => ShowHiddenPanel(panel);
            items.Add(item);
        }
    }

    private void ShowHiddenPanel(PanelInstanceId panel)
    {
        if (DockWorkspace is not { IsDisposed: false } dock)
            return;

        dock.ShowPanel(panel);
        UpdateDockState();
    }

    private void OnScriptLogMenuClick(object? sender, RoutedEventArgs e)
    {
        if (DockWorkspace is not { IsDisposed: false } dock)
            return;

        var result = dock.OpenPanel(DockPanelIds.ScriptLog);
        if (!result.Success)
        {
            if (ViewModel is not null)
                ViewModel.StatusText = result.Diagnostic;
            return;
        }

        if (dock.Workspace.MainRoot.TryFindPanel(
                DockPanelIds.ScriptLog, out var group, out _))
        {
            dock.ActivateTab(group!.Id, DockPanelIds.ScriptLog);
        }

        UpdateDockState();
    }

    private void OnAnimationTimelineMenuClick(object? sender, RoutedEventArgs e)
    {
        if (DockWorkspace is not { IsDisposed: false } dock)
            return;

        var result = dock.OpenPanel(DockPanelIds.AnimationTimeline);
        if (!result.Success)
        {
            if (ViewModel is not null)
                ViewModel.StatusText = result.Diagnostic;
            return;
        }

        if (dock.Workspace.MainRoot.TryFindPanel(
                DockPanelIds.AnimationTimeline, out var group, out _))
        {
            dock.ActivateTab(group!.Id, DockPanelIds.AnimationTimeline);
        }

        UpdateDockState();
    }

    public event Action? PluginsRequested;

    private void OnPluginsMenuClick(object? sender, RoutedEventArgs e)
        => PluginsRequested?.Invoke();

    public event Action? AgentTraceRequested;

    private void OnAgentTraceMenuClick(object? sender, RoutedEventArgs e)
        => AgentTraceRequested?.Invoke();

    private void OnMeasurementsMenuClick(object? sender, RoutedEventArgs e)
    {
        if (DockWorkspace is not { IsDisposed: false } dock)
            return;

        var result = dock.OpenPanel(DockPanelIds.Measurements);
        if (!result.Success)
        {
            if (ViewModel is not null)
                ViewModel.StatusText = result.Diagnostic;
            return;
        }

        // OpenPanel may have inserted the tab behind an existing one, so pull
        // it to the front of its group to make the action visibly do something.
        if (dock.Workspace.MainRoot.TryFindPanel(
                DockPanelIds.Measurements, out var group, out _))
        {
            dock.ActivateTab(group!.Id, DockPanelIds.Measurements);
        }

        UpdateDockState();
    }

    private void UpdateDockDiagnostic(EditorDockWorkspace? dock)
    {
        var unresolved = dock?.UnresolvedPanels ?? Array.Empty<PanelInstanceId>();
        if (unresolved.Count == 0)
        {
            DockDiagnosticText.Text = string.Empty;
            DockDiagnosticText.IsVisible = false;
            return;
        }

        var paused = ViewModel?.Workspace.IsPersistenceSuppressed == true;
        DockDiagnosticText.Text = paused
            ? NovaStrings.Format("dock.unresolved.paused", unresolved.Count)
            : NovaStrings.Format("dock.unresolved", unresolved.Count);
        DockDiagnosticText.IsVisible = true;
    }

    private void OnExit(object? sender, RoutedEventArgs e)
    {
        // MainWindow owns the close-save-close sequence; do not write twice.
        if (TopLevel.GetTopLevel(this) is Window window)
            window.Close();
    }

    private void OnDetached(object? sender, VisualTreeAttachmentEventArgs e)
        => Dispose();

    public void Dispose()
    {
        if (_detached)
            return;

        _detached = true;
        Loaded -= OnLoaded;
        DetachedFromVisualTree -= OnDetached;
        foreach (var binding in _stateBindings)
            binding.Dispose();
        _stateBindings.Clear();

        if (ViewModel is not null)
        {
            ViewModel.Workspace.Theme.Changed -= OnThemeChanged;
            ViewModel.AddComponentRequested -= OnAddComponentRequested;
            ViewModel.AssetPickRequested -= OnAssetPickRequested;
        }
        _subscribed = false;

        if (ViewModel is not null)
        {
            ViewModel.DiagnosticsPublished -= OnDiagnosticsPublished;
            ViewModel.Workspace.LayoutSaveCompleted -= OnLayoutSaveCompleted;
            ViewModel.Workspace.DetachDockPersistence();
        }

        if (DockWorkspace is not null)
        {
            DockWorkspace.StateChanged -= OnDockStateChanged;
            DockWorkspace.Dispose();
        }

        DockRoot.Content = null;
        ViewModel?.Dispose();
    }
}
