using System.ComponentModel;
using System.Numerics;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using Avalonia.VisualTree;
using Nova.Editor.Services;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.Editor.Views.Viewport;
using Nova.UI;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Avalonia.Viewport;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Scene viewport: a real three-region surface (toolbar / canvas / status) with
/// engine frames presented by <see cref="SceneFramePresenter"/> and a floating,
/// hit-test-separated chrome layer over the canvas.
///
/// Scheduling is refresh-aligned (`RequestAnimationFrame`) and stops the moment
/// the panel is hidden or detached; the fixed 33 ms poll is gone.
/// </summary>
public partial class ScenePanelView : UserControl, IDockPanelView
{
    private readonly List<IDisposable> _bindings = [];
    private readonly SceneFramePresenter _presenter = new();
    private readonly SceneFramePresenter _gameViewPresenter = new();
    private SharedTexturePresenter _sharedTexturePresenter = new();
    private readonly SharedTextureFallbackTracker _sharedTexturePolicy = new();
    private readonly SceneViewportSchedule _schedule = new();
    private IViewportFrameSource? _source;

    private static readonly (UiId Id, string Label)[] AlignMenuEntries =
    [
        (NovaCommandIds.ViewportAlignXMin, NovaStrings.Get("viewport.align.x-min")),
        (NovaCommandIds.ViewportAlignXCenter, NovaStrings.Get("viewport.align.x-center")),
        (NovaCommandIds.ViewportAlignXMax, NovaStrings.Get("viewport.align.x-max")),
        (NovaCommandIds.ViewportAlignYMin, NovaStrings.Get("viewport.align.y-min")),
        (NovaCommandIds.ViewportAlignYCenter, NovaStrings.Get("viewport.align.y-center")),
        (NovaCommandIds.ViewportAlignYMax, NovaStrings.Get("viewport.align.y-max")),
        (NovaCommandIds.ViewportAlignZMin, NovaStrings.Get("viewport.align.z-min")),
        (NovaCommandIds.ViewportAlignZCenter, NovaStrings.Get("viewport.align.z-center")),
        (NovaCommandIds.ViewportAlignZMax, NovaStrings.Get("viewport.align.z-max")),
    ];

    private static readonly (UiId Id, string Label)[] DistributeMenuEntries =
    [
        (NovaCommandIds.ViewportDistributeXCenters, NovaStrings.Get("viewport.distribute.x-centers")),
        (NovaCommandIds.ViewportDistributeXGaps, NovaStrings.Get("viewport.distribute.x-gaps")),
        (NovaCommandIds.ViewportDistributeYCenters, NovaStrings.Get("viewport.distribute.y-centers")),
        (NovaCommandIds.ViewportDistributeYGaps, NovaStrings.Get("viewport.distribute.y-gaps")),
        (NovaCommandIds.ViewportDistributeZCenters, NovaStrings.Get("viewport.distribute.z-centers")),
        (NovaCommandIds.ViewportDistributeZGaps, NovaStrings.Get("viewport.distribute.z-gaps")),
    ];

    private static readonly (UiId Id, string Label)[] AlignActiveMenuEntries =
    [
        (NovaCommandIds.ViewportAlignActiveXMin, NovaStrings.Get("viewport.align-active.x-min")),
        (NovaCommandIds.ViewportAlignActiveXCenter, NovaStrings.Get("viewport.align-active.x-center")),
        (NovaCommandIds.ViewportAlignActiveXMax, NovaStrings.Get("viewport.align-active.x-max")),
        (NovaCommandIds.ViewportAlignActiveYMin, NovaStrings.Get("viewport.align-active.y-min")),
        (NovaCommandIds.ViewportAlignActiveYCenter, NovaStrings.Get("viewport.align-active.y-center")),
        (NovaCommandIds.ViewportAlignActiveYMax, NovaStrings.Get("viewport.align-active.y-max")),
        (NovaCommandIds.ViewportAlignActiveZMin, NovaStrings.Get("viewport.align-active.z-min")),
        (NovaCommandIds.ViewportAlignActiveZCenter, NovaStrings.Get("viewport.align-active.z-center")),
        (NovaCommandIds.ViewportAlignActiveZMax, NovaStrings.Get("viewport.align-active.z-max")),
        (NovaCommandIds.ViewportAlignActiveRotation, NovaStrings.Get("viewport.align-active.rotation")),
    ];
    private SceneViewportViewModel? _viewModel;
    private TopLevel? _topLevel;
    private Window? _window;
    private ViewportResizeRequest _lastResize;
    private ViewportResizeRequest _lastValidResize;
    private TimeSpan _lastFrameTime;
    private ViewportFrame? _lastPresentedFrame;
    private bool _disposed;
    private bool _syncingGameDebugMenu;

    private bool _orbiting;
    private readonly ViewportInputStateMachine _inputState = new();
    private Point _lastPointer;
    private bool _contextPickPending;
    private Point _contextMenuPoint;
    private int _contextPickFrames;
    private bool _pickAdditive;
    private bool _pickToggle;
    private int _pickPendingFrames;
    private int _focusClickCount;
    private bool _focusOnPick;
    private bool _marqueeArmed;
    private Point _marqueeOrigin;
    private Point _marqueeCurrent;
    private bool _meshMarqueeArmed;
    private Point _meshMarqueeOrigin;
    private Point _meshMarqueeCurrent;
    private bool _meshMarqueeAdditive;
    private bool _meshMarqueeToggle;
    private bool _circleSelectArmed;
    private bool _circlePainting;
    private const float CircleBrushRadius = 48f;
    private int _marqueePendingFrames;
    private bool _marqueeAdditive;
    private bool _marqueeToggle;
    private SceneViewportSelectionShape _marqueeShape =
        SceneViewportSelectionShape.Box;
    private readonly List<Point> _marqueePoints = [];
    private ViewportSelectionRegion? _marqueeFilterRegion;
    private bool _marqueeThrough;
    private int _splitDragAxis; // 0 none, 1 vertical splitter, 2 horizontal splitter
    // Cursor construction needs the platform cursor factory. Building them
    // lazily keeps panel construction testable off-screen (no drag => no
    // cursor) instead of failing the whole type initializer.
    private static readonly Lazy<Cursor> SplitHorizontalCursor =
        new(() => new Cursor(StandardCursorType.SizeWestEast));
    private static readonly Lazy<Cursor> SplitVerticalCursor =
        new(() => new Cursor(StandardCursorType.SizeNorthSouth));
    private bool _cyclePickPending;
    private int _cyclePendingFrames;
    private ViewportSnapDetail? _snapDetail;
    private bool _gizmoDragging;
    private IDisposable? _gizmoHumanScope;
    private bool _customToolPointerCaptured;
    private Point _customToolPointerLast;
    private bool _meshEditDragging;
    private Vector3 _meshEditDragPlanePoint;
    private Vector3 _meshEditDragPlaneNormal;
    private Vector3 _meshEditDragStartHit;
    private Vector3 _meshEditDragLastDelta;
    private bool _meshEditDragApplied;
    private Vector3 _meshEditDragAxis;
    private float _meshEditDragAxisStart;
    private readonly List<Avalonia.Controls.Shapes.Ellipse> _meshEditMarkers = [];
    private readonly List<Avalonia.Controls.Shapes.Line> _meshEditAxisLines = [];
    private GizmoHit _gizmoHit;
    private Point _gizmoStartPointer;
    private Point _gizmoLastPointer;
    private KeyModifiers _gizmoModifiers;
    private int _gizmoConstraintAxis = -1;
    private bool _gizmoConstraintPlane;
    private string _gizmoNumeric = string.Empty;
    private Vector3 _gizmoPivot;
    private SceneNode? _gizmoPrimary;
    private readonly List<(SceneNode Node, TransformSnapshot Start)> _gizmoTargets = [];
    private readonly Dictionary<SceneNode, float> _gizmoWeights =
        new(ReferenceEqualityComparer.Instance);
    private readonly HashSet<SceneNode> _gizmoNeighbors =
        new(ReferenceEqualityComparer.Instance);
    private readonly float[] _viewProjection = new float[16];
    private readonly float[] _dropPreviewProjection = new float[16];
    private readonly List<Avalonia.Controls.Shapes.Line> _completedMeasureLines = [];
    private readonly List<Avalonia.Controls.Shapes.Line> _completedMeasureSecondLines = [];
    private readonly List<Border> _completedMeasureLabels = [];
    private Avalonia.Media.IBrush? _completedMeasureBrush;
    private Avalonia.Media.IBrush? _measureLabelBackgroundBrush;
    private Avalonia.Media.IBrush? _measureLabelBorderBrush;
    private Avalonia.Media.IBrush? _measureLabelTextBrush;

    private static Vector2 ToVector(Point point)
        => new((float)point.X, (float)point.Y);

    private static Point ToPoint(Vector2 point)
        => new(point.X, point.Y);

    public ScenePanelView() => InitializeComponent();

    public ScenePanelView(EditorShellViewModel viewModel) : this()
    {
        ViewModel = viewModel;
        _viewModel = viewModel.Scene;
        DataContext = _viewModel;

        var viewport = viewModel.Workspace.Viewport;
        viewport.AvailabilityChanged += OnViewportAvailabilityChanged;
        _viewModel.TransportChanged += OnAuthoringStateChanged;
        _viewModel.PropertyChanged += OnSceneViewModelPropertyChanged;
        viewModel.Workspace.SceneSaveStateChanged += OnAuthoringStateChanged;

        _source = viewModel.Workspace.ViewportFrameSource;
        _presenter.Target = ViewportImage;
        _gameViewPresenter.Target = GameViewImage;

        ViewportGrid.ViewportLayoutChanged += OnViewportLayoutChanged;
        ViewportCanvas.SizeChanged += OnCanvasSizeChanged;
        if (Application.Current is { } app)
            app.ActualThemeVariantChanged += OnActualThemeVariantChanged;
        ViewportCanvas.PointerPressed += OnCanvasPointerPressed;
        ViewportCanvas.PointerMoved += OnCanvasPointerMoved;
        ViewportCanvas.PointerReleased += OnCanvasPointerReleased;
        ViewportCanvas.PointerExited += OnCanvasPointerExited;
        ViewportCanvas.PointerCaptureLost += OnCanvasPointerCaptureLost;
        ViewportCanvas.PointerWheelChanged += OnCanvasWheel;
        ViewportCanvas.KeyDown += OnCanvasKeyDown;
        ViewportCanvas.KeyUp += OnCanvasKeyUp;
        ViewportCanvas.Focusable = true;
        ViewportCanvas.PropertyChanged += OnCanvasPropertyChanged;

        // Asset drops create the entity at the surface under the pointer,
        // matching the hierarchy drop target and Unity/Unreal placement.
        DragDrop.SetAllowDrop(ViewportCanvas, true);
        ViewportCanvas.AddHandler(DragDrop.DragOverEvent, OnViewportDragOver);
        ViewportCanvas.AddHandler(DragDrop.DragLeaveEvent, OnViewportDragLeave);
        ViewportCanvas.AddHandler(DragDrop.DropEvent, OnViewportDrop);

        PropertyChanged += OnViewPropertyChanged;

        ApplyAvailability(viewport.IsAvailable, viewport.BackendName);
        ReportGeometry();
        UpdateFrameSize();
        _viewModel.SetWidth(CanvasRegion.Width);
        _viewModel.SyncSourceState();
    }

    public EditorShellViewModel? ViewModel { get; }

    public string Title => NovaStrings.Get("panel.scene.title");

    /// <summary>Host for a backend-provided presentation surface (may be null).</summary>
    public ContentControl ViewportSurfaceHost => ViewportSurface;

    public bool HasViewportGeometry => ViewportGrid.HasSolvedLayout;

    public ViewportRegion CanvasRegion => ViewportGrid.CanvasRegion;

    public ViewportPixelSize FramebufferSize => ViewportGrid.FramebufferSize;

    public bool IsLiveViewport => _source is { IsAvailable: true };

    public int FrameBitmapAllocations => _presenter.BitmapAllocations;

    public ulong DisplayedFrameId => Math.Max(
        _presenter.DisplayedFrameId, _sharedTexturePresenter.DisplayedFrameId);

    Control IDockPanelView.Content => this;

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        _schedule.Stop();
        _presenter.Reset();
        _gameViewPresenter.Reset();
        _sharedTexturePresenter.Dispose();
        GameDebugButton.Flyout?.Hide();

        ViewportGrid.ViewportLayoutChanged -= OnViewportLayoutChanged;
        ViewportCanvas.SizeChanged -= OnCanvasSizeChanged;
        if (Application.Current is { } app)
            app.ActualThemeVariantChanged -= OnActualThemeVariantChanged;
        ViewportCanvas.PointerPressed -= OnCanvasPointerPressed;
        ViewportCanvas.PointerMoved -= OnCanvasPointerMoved;
        ViewportCanvas.PointerReleased -= OnCanvasPointerReleased;
        ViewportCanvas.PointerExited -= OnCanvasPointerExited;
        ViewportCanvas.PointerCaptureLost -= OnCanvasPointerCaptureLost;
        ViewportCanvas.PointerWheelChanged -= OnCanvasWheel;
        ViewportCanvas.KeyDown -= OnCanvasKeyDown;
        ViewportCanvas.KeyUp -= OnCanvasKeyUp;
        ViewportCanvas.PropertyChanged -= OnCanvasPropertyChanged;
        ViewportCanvas.RemoveHandler(DragDrop.DragOverEvent, OnViewportDragOver);
        ViewportCanvas.RemoveHandler(DragDrop.DragLeaveEvent, OnViewportDragLeave);
        ViewportCanvas.RemoveHandler(DragDrop.DropEvent, OnViewportDrop);
        PropertyChanged -= OnViewPropertyChanged;

        if (ViewModel is not null)
        {
            ViewModel.Workspace.Viewport.AvailabilityChanged -= OnViewportAvailabilityChanged;
            ViewModel.Workspace.SceneSaveStateChanged -= OnAuthoringStateChanged;
        }
        if (_viewModel is not null)
        {
            _viewModel.TransportChanged -= OnAuthoringStateChanged;
            _viewModel.PropertyChanged -= OnSceneViewModelPropertyChanged;
        }

        // Capture the final pane cameras before the source is released.
        _viewModel?.PersistViewportState();
        foreach (var binding in _bindings)
            binding.Dispose();
        _bindings.Clear();
        DataContext = null;
        _viewModel = null;
        _source = null;
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        var arranged = base.ArrangeOverride(finalSize);
        // The panel's own arrange is the final word on canvas geometry; this
        // also covers hosts where the inner panel event is coalesced.
        UpdateFrameSize();
        return arranged;
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        _topLevel = TopLevel.GetTopLevel(this);
        _window = _topLevel as Window;
        if (_window is not null)
            _window.Deactivated += OnWindowDeactivated;
        if (_source is { IsAvailable: true })
        {
            _schedule.Start();
            ScheduleNextFrame();
        }
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        _schedule.Stop();
        _viewModel?.PersistViewportState();
        if (_window is not null)
            _window.Deactivated -= OnWindowDeactivated;
        _window = null;
        _topLevel = null;
        _source?.ReleaseCameraInput();
        ResetSharedTexturePath();
        base.OnDetachedFromVisualTree(e);
    }

    private void OnAuthoringStateChanged(object? sender, EventArgs e)
    {
        if (_gizmoDragging && ViewModel is { } shell && !shell.Workspace.CanEditScene)
            CancelGizmoDrag();
    }

    private void OnSceneViewModelPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (_viewModel is null)
            return;

        if (e.PropertyName is nameof(SceneViewportViewModel.CameraViewActive)
            or nameof(SceneViewportViewModel.CameraViewAspect))
        {
            UpdatePassepartout();
            return;
        }

        if (e.PropertyName is nameof(SceneViewportViewModel.CursorX)
            or nameof(SceneViewportViewModel.CursorY)
            or nameof(SceneViewportViewModel.CursorZ)
            or nameof(SceneViewportViewModel.PivotMode))
        {
            UpdateCursorOverlay();
            return;
        }

        if (e.PropertyName is nameof(SceneViewportViewModel.MeasureActive)
            or nameof(SceneViewportViewModel.MeasureVisible)
            or nameof(SceneViewportViewModel.MeasureMode)
            or nameof(SceneViewportViewModel.MeasureStartWorld)
            or nameof(SceneViewportViewModel.MeasureVertexWorld)
            or nameof(SceneViewportViewModel.MeasureEndWorld)
            or nameof(SceneViewportViewModel.MeasureDistance)
            or nameof(SceneViewportViewModel.MeasureAngle)
            or nameof(SceneViewportViewModel.MeasureHasStart)
            or nameof(SceneViewportViewModel.MeasureHasVertex)
            or nameof(SceneViewportViewModel.MeasureHasEnd))
        {
            UpdateMeasureOverlay();
            return;
        }

        if (_syncingGameDebugMenu ||
            e.PropertyName != nameof(SceneViewportViewModel.GameDebugMenuOpen))
        {
            return;
        }

        var flyout = GameDebugButton.Flyout;
        if (_viewModel.GameDebugMenuOpen)
        {
            if (flyout is { IsOpen: false })
                flyout.ShowAt(GameDebugButton);
        }
        else if (flyout is { IsOpen: true })
        {
            flyout.Hide();
        }
    }

    private void OnViewOptionsFlyoutOpened(object? sender, EventArgs e)
        => _viewModel?.RefreshTagFilterOptions();

    private void OnGameDebugFlyoutOpened(object? sender, EventArgs e)
    {
        if (_viewModel is null)
            return;
        _syncingGameDebugMenu = true;
        try
        {
            _viewModel.GameDebugMenuOpen = true;
        }
        finally
        {
            _syncingGameDebugMenu = false;
        }

        // The flyout opens from a toolbar Button; move focus into the panel so
        // Escape closes it instead of editing the viewport behind it.
        Dispatcher.UIThread.Post(() =>
        {
            if (sender is Flyout { Content: Control content })
                content.Focus();
        }, DispatcherPriority.Input);
    }

    private void OnGameDebugFlyoutKeyDown(object? sender, KeyEventArgs e)
    {
        if (e.Key == Key.F3)
        {
            e.Handled = true;
            _viewModel?.ToggleGameDebugMenu();
            return;
        }
        if (e.Key != Key.Escape)
            return;
        e.Handled = true;
        _viewModel?.CloseGameDebugMenu();
    }

    private void OnGameDebugFlyoutClosed(object? sender, EventArgs e)
    {
        if (_viewModel is null)
            return;
        _syncingGameDebugMenu = true;
        try
        {
            _viewModel.GameDebugMenuOpen = false;
        }
        finally
        {
            _syncingGameDebugMenu = false;
        }
    }

    private void OnGameDebugPauseClick(object? sender, RoutedEventArgs e)
        => _viewModel?.Pause();

    private void OnGameDebugResumeClick(object? sender, RoutedEventArgs e)
        => _viewModel?.Play();

    private void OnGameDebugStepClick(object? sender, RoutedEventArgs e)
        => _viewModel?.Step();

    private void OnGameDebugStopClick(object? sender, RoutedEventArgs e)
        => _viewModel?.StopTransport();

    private void OnGameDebugCloseClick(object? sender, RoutedEventArgs e)
        => _viewModel?.CloseGameDebugMenu();

    private void OnViewPropertyChanged(object? sender, AvaloniaPropertyChangedEventArgs e)
    {
        if (e.Property != Visual.IsVisibleProperty || _source is not { IsAvailable: true })
            return;

        if (IsEffectivelyVisible)
        {
            _schedule.Start();
            ScheduleNextFrame();
        }
        else
        {
            _schedule.Stop();
        }
    }

    // ── Frame scheduling ──────────────────────────────────────────────────

    private void ScheduleNextFrame()
    {
        if (_disposed || _source is not { IsAvailable: true })
            return;

        TopLevel.GetTopLevel(this)?.RequestAnimationFrame(OnAnimationFrame);
    }

    private void OnAnimationFrame(TimeSpan timestamp)
    {
        if (_disposed || _source is null)
            return;

        var transitionDelta = _lastFrameTime == default(TimeSpan)
            ? 0d
            : (timestamp - _lastFrameTime).TotalSeconds;
        _viewModel?.AdvanceCameraTransition(transitionDelta);

        var sharedTextureActive = false;
        var sharedSnapshot = default(PresentationSharedTextureSnapshot);
        if (IsEffectivelyVisible)
            sharedTextureActive = TryUseSharedTexture(out sharedSnapshot);

        // On the GPU path the shared texture owns the frame id, so the schedule
        // must not fall behind the readback transport's last frame.
        var scheduleFrameId = sharedTextureActive
            ? sharedSnapshot.FrameId
            : _source.LastFrameId;
        var tick = _schedule.Evaluate(
            IsEffectivelyVisible, _disposed, scheduleFrameId);
        if (tick == SceneViewportTick.Idle)
            return;

        if (tick == SceneViewportTick.PumpAndPresent)
        {
            var delta = _lastFrameTime == default(TimeSpan)
                ? 1d / 60d
                : (timestamp - _lastFrameTime).TotalSeconds;
            // Playback is pumped by the shell timer so hiding the Scene panel
            // cannot freeze gameplay. The panel still owns presentation.
            if (_source.TransportState != TransportState.Playing)
                _source.TryPump(delta);
            // v1.58: while the edit-mode transport plays, adopt the
            // host-advanced time so the scrub slider follows playback.
            if (_viewModel is { AnimationTransportPlaying: true })
                _viewModel.RefreshAnimationTransportState();
        }

        _lastFrameTime = timestamp;

        if (sharedTextureActive)
        {
            if (_sharedTexturePresenter.TryPresent(
                    sharedSnapshot, ViewportGrid.RenderScaling))
            {
                PresentSharedTexture(sharedSnapshot);
            }
            else if (_sharedTexturePresenter.IsFailed)
            {
                // Device-lost / import fault: drop the GPU presenter and
                // present the CPU readback frame in this same tick.
                _sharedTexturePolicy.NotifyPresenterFault();
                ResetSharedTexturePath();
                PresentReadbackFrame();
            }
        }
        else
        {
            PresentReadbackFrame();
        }

        if (_viewModel is { ShowPictureInPicture: true })
        {
            // EC-M2.1: the PiP surface uses the same async ring as the main
            // viewport whenever the backend supports it, so a Game View frame
            // is only presented once its DMA copy actually completed.
            if (_source.Capabilities.SupportsAsyncReadback)
            {
                if (_source.TryFetchGameViewFrameAsync(out var asyncGameFrame,
                        out var gamePending) && asyncGameFrame is not null)
                    PresentGameView(asyncGameFrame, async: true);
                // Pending keeps the last complete PiP image; no stale re-send.
            }
            else if (_source.TryFetchGameViewFrame(out var gameFrame) &&
                gameFrame is not null)
            {
                PresentGameView(gameFrame, async: false);
            }
        }

        if (_pickPendingFrames > 0 && _source.Capabilities.SupportsPick)
        {
            var outcome = _source.TryFetchPick(out var sceneEntityId);
            if (outcome == ViewportPickOutcome.Hit)
            {
                if (ViewModel?.Workspace.SceneProjection is { } projection &&
                    projection.TryGetManagedId(sceneEntityId, out var managedId))
                {
                    ApplyPointSelection(managedId);
                    TryInspectPickedVertex(managedId);
                }
                else
                {
                    _source.SetSelection(new[] { sceneEntityId });
                }
                UpdateSurfaceNormalFromPick(ToPoint(_inputState.PickOrigin));
                // Double-click focus runs after the pick has updated the
                // workspace selection, so FocusSelected frames the clicked
                // object (and the active quad pane) rather than stale state.
                if (_focusOnPick)
                    _viewModel?.FocusSelected();
                _focusOnPick = false;
                _pickPendingFrames = 0;
                _pickAdditive = false;
                _pickToggle = false;
            }
            else if (outcome == ViewportPickOutcome.Miss)
            {
                if (_viewModel is { VertexInspectEnabled: true })
                    _viewModel.ClearVertexInspect();
                if (!_pickAdditive && !_pickToggle)
                {
                    ViewModel?.Workspace.Selection.Clear();
                    _source.SetSelection(Array.Empty<ulong>());
                }
                _viewModel?.SetSurfaceNormal(null);
                _focusOnPick = false;
                _pickPendingFrames = 0;
                _pickAdditive = false;
                _pickToggle = false;
            }
            else if (outcome != ViewportPickOutcome.Pending)
            {
                // Outside/Invalid/NotReady/Fault are terminal and must not
                // consume the previous selection or spin forever.
                _focusOnPick = false;
                _pickPendingFrames = 0;
                _pickAdditive = false;
                _pickToggle = false;
                _viewModel?.SetDelta(NovaStrings.Get("viewport.pick.unavailable"));
            }
            else
            {
                --_pickPendingFrames;
            }
        }

        if (_contextPickPending && _source.Capabilities.SupportsPick)
        {
            if (_contextPickFrames-- <= 0)
            {
                _contextPickPending = false;
                ShowContextMenu(_contextMenuPoint, hasEntity: false);
            }
            else
            {
                var outcome = _source.TryFetchPick(out var sceneEntityId);
                if (outcome == ViewportPickOutcome.Hit)
                {
                    _contextPickPending = false;
                    if (ViewModel?.Workspace.SceneProjection is { } projection &&
                        projection.TryGetManagedId(sceneEntityId, out var managedId))
                    {
                        ViewModel.Workspace.Selection.Select(managedId);
                    }
                    ShowContextMenu(_contextMenuPoint, hasEntity: true);
                }
                else if (outcome != ViewportPickOutcome.Pending)
                {
                    _contextPickPending = false;
                    ShowContextMenu(_contextMenuPoint, hasEntity: false);
                }
            }
        }

        if (_marqueePendingFrames > 0 && _source.Capabilities.SupportsRegionPick)
        {
            var region = _source.TryFetchRegionPick();
            if (region.Outcome == ViewportRegionPickOutcome.Completed)
            {
                var ids = _marqueeFilterRegion is { } filter
                    ? FilterRegionPick(filter, region.EntityIds)
                    : region.EntityIds;
                ApplyMarqueeSelection(ids);
                _viewModel?.SetDelta(NovaStrings.Format(
                    "viewport.marquee.result", ids.Length));
                _marqueePendingFrames = 0;
                _marqueeFilterRegion = null;
            }
            else if (region.Outcome != ViewportRegionPickOutcome.Pending)
            {
                // Stale/Failed/Overflow/Fault are terminal; keep the previous
                // selection and report once rather than spinning forever.
                _marqueePendingFrames = 0;
                _marqueeFilterRegion = null;
                _viewModel?.SetDelta(NovaStrings.Get("viewport.marquee.unavailable"));
            }
            else
            {
                --_marqueePendingFrames;
            }
        }

        if (_cyclePickPending && _source.Capabilities.SupportsRegionPick)
        {
            var region = _source.TryFetchRegionPick();
            if (region.Outcome == ViewportRegionPickOutcome.Completed)
            {
                _cyclePickPending = false;
                ApplyCycleSelection(region.EntityIds);
            }
            else if (region.Outcome != ViewportRegionPickOutcome.Pending)
            {
                _cyclePickPending = false;
            }
            else if (--_cyclePendingFrames <= 0)
            {
                _cyclePickPending = false;
            }
        }

        // v1.26 op 80: real per-frame submission count from the host. The
        // non-destructive read keeps the in-engine HUD's reset untouched.
        // v1.43 op 94: the same frame carries the triangle/vertex counters.
        int? drawCalls = _lastPresentedFrame?.Metadata is { } metadata
            ? (int)metadata.DrawCalls
            : _source.TryGetDrawCalls(out var drawCallCount) ? drawCallCount : null;
        var renderStats = _lastPresentedFrame?.Metadata?.RenderStats;
        int? entityCount = _lastPresentedFrame?.Metadata is { } frameMetadata
            ? (int)frameMetadata.EntityCount
            : null;
        _viewModel?.UpdateMetrics(_source.LastFrameSeconds, drawCalls, renderStats, entityCount);
        // Projection polling is shell-global (EditorShellView) so inspector edits
        // still advance while this panel is hidden.
        _viewModel?.RefreshCameraSnapshot();

        ScheduleNextFrame();
    }

    private void StartCyclePick(Point position)
    {
        if (_source is null)
            return;
        var scale = ViewportGrid.RenderScaling;
        var x = (float)(position.X * scale);
        var y = (float)(position.Y * scale);
        const float radius = 6f;
        if (_source.Capabilities.SupportsRegionPick &&
            !_cyclePickPending && _marqueePendingFrames == 0 &&
            _source.RequestRegionPick(
                x - radius, y - radius, x + radius, y + radius))
        {
            _cyclePickPending = true;
            _cyclePendingFrames = 8;
            _viewModel?.SetDelta(NovaStrings.Get("viewport.cycle.pending"));
            return;
        }
        if (_source.Capabilities.SupportsPick && _source.RequestPick(x, y))
        {
            _inputState.SetPickOrigin(ToVector(position));
            _pickPendingFrames = 30;
        }
    }

    private void ApplyCycleSelection(ulong[] entityIds)
    {
        if (ViewModel?.Workspace.SceneProjection is not { } projection ||
            ViewModel.Workspace.Selection is not { } selection)
            return;
        var candidates = new List<UiId>();
        foreach (var nativeId in entityIds)
        {
            if (projection.TryGetManagedId(nativeId, out var managed) &&
                !candidates.Contains(managed))
            {
                candidates.Add(managed);
            }
        }
        if (SelectionCyclePolicy.Next(candidates, selection.SelectedId)
            is not { } next)
            return;
        _pickAdditive = false;
        _pickToggle = false;
        ApplyPointSelection(next);
        UpdateSurfaceNormalFromPick(ToPoint(_inputState.AltPressPoint));
        _viewModel?.SetDelta(NovaStrings.Format(
            "viewport.cycle.result", candidates.Count));
    }

    /// <summary>
    /// Applies Shift/Ctrl semantics to a single native pick. The native pick
    /// returns one entity, so this is the only place that turns it into a
    /// selection transition; the scene projection bridge then pushes the full
    /// ordered id set back to the renderer.
    /// </summary>
    private void ApplyPointSelection(UiId picked)
    {
        if (ViewModel?.Workspace.Selection is not { } selection)
            return;

        UiId[] next;
        if (!_pickAdditive && !_pickToggle)
        {
            next = new[] { picked };
        }
        else
        {
            var set = selection.SelectedIds.ToHashSet();
            if (_pickToggle)
            {
                if (!set.Add(picked))
                    set.Remove(picked);
            }
            else
            {
                set.Add(picked);
            }
            next = set.ToArray();
        }

        UiId? primary = null;
        if (selection.SelectedId is { } current && next.Contains(current))
            primary = current;
        else if (next.Length > 0)
            primary = next[0];
        selection.SetSelection(next, primary);
    }

    private void ApplyMarqueeSelection(ulong[] sceneIds)
    {
        var projection = ViewModel?.Workspace.SceneProjection;
        var selection = ViewModel?.Workspace.Selection;
        if (projection is null || selection is null)
            return;

        var managed = new List<UiId>();
        foreach (var sceneId in sceneIds)
        {
            if (projection.TryGetManagedId(sceneId, out var id))
                managed.Add(id);
        }

        var current = selection.SelectedIds.ToArray();
        UiId[] next;
        if (!_marqueeAdditive && !_marqueeToggle)
        {
            next = managed.ToArray();
        }
        else if (_marqueeToggle)
        {
            var set = current.ToHashSet();
            foreach (var id in managed)
            {
                if (!set.Add(id)) set.Remove(id);
            }
            next = set.ToArray();
        }
        else
        {
            next = current.Concat(managed).Distinct().ToArray();
        }

        selection.SetSelection(next, next.Length > 0 ? next[0] : null);
        _source?.SetSelection(sceneIds);
    }

    /// <summary>Builds the pure screen-space region for the active gesture.</summary>
    private ViewportSelectionRegion BuildMarqueeRegion()
        => ViewportPanelSelectionPolicy.BuildRegion(
            _marqueeShape, ToVector(_marqueeOrigin), ToVector(_marqueeCurrent),
            _marqueePoints.Select(ToVector).ToList());

    /// <summary>
    /// v1.33: submits a circle/lasso region pick through the same PICK op.
    /// Returns false when the source has no shape-aware overload, in which case
    /// the caller falls back to the rectangle candidate set plus the managed
    /// origin filter.
    /// </summary>
    private bool TryRequestShapeRegionPick(ViewportSelectionRegion region, double scale)
    {
        if (_source is null)
            return false;
        var min = region.Min * (float)scale;
        var max = region.Max * (float)scale;
        if (region.Shape == SceneViewportSelectionShape.Circle)
        {
            return _source.RequestRegionPick(
                ViewportRegionPickMask.Circle,
                (float)(region.Start.X * scale),
                (float)(region.Start.Y * scale),
                (float)(region.CircleRadius * scale),
                0f,
                null);
        }
        if (region.Shape == SceneViewportSelectionShape.Lasso &&
            region.Points is { Count: >= 3 } points)
        {
            var wire = ViewportRegionPickMask.FormatPolygonWire(points, (float)scale);
            if (wire.Length == 0)
                return false;
            return _source.RequestRegionPick(
                ViewportRegionPickMask.Polygon,
                min.X, min.Y, max.X, max.Y, wire);
        }
        return false;
    }

    /// <summary>
    /// Blender-style through selection: projects every scene entity origin and
    /// selects anything inside the region, ignoring depth occlusion.
    /// </summary>
    private void ApplyThroughSelection(ViewportSelectionRegion region)
    {
        if (ViewModel?.Workspace.Document is not { } document ||
            ViewModel.Workspace.SceneProjection is not { } projection ||
            _source is null)
            return;
        if (!TryGetActiveViewProjection(_viewProjection))
        {
            _viewModel?.SetDelta(NovaStrings.Get("viewport.marquee.unavailable"));
            return;
        }

        if (!TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight))
            return;
        var enclose = _viewModel?.EncloseSelection == true;
        var nativeIds = new List<ulong>();
        foreach (var node in document.Root.Descendants())
        {
            if (!node.HasComponent(SceneComponentTypes.Transform))
                continue;
            var inside = enclose
                ? NodeBoundsInsideRegion(region, node, paneX, paneY,
                    paneWidth, paneHeight)
                : IsNodeOriginInsideRegion(region, node, paneX, paneY,
                    paneWidth, paneHeight);
            if (!inside)
                continue;
            if (projection.TryGetNativeId(node.Id, out var nativeId))
                nativeIds.Add(nativeId);
        }

        ApplyMarqueeSelection(nativeIds.ToArray());
        _viewModel?.SetDelta(NovaStrings.Format(
            "viewport.marquee.result", nativeIds.Count));
    }

    /// <summary>
    /// Filters the native depth-tested region hit set to the lasso/circle shape.
    /// The native backend only understands a bounding rectangle, so shape
    /// membership is resolved here against projected entity origins.
    /// </summary>
    private ulong[] FilterRegionPick(
        ViewportSelectionRegion region, ulong[] entityIds)
    {
        var projection = ViewModel?.Workspace.SceneProjection;
        var document = ViewModel?.Workspace.Document;
        if (projection is null || document is null ||
            !TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight))
            return entityIds;

        var enclose = _viewModel?.EncloseSelection == true;
        var kept = new List<ulong>(entityIds.Length);
        foreach (var id in entityIds)
        {
            if (!projection.TryGetManagedId(id, out var managed) ||
                document.Find(managed) is not { } node)
                continue;
            var inside = enclose
                ? NodeBoundsInsideRegion(region, node, paneX, paneY,
                    paneWidth, paneHeight)
                : IsNodeOriginInsideRegion(region, node, paneX, paneY,
                    paneWidth, paneHeight);
            if (inside)
                kept.Add(id);
        }
        return kept.ToArray();
    }

    /// <summary>
    /// Origin-point containment used by contact-style lasso/circle filtering.
    /// </summary>
    private bool IsNodeOriginInsideRegion(ViewportSelectionRegion region,
        SceneNode node, double paneX, double paneY,
        double paneWidth, double paneHeight)
        => ViewportPanelSelectionPolicy.IsNodeOriginInsideRegion(
            region, node, _viewProjection, paneX, paneY,
            paneWidth, paneHeight);

    /// <summary>
    /// Enclose containment: projects the node's world AABB and requires its
    /// screen-space bounds to sit fully inside the marquee. Depth occlusion is
    /// intentionally ignored here; Enclose is a spatial rule, not a visibility
    /// rule, and the native candidate set has already rejected other depth
    /// semantics for contact mode.
    /// </summary>
    private bool NodeBoundsInsideRegion(ViewportSelectionRegion region,
        SceneNode node, double paneX, double paneY,
        double paneWidth, double paneHeight)
    {
        if (_viewModel is null ||
            !_viewModel.TryComputeNodeBounds(node, out var min, out var max))
        {
            return false;
        }
        return ViewportPanelSelectionPolicy.AreBoundsInsideRegion(
            region, min, max, _viewProjection, paneX, paneY,
            paneWidth, paneHeight);
    }

    /// <summary>
    /// Resolves the GPU shared-texture path for this tick. The native snapshot
    /// is only trusted when the producer reports a real keyed-mutex handle and
    /// a published frame; until the compositor import is ready the caller must
    /// keep the RGBA readback path alive.
    /// </summary>
    private bool TryUseSharedTexture(
        out PresentationSharedTextureSnapshot snapshot)
    {
        snapshot = default;
        var capable = _source is { Capabilities.SupportsGpuSharedTexture: true };
        var fetched = capable &&
                      _source!.TryGetPresentationSharedTexture(out snapshot);
        var route = _sharedTexturePolicy.Evaluate(new SharedTextureRouteInput(
            CapabilitySupported: capable,
            ProducerAvailable: fetched && snapshot.Available,
            SnapshotUsable: fetched &&
                            SharedTexturePresenter.IsUsableSnapshot(snapshot),
            Status: fetched ? snapshot.Status : 1u,
            Generation: fetched ? snapshot.Generation : 0u,
            PresenterReady: _sharedTexturePresenter.IsReady,
            PresenterFailed: _sharedTexturePresenter.IsFailed));

        switch (route.Action)
        {
            case SharedTextureRouteAction.DisablePresenter:
                _sharedTexturePresenter.Dispose();
                ResetSharedTexturePath();
                return false;
            case SharedTextureRouteAction.ResetPresenter:
                ResetSharedTexturePath();
                return false;
            case SharedTextureRouteAction.StartPresenter:
                _sharedTexturePresenter.TryStart(ViewportSurface);
                return false;
            default:
                return route.Decision == SharedTextureRouteDecision.UseSharedTexture;
        }
    }

    private void PresentReadbackFrame()
    {
        if (_source is null)
            return;
        if (_source.Capabilities.SupportsAsyncReadback)
        {
            if (_source.TryFetchFrameAsync(out var asyncFrame, out _) &&
                asyncFrame is not null)
                Present(asyncFrame, async: true);
            // Pending retains the last complete image; there is no stale re-send.
        }
        else if (_source.TryFetchFrame(out var frame) && frame is not null)
        {
            Present(frame, async: false);
        }
    }

    private void ResetSharedTexturePath()
    {
        _sharedTexturePolicy.NotifyReset();
        _sharedTexturePresenter.Reset();
        ViewportImage.IsVisible = true;
    }

    private void ResetSharedTextureState()
    {
        _sharedTexturePresenter.Dispose();
        _sharedTexturePresenter = new SharedTexturePresenter();
        _sharedTexturePolicy.ResetForNewSession();
        ViewportImage.IsVisible = true;
    }

    private void PresentSharedTexture(PresentationSharedTextureSnapshot snapshot)
    {
        _sharedTexturePolicy.NotifyPresented();
        // The composition visual is drawn above the readback Image; hiding
        // the bitmap prevents a stale PBO frame from peeking through if the
        // GPU update is skipped.
        ViewportImage.IsVisible = false;
        ViewportEmptyHint.IsVisible = false;
        ViewportStateText.Text = _source?.BackendName ?? string.Empty;
        ViewportFrameIdText.Text = NovaStrings.Format(
            "viewport.stats.frame-readout",
            snapshot.FrameId,
            NovaStrings.Get("viewport.readback.shared"));
        UpdateMeasureOverlay();
        UpdateCursorOverlay();
    }

    private void Present(ViewportFrame frame, bool async)
    {
        if (!_presenter.Present(frame, ViewportGrid.RenderScaling))
            return;
        _lastPresentedFrame = frame;
        ViewportEmptyHint.IsVisible = false;
        ViewportStateText.Text = _source?.BackendName ?? string.Empty;
        // Live readback path + presented frame id. Only updated when the
        // presenter accepted the frame, so a pending poll or a late packet
        // never advances the readout.
        var modeText = async
            ? NovaStrings.Get("viewport.readback.async")
            : NovaStrings.Get("viewport.readback.sync");
        ViewportFrameIdText.Text = NovaStrings.Format(
            "viewport.stats.frame-readout", frame.FrameId, modeText);
        UpdateMeasureOverlay();
        UpdateCursorOverlay();
    }

    /// <summary>
    /// Presents one Game View frame. The readout follows the same rule as the
    /// viewport: it advances only after the PiP presenter accepted the frame.
    /// </summary>
    private void PresentGameView(ViewportFrame frame, bool async)
    {
        if (!_gameViewPresenter.Present(frame, ViewportGrid.RenderScaling))
            return;
        var modeText = async
            ? NovaStrings.Get("viewport.readback.async")
            : NovaStrings.Get("viewport.readback.sync");
        GameViewFrameIdText.Text = NovaStrings.Format(
            "viewport.game-view.frame-readout", frame.FrameId, modeText);

        // v1.29: camera banner is driven by the native runtime binding, not by
        // editor camera state. It updates only after a frame was accepted.
        if (_source is not null &&
            _source.TryGetRuntimeGameCamera(out var camera) &&
            _source.Capabilities.SupportsPictureInPicture)
        {
            GameViewCameraBanner.IsVisible = true;
            if (camera.HasRuntimeCamera && !camera.IsFallback &&
                ViewModel?.Workspace.SceneProjection is { } projection &&
                projection.TryGetManagedId(camera.ActiveCameraId, out var managedId) &&
                ViewModel.Workspace.Document.Find(managedId) is { } node)
            {
                GameViewCameraText.Text = NovaStrings.Format(
                    "viewport.game-view.camera", node.Name);
            }
            else
            {
                GameViewCameraText.Text = NovaStrings.Get(
                    "viewport.game-view.camera-fallback");
            }
        }
        else
        {
            GameViewCameraBanner.IsVisible = false;
        }
    }

    // ── Geometry / resize ────────────────────────────────────────────────

    private void OnViewportLayoutChanged(object? sender, EventArgs e) => ReportGeometry();

    private void OnCanvasSizeChanged(object? sender, SizeChangedEventArgs e)
    {
        UpdateFrameSize();
        UpdatePassepartout();
        UpdateMeasureOverlay();
        UpdateCursorOverlay();
    }

    private void OnCanvasPropertyChanged(object? sender, AvaloniaPropertyChangedEventArgs e)
    {
        if (e.Property != InputElement.IsKeyboardFocusWithinProperty)
            return;
        _viewModel?.SetNavigationHintsFocused(
            e.NewValue is bool focused && focused);
    }

    private void OnActualThemeVariantChanged(object? sender, EventArgs e)
    {
        if (_disposed)
            return;
        // Fluent style/resource replacement can briefly detach or re-measure the
        // surface. Reconcile once the render pass is stable so the native target
        // can never remain at its 800x600 bootstrap size.
        Dispatcher.UIThread.Post(() =>
        {
            if (_disposed)
                return;
            ReportGeometry();
            UpdateFrameSize(force: true);
            UpdatePassepartout();
            UpdateMeasureOverlay();
            UpdateCursorOverlay();
        }, DispatcherPriority.Render);
    }

    public void RefreshViewportReadout() => ReportGeometry();

    /// <summary>Last non-empty canvas size, retained across theme re-attach.</summary>
    public ViewportResizeRequest LastValidPhysicalSize => _lastValidResize;

    /// <summary>Last size successfully dispatched to the frame source.</summary>
    public ViewportResizeRequest LastSentPhysicalSize => _lastResize;

    /// <summary>Test/theme seam: reconcile the current canvas with the native target.</summary>
    public void SyncViewportSizeNow() => UpdateFrameSize(force: true);

    private void ReportGeometry()
    {
        if (_disposed)
            return;

        var canvas = ViewportGrid.CanvasRegion;
        var (dip, pixels) = ViewportReadout.Canvas(canvas, ViewportGrid.RenderScaling);

        ViewportSizeText.Text = dip;
        ViewportPixelText.Text = pixels;

        UpdateFrameSize();
        UpdatePassepartout();
        _viewModel?.SetWidth(canvas.Width);
    }

    private void UpdateFrameSize(bool force = false)
    {
        if (_disposed)
            return;

        var canvas = ViewportGrid.CanvasRegion;
        var request = ViewportSizing.ToPhysical(
            canvas.Width, canvas.Height, ViewportGrid.RenderScaling);

        // A detach/theme pass may transiently report 0x0. Never let that erase
        // the last valid size or dispatch a bootstrap default.
        if (request.IsEmpty)
            return;
        _lastValidResize = request;

        if (_source is null ||
            !ViewportSizing.ShouldSend(_lastResize, request, force))
        {
            return;
        }

        if (_source.TryResize(request.Width, request.Height))
            _lastResize = request;
    }

    // ── Availability ──────────────────────────────────────────────────────

    private void OnViewportAvailabilityChanged(object? sender, EventArgs e)
    {
        if (_disposed || ViewModel is null)
            return;

        var viewport = ViewModel.Workspace.Viewport;
        _source = ViewModel.Workspace.ViewportFrameSource;
        ApplyAvailability(viewport.IsAvailable, viewport.BackendName);
        _viewModel?.SyncSourceState();

        if (_source is { IsAvailable: true } && _topLevel is not null)
        {
            // A host that attaches after the panel was created must start the
            // RAF loop too; OnAttachedToVisualTree only sees the initial state.
            _schedule.Start();
            _lastFrameTime = default;
            ScheduleNextFrame();
        }
        else if (_source is not { IsAvailable: true })
        {
            _schedule.Stop();
        }
        ResetSharedTextureState();
    }

    private void ApplyAvailability(bool available, string backendName)
    {
        var live = _source is { IsAvailable: true };
        ViewportEmptyHint.IsVisible = !live && !available;
        ViewportStateText.Text = live
            ? _source!.BackendName
            : available ? backendName : NovaStrings.Get("viewport.state.offline");
    }

    // Pointer: camera orbit, pan, zoom and axis preview.

    private int PaneIndex(Point position, double width, double height)
    {
        var scale = ViewportGrid.RenderScaling;
        if (_viewModel is { SupportsViewportLayout: true } layoutViewModel)
        {
            var splitX = layoutViewModel.SupportsViewportSplit
                ? layoutViewModel.QuadSplitX
                : 0.5d;
            var splitY = layoutViewModel.SupportsViewportSplit
                ? layoutViewModel.QuadSplitY
                : 0.5d;
            return ViewportPaneLayout.PaneAtPointDip(
                position.X, position.Y, width, height, scale,
                layoutViewModel.ViewportLayoutMode, splitX, splitY);
        }
        return ViewportPaneLayout.PaneAtPointDip(
            position.X, position.Y, width, height, scale, 0.5d, 0.5d);
    }

    /// <summary>
    /// v1.35/v1.40: splitter hit test in canvas DIPs. The tolerance covers the
    /// native integer rounding at the ratio boundary. Axis 1 is the vertical
    /// splitter (moves X), axis 2 the horizontal one (moves Y); 0 is a miss.
    /// Columns only own the vertical splitter, rows only the horizontal one.
    /// </summary>
    private int HitTestSplitter(Point position, double width, double height)
    {
        if (_viewModel is not { IsMultiPane: true, SupportsViewportSplit: true } vm ||
            width <= 0d || height <= 0d)
        {
            return 0;
        }
        return ViewportPaneLayout.HitTestSplitterDip(
            position.X, position.Y, width, height,
            ViewportGrid.RenderScaling, vm.ViewportLayoutMode,
            vm.QuadSplitX, vm.QuadSplitY);
    }

    private bool TryBeginSplitDrag(Point position)
    {
        var axis = HitTestSplitter(
            position, ViewportCanvas.Bounds.Width, ViewportCanvas.Bounds.Height);
        if (axis == 0)
            return false;
        _splitDragAxis = axis;
        UpdateSplitDrag(position);
        ViewportCanvas.Cursor = axis == 1
            ? SplitHorizontalCursor.Value
            : SplitVerticalCursor.Value;
        return true;
    }

    private void UpdateSplitDrag(Point position)
    {
        if (_viewModel is not { } vm)
            return;
        var width = Math.Max(1d, ViewportCanvas.Bounds.Width);
        var height = Math.Max(1d, ViewportCanvas.Bounds.Height);
        var scale = ViewportGrid.RenderScaling;
        if (_splitDragAxis == 1)
        {
            vm.QuadSplitX = ViewportPaneLayout.SplitRatioFromDip(
                width, scale, position.X);
        }
        else if (_splitDragAxis == 2)
        {
            vm.QuadSplitY = ViewportPaneLayout.SplitRatioFromDip(
                height, scale, position.Y);
        }
    }

    private void EndSplitDrag()
    {
        _splitDragAxis = 0;
        ViewportCanvas.Cursor = Cursor.Default;
    }

    /// <summary>
    /// v1.34/v1.40: true when interactions must use one composed pane instead
    /// of the full live view.
    /// </summary>
    private bool IsPaneActive
        => _viewModel is { IsMultiPane: true, SupportsViewportLayout: true };

    /// <summary>
    /// Active pane rectangle in DIPs. Single layout returns the whole canvas so
    /// every caller keeps its pre-quad behavior.
    /// </summary>
    private bool TryGetActivePane(
        out double originX, out double originY,
        out double width, out double height)
        => TryGetPaneRect(_viewModel?.ActiveViewportSlot ?? 1,
            out originX, out originY, out width, out height);

    private bool TryGetPaneRect(int slot,
        out double originX, out double originY,
        out double width, out double height)
    {
        originX = 0d;
        originY = 0d;
        width = Math.Max(1d, ViewportCanvas.Bounds.Width);
        height = Math.Max(1d, ViewportCanvas.Bounds.Height);
        if (!IsPaneActive)
            return true;
        var scale = ViewportGrid.RenderScaling;
        var layout = _viewModel?.ViewportLayoutMode
            ?? ViewportPaneLayout.LayoutQuad;
        if (_viewModel is { SupportsViewportSplit: true } viewModel)
        {
            ViewportPaneLayout.PaneRectDip(slot, width, height, scale,
                layout, viewModel.QuadSplitX, viewModel.QuadSplitY,
                out originX, out originY, out width, out height);
        }
        else
        {
            ViewportPaneLayout.PaneRectDip(slot, width, height, scale,
                layout, 0.5d, 0.5d,
                out originX, out originY, out width, out height);
        }
        return width > 0d && height > 0d;
    }

    /// <summary>
    /// Projection for an explicit pane, used by drag previews that may run over
    /// a non-active pane. Single-pane layouts keep the live editor matrix.
    /// </summary>
    private bool TryGetPaneViewProjection(int slot, float[] destination)
    {
        if (_source is null)
            return false;
        var viewModel = _viewModel;
        if (!IsPaneActive || viewModel is null
            || !viewModel.IsMultiPane || !viewModel.SupportsViewportLayout)
        {
            return TryGetActiveViewProjection(destination);
        }
        return slot == viewModel.ActiveViewportSlot
            ? TryGetActiveViewProjection(destination)
            : _source.TryGetViewportViewProjection(slot, destination);
    }

    /// <summary>
    /// v1.34: projection for the active pane; the live editor matrix in single
    /// layout.
    /// </summary>
    private bool TryGetActiveViewProjection(float[] destination)
    {
        if (_source is null)
            return false;
        if (!IsPaneActive)
            return _source.TryGetEditorViewProjection(destination);
        return _source.TryGetViewportViewProjection(
            _viewModel?.ActiveViewportSlot ?? 1, destination);
    }

    /// <summary>
    /// v1.65: routes pane-local pointer events to the active extension tool's
    /// custom Pointer handler (custom drag semantics). Built-in tools and
    /// extension tools without a Pointer handler return false and keep the
    /// existing gizmo/selection paths.
    /// </summary>
    private bool TryRouteCustomToolPointer(
        ViewportToolPointerPhase phase, Point position, KeyModifiers modifiers)
    {
        if (_viewModel is null || _source is null)
            return false;
        if (!TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidthDip, out var paneHeightDip))
        {
            return false;
        }
        var scale = (float)ViewportGrid.RenderScaling;
        var local = new Vector2(
            (float)((position.X - paneX) * scale),
            (float)((position.Y - paneY) * scale));
        var width = (float)(paneWidthDip * scale);
        var height = (float)(paneHeightDip * scale);
        return _viewModel.TryHandleCustomToolPointer(
            phase, local, width, height, (float[])_viewProjection.Clone(),
            modifiers);
    }

    private void OnCanvasPointerPressed(object? sender, PointerPressedEventArgs e)
    {
        var point = e.GetCurrentPoint(ViewportCanvas);
        var alt = e.KeyModifiers.HasFlag(KeyModifiers.Alt);
        var orbit = point.Properties.IsMiddleButtonPressed;

        if (point.Properties.IsLeftButtonPressed)
        {
            _pickAdditive = e.KeyModifiers.HasFlag(KeyModifiers.Shift);
            _pickToggle = e.KeyModifiers.HasFlag(KeyModifiers.Control);
        }

        ViewportCanvas.Focus();
        _source?.CameraModifiers(alt, e.KeyModifiers.HasFlag(KeyModifiers.Shift));

        if (point.Properties.IsLeftButtonPressed &&
            TryBeginSplitDrag(point.Position))
        {
            // v1.35: dragging the quad splitter owns the press; it must not
            // also change the active pane or start a selection.
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (ViewportPointerRoutePolicy.ShouldActivatePane(
                point.Properties.IsLeftButtonPressed,
                _viewModel is { IsMultiPane: true },
                _viewModel is { SupportsViewportLayout: true },
                splitterHandled: false) &&
            _viewModel is { } paneViewModel)
        {
            // v1.34: clicking a pane makes it the navigation target. The pick
            // itself still resolves through that pane's native camera.
            paneViewModel.ActiveViewportSlot = PaneIndex(
                point.Position, ViewportCanvas.Bounds.Width,
                ViewportCanvas.Bounds.Height);
        }

        if (ViewportPointerRoutePolicy.ShouldHandleRightPress(
                point.Properties.IsRightButtonPressed,
                splitterHandled: false, multiPaneHandled: false))
        {
            // Right press is ambiguous until the pointer moves: a short press
            // opens the context menu, a drag (or flight key) orbits the camera.
            _inputState.BeginRightPress(ToVector(point.Position));
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (ViewportPointerRoutePolicy.ShouldHandleAltClick(
                alt, point.Properties.IsLeftButtonPressed,
                splitterHandled: false, rightHandled: false))
        {
            // Alt+click is ambiguous until the pointer moves: a click cycles
            // through the candidates near the cursor, a drag orbits the camera.
            _inputState.BeginAltClick(ToVector(point.Position));
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (ViewportPointerRoutePolicy.ShouldHandleMiddleOrbit(
                orbit, splitterHandled: false, rightHandled: false))
        {
            _viewModel?.ExitCameraView();
            _orbiting = true;
            _lastPointer = point.Position;
            if (point.Properties.IsMiddleButtonPressed) _source?.CameraButton(2, true);
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (ViewportPointerRoutePolicy.ShouldHandleMeasure(
                point.Properties.IsLeftButtonPressed,
                earlierGestureHandled: false,
                _viewModel is { MeasureActive: true }))
        {
            // Ruler mode owns the left click; selection and gizmo capture are
            // suppressed while measuring. Middle/right navigation still works.
            TryAddMeasurePoint(point.Position);
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (point.Properties.IsLeftButtonPressed &&
            _viewModel is { MeshEditEnabled: true, HasMeshEditSelection: true } &&
            TryBeginMeshEditDrag(point.Position))
        {
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (point.Properties.IsLeftButtonPressed &&
            TryRouteCustomToolPointer(
                ViewportToolPointerPhase.Press, point.Position, e.KeyModifiers))
        {
            _customToolPointerCaptured = true;
            _customToolPointerLast = point.Position;
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (point.Properties.IsLeftButtonPressed &&
            TryBeginGizmoDrag(point.Position, e.KeyModifiers))
        {
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (ViewportPointerRoutePolicy.ShouldBeginCircleSelect(
                point.Properties.IsLeftButtonPressed,
                earlierGestureHandled: false,
                _circleSelectArmed,
                _viewModel is { MeshEditEnabled: true },
                _viewModel is { MeshEditNode: not null }))
        {
            _circlePainting = true;
            PaintCircleAt(point.Position);
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (ViewportPointerRoutePolicy.ShouldBeginMeshMarquee(
                point.Properties.IsLeftButtonPressed,
                earlierGestureHandled: false,
                _viewModel is { MeshEditEnabled: true },
                _viewModel is { MeshEditNode: not null },
                _source is { Capabilities.SupportsMeshEdit: true }))
        {
            // Mesh-edit box select owns the left press (the drag/gizmo
            // attempts above already declined); a sub-threshold release
            // falls back to the ordinary element click-pick.
            _meshMarqueeArmed = true;
            _meshMarqueeOrigin = point.Position;
            _meshMarqueeCurrent = point.Position;
            _meshMarqueeAdditive = e.KeyModifiers.HasFlag(KeyModifiers.Shift);
            _meshMarqueeToggle = e.KeyModifiers.HasFlag(KeyModifiers.Control);
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (ViewportPointerRoutePolicy.ShouldBeginRegionMarquee(
                point.Properties.IsLeftButtonPressed,
                earlierGestureHandled: false,
                _source is { Capabilities.SupportsRegionPick: true },
                _inputState.PickArmed))
        {
            _marqueeArmed = true;
            _marqueeOrigin = point.Position;
            _marqueeCurrent = point.Position;
            _marqueeAdditive = e.KeyModifiers.HasFlag(KeyModifiers.Shift);
            _marqueeToggle = e.KeyModifiers.HasFlag(KeyModifiers.Control);
            _marqueeShape = _viewModel?.SelectionShape ??
                            SceneViewportSelectionShape.Box;
            _marqueeThrough = _viewModel?.SelectThrough ?? false;
            _marqueePoints.Clear();
            _marqueePoints.Add(point.Position);
            _focusClickCount = e.ClickCount;
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (ViewportPointerRoutePolicy.ShouldBeginPointPick(
                point.Properties.IsLeftButtonPressed,
                earlierGestureHandled: false,
                _source is { Capabilities.SupportsPick: true }) &&
            _source is { } pickSource)
        {
            pickSource.CameraButton(0, true);
            _inputState.ArmPick(ToVector(point.Position));
            _focusClickCount = e.ClickCount;
        }
    }

    private bool TryBeginMeshEditDrag(Point position)
    {
        if (_viewModel is not { } sceneVm ||
            !TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight))
            return false;
        if (!sceneVm.TryGetMeshEditSelectionWorld(out _,
                out var worldPositions, out var centroid))
            return false;
        var point = new Vector2((float)(position.X - paneX),
            (float)(position.Y - paneY));
        if (!TransformGizmoMath.TryScreenRay(_viewProjection, point,
                (float)paneWidth, (float)paneHeight, out var origin,
                out var direction))
            return false;
        // Axis handles win over the selected-vertex grab: pressing on a
        // drawn X/Y/Z line constrains the drag to that world axis.
        var axisLength = MeshEditAxisLength(worldPositions, centroid);
        if (TransformGizmoMath.TryFindNearestAxis(_viewProjection, point,
                (float)paneWidth, (float)paneHeight, centroid, axisLength,
                10f, out var axis, out _) &&
            TransformGizmoMath.TryRayLineParameter(origin, direction,
                centroid, axis, out var axisStart))
        {
            _meshEditDragging = true;
            _meshEditDragPlanePoint = centroid;
            _meshEditDragPlaneNormal = direction;
            _meshEditDragStartHit = centroid + axis * axisStart;
            _meshEditDragAxis = axis;
            _meshEditDragAxisStart = axisStart;
            _meshEditDragLastDelta = Vector3.Zero;
            _meshEditDragApplied = false;
            return true;
        }
        if (!TransformGizmoMath.TryFindNearestVertex(worldPositions,
                _viewProjection, (float)paneWidth, (float)paneHeight, point,
                12f, out _))
            return false;
        if (!TransformGizmoMath.TryIntersectRayPlane(origin, direction,
                centroid, direction, out var hit))
            return false;
        _meshEditDragging = true;
        _meshEditDragPlanePoint = centroid;
        _meshEditDragPlaneNormal = direction;
        _meshEditDragStartHit = hit;
        _meshEditDragAxis = Vector3.Zero;
        _meshEditDragAxisStart = 0f;
        _meshEditDragLastDelta = Vector3.Zero;
        _meshEditDragApplied = false;
        return true;
    }

    private static float MeshEditAxisLength(Vector3[] worldPositions,
        Vector3 centroid)
    {
        var radius = 0f;
        foreach (var p in worldPositions)
            radius = MathF.Max(radius, (p - centroid).Length());
        return Math.Clamp(radius * 1.5f, 0.5f, 25f);
    }

    private void UpdateMeshEditDrag(Point position)
    {
        if (_viewModel is not { MeshEditEnabled: true } sceneVm ||
            sceneVm.MeshEditNode is not { } node)
        {
            _viewModel?.CancelMeshEditPreview();
            _meshEditDragging = false;
            return;
        }
        if (!TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight))
            return;
        var point = new Vector2((float)(position.X - paneX),
            (float)(position.Y - paneY));
        if (!TransformGizmoMath.TryScreenRay(_viewProjection, point,
                (float)paneWidth, (float)paneHeight, out var origin,
                out var direction))
            return;
        Vector3 worldDelta;
        if (_meshEditDragAxis != Vector3.Zero)
        {
            if (!TransformGizmoMath.TryRayLineParameter(origin, direction,
                    _meshEditDragPlanePoint, _meshEditDragAxis, out var t))
                return;
            worldDelta = _meshEditDragAxis * (t - _meshEditDragAxisStart);
        }
        else
        {
            if (!TransformGizmoMath.TryIntersectRayPlane(origin, direction,
                    _meshEditDragPlanePoint, _meshEditDragPlaneNormal,
                    out var hit))
                return;
            worldDelta = hit - _meshEditDragStartHit;
        }
        var world = sceneVm.MeshEditNode is { } editNode
            ? TransformGizmoMath.WorldTransform(editNode)
            : default;
        var localDelta = Vector3.Transform(
            new Vector3(worldDelta.X / world.Scale.X,
                        worldDelta.Y / world.Scale.Y,
                        worldDelta.Z / world.Scale.Z),
            Quaternion.Inverse(world.Rotation));
        _meshEditDragApplied =
            sceneVm.PreviewMeshEditMove(localDelta) || _meshEditDragApplied;
        _meshEditDragLastDelta = localDelta;
        _ = node;
    }

    private bool TryBeginGizmoDrag(Point position, KeyModifiers modifiers)
    {
        if (_source is null || _viewModel is null || ViewModel is not { } shell ||
            !shell.Workspace.CanEditScene ||
            _viewModel.Tool == SceneViewportTool.Select ||
            !_viewModel.SupportsGizmoState)
        {
            return false;
        }

        var document = shell.Workspace.Document;
        var nodes = shell.Workspace.Selection.SelectedIds
            .Select(document.Find)
            .Where(node => node is not null && !ReferenceEquals(node, document.Root))
            .Select(node => node!)
            .ToArray();
        if (nodes.Length == 0) return false;
        var primary = nodes.FirstOrDefault(node =>
                          node.Id == shell.Workspace.Selection.SelectedId) ?? nodes[0];
        if (!TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidthDip, out var paneHeightDip))
            return false;

        var scale = (float)ViewportGrid.RenderScaling;
        var width = (float)(paneWidthDip * scale);
        var height = (float)(paneHeightDip * scale);
        var pointer = new Vector2(
            (float)((position.X - paneX) * scale),
            (float)((position.Y - paneY) * scale));
        var primaryPivot = TransformGizmoMath.WorldTransform(primary).Position;
        var boundsPivot = _viewModel.TryComputeSelectionBounds(
                nodes, out var boundsMin, out var boundsMax)
            ? SelectionBounds.Center(boundsMin, boundsMax)
            : primaryPivot;
        var pivot = SceneViewportGizmoPolicy.ResolvePivot(
            _viewModel.PivotMode,
            TransformGizmoMath.Pivot(nodes),
            primaryPivot,
            _viewModel.CursorPosition,
            boundsPivot);
        var primaryWorld = TransformGizmoMath.WorldTransform(primary);
        var localSpace = SceneViewportGizmoPolicy.UsesLocalAxes(
            _viewModel.Tool, _viewModel.Space);
        var viewSpace = SceneViewportGizmoPolicy.UsesViewAxes(
            _viewModel.Tool, _viewModel.Space);
        var gimbalSpace = SceneViewportGizmoPolicy.UsesGimbalAxes(
            _viewModel.Tool, _viewModel.Space);
        var normalSpace = SceneViewportGizmoPolicy.UsesNormalAxes(
            _viewModel.Tool, _viewModel.Space);
        GizmoAxes axes;
        var built = normalSpace
            ? BuildNormalAxes(primary, pivot, width, height, out axes)
            : gimbalSpace
                ? BuildGimbalAxes(primary, pivot, width, height, out axes)
                : TransformGizmoMath.TryBuildAxes(_viewProjection, pivot,
                    primaryWorld.Rotation, localSpace, viewSpace,
                    width, height, out axes);
        if (!built ||
            !TransformGizmoMath.TryHit(axes, pointer, scale, out var hit,
                (int)_viewModel.Tool))
        {
            return false;
        }
        if (hit.Plane >= 0 && _viewModel.Tool != SceneViewportTool.Move)
            return false;

        _gizmoDragging = true;
        _gizmoHumanScope = shell.Workspace.CoPilot.BeginGizmoDrag();
        _gizmoPrimary = primary;
        _gizmoPivot = pivot;
        _gizmoHit = hit;
        _gizmoStartPointer = position;
        _gizmoLastPointer = position;
        _gizmoModifiers = modifiers;
        _gizmoConstraintAxis = -1;
        _gizmoConstraintPlane = false;
        _gizmoNumeric = string.Empty;
        _gizmoTargets.Clear();
        _gizmoWeights.Clear();
        _gizmoNeighbors.Clear();
        foreach (var node in nodes)
        {
            _gizmoTargets.Add((node, TransformGizmoMath.ReadTransform(node)));
            _gizmoWeights[node] = 1f;
        }

        // Proportional editing weights the whole transform delta (translation,
        // rotation angle, or scale factor) for unrelated nodes inside the
        // radius, mirroring Blender's object-mode falloff. Neighbors join the
        // same drag and the same single undo entry. Related nodes are excluded
        // by the policy so a parent/child pair is never transformed twice.
        if (_viewModel.ProportionalEditing &&
            ProportionalEditingPolicy.AppliesTo(_viewModel.Tool))
        {
            var neighbors = ProportionalEditingPolicy.CollectNeighbors(
                document.Root, nodes, pivot, _viewModel.ProportionalRadius,
                _viewModel.ProportionalFalloff);
            foreach (var neighbor in neighbors)
            {
                _gizmoTargets.Add((neighbor.Node,
                    TransformGizmoMath.ReadTransform(neighbor.Node)));
                _gizmoWeights[neighbor.Node] = neighbor.Weight;
                _gizmoNeighbors.Add(neighbor.Node);
            }
            ShowProportionalFalloffRing(pivot);
        }
        else
        {
            HideProportionalFalloffRing();
        }

        _viewModel.SetDelta(string.Empty);
        return true;
    }

    private bool BuildGimbalAxes(SceneNode primary, Vector3 pivot,
        float width, float height, out GizmoAxes axes)
    {
        var basis = TransformGizmoMath.GimbalBasis(primary);
        return TransformGizmoMath.TryBuildAxesWithBasis(
            _viewProjection, pivot, basis.X, basis.Y, basis.Z,
            width, height, out axes);
    }

    private bool BuildNormalAxes(SceneNode primary, Vector3 pivot,
        float width, float height, out GizmoAxes axes)
    {
        var normal = _viewModel?.NormalOrientationNormal ??
                     Vector3.Transform(Vector3.UnitZ,
                         TransformGizmoMath.WorldTransform(primary).Rotation);
        var basis = TransformGizmoMath.NormalBasis(normal);
        return TransformGizmoMath.TryBuildAxesWithBasis(
            _viewProjection, pivot, basis.X, basis.Y, basis.Z,
            width, height, out axes);
    }

    private void UpdateSurfaceNormalFromPick(Point point)
    {
        if (_viewModel is null || _source is null)
            return;
        var scale = ViewportGrid.RenderScaling;
        if (_source.TryGetViewportSnapDetail(
                (float)(point.X * scale), (float)(point.Y * scale),
                out var detail) && detail.Valid)
        {
            _snapDetail = detail;
            _viewModel.SetSurfaceHit(
                new Vector3(detail.HitX, detail.HitY, detail.HitZ),
                new Vector3(detail.NormalX, detail.NormalY, detail.NormalZ));
            _viewModel.SetVertexNormal(
                new Vector3(detail.VertexNormalX, detail.VertexNormalY,
                    detail.VertexNormalZ));
        }
        else
        {
            _snapDetail = null;
            _viewModel.SetSurfaceHit(null, null);
            _viewModel.SetVertexNormal(null);
        }
    }

    /// <summary>
    /// Ruler click: resolve the surface point with the same CPU pick used by
    /// snap detail, then hand its world position to the view model. Empty
    /// space reports a reason instead of silently starting at an arbitrary
    /// depth.
    /// </summary>
    private bool TryAddMeasurePoint(Point position)
    {
        if (_viewModel is null || _source is null)
            return false;
        var scale = ViewportGrid.RenderScaling;
        if (!_source.TryGetViewportPickDetail(
                (float)(position.X * scale), (float)(position.Y * scale),
                out var detail) || !detail.Valid)
        {
            _viewModel.SetDelta(NovaStrings.Get("viewport.measure.no-hit"));
            return false;
        }

        var point = new Vector3(detail.HitX, detail.HitY, detail.HitZ);
        // Ruler placement honors the viewport snap settings: vertex/edge
        // targets and the absolute grid come from the same native snap detail
        // the gizmo uses, so measuring can land exactly on authored geometry.
        if (_viewModel.SnapEnabled
            && _source.TryGetViewportSnapDetail(
                (float)(position.X * scale), (float)(position.Y * scale),
                out var snap) && snap.Valid)
        {
            point = TransformGizmoMath.SnapPickPoint(
                point,
                new Vector3(snap.VertexX, snap.VertexY, snap.VertexZ),
                new Vector3(snap.FaceX, snap.FaceY, snap.FaceZ),
                new Vector3(snap.EdgeAX, snap.EdgeAY, snap.EdgeAZ),
                new Vector3(snap.EdgeBX, snap.EdgeBY, snap.EdgeBZ),
                _viewModel.SnapMode, _viewModel.SnapStep);
        }

        return _viewModel.AddMeasurePoint(point);
    }

    private void OnViewportDragOver(object? sender, DragEventArgs e)
    {
        if (ViewModel is not { } shell
            || !e.Data.Contains(AssetBrowserViewModel.DragFormat))
        {
            return;
        }

        var relative = ReadAssetPath(e);
        var point = e.GetPosition(ViewportCanvas);
        var accepted = relative is not null
            && shell.Scene.CanDropAssetAt(relative,
                point.X, point.Y, ViewportGrid.RenderScaling);
        if (accepted && !SceneViewportViewModel.IsMaterialAsset(relative!))
        {
            UpdateDropPreview(point);
        }
        else
        {
            // Materials bind to the entity under the pointer, so the surface
            // placement ring would promise a new entity the drop never makes.
            HideDropPreview();
        }
        e.DragEffects = accepted ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private void OnViewportDragLeave(object? sender, RoutedEventArgs e)
        => HideDropPreview();

    private void OnViewportDrop(object? sender, DragEventArgs e)
    {
        HideDropPreview();
        if (ViewModel is not { } shell
            || !e.Data.Contains(AssetBrowserViewModel.DragFormat))
        {
            return;
        }

        var relative = ReadAssetPath(e);
        if (relative is null)
        {
            e.Handled = true;
            return;
        }

        var point = e.GetPosition(ViewportCanvas);
        var accepted = shell.Scene.DropAssetAt(
            relative, point.X, point.Y, ViewportGrid.RenderScaling);
        e.DragEffects = accepted ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    /// <summary>
    /// Projects the world point the drop would actually use (surface hit +
    /// snap, or the 3D-cursor fallback) through the pane under the pointer.
    /// Keeping the preview on the real placement point avoids showing a ring
    /// under the cursor while the entity lands somewhere else.
    /// </summary>
    private void UpdateDropPreview(Point point)
    {
        if (ViewModel is not { } shell)
        {
            HideDropPreview();
            return;
        }

        // A no-hit result still carries the honest 3D-cursor fallback, so the
        // preview and the drop always agree on the landing point.
        shell.Scene.TryResolvePreviewPlacement(
            point.X, point.Y, ViewportGrid.RenderScaling,
            out var world, out _);

        var slot = shell.Scene.IsMultiPane && shell.Scene.SupportsViewportLayout
            ? PaneIndex(point, ViewportCanvas.Bounds.Width,
                ViewportCanvas.Bounds.Height)
            : shell.Scene.ActiveViewportSlot;
        if (!TryGetPaneViewProjection(slot, _dropPreviewProjection)
            || !TryGetPaneRect(slot, out var paneX, out var paneY,
                out var paneWidth, out var paneHeight)
            || !TransformGizmoMath.TryProjectWorld(
                _dropPreviewProjection, world,
                (float)paneWidth, (float)paneHeight, out var local))
        {
            HideDropPreview();
            return;
        }

        var x = local.X + paneX;
        var y = local.Y + paneY;
        Canvas.SetLeft(DropPreviewRing, x - 11d);
        Canvas.SetTop(DropPreviewRing, y - 11d);
        Canvas.SetLeft(DropPreviewDot, x - 3d);
        Canvas.SetTop(DropPreviewDot, y - 3d);
        DropPreviewOverlay.IsVisible = true;
    }

    private void HideDropPreview()
        => DropPreviewOverlay.IsVisible = false;

    private static string? ReadAssetPath(DragEventArgs e)
    {
        var payload = e.Data.Get(AssetBrowserViewModel.DragFormat) as string;
        if (string.IsNullOrEmpty(payload))
            return null;

        var prefix = AssetBrowserViewModel.DragFormat + ":";
        return payload.StartsWith(prefix, StringComparison.Ordinal)
            ? payload[prefix.Length..]
            : payload;
    }

    private float GizmoTargetWeight(SceneNode node)
        => _gizmoWeights.TryGetValue(node, out var weight) ? weight : 1f;

    private void UpdateGizmoDrag(Point position, KeyModifiers modifiers)
    {
        if (!_gizmoDragging || _gizmoPrimary is not { } primary ||
            _viewModel is null || ViewModel is not { } shell)
            return;
        if (!shell.Workspace.CanEditScene)
        {
            CancelGizmoDrag();
            return;
        }
        var changed = false;
        var scale = (float)ViewportGrid.RenderScaling;
        if (!TryGetActivePane(out var paneX, out var paneY,
                out var paneWidthDip, out var paneHeightDip))
        {
            CancelGizmoDrag();
            return;
        }
        var pointer = new Vector2(
            (float)((position.X - paneX) * scale),
            (float)((position.Y - paneY) * scale));
        var start = new Vector2(
            (float)((_gizmoStartPointer.X - paneX) * scale),
            (float)((_gizmoStartPointer.Y - paneY) * scale));
        var delta = pointer - start;
        var widthDip = (float)(paneWidthDip * scale);
        var heightDip = (float)(paneHeightDip * scale);

        var localSpace = SceneViewportGizmoPolicy.UsesLocalAxes(
            _viewModel.Tool, _viewModel.Space);
        var viewSpace = SceneViewportGizmoPolicy.UsesViewAxes(
            _viewModel.Tool, _viewModel.Space);
        var gimbalSpace = SceneViewportGizmoPolicy.UsesGimbalAxes(
            _viewModel.Tool, _viewModel.Space);
        var normalSpace = SceneViewportGizmoPolicy.UsesNormalAxes(
            _viewModel.Tool, _viewModel.Space);
        var primaryWorld = TransformGizmoMath.WorldTransform(primary);
        GizmoAxes axes;
        var built = normalSpace
            ? BuildNormalAxes(primary, _gizmoPivot, widthDip, heightDip, out axes)
            : gimbalSpace
                ? BuildGimbalAxes(primary, _gizmoPivot, widthDip, heightDip, out axes)
                : TransformGizmoMath.TryBuildAxes(_viewProjection, _gizmoPivot,
                    primaryWorld.Rotation, localSpace, viewSpace,
                    widthDip, heightDip, out axes);
        if (!built)
        {
            CancelGizmoDrag();
            return;
        }

        _gizmoLastPointer = position;
        _gizmoModifiers = modifiers;
        var precision = TransformDragPolicy.PrecisionScale(
            (modifiers & KeyModifiers.Shift) != 0,
            (modifiers & KeyModifiers.Control) != 0);
        var hasNumeric =
            TransformDragPolicy.TryParseNumber(_gizmoNumeric, out var numericValue);
        if (!hasNumeric && _gizmoNumeric.Length > 0)
        {
            // A partial entry such as "-" is not a number yet; keep the start
            // pose and echo the raw buffer instead of a stale pointer delta.
            foreach (var (node, nodeStart) in _gizmoTargets)
                TransformGizmoMath.WritePreview(node, nodeStart);
            PushGizmoOverrides();
            _viewModel.SetDelta(_gizmoNumeric);
            return;
        }

        var snap = _viewModel.SnapEnabled;
        var snapStep = _viewModel.Tool switch
        {
            SceneViewportTool.Rotate => _viewModel.RotationSnapDegrees,
            SceneViewportTool.Scale => _viewModel.ScaleSnapStep,
            _ => _viewModel.SnapStep,
        };
        var center = _gizmoHit.IsCenter;
        var axis = _gizmoHit.Axis;
        var individual = _viewModel.PivotMode == SceneViewportPivotMode.Individual;
        var worldAxis = center ? axes.WorldZ : axes.WorldAxis(axis);
        var screenDirection = center
            ? Vector2.Normalize(new Vector2(0f, -1f))
            : _gizmoHit.ScreenDirection;
        if (_viewModel.Tool == SceneViewportTool.Rotate)
        {
            var rotationAxis = worldAxis;
            if (_gizmoConstraintAxis >= 0)
            {
                rotationAxis = axes.WorldAxis(_gizmoConstraintAxis);
            }
            else if (center &&
                TransformGizmoMath.TryGetCameraPlane(
                    _viewProjection, _gizmoPivot, widthDip, heightDip,
                    out var cameraRight, out var cameraUp,
                    out _, out _))
            {
                // The centre rotate handle follows the view axis, not world Z.
                rotationAxis = Vector3.Normalize(Vector3.Cross(cameraRight, cameraUp));
            }

            var degrees = hasNumeric
                ? numericValue
                : TransformDragPolicy.ApplyPrecision(
                    TransformGizmoMath.RotateDegrees(delta, screenDirection),
                    precision);
            if (!hasNumeric && snap && snapStep > 0f)
                degrees = MathF.Round(degrees / snapStep) * snapStep;
            foreach (var (node, nodeStart) in _gizmoTargets)
            {
                changed |= TransformGizmoMath.WritePreview(node, nodeStart);
                // Falloff neighbors rotate around the shared drag pivot by a
                // weighted angle; the Individual pivot only ever applies to
                // the selection itself.
                var isNeighbor = _gizmoNeighbors.Contains(node);
                var weight = GizmoTargetWeight(node);
                var nodePivot = !isNeighbor && individual
                    ? TransformGizmoMath.WorldTransform(node).Position
                    : _gizmoPivot;
                changed |= TransformGizmoMath.WritePreview(node,
                    TransformGizmoMath.RotateAroundPivot(node, nodePivot,
                        rotationAxis,
                        ProportionalEditingPolicy.WeightedDegrees(
                            degrees, weight)));
            }
            var displayAxis = TransformDragPolicy.ResolveAxis(
                axis, _gizmoConstraintAxis);
            _viewModel.SetDelta(
                center && _gizmoConstraintAxis < 0
                    ? $"All {degrees:+0.0;-0.0}°"
                    : $"{AxisName(displayAxis)} {degrees:+0.0;-0.0}°");
        }
        else if (_viewModel.Tool == SceneViewportTool.Scale)
        {
            var scaleAxis = TransformDragPolicy.ResolveAxis(
                axis, _gizmoConstraintAxis);
            var planeLocked = _gizmoConstraintAxis >= 0 && _gizmoConstraintPlane;
            var uniform = center && _gizmoConstraintAxis < 0;
            var factor = hasNumeric
                ? numericValue
                : TransformDragPolicy.ApplyScalePrecision(
                    TransformGizmoMath.ScaleFactor(delta, screenDirection),
                    precision);
            if (!hasNumeric && snap && snapStep > 0f)
                factor = Math.Max(TransformGizmoMath.MinimumScaleFactor,
                    MathF.Round(factor / snapStep) * snapStep);
            factor = Math.Max(TransformGizmoMath.MinimumScaleFactor, factor);
            var planeFirstAxis = -1;
            var planeSecondAxis = -1;
            if (planeLocked)
                (planeFirstAxis, planeSecondAxis) =
                    TransformDragPolicy.PlaneAxesExcluding(_gizmoConstraintAxis);
            foreach (var (node, nodeStart) in _gizmoTargets)
            {
                changed |= TransformGizmoMath.WritePreview(node, nodeStart);
                // Falloff neighbors scale around the shared drag pivot with a
                // factor blended toward identity by their weight
                // (1 + (factor - 1) * weight); a zero-weight neighbor keeps
                // factor 1 even though it remains a drag target for the ring.
                var isNeighbor = _gizmoNeighbors.Contains(node);
                var weight = GizmoTargetWeight(node);
                var effectiveFactor =
                    ProportionalEditingPolicy.WeightedScaleFactor(factor, weight);
                var nodePivot = !isNeighbor && individual
                    ? TransformGizmoMath.WorldTransform(node).Position
                    : _gizmoPivot;
                if (planeLocked)
                {
                    changed |= TransformGizmoMath.WritePreview(node,
                        TransformGizmoMath.ScalePlaneAroundPivot(node,
                            nodePivot, _gizmoConstraintAxis,
                            axes.WorldAxis(planeFirstAxis),
                            axes.WorldAxis(planeSecondAxis), effectiveFactor));
                }
                else
                {
                    changed |= TransformGizmoMath.WritePreview(node,
                        TransformGizmoMath.ScaleAroundPivot(node, nodePivot,
                            scaleAxis, axes.WorldAxis(scaleAxis), effectiveFactor,
                            uniform));
                }
            }
            if (planeLocked)
            {
                _viewModel.SetDelta(
                    $"{AxisName(planeFirstAxis)}{AxisName(planeSecondAxis)} " +
                    $"×{factor:0.###}");
            }
            else
            {
                _viewModel.SetDelta(uniform
                    ? $"All ×{factor:0.###}"
                    : $"{AxisName(scaleAxis)} ×{factor:0.###}");
            }
        }
        else
        {
            var plane = _gizmoHit.Plane;
            var constraint = _gizmoConstraintAxis;
            var planeLocked = constraint >= 0 && _gizmoConstraintPlane;
            var constrainedValue = 0f;
            var planeFirstAxis = -1;
            var planeSecondAxis = -1;
            Vector3 worldDelta;
            if (planeLocked)
            {
                (planeFirstAxis, planeSecondAxis) =
                    TransformDragPolicy.PlaneAxesExcluding(constraint);
                var firstScreen = axes.End(planeFirstAxis) - axes.Origin;
                var secondScreen = axes.End(planeSecondAxis) - axes.Origin;
                if (firstScreen.Length() < 1e-4f ||
                    secondScreen.Length() < 1e-4f)
                {
                    CancelGizmoDrag();
                    return;
                }

                var firstUnits = TransformGizmoMath.TranslateUnits(
                    delta, Vector2.Normalize(firstScreen));
                var secondUnits = TransformGizmoMath.TranslateUnits(
                    delta, Vector2.Normalize(secondScreen));
                if (hasNumeric)
                {
                    // A typed distance follows the current in-plane drag
                    // direction, so Shift+X then 2.5 still moves 2.5 units.
                    var magnitude = new Vector2(firstUnits, secondUnits).Length();
                    if (magnitude > 1e-6f)
                    {
                        var ratio = numericValue / magnitude;
                        firstUnits *= ratio;
                        secondUnits *= ratio;
                    }
                    else
                    {
                        firstUnits = numericValue;
                        secondUnits = 0f;
                    }
                }
                else
                {
                    firstUnits *= precision;
                    secondUnits *= precision;
                    if (snap && snapStep > 0f &&
                        _viewModel.SnapMode is SceneViewportSnapMode.Absolute
                            or SceneViewportSnapMode.Incremental)
                    {
                        var absolute = _viewModel.SnapMode ==
                            SceneViewportSnapMode.Absolute;
                        firstUnits = TransformGizmoMath.SnapAxisUnits(
                            _gizmoPivot, axes.WorldAxis(planeFirstAxis),
                            firstUnits, snapStep, absolute);
                        secondUnits = TransformGizmoMath.SnapAxisUnits(
                            _gizmoPivot, axes.WorldAxis(planeSecondAxis),
                            secondUnits, snapStep, absolute);
                    }
                }

                worldDelta =
                    axes.WorldAxis(planeFirstAxis) * firstUnits +
                    axes.WorldAxis(planeSecondAxis) * secondUnits;
                // Gimbal/normal bases are not guaranteed orthogonal; remove
                // any residue along the excluded axis so the lock is exact.
                worldDelta = TransformDragPolicy.ProjectOntoPlane(
                    worldDelta, axes.WorldAxis(constraint));
                if (!hasNumeric && snap && _snapDetail is { Valid: true } &&
                    _viewModel.SnapMode is SceneViewportSnapMode.Surface
                        or SceneViewportSnapMode.Vertex
                        or SceneViewportSnapMode.Edge
                        or SceneViewportSnapMode.Face)
                {
                    // Detail snaps target a 3D point; keep the result inside
                    // the locked plane instead of silently leaving it.
                    worldDelta = TransformDragPolicy.ProjectOntoPlane(
                        ApplyGizmoSnapDetail(worldDelta, _gizmoPivot),
                        axes.WorldAxis(constraint));
                }
            }
            else if (constraint >= 0)
            {
                var axisScreen = axes.End(constraint) - axes.Origin;
                var units = hasNumeric
                    ? numericValue
                    : TransformDragPolicy.ApplyPrecision(
                        TransformGizmoMath.TranslateUnits(
                            delta,
                            axisScreen.Length() >= 1e-4f
                                ? Vector2.Normalize(axisScreen)
                                : screenDirection),
                        precision);
                if (!hasNumeric && snap && snapStep > 0f)
                {
                    units = TransformGizmoMath.SnapAxisUnits(
                        _gizmoPivot, axes.WorldAxis(constraint), units, snapStep,
                        _viewModel.SnapMode == SceneViewportSnapMode.Absolute);
                }
                constrainedValue = units;
                worldDelta = axes.WorldAxis(constraint) * units;
            }
            else if (hasNumeric)
            {
                var numericAxis = TransformDragPolicy.ResolveAxis(axis, -1);
                constrainedValue = numericValue;
                worldDelta = axes.WorldAxis(numericAxis) * numericValue;
            }
            else if (center)
            {
                if (TransformGizmoMath.TryGetCameraPlane(
                        _viewProjection, _gizmoPivot, widthDip, heightDip,
                        out var cameraRight, out var cameraUp,
                        out var screenRight, out var screenUp))
                {
                    worldDelta =
                        cameraRight * TransformGizmoMath.TranslateUnits(
                            delta, screenRight) +
                        cameraUp * TransformGizmoMath.TranslateUnits(
                            delta, screenUp);
                }
                else
                {
                    var dirX = axes.X - axes.Origin;
                    var dirY = axes.Y - axes.Origin;
                    if (dirX.Length() < 1e-4f || dirY.Length() < 1e-4f)
                    {
                        CancelGizmoDrag();
                        return;
                    }
                    dirX = Vector2.Normalize(dirX);
                    dirY = Vector2.Normalize(dirY);
                    worldDelta = axes.WorldX * TransformGizmoMath.TranslateUnits(delta, dirX) +
                                 axes.WorldY * TransformGizmoMath.TranslateUnits(delta, dirY);
                }
            }
            else if (plane >= 0)
            {
                var firstAxis = plane == 2 ? 1 : 0;
                var secondAxis = plane == 0 ? 1 : 2;
                var first = axes.End(firstAxis) - axes.Origin;
                var second = axes.End(secondAxis) - axes.Origin;
                if (first.Length() < 1e-4f || second.Length() < 1e-4f)
                {
                    CancelGizmoDrag();
                    return;
                }
                worldDelta = axes.WorldAxis(firstAxis) *
                                 TransformGizmoMath.TranslateUnits(
                                     delta, Vector2.Normalize(first)) +
                             axes.WorldAxis(secondAxis) *
                                 TransformGizmoMath.TranslateUnits(
                                     delta, Vector2.Normalize(second));
            }
            else
            {
                var units = TransformGizmoMath.TranslateUnits(delta, screenDirection);
                worldDelta = worldAxis * units;
            }
            if (!hasNumeric && constraint < 0)
            {
                worldDelta *= precision;
                if (snap && _snapDetail is { Valid: true } &&
                    _viewModel.SnapMode is SceneViewportSnapMode.Surface
                        or SceneViewportSnapMode.Vertex
                        or SceneViewportSnapMode.Edge
                        or SceneViewportSnapMode.Face)
                {
                    worldDelta = ApplyGizmoSnapDetail(worldDelta, _gizmoPivot);
                }
                else if (snap)
                {
                    worldDelta =
                        _viewModel.SnapMode == SceneViewportSnapMode.Incremental
                            ? TransformGizmoMath.SnapWorldDeltaIncremental(
                                worldDelta, snapStep)
                            : TransformGizmoMath.SnapWorldDelta(
                                _gizmoPivot, worldDelta, snapStep);
                }
            }
            foreach (var (node, nodeStart) in _gizmoTargets)
            {
                changed |= TransformGizmoMath.WritePreview(node, nodeStart);
                var weight = GizmoTargetWeight(node);
                changed |= TransformGizmoMath.WritePreview(node,
                    TransformGizmoMath.TranslateWorld(node, worldDelta * weight));
            }
            string deltaText;
            if (planeLocked)
            {
                var firstAxisWorld = axes.WorldAxis(planeFirstAxis);
                var secondAxisWorld = axes.WorldAxis(planeSecondAxis);
                var firstValue = firstAxisWorld.LengthSquared() > 1e-8f
                    ? Vector3.Dot(worldDelta, Vector3.Normalize(firstAxisWorld))
                    : 0f;
                var secondValue = secondAxisWorld.LengthSquared() > 1e-8f
                    ? Vector3.Dot(worldDelta, Vector3.Normalize(secondAxisWorld))
                    : 0f;
                deltaText = $"{AxisName(planeFirstAxis)} " +
                            $"{firstValue:+0.###;-0.###}  " +
                            $"{AxisName(planeSecondAxis)} " +
                            $"{secondValue:+0.###;-0.###}";
            }
            else if (constraint >= 0 || hasNumeric)
            {
                var displayAxis = TransformDragPolicy.ResolveAxis(axis, constraint);
                deltaText = $"{AxisName(displayAxis)} " +
                            $"{constrainedValue:+0.###;-0.###}";
            }
            else if (center)
            {
                deltaText = $"X {worldDelta.X:+0.###;-0.###}  " +
                            $"Y {worldDelta.Y:+0.###;-0.###}";
            }
            else if (plane >= 0)
            {
                var firstLabel = plane == 2 ? "Y" : "X";
                var firstValue = plane == 2 ? worldDelta.Y : worldDelta.X;
                var secondLabel = plane == 0 ? "Y" : "Z";
                var secondValue = plane == 0 ? worldDelta.Y : worldDelta.Z;
                deltaText = (plane switch { 0 => "XY ", 1 => "XZ ", _ => "YZ " }) +
                            $"{firstLabel} {firstValue:+0.###;-0.###}  " +
                            $"{secondLabel} {secondValue:+0.###;-0.###}";
            }
            else
            {
                deltaText = $"{AxisName(axis)} " +
                            $"{Vector3.Dot(worldDelta, worldAxis):+0.###;-0.###}";
            }
            _viewModel.SetDelta(deltaText);
        }
        if (changed)
            shell.Workspace.Document.MarkChanged();
        PushGizmoOverrides();
    }

    /// <summary>
    /// v1.54: mirrors the live preview transforms to the native host as
    /// ephemeral overrides so the native gizmo and meshes track the
    /// pointer this frame instead of waiting for the ack-gated projection
    /// patch. Cleared when the drag ends; the committed document state
    /// then flows through the normal bridge patch.
    /// </summary>
    private void PushGizmoOverrides()
    {
        if (ViewModel is not { } shell)
            return;
        var source = shell.Workspace.ViewportFrameSource;
        var bridge = shell.Workspace.SceneProjection;
        if (source is null || bridge is null ||
            !source.Capabilities.SupportsTransformOverrides)
            return;
        foreach (var (node, _) in _gizmoTargets)
        {
            if (!bridge.Identity.TryGetNativeId(node.Id, out var nativeId))
                continue;
            var local = TransformGizmoMath.ReadTransform(node);
            var values = new float[9];
            for (var i = 0; i < values.Length; i++)
                values[i] = (float)local[i];
            source.SetTransformOverride(nativeId, values);
        }
    }

    private Vector3 ApplyGizmoSnapDetail(Vector3 worldDelta, Vector3 pivot)
    {
        if (_viewModel is null || _snapDetail is not { Valid: true } detail)
            return worldDelta;
        var target = pivot + worldDelta;
        return _viewModel.SnapMode switch
        {
            SceneViewportSnapMode.Surface =>
                TransformGizmoMath.SnapWorldDeltaToPlane(pivot, worldDelta,
                    new Vector3(detail.HitX, detail.HitY, detail.HitZ),
                    new Vector3(detail.NormalX, detail.NormalY,
                        detail.NormalZ)),
            SceneViewportSnapMode.Vertex =>
                TransformGizmoMath.SnapWorldDeltaToPoint(pivot,
                    new Vector3(detail.VertexX, detail.VertexY,
                        detail.VertexZ)),
            SceneViewportSnapMode.Edge =>
                TransformGizmoMath.SnapWorldDeltaToEdge(pivot, target,
                    new Vector3(detail.EdgeAX, detail.EdgeAY, detail.EdgeAZ),
                    new Vector3(detail.EdgeBX, detail.EdgeBY, detail.EdgeBZ)),
            SceneViewportSnapMode.Face =>
                TransformGizmoMath.SnapWorldDeltaToPoint(pivot,
                    new Vector3(detail.FaceX, detail.FaceY, detail.FaceZ)),
            _ => worldDelta,
        };
    }

    private void CommitGizmoDrag()
    {
        if (!_gizmoDragging || _viewModel is null || ViewModel is not { } shell)
        {
            EndGizmoDrag();
            return;
        }
        if (!shell.Workspace.CanEditScene)
        {
            CancelGizmoDrag();
            return;
        }
        var keys = new[]
        {
            "position.x", "position.y", "position.z",
            "rotation.x", "rotation.y", "rotation.z",
            "scale.x", "scale.y", "scale.z",
        };
        var commands = new List<IUndoableCommand>();
        var restored = false;
        foreach (var (node, nodeStart) in _gizmoTargets)
        {
            var end = TransformGizmoMath.ReadTransform(node);
            restored |= TransformGizmoMath.WritePreview(node, nodeStart);
            for (var index = 0; index < keys.Length; index++)
            {
                if (!nodeStart.HasProperty(index)) continue;
                var startValue = nodeStart[index];
                var finish = end[index];
                if (Math.Abs(startValue - finish) < 1e-9) continue;
                commands.Add(new EditPropertyCommand(
                    shell.Workspace.Document, node, keys[index], finish));
            }
        }
        if (commands.Count > 0)
        {
            try
            {
                shell.Workspace.History.Execute(new CompositeCommand(
                    "Transform", shell.Workspace.Document.ContextId, commands));
            }
            catch (InvalidOperationException)
            {
                CancelGizmoDrag();
                return;
            }
        }
        else if (restored)
        {
            shell.Workspace.Document.MarkChanged();
        }
        _viewModel.SetDelta(string.Empty);
        EndGizmoDrag();
    }

    private void CancelGizmoDrag()
    {
        if (_gizmoDragging && _viewModel is not null && ViewModel is { } shell)
        {
            var restored = false;
            foreach (var (node, nodeStart) in _gizmoTargets)
                restored |= TransformGizmoMath.WritePreview(node, nodeStart);
            if (restored)
                shell.Workspace.Document.MarkChanged();
        }
        _viewModel?.SetDelta(string.Empty);
        EndGizmoDrag();
    }

    private void EndGizmoDrag()
    {
        var humanScope = _gizmoHumanScope;
        _gizmoHumanScope = null;
        humanScope?.Dispose();
        if (_gizmoDragging && ViewModel is { } shell)
        {
            var source = shell.Workspace.ViewportFrameSource;
            if (source is not null &&
                source.Capabilities.SupportsTransformOverrides)
                source.ClearTransformOverrides();
        }
        _gizmoDragging = false;
        _gizmoPrimary = null;
        _gizmoTargets.Clear();
        _gizmoWeights.Clear();
        _gizmoNeighbors.Clear();
        _gizmoConstraintAxis = -1;
        _gizmoConstraintPlane = false;
        _gizmoNumeric = string.Empty;
        _gizmoModifiers = KeyModifiers.None;
        HideProportionalFalloffRing();
    }

    /// <summary>
    /// Rebuilds the falloff neighbor set after a mid-drag radius change. The
    /// preview is first rewound to the drag-start snapshots so membership and
    /// weights are measured from authored poses, not from the half-dragged
    /// preview; the current pointer pose is then re-applied through the normal
    /// update path, keeping one undo entry for the whole gesture.
    /// </summary>
    private void RebuildProportionalNeighbors()
    {
        if (!_gizmoDragging || _viewModel is null ||
            ViewModel is not { } shell ||
            !ProportionalEditingPolicy.AppliesTo(_viewModel.Tool))
        {
            return;
        }

        var selected = new List<SceneNode>();
        foreach (var (node, nodeStart) in _gizmoTargets)
        {
            TransformGizmoMath.WritePreview(node, nodeStart);
            if (!_gizmoNeighbors.Contains(node))
                selected.Add(node);
        }

        _gizmoTargets.RemoveAll(target => _gizmoNeighbors.Contains(target.Node));
        _gizmoNeighbors.Clear();
        foreach (var node in selected)
            _gizmoWeights[node] = 1f;

        var neighbors = ProportionalEditingPolicy.CollectNeighbors(
            shell.Workspace.Document.Root, selected, _gizmoPivot,
            _viewModel.ProportionalRadius, _viewModel.ProportionalFalloff);
        foreach (var neighbor in neighbors)
        {
            _gizmoTargets.Add((neighbor.Node,
                TransformGizmoMath.ReadTransform(neighbor.Node)));
            _gizmoWeights[neighbor.Node] = neighbor.Weight;
            _gizmoNeighbors.Add(neighbor.Node);
        }

        ShowProportionalFalloffRing(_gizmoPivot);
        UpdateGizmoDrag(_gizmoLastPointer, _gizmoModifiers);
    }

    /// <summary>
    /// Draws the falloff radius as a view-facing world circle around the pivot.
    /// The ring is feedback for the authored radius; it does not imply a
    /// different transform than the one the drag actually applies.
    /// </summary>
    private void ShowProportionalFalloffRing(Vector3 pivot)
    {
        if (_viewModel is null ||
            !TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight) ||
            !TransformGizmoMath.TryProjectWorld(
                _viewProjection, pivot,
                (float)paneWidth, (float)paneHeight, out var center) ||
            !TransformGizmoMath.TryGetCameraPlane(
                _viewProjection, pivot,
                (float)paneWidth, (float)paneHeight,
                out var right, out _, out _, out _) ||
            !TransformGizmoMath.TryProjectWorld(
                _viewProjection, pivot + right * _viewModel.ProportionalRadius,
                (float)paneWidth, (float)paneHeight, out var edge))
        {
            HideProportionalFalloffRing();
            return;
        }

        var radius = System.Numerics.Vector2.Distance(center, edge);
        if (!float.IsFinite(radius) || radius < 1f)
        {
            HideProportionalFalloffRing();
            return;
        }

        ProportionalFalloffRing.Width = radius * 2d;
        ProportionalFalloffRing.Height = radius * 2d;
        Canvas.SetLeft(ProportionalFalloffRing,
            center.X + paneX - radius);
        Canvas.SetTop(ProportionalFalloffRing,
            center.Y + paneY - radius);
        ProportionalFalloffOverlay.IsVisible = true;
    }

    private void HideProportionalFalloffRing()
        => ProportionalFalloffOverlay.IsVisible = false;

    private static string AxisName(int axis) => axis switch
    {
        0 => "X",
        1 => "Y",
        2 => "Z",
        _ => "?",
    };

    private void OnCanvasPointerMoved(object? sender, PointerEventArgs e)
    {
        var point = e.GetCurrentPoint(ViewportCanvas);
        if (_splitDragAxis != 0)
        {
            UpdateSplitDrag(point.Position);
            e.Handled = true;
            return;
        }

        var splitter = HitTestSplitter(
            point.Position, ViewportCanvas.Bounds.Width, ViewportCanvas.Bounds.Height);
        ViewportCanvas.Cursor = splitter == 1
            ? SplitHorizontalCursor.Value
            : splitter == 2 ? SplitVerticalCursor.Value : Cursor.Default;

        var scale = ViewportGrid.RenderScaling;
        _source?.CameraModifiers(
            e.KeyModifiers.HasFlag(KeyModifiers.Alt),
            e.KeyModifiers.HasFlag(KeyModifiers.Shift));
        _source?.CameraHover((float)(point.Position.X * scale),
            (float)(point.Position.Y * scale), inside: true);

        if (_inputState.AltClickPending)
        {
            if (!_inputState.TryBeginAltOrbit(ToVector(point.Position)))
                return;
            _viewModel?.ExitCameraView();
            _orbiting = true;
            _lastPointer = ToPoint(_inputState.AltPressPoint);
            _source?.CameraButton(0, true);
        }

        if (_inputState.ShouldBeginRightDrag(ToVector(point.Position)))
        {
            BeginRightDragOrbit();
        }

        if (_customToolPointerCaptured && _viewModel is not null)
        {
            _customToolPointerLast = point.Position;
            if (TryRouteCustomToolPointer(
                    ViewportToolPointerPhase.Move, point.Position,
                    e.KeyModifiers))
            {
                e.Handled = true;
                return;
            }
        }

        if (_gizmoDragging)
        {
            UpdateGizmoDrag(point.Position, e.KeyModifiers);
            return;
        }

        if (_meshEditDragging)
        {
            UpdateMeshEditDrag(point.Position);
            return;
        }

        if (_orbiting)
        {
            var delta = point.Position - _lastPointer;
            _lastPointer = point.Position;
            _source?.CameraPointerDelta((float)delta.X, (float)delta.Y);
            return;
        }

        if (_circlePainting)
        {
            PaintCircleAt(point.Position);
            return;
        }

        if (_meshMarqueeArmed)
        {
            _meshMarqueeCurrent = point.Position;
            UpdateMeshMarqueeOverlay();
            return;
        }

        if (_marqueeArmed)
        {
            _marqueeCurrent = point.Position;
            if (_marqueeShape == SceneViewportSelectionShape.Lasso &&
                Distance(point.Position, _marqueePoints[^1]) >= 2d)
            {
                _marqueePoints.Add(point.Position);
            }
            UpdateMarqueeOverlay();
            return;
        }

        _inputState.DisarmPickIfMoved(ToVector(point.Position));
    }

    private void BeginRightDragOrbit()
    {
        if (!_inputState.RightPressed || _inputState.RightDragging)
            return;
        _viewModel?.ExitCameraView();
        _inputState.MarkRightDragStarted();
        _orbiting = true;
        _lastPointer = ToPoint(_inputState.RightPressPoint);
        _source?.CameraButton(1, true);
    }

    private void UpdatePassepartout()
    {
        if (_disposed || _viewModel is null)
            return;

        var width = ViewportCanvas.Bounds.Width;
        var height = ViewportCanvas.Bounds.Height;
        if (!_viewModel.CameraViewActive ||
            !ViewportPassepartout.TryCompute(
                width, height, _viewModel.CameraViewAspect, 8d, out var frame))
        {
            return;
        }

        SetPassepartoutBand(PassepartoutTopBand, frame.TopBand);
        SetPassepartoutBand(PassepartoutBottomBand, frame.BottomBand);
        SetPassepartoutBand(PassepartoutLeftBand, frame.LeftBand);
        SetPassepartoutBand(PassepartoutRightBand, frame.RightBand);

        Canvas.SetLeft(PassepartoutFrameBorder, frame.Left);
        Canvas.SetTop(PassepartoutFrameBorder, frame.Top);
        PassepartoutFrameBorder.Width = frame.Width;
        PassepartoutFrameBorder.Height = frame.Height;
    }

    private static void SetPassepartoutBand(
        Border band, ViewportPassepartoutBand geometry)
    {
        Canvas.SetLeft(band, geometry.X);
        Canvas.SetTop(band, geometry.Y);
        band.Width = Math.Max(0d, geometry.Width);
        band.Height = Math.Max(0d, geometry.Height);
    }

    /// <summary>
    /// Draws the managed 3D cursor marker in pivot modes where the native host
    /// does not already render the pivot gizmo at the cursor. The marker reads
    /// the authored cursor position; it never invents a second cursor state.
    /// </summary>
    /// <summary>
    /// Read-only vertex inspection: on a successful point pick while the
    /// toggle is on, finds the source vertex nearest to the click in
    /// pane-local screen space. Object selection proceeds unchanged.
    /// </summary>
    private void TryInspectPickedVertex(UiId managedId)
    {
        if (_viewModel is not { } sceneVm ||
            !(sceneVm.VertexInspectEnabled || sceneVm.MeshEditEnabled) ||
            !TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight))
            return;
        if (ViewModel is null)
            return;
        SceneNode? node = null;
        foreach (var candidate in ViewModel.Workspace.Document.AllNodes())
        {
            if (candidate.Id.Equals(managedId))
            {
                node = candidate;
                break;
            }
        }
        if (node is null)
            return;
        var pickOrigin = _inputState.PickOrigin;
        var point = new Vector2((float)(pickOrigin.X - paneX),
            (float)(pickOrigin.Y - paneY));
        if (sceneVm.MeshEditEnabled)
            sceneVm.PickMeshElementAt(node, point, _viewProjection,
                (float)paneWidth, (float)paneHeight, _pickAdditive);
        else
            sceneVm.InspectVertexAt(node, point, _viewProjection,
                (float)paneWidth, (float)paneHeight);
    }

    private void UpdateMeshEditMarkers()
    {
        if (VertexInspectMarker.Parent is not Canvas parent)
            return;
        double paneX = 0, paneY = 0, paneWidth = 0, paneHeight = 0;
        Vector3[]? worldPositions = null;
        var centroid = Vector3.Zero;
        var show = !_disposed && _viewModel is { MeshEditEnabled: true, HasMeshEditSelection: true } &&
            TryGetActiveViewProjection(_viewProjection) &&
            TryGetActivePane(out paneX, out paneY,
                out paneWidth, out paneHeight) &&
            _viewModel.TryGetMeshEditSelectionWorld(out _,
                out worldPositions, out centroid);
        var count = show ? (worldPositions?.Length ?? 0) : 0;
        while (_meshEditMarkers.Count < count)
        {
            Avalonia.Media.IBrush stroke = Avalonia.Media.Brushes.Orange;
            if (this.TryGetResource("Nova.Brush.color.accent", null,
                    out var accent) &&
                accent is Avalonia.Media.IBrush accentBrush)
                stroke = accentBrush;
            var marker = new Avalonia.Controls.Shapes.Ellipse
            {
                Width = 9,
                Height = 9,
                Stroke = stroke,
                StrokeThickness = 2,
                Fill = Avalonia.Media.Brushes.Transparent,
                IsVisible = false,
            };
            parent.Children.Add(marker);
            _meshEditMarkers.Add(marker);
        }
        for (var i = 0; i < _meshEditMarkers.Count; i++)
        {
            var marker = _meshEditMarkers[i];
            if (i >= count ||
                !TransformGizmoMath.TryProjectWorld(_viewProjection,
                    worldPositions![i], (float)paneWidth, (float)paneHeight,
                    out var local))
            {
                marker.IsVisible = false;
                continue;
            }
            Canvas.SetLeft(marker, local.X + paneX - 4.5);
            Canvas.SetTop(marker, local.Y + paneY - 4.5);
            marker.IsVisible = true;
        }
        UpdateMeshEditAxisLines(parent, show ? worldPositions : null,
            centroid, paneX, paneY, (float)paneWidth, (float)paneHeight);
    }

    private void UpdateMeshEditAxisLines(Canvas parent,
        Vector3[]? worldPositions, Vector3 centroid,
        double paneX, double paneY, float paneWidth, float paneHeight)
    {
        Span<Avalonia.Media.IBrush> brushes =
        [
            Avalonia.Media.Brushes.Red,
            Avalonia.Media.Brushes.LimeGreen,
            Avalonia.Media.Brushes.RoyalBlue,
        ];
        Span<Vector3> axes =
        [
            new Vector3(1f, 0f, 0f),
            new Vector3(0f, 1f, 0f),
            new Vector3(0f, 0f, 1f),
        ];
        while (_meshEditAxisLines.Count < 3)
        {
            var line = new Avalonia.Controls.Shapes.Line
            {
                Stroke = brushes[_meshEditAxisLines.Count],
                StrokeThickness = 2,
                IsVisible = false,
            };
            parent.Children.Add(line);
            _meshEditAxisLines.Add(line);
        }
        var axisLength = worldPositions is { Length: > 0 }
            ? MeshEditAxisLength(worldPositions, centroid)
            : 0f;
        for (var i = 0; i < 3; i++)
        {
            var line = _meshEditAxisLines[i];
            if (axisLength <= 0f ||
                !TransformGizmoMath.TryProjectWorld(_viewProjection,
                    centroid - axes[i] * axisLength, paneWidth, paneHeight,
                    out var start) ||
                !TransformGizmoMath.TryProjectWorld(_viewProjection,
                    centroid + axes[i] * axisLength, paneWidth, paneHeight,
                    out var end))
            {
                line.IsVisible = false;
                continue;
            }
            line.StartPoint = new Point(start.X + paneX, start.Y + paneY);
            line.EndPoint = new Point(end.X + paneX, end.Y + paneY);
            line.IsVisible = true;
        }
    }

    private void UpdateVertexInspectOverlay()
    {
        UpdateMeshEditMarkers();
        if (_disposed || _viewModel is null ||
            !_viewModel.HasInspectedVertex ||
            _viewModel.InspectedVertexWorld is not { } world ||
            !TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight) ||
            !TransformGizmoMath.TryProjectWorld(
                _viewProjection, world, (float)paneWidth, (float)paneHeight,
                out var local))
        {
            VertexInspectMarker.IsVisible = false;
            return;
        }
        Canvas.SetLeft(VertexInspectMarker, local.X + paneX - 4.5d);
        Canvas.SetTop(VertexInspectMarker, local.Y + paneY - 4.5d);
        VertexInspectMarker.IsVisible = true;
    }

    private void UpdateCursorOverlay()
    {
        if (_disposed || _viewModel is null
            || (_viewModel.PivotMode == SceneViewportPivotMode.Cursor
                && _viewModel.SupportsGizmoState)
            || !TryGetActiveViewProjection(_viewProjection)
            || !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight)
            || !TransformGizmoMath.TryProjectWorld(
                _viewProjection, _viewModel.CursorPosition,
                (float)paneWidth, (float)paneHeight, out var local))
        {
            SceneCursorOverlay.IsVisible = false;
            return;
        }

        var x = local.X + paneX;
        var y = local.Y + paneY;
        Canvas.SetLeft(SceneCursorLineH, x - 7d);
        Canvas.SetTop(SceneCursorLineH, y);
        Canvas.SetLeft(SceneCursorLineV, x);
        Canvas.SetTop(SceneCursorLineV, y - 7d);
        Canvas.SetLeft(SceneCursorRing, x - 3.5d);
        Canvas.SetTop(SceneCursorRing, y - 3.5d);
        SceneCursorOverlay.IsVisible = true;
    }

    /// <summary>
    /// Projects the ruler's stored world points through the active pane camera.
    /// Called on every accepted frame so the segment follows orbiting/zooming.
    /// </summary>
    private void UpdateMeasureOverlay()
    {
        UpdateVertexInspectOverlay();
        if (_disposed || _viewModel is null)
            return;

        if (!_viewModel.MeasureVisible)
        {
            HideMeasureOverlay();
            return;
        }

        if (!TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight))
        {
            HideMeasureOverlay();
            return;
        }

        // Completed annotations are independent of the live ruler segment and
        // are drawn behind it. The newest completed segment is drawn by the
        // static line/markers below, so only the older ones need dynamic lines.
        var olderSegments = _viewModel.MeasureEndWorld is not null
            ? Math.Max(0, _viewModel.CompletedMeasurements.Count - 1)
            : _viewModel.CompletedMeasurements.Count;
        UpdateCompletedMeasureAnnotations(paneX, paneY,
            (float)paneWidth, (float)paneHeight, olderSegments);

        if (_viewModel.MeasureStartWorld is not { } start ||
            !TransformGizmoMath.TryProjectWorld(_viewProjection, start,
                (float)paneWidth, (float)paneHeight, out var startLocal))
        {
            HideLiveMeasureOverlay();
            return;
        }

        var startX = startLocal.X + paneX;
        var startY = startLocal.Y + paneY;
        Canvas.SetLeft(MeasureStartMarker, startX - 3d);
        Canvas.SetTop(MeasureStartMarker, startY - 3d);
        MeasureStartMarker.IsVisible = true;

        if (_viewModel.MeasureVertexWorld is not null)
        {
            // A pending vertex means the live gesture is an angle, including a
            // restored annotation whose session-only mode defaulted to
            // distance. The real picked vertex decides the geometry.
            UpdateLiveAngle(startX, startY, paneX, paneY,
                (float)paneWidth, (float)paneHeight);
            return;
        }

        MeasureVertexMarker.IsVisible = false;
        MeasureSecondLineSegment.IsVisible = false;

        if (_viewModel.MeasureEndWorld is not { } end ||
            _viewModel.MeasureDistance is not { } distance ||
            !TransformGizmoMath.TryProjectWorld(_viewProjection, end,
                (float)paneWidth, (float)paneHeight, out var endLocal))
        {
            MeasureEndMarker.IsVisible = false;
            MeasureLineSegment.IsVisible = false;
            MeasureLabel.IsVisible = false;
            return;
        }

        var endX = endLocal.X + paneX;
        var endY = endLocal.Y + paneY;
        Canvas.SetLeft(MeasureEndMarker, endX - 3d);
        Canvas.SetTop(MeasureEndMarker, endY - 3d);
        MeasureEndMarker.IsVisible = true;

        MeasureLineSegment.StartPoint = new Point(startX, startY);
        MeasureLineSegment.EndPoint = new Point(endX, endY);
        MeasureLineSegment.IsVisible = true;

        MeasureLabelText.Text = NovaStrings.Format(
            "viewport.measure.length", distance);
        Canvas.SetLeft(MeasureLabel, (startX + endX) * 0.5d + 12d);
        Canvas.SetTop(MeasureLabel, (startY + endY) * 0.5d + 12d);
        MeasureLabel.IsVisible = true;
    }

    /// <summary>
    /// Live angle preview: the first leg is drawn as soon as the vertex exists,
    /// the second and the degree label only after the third pick. Degenerate
    /// rays hide the label instead of showing a made-up angle.
    /// </summary>
    private void UpdateLiveAngle(double startX, double startY,
        double paneX, double paneY, float paneWidth, float paneHeight)
    {
        var vertex = _viewModel!.MeasureVertexWorld;
        if (vertex is not { } vertexWorld ||
            !TransformGizmoMath.TryProjectWorld(_viewProjection, vertexWorld,
                paneWidth, paneHeight, out var vertexLocal))
        {
            MeasureVertexMarker.IsVisible = false;
            MeasureEndMarker.IsVisible = false;
            MeasureLineSegment.IsVisible = false;
            MeasureSecondLineSegment.IsVisible = false;
            MeasureLabel.IsVisible = false;
            return;
        }

        var vertexX = vertexLocal.X + paneX;
        var vertexY = vertexLocal.Y + paneY;
        Canvas.SetLeft(MeasureVertexMarker, vertexX - 3d);
        Canvas.SetTop(MeasureVertexMarker, vertexY - 3d);
        MeasureVertexMarker.IsVisible = true;

        MeasureLineSegment.StartPoint = new Point(startX, startY);
        MeasureLineSegment.EndPoint = new Point(vertexX, vertexY);
        MeasureLineSegment.IsVisible = true;

        var end = _viewModel.MeasureEndWorld;
        if (end is not { } endWorld
            || _viewModel.MeasureAngle is not { } angle
            || !TransformGizmoMath.TryProjectWorld(_viewProjection, endWorld,
                paneWidth, paneHeight, out var endLocal))
        {
            MeasureEndMarker.IsVisible = false;
            MeasureSecondLineSegment.IsVisible = false;
            MeasureLabel.IsVisible = false;
            return;
        }

        var endX = endLocal.X + paneX;
        var endY = endLocal.Y + paneY;
        Canvas.SetLeft(MeasureEndMarker, endX - 3d);
        Canvas.SetTop(MeasureEndMarker, endY - 3d);
        MeasureEndMarker.IsVisible = true;

        MeasureSecondLineSegment.StartPoint = new Point(vertexX, vertexY);
        MeasureSecondLineSegment.EndPoint = new Point(endX, endY);
        MeasureSecondLineSegment.IsVisible = true;

        MeasureLabelText.Text = NovaStrings.Format(
            "viewport.measure.angle.value", angle);
        Canvas.SetLeft(MeasureLabel, vertexX + 12d);
        Canvas.SetTop(MeasureLabel, vertexY + 12d);
        MeasureLabel.IsVisible = true;
    }

    private void HideMeasureOverlay()
    {
        HideLiveMeasureOverlay();
        foreach (var line in _completedMeasureLines)
            line.IsVisible = false;
        foreach (var line in _completedMeasureSecondLines)
            line.IsVisible = false;
        foreach (var label in _completedMeasureLabels)
            label.IsVisible = false;
    }

    private void HideLiveMeasureOverlay()
    {
        MeasureStartMarker.IsVisible = false;
        MeasureVertexMarker.IsVisible = false;
        MeasureEndMarker.IsVisible = false;
        MeasureLineSegment.IsVisible = false;
        MeasureSecondLineSegment.IsVisible = false;
        MeasureLabel.IsVisible = false;
    }

    /// <summary>
    /// Lazily creates one line and distance label per older completed
    /// annotation and projects its stored endpoints through the active pane
    /// camera. Controls are reused across frames and only visibility, points
    /// and text change, so static frames stay allocation free.
    /// </summary>
    private void UpdateCompletedMeasureAnnotations(
        double paneX, double paneY, float paneWidth, float paneHeight,
        int visibleCount)
    {
        if (_viewModel is null)
            return;

        EnsureCompletedMeasureAnnotationCount(visibleCount);
        var segments = _viewModel.CompletedMeasurements;
        for (var i = 0; i < _completedMeasureLines.Count; i++)
        {
            var line = _completedMeasureLines[i];
            var secondLine = _completedMeasureSecondLines[i];
            var label = _completedMeasureLabels[i];
            if (i >= visibleCount || i >= segments.Count)
            {
                line.IsVisible = false;
                secondLine.IsVisible = false;
                label.IsVisible = false;
                continue;
            }

            var segment = segments[i];
            if (segment.IsAngle)
            {
                DrawAngleAnnotation(segment, line, secondLine, label,
                    paneX, paneY, paneWidth, paneHeight);
                continue;
            }

            secondLine.IsVisible = false;
            if (!TransformGizmoMath.TryProjectWorld(_viewProjection,
                    segment.Start.ToVector(), paneWidth, paneHeight,
                    out var startLocal)
                || !TransformGizmoMath.TryProjectWorld(_viewProjection,
                    segment.End.ToVector(), paneWidth, paneHeight,
                    out var endLocal))
            {
                line.IsVisible = false;
                label.IsVisible = false;
                continue;
            }

            var startX = startLocal.X + paneX;
            var startY = startLocal.Y + paneY;
            var endX = endLocal.X + paneX;
            var endY = endLocal.Y + paneY;
            line.StartPoint = new Point(startX, startY);
            line.EndPoint = new Point(endX, endY);
            line.IsVisible = true;

            if (label.Child is TextBlock text)
            {
                text.Text = NovaStrings.Format(
                    "viewport.measure.length", segment.Length);
            }
            Canvas.SetLeft(label, (startX + endX) * 0.5d + 12d);
            Canvas.SetTop(label, (startY + endY) * 0.5d + 12d);
            label.IsVisible = true;
        }
    }

    /// <summary>
    /// Draws both legs of a completed angle and the degree label at the vertex.
    /// The label is suppressed if either ray is degenerate, never guessed.
    /// </summary>
    private void DrawAngleAnnotation(ViewportMeasureSegment segment,
        Avalonia.Controls.Shapes.Line firstLine,
        Avalonia.Controls.Shapes.Line secondLine, Border label,
        double paneX, double paneY, float paneWidth, float paneHeight)
    {
        if (segment.Vertex is not { } vertex
            || !TransformGizmoMath.TryProjectWorld(_viewProjection,
                segment.Start.ToVector(), paneWidth, paneHeight,
                out var startLocal)
            || !TransformGizmoMath.TryProjectWorld(_viewProjection,
                vertex.ToVector(), paneWidth, paneHeight,
                out var vertexLocal)
            || !TransformGizmoMath.TryProjectWorld(_viewProjection,
                segment.End.ToVector(), paneWidth, paneHeight,
                out var endLocal))
        {
            firstLine.IsVisible = false;
            secondLine.IsVisible = false;
            label.IsVisible = false;
            return;
        }

        var startX = startLocal.X + paneX;
        var startY = startLocal.Y + paneY;
        var vertexX = vertexLocal.X + paneX;
        var vertexY = vertexLocal.Y + paneY;
        var endX = endLocal.X + paneX;
        var endY = endLocal.Y + paneY;

        firstLine.StartPoint = new Point(startX, startY);
        firstLine.EndPoint = new Point(vertexX, vertexY);
        firstLine.IsVisible = true;
        secondLine.StartPoint = new Point(vertexX, vertexY);
        secondLine.EndPoint = new Point(endX, endY);
        secondLine.IsVisible = true;

        if (label.Child is not TextBlock text || segment.AngleDegrees <= 0d)
        {
            // A degenerate ray pair has no meaningful angle; hide the label
            // rather than reusing stale text from a previous annotation.
            label.IsVisible = false;
            return;
        }
        text.Text = NovaStrings.Format(
            "viewport.measure.angle.value", segment.AngleDegrees);
        Canvas.SetLeft(label, vertexX + 12d);
        Canvas.SetTop(label, vertexY + 12d);
        label.IsVisible = true;
    }

    private void EnsureCompletedMeasureAnnotationCount(int count)
    {
        if (count <= 0)
            return;
        var lineBrush = MeasureBrush(
            "Nova.Brush.color.accent",
            Avalonia.Media.Color.FromArgb(255, 96, 165, 250),
            ref _completedMeasureBrush);
        while (_completedMeasureLines.Count < count)
        {
            var line = new Avalonia.Controls.Shapes.Line
            {
                Stroke = lineBrush,
                StrokeThickness = 1,
                IsHitTestVisible = false,
                IsVisible = false,
            };
            CompletedMeasureCanvas.Children.Add(line);
            _completedMeasureLines.Add(line);

            var secondLine = new Avalonia.Controls.Shapes.Line
            {
                Stroke = lineBrush,
                StrokeThickness = 1,
                IsHitTestVisible = false,
                IsVisible = false,
            };
            CompletedMeasureCanvas.Children.Add(secondLine);
            _completedMeasureSecondLines.Add(secondLine);

            var label = new Border
            {
                Background = MeasureBrush(
                    "Nova.Brush.color.bg.elevated",
                    Avalonia.Media.Color.FromArgb(255, 44, 52, 64),
                    ref _measureLabelBackgroundBrush),
                BorderBrush = MeasureBrush(
                    "Nova.Brush.color.border.default",
                    Avalonia.Media.Color.FromArgb(255, 70, 80, 96),
                    ref _measureLabelBorderBrush),
                BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(2),
                Padding = new Thickness(4, 2),
                IsHitTestVisible = false,
                IsVisible = false,
                Child = new TextBlock
                {
                    Foreground = MeasureBrush(
                        "Nova.Brush.color.fg.muted",
                        Avalonia.Media.Color.FromArgb(255, 160, 170, 185),
                        ref _measureLabelTextBrush),
                },
            };
            CompletedMeasureCanvas.Children.Add(label);
            _completedMeasureLabels.Add(label);
        }
    }

    private static Avalonia.Media.IBrush MeasureBrush(
        string key, Avalonia.Media.Color fallback,
        ref Avalonia.Media.IBrush? cache)
    {
        if (cache is not null)
            return cache;

        var color = fallback;
        if (Application.Current is { } app
            && app.TryFindResource(key, out var value)
            && value is Avalonia.Media.ISolidColorBrush brush)
        {
            color = brush.Color;
        }
        cache = new Avalonia.Media.SolidColorBrush(color);
        return cache;
    }

    private void PaintCircleAt(Point position)
    {
        ProportionalFalloffRing.Width = CircleBrushRadius * 2d;
        ProportionalFalloffRing.Height = CircleBrushRadius * 2d;
        Canvas.SetLeft(ProportionalFalloffRing,
            position.X - CircleBrushRadius);
        Canvas.SetTop(ProportionalFalloffRing,
            position.Y - CircleBrushRadius);
        ProportionalFalloffOverlay.IsVisible = true;
        if (_viewModel is not { MeshEditEnabled: true } sceneVm ||
            !TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight))
            return;
        var center = new Vector2((float)(position.X - paneX),
            (float)(position.Y - paneY));
        sceneVm.SelectMeshElementsInCircle(center, CircleBrushRadius,
            _viewProjection, (float)paneWidth, (float)paneHeight);
    }

    private void UpdateMeshMarqueeOverlay()
    {
        var x = Math.Min(_meshMarqueeOrigin.X, _meshMarqueeCurrent.X);
        var y = Math.Min(_meshMarqueeOrigin.Y, _meshMarqueeCurrent.Y);
        MarqueeOverlay.IsVisible = true;
        MarqueeOverlay.Margin = new Thickness(x, y, 0, 0);
        MarqueeOverlay.Width = Math.Abs(_meshMarqueeCurrent.X - _meshMarqueeOrigin.X);
        MarqueeOverlay.Height = Math.Abs(_meshMarqueeCurrent.Y - _meshMarqueeOrigin.Y);
        GesturePolyline.IsVisible = false;
    }

    private void CommitMeshMarquee(Point release)
    {
        if (_viewModel is not { MeshEditEnabled: true, MeshEditNode: { } node }
            sceneVm ||
            !TryGetActiveViewProjection(_viewProjection) ||
            !TryGetActivePane(out var paneX, out var paneY,
                out var paneWidth, out var paneHeight))
            return;
        var originPane = new Vector2((float)(_meshMarqueeOrigin.X - paneX),
            (float)(_meshMarqueeOrigin.Y - paneY));
        if (Distance(release, _meshMarqueeOrigin) <= 4d)
        {
            sceneVm.PickMeshElementAt(node, originPane, _viewProjection,
                (float)paneWidth, (float)paneHeight, _meshMarqueeAdditive);
            return;
        }
        var currentPane = new Vector2((float)(release.X - paneX),
            (float)(release.Y - paneY));
        sceneVm.SelectMeshElementsInRect(originPane, currentPane,
            _viewProjection, (float)paneWidth, (float)paneHeight,
            _meshMarqueeAdditive, _meshMarqueeToggle);
    }

    private void UpdateMarqueeOverlay()
    {
        if (_marqueeShape == SceneViewportSelectionShape.Box)
        {
            var x = Math.Min(_marqueeOrigin.X, _marqueeCurrent.X);
            var y = Math.Min(_marqueeOrigin.Y, _marqueeCurrent.Y);
            var width = Math.Abs(_marqueeCurrent.X - _marqueeOrigin.X);
            var height = Math.Abs(_marqueeCurrent.Y - _marqueeOrigin.Y);
            MarqueeOverlay.IsVisible = true;
            MarqueeOverlay.Margin = new Thickness(x, y, 0, 0);
            MarqueeOverlay.Width = width;
            MarqueeOverlay.Height = height;
            GesturePolyline.IsVisible = false;
            return;
        }

        MarqueeOverlay.IsVisible = false;
        var points = _marqueeShape == SceneViewportSelectionShape.Lasso
            ? _marqueePoints
            : ViewportPanelSelectionPolicy
                .SampleCircle(ToVector(_marqueeOrigin), ToVector(_marqueeCurrent))
                .Select(ToPoint)
                .ToList();
        GesturePolyline.Points = points.ToList();
        GesturePolyline.IsVisible = points.Count >= 2;
    }

    private void OnCanvasPointerExited(object? sender, PointerEventArgs e)
    {
        if (!_marqueeArmed)
            ReleasePointerInput();
    }

    private void OnCanvasPointerCaptureLost(object? sender, PointerCaptureLostEventArgs e)
    {
        if (!_marqueeArmed)
            ReleasePointerInput();
    }

    private void OnWindowDeactivated(object? sender, EventArgs e)
        => ReleasePointerInput();

    private void ReleasePointerInput()
    {
        CancelGizmoDrag();
        if (_customToolPointerCaptured)
        {
            _customToolPointerCaptured = false;
            TryRouteCustomToolPointer(
                ViewportToolPointerPhase.Cancel, _customToolPointerLast,
                KeyModifiers.None);
        }
        _orbiting = false;
        _inputState.Reset();
        _contextPickPending = false;
        _contextPickFrames = 0;
        _pickPendingFrames = 0;
        _focusClickCount = 0;
        _focusOnPick = false;
        _marqueeArmed = false;
        _meshMarqueeArmed = false;
        _circleSelectArmed = false;
        _circlePainting = false;
        HideProportionalFalloffRing();
        _marqueePendingFrames = 0;
        _cyclePickPending = false;
        _cyclePendingFrames = 0;
        if (_splitDragAxis != 0)
            EndSplitDrag();
        MarqueeOverlay.IsVisible = false;
        _source?.ReleaseCameraInput();
        _viewModel?.SetDelta(string.Empty);
    }

    private void OnCanvasPointerReleased(object? sender, PointerReleasedEventArgs e)
    {
        try
        {
            HandleCanvasPointerReleased(e);
        }
        finally
        {
            // Native owns orbit/pan, so the settled pane camera is only
            // readable once the pointer is released. Persist here instead of
            // every frame; the workspace deduplicates unchanged snapshots.
            _viewModel?.PersistViewportState();
        }
    }

    private void HandleCanvasPointerReleased(PointerReleasedEventArgs e)
    {
        if (_customToolPointerCaptured)
        {
            var position = e.GetPosition(ViewportCanvas);
            _customToolPointerCaptured = false;
            _customToolPointerLast = position;
            TryRouteCustomToolPointer(
                ViewportToolPointerPhase.Release, position, e.KeyModifiers);
            e.Pointer.Capture(null);
            e.Handled = true;
            return;
        }

        if (_splitDragAxis != 0)
        {
            UpdateSplitDrag(e.GetPosition(ViewportCanvas));
            EndSplitDrag();
            e.Pointer.Capture(null);
            e.Handled = true;
            return;
        }

        if (_inputState.RightPressed)
        {
            var action = _inputState.ReleaseRight();
            var wasDragging = action == ViewportRightReleaseAction.EndOrbit;
            if (wasDragging || _orbiting)
            {
                _orbiting = false;
                _source?.CameraButton(1, false);
                _source?.ReleaseCameraInput();
                e.Pointer.Capture(null);
                e.Handled = true;
                return;
            }

            e.Pointer.Capture(null);
            BeginContextMenu(e.GetPosition(ViewportCanvas));
            e.Handled = true;
            return;
        }

        if (_inputState.AltClickPending)
        {
            var position = e.GetPosition(ViewportCanvas);
            var clicked = _inputState.CompleteAltClick(ToVector(position));
            e.Pointer.Capture(null);
            e.Handled = true;
            if (clicked)
                StartCyclePick(position);
            _source?.ReleaseCameraInput();
            return;
        }

        if (_gizmoDragging)
        {
            CommitGizmoDrag();
            e.Pointer.Capture(null);
            e.Handled = true;
            return;
        }

        if (_meshEditDragging)
        {
            if (_meshEditDragApplied)
                _viewModel?.CommitMeshEditMove(_meshEditDragLastDelta);
            else
                _viewModel?.CancelMeshEditPreview();
            _meshEditDragging = false;
            _meshEditDragApplied = false;
            e.Pointer.Capture(null);
            e.Handled = true;
            return;
        }

        if (_orbiting)
        {
            _orbiting = false;
            _source?.CameraButton(0, false);
            _source?.CameraButton(1, false);
            _source?.CameraButton(2, false);
            _source?.ReleaseCameraInput();
            e.Pointer.Capture(null);
            return;
        }

        if (_viewModel is { MeasureActive: true })
        {
            // The ruler consumed the press; do not run the selection fallback
            // and keep the last result message visible.
            e.Pointer.Capture(null);
            e.Handled = true;
            return;
        }

        if (_circlePainting)
        {
            _circlePainting = false;
            HideProportionalFalloffRing();
            e.Pointer.Capture(null);
            e.Handled = true;
            return;
        }

        if (_meshMarqueeArmed)
        {
            _meshMarqueeArmed = false;
            MarqueeOverlay.IsVisible = false;
            GesturePolyline.IsVisible = false;
            CommitMeshMarquee(e.GetPosition(ViewportCanvas));
            e.Pointer.Capture(null);
            e.Handled = true;
            return;
        }

        if (_marqueeArmed)
        {
            _marqueeArmed = false;
            MarqueeOverlay.IsVisible = false;
            GesturePolyline.IsVisible = false;
            var scale = ViewportGrid.RenderScaling;
            var region = BuildMarqueeRegion();
            var moveX = _marqueeCurrent.X - _marqueeOrigin.X;
            var moveY = _marqueeCurrent.Y - _marqueeOrigin.Y;
            // Only the point-pick fallback below may turn a double click into
            // a focus; an actual marquee/region drag never does.
            var focusCandidate = ViewportGesturePolicy.ShouldFocusAfterClick(
                _focusClickCount, moveX, moveY);
            _focusClickCount = 0;
            _focusOnPick = false;

            if (_marqueeThrough && Distance(_marqueeCurrent, _marqueeOrigin) > 4d)
            {
                ApplyThroughSelection(region);
            }
            else
            {
                var min = region.Min;
                var max = region.Max;
                var release = ViewportGesturePolicy.ResolveLeftRelease(
                    _source?.Capabilities.SupportsRegionPick == true,
                    _source?.Capabilities.SupportsPick == true,
                    moveX, moveY);
                // Contact box selection is resolved by the native depth-tested
                // region pick. Enclose needs the managed AABB filter for every
                // shape, including box, because native reports contact only.
                var enclose = _viewModel?.EncloseSelection == true;
                _marqueeFilterRegion =
                    _marqueeShape == SceneViewportSelectionShape.Box && !enclose
                        ? null
                        : region;
                var shapeAccepted = false;
                if (_marqueeShape == SceneViewportSelectionShape.Box &&
                    release == ViewportLeftReleaseAction.RegionPick &&
                    _source is not null)
                {
                    shapeAccepted = _source.RequestRegionPick(
                        (float)(min.X * scale), (float)(min.Y * scale),
                        (float)(max.X * scale), (float)(max.Y * scale));
                }
                else if (_marqueeShape != SceneViewportSelectionShape.Box &&
                         Distance(_marqueeCurrent, _marqueeOrigin) > 4d &&
                         _source is not null)
                {
                    // v1.33: submit the real circle/lasso mask so the native
                    // depth-tested pass filters the pixels itself. When the
                    // source predates v1.33 the overload returns false and we
                    // fall back to the rectangle + managed origin filter below.
                    shapeAccepted = TryRequestShapeRegionPick(region, scale);
                }
                else if ((release is ViewportLeftReleaseAction.RegionPick
                          or ViewportLeftReleaseAction.PointPick) &&
                         _source is { Capabilities.SupportsPick: true })
                {
                    // A click is a zero-area marquee. The region backend owns the
                    // press path, so the fallback must issue the point pick here or
                    // single-click selection is unreachable on EngineHost.
                    _marqueeFilterRegion = null;
                    _inputState.SetPickOrigin(ToVector(_marqueeCurrent));
                    _focusOnPick = focusCandidate;
                    var accepted = _source.RequestPick(
                        (float)(_marqueeCurrent.X * scale),
                        (float)(_marqueeCurrent.Y * scale));
                    _pickPendingFrames = accepted ? 30 : 0;
                    if (!accepted)
                    {
                        _focusOnPick = false;
                        _viewModel?.SetDelta(NovaStrings.Get("viewport.pick.busy"));
                    }
                }
                if (shapeAccepted)
                {
                    // The native mask already applied the exact shape, so the
                    // managed origin filter must not trim its result. Enclose
                    // keeps the filter because native answers contact only.
                    _marqueeFilterRegion = enclose ? region : null;
                    _marqueePendingFrames = 8;
                }
                else if (_marqueeShape != SceneViewportSelectionShape.Box &&
                         Distance(_marqueeCurrent, _marqueeOrigin) > 4d &&
                         _source is not null &&
                         _source.RequestRegionPick(
                             (float)(min.X * scale), (float)(min.Y * scale),
                             (float)(max.X * scale), (float)(max.Y * scale)))
                {
                    _marqueePendingFrames = 8;
                }
            }
            e.Pointer.Capture(null);
            e.Handled = true;
            return;
        }

        if (_inputState.PickArmed && _source is { Capabilities.SupportsPick: true })
        {
            var scale = ViewportGrid.RenderScaling;
            var position = e.GetPosition(ViewportCanvas);
            var pickOrigin = ToPoint(_inputState.PickOrigin);
            var dx = position.X - pickOrigin.X;
            var dy = position.Y - pickOrigin.Y;
            _focusOnPick = ViewportGesturePolicy.ShouldFocusAfterClick(
                _focusClickCount, dx, dy);
            _focusClickCount = 0;
            var accepted = _source.RequestPick(
                (float)(position.X * scale),
                (float)(position.Y * scale));
            _source.CameraButton(0, false);
            _pickPendingFrames = accepted ? 30 : 0;
            if (!accepted)
            {
                _focusOnPick = false;
                _viewModel?.SetDelta(NovaStrings.Get("viewport.pick.busy"));
            }
        }
        else
        {
            _focusClickCount = 0;
            _focusOnPick = false;
            _source?.CameraButton(0, false);
        }

        _inputState.DisarmPick();
        _viewModel?.SetDelta(string.Empty);
    }

    private void BeginContextMenu(Point point)
    {
        _contextMenuPoint = point;
        if (_source is { Capabilities.SupportsPick: true })
        {
            var scale = ViewportGrid.RenderScaling;
            if (_source.RequestPick(
                    (float)(point.X * scale), (float)(point.Y * scale)))
            {
                _contextPickPending = true;
                _contextPickFrames = 30;
                return;
            }
        }

        ShowContextMenu(point, hasEntity: ViewModel?.Workspace.Selection.SelectedId is not null);
    }

    private void ShowContextMenu(Point point, bool hasEntity)
    {
        if (ViewModel is not { } shell)
            return;
        _ = point;

        var menu = new ContextMenu
        {
            Placement = PlacementMode.Pointer,
            PlacementTarget = ViewportCanvas,
        };
        if (hasEntity && shell.Workspace.Selection.SelectedId is { } selected)
        {
            var node = shell.Workspace.Document.Find(selected);
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.context.focus"),
                NovaIconKind.Camera, () => shell.Scene.FocusSelected()));
            if (node is not null && IsCameraNode(node))
            {
                menu.Items.Add(ContextItem(
                    NovaStrings.Get("viewport.context.camera-view"),
                    NovaIconKind.Eye,
                    () => shell.Scene.AlignViewToSelectedCamera(),
                    shell.Scene.Capabilities.SupportsCameraState));
            }
            if (shell.Workspace.SelectedSubtreeRootCount >= 2)
            {
                var align = new MenuItem
                {
                    Header = NovaStrings.Get("viewport.context.align"),
                    Icon = new NovaPathIcon
                    {
                        Kind = NovaIconKind.Move,
                        Width = 12,
                        Height = 12,
                    },
                };
                foreach (var (id, label) in AlignMenuEntries)
                {
                    align.Items.Add(ContextItem(
                        label, NovaIconKind.Move,
                        () => shell.Workspace.Execute(id),
                        shell.Workspace.Router.CanExecute(id)));
                }
                menu.Items.Add(align);

                var alignActive = new MenuItem
                {
                    Header = NovaStrings.Get("viewport.context.align-active"),
                    Icon = new NovaPathIcon
                    {
                        Kind = NovaIconKind.Move,
                        Width = 12,
                        Height = 12,
                    },
                };
                foreach (var (id, label) in AlignActiveMenuEntries)
                {
                    alignActive.Items.Add(ContextItem(
                        label, NovaIconKind.Move,
                        () => shell.Workspace.Execute(id),
                        shell.Workspace.Router.CanExecute(id)));
                }
                menu.Items.Add(alignActive);
            }
            menu.Items.Add(ContextItem(
                NovaStrings.Get("viewport.context.align-cursor"),
                NovaIconKind.Snap,
                () => shell.Workspace.Execute(NovaCommandIds.ViewportAlignToCursor),
                shell.Workspace.Router.CanExecute(NovaCommandIds.ViewportAlignToCursor)));
            menu.Items.Add(ContextItem(
                NovaStrings.Get("viewport.cursor.to-selected"),
                NovaIconKind.Select,
                () => shell.Scene.SnapCursorToSelection(),
                shell.Workspace.SelectedSubtreeRootCount >= 1));
            menu.Items.Add(ContextItem(
                NovaStrings.Get("viewport.cursor.to-active"),
                NovaIconKind.Gizmo,
                () => shell.Scene.SnapCursorToActive(),
                shell.Workspace.SelectedSubtreeRootCount >= 1));
            menu.Items.Add(ContextItem(
                NovaStrings.Get("viewport.cursor.to-median"),
                NovaIconKind.Gizmo,
                () => shell.Scene.SnapCursorToMedianOrigins(),
                shell.Workspace.SelectedSubtreeRootCount >= 1));
            menu.Items.Add(ContextItem(
                NovaStrings.Get("viewport.cursor.to-grid"),
                NovaIconKind.Grid,
                () => shell.Scene.SnapCursorToGrid()));
            menu.Items.Add(ContextItem(
                NovaStrings.Get("viewport.cursor.to-origin"),
                NovaIconKind.World,
                () => shell.Scene.ResetCursor()));
            if (shell.Workspace.SelectedSubtreeRootCount >= 3)
            {
                var distribute = new MenuItem
                {
                    Header = NovaStrings.Get("viewport.context.distribute"),
                    Icon = new NovaPathIcon
                    {
                        Kind = NovaIconKind.Move,
                        Width = 12,
                        Height = 12,
                    },
                };
                foreach (var (id, label) in DistributeMenuEntries)
                {
                    distribute.Items.Add(ContextItem(
                        label, NovaIconKind.Move,
                        () => shell.Workspace.Execute(id),
                        shell.Workspace.Router.CanExecute(id)));
                }
                menu.Items.Add(distribute);
            }
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.command.select-similar"),
                NovaIconKind.Select, () => shell.Workspace.Execute(
                    NovaCommandIds.ViewportSelectSimilar),
                shell.Workspace.Router.CanExecute(NovaCommandIds.ViewportSelectSimilar)));
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.command.isolate"),
                NovaIconKind.Eye, () => shell.Workspace.Execute(
                    NovaCommandIds.ViewportIsolateSelection),
                shell.Workspace.Router.CanExecute(NovaCommandIds.ViewportIsolateSelection)));
            if (node is not null &&
                node.HasComponent(SceneComponentTypes.LightProbe))
            {
                menu.Items.Add(ContextItem(
                    NovaStrings.Get("viewport.context.bake-light-probe"),
                    NovaIconKind.Gizmo,
                    () => shell.Scene.BakeLightProbe(node),
                    shell.Scene.SupportsLightProbes));
            }
            menu.Items.Add(ContextItem(
                NovaStrings.Get("viewport.context.find-path-cursor"),
                NovaIconKind.Move,
                () => shell.Scene.FindPathToCursor(),
                shell.Scene.SupportsNavMesh));
            menu.Items.Add(new Separator());
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.context.rename"),
                NovaIconKind.Tag, BeginRename,
                shell.CanRenameSelection));
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.context.duplicate"),
                NovaIconKind.File, () => shell.DuplicateNodeCommand.Execute(null),
                shell.CanDuplicateNode));
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.context.copy"),
                NovaIconKind.File, () => shell.CopyNodeCommand.Execute(null),
                shell.CanCopyNode));
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.context.paste"),
                NovaIconKind.Plus, () => shell.PasteNodeCommand.Execute(null),
                shell.CanPasteNode));
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.context.create-child"),
                NovaIconKind.Plus, CreateEmptyChild, shell.Workspace.CanEditScene));
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.context.delete"),
                NovaIconKind.Close, () => shell.DeleteNodeCommand.Execute(null),
                shell.CanDeleteNode));
            if (node is null && menu.Items[^1] is MenuItem deleteItem)
                deleteItem.IsEnabled = false;
        }
        else
        {
            // Placement mirrors Blender/Unity: the empty-space menu offers a
            // create action that lands on the surface under the pointer, with
            // the 3D cursor as an honest fallback when no host can ray-cast.
            var placementLabel = shell.Scene.Capabilities.SupportsPick
                ? NovaStrings.Get("viewport.context.create-entity-here")
                : NovaStrings.Get("viewport.context.create-entity-cursor");
            menu.Items.Add(ContextItem(placementLabel,
                NovaIconKind.Plus,
                () => shell.Scene.PlaceEntityAt(
                    point.X, point.Y, ViewportGrid.RenderScaling),
                shell.Workspace.CanEditScene));
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.context.create-entity"),
                NovaIconKind.Plus, CreateRootEntity, shell.Workspace.CanEditScene));
            menu.Items.Add(ContextItem(
                NovaStrings.Get("viewport.context.set-cursor"),
                NovaIconKind.Snap,
                () => shell.Scene.SetCursorAt(
                    point.X, point.Y, ViewportGrid.RenderScaling),
                shell.Scene.Capabilities.SupportsPick));
            menu.Items.Add(ContextItem(
                NovaStrings.Get("viewport.cursor.to-grid"),
                NovaIconKind.Grid,
                () => shell.Scene.SnapCursorToGrid()));
            menu.Items.Add(ContextItem(
                NovaStrings.Get("viewport.cursor.to-origin"),
                NovaIconKind.World,
                () => shell.Scene.ResetCursor()));
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.context.paste"),
                NovaIconKind.File, () => shell.PasteNodeCommand.Execute(null),
                shell.CanPasteNode));
            menu.Items.Add(new Separator());
            menu.Items.Add(ContextItem(NovaStrings.Get("viewport.context.frame-all"),
                NovaIconKind.Camera, () => shell.Scene.FrameAll(),
                shell.Scene.Capabilities.SupportsCameraState));
        }

        menu.Open(ViewportCanvas);
    }

    private static MenuItem ContextItem(
        string header, NovaIconKind icon, Action action, bool enabled = true)
    {
        var item = new MenuItem
        {
            Header = header,
            Icon = new NovaPathIcon { Kind = icon, Width = 12, Height = 12 },
            IsEnabled = enabled,
        };
        item.Click += (_, _) => action();
        return item;
    }

    private static bool IsCameraNode(SceneNode node)
        => node.Type == SceneComponentTypes.Camera ||
           node.HasComponent(SceneComponentTypes.Camera);

    private void CreateEmptyChild()
    {
        if (ViewModel is not { } shell || !shell.Workspace.CanEditScene)
            return;
        var document = shell.Workspace.Document;
        var parent = shell.Workspace.Selection.SelectedId is { } selected
            ? document.Find(selected) ?? document.Root
            : document.Root;
        var node = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), "Entity", "Entity");
        shell.Workspace.History.Execute(new AddNodeCommand(document, parent, node));
        shell.Workspace.Selection.Select(node.Id);
    }

    private void CreateRootEntity()
    {
        if (ViewModel is not { } shell || !shell.Workspace.CanEditScene)
            return;
        var document = shell.Workspace.Document;
        var node = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), "Entity", "Entity");
        shell.Workspace.History.Execute(new AddNodeCommand(document, document.Root, node));
        shell.Workspace.Selection.Select(node.Id);
    }

    private void OnCanvasWheel(object? sender, PointerWheelEventArgs e)
    {
        // During a proportional transform drag the wheel resizes the falloff
        // radius (Blender convention) instead of zooming the camera; outside
        // a drag it keeps its navigation meaning.
        if (_gizmoDragging && _viewModel is not null &&
            _viewModel.ProportionalEditing &&
            ProportionalEditingPolicy.AppliesTo(_viewModel.Tool) &&
            e.Delta.Y != 0d)
        {
            _viewModel.AdjustProportionalRadius((float)e.Delta.Y);
            RebuildProportionalNeighbors();
            e.Handled = true;
            return;
        }

        _viewModel?.ExitCameraView();
        _source?.CameraWheel((float)e.Delta.Y);
        e.Handled = true;
    }

    private static double Distance(Point a, Point b)
    {
        var dx = a.X - b.X;
        var dy = a.Y - b.Y;
        return Math.Sqrt(dx * dx + dy * dy);
    }

    // ── Keys ─────────────────────────────────────────────────────────────

    private void OnCanvasKeyDown(object? sender, KeyEventArgs e)
    {
        if (_viewModel is null)
            return;

        if (_gizmoDragging && HandleGizmoKey(e))
        {
            e.Handled = true;
            return;
        }

        // Mesh-edit keyboard ops own these chords while edit mode is on
        // (and no drag is live); otherwise they fall through to the
        // shell bindings (document undo, shading cycle, ...).
        if (_viewModel is { MeshEditEnabled: true } &&
            !_meshEditDragging && !_gizmoDragging)
        {
            if (e.Key == Key.C && e.KeyModifiers == KeyModifiers.None &&
                !_circleSelectArmed)
            {
                _circleSelectArmed = true;
                e.Handled = true;
                return;
            }
            var handled = e.Key switch
            {
                Key.Delete or Key.Back =>
                    _viewModel.DeleteMeshSelection(),
                Key.Z when e.KeyModifiers.HasFlag(KeyModifiers.Control) &&
                           e.KeyModifiers.HasFlag(KeyModifiers.Shift) =>
                    _viewModel.RedoMeshEdit(),
                Key.Z when e.KeyModifiers.HasFlag(KeyModifiers.Control) =>
                    _viewModel.UndoMeshEdit(),
                Key.Y when e.KeyModifiers.HasFlag(KeyModifiers.Control) =>
                    _viewModel.RedoMeshEdit(),
                _ => false,
            };
            if (handled)
            {
                e.Handled = true;
                return;
            }
        }

        if (_inputState.RightPressed &&
            e.Key is Key.W or Key.A or Key.S or Key.D or Key.Q or Key.E)
        {
            // Right mouse owns WASD/QE in fly mode. Writing W/E to the tool
            // switch here used to make forward/up navigation require Ctrl.
            BeginRightDragOrbit();
            _source?.CameraKey(char.ToLowerInvariant(e.Key switch
            {
                Key.W => 'w',
                Key.A => 'a',
                Key.S => 's',
                Key.D => 'd',
                Key.Q => 'q',
                _ => 'e',
            }), true);
            e.Handled = true;
            return;
        }

        // Tool shortcuts live on the registry so extension tools bind the same
        // way as the built-ins. The default registry carries Q/W/E/R.
        if (_viewModel.TryActivateToolByShortcut(e.Key, e.KeyModifiers))
        {
            e.Handled = true;
            return;
        }

        switch (e.Key)
        {
            case Key.A when e.KeyModifiers == KeyModifiers.None:
                ViewModel?.Hierarchy.SelectAll();
                break;
            case Key.A when e.KeyModifiers == KeyModifiers.Alt:
                ViewModel?.Workspace.Selection.Clear();
                break;
            case Key.I when e.KeyModifiers == KeyModifiers.Control:
                ViewModel?.Hierarchy.InvertSelection();
                break;
            case Key.S:
            case Key.D:
                // Not flying: leave movement letters to the shell.
                return;
            case Key.Up:
            case Key.Down:
            case Key.Left:
            case Key.Right:
                return;
            case Key.F2:
                BeginRename();
                break;
            case Key.F:
                _viewModel.FocusSelected();
                break;
            case Key.Home:
                _viewModel.FrameAll();
                break;
            case Key.NumPad1
                when (e.KeyModifiers & KeyModifiers.Control) != 0:
                _viewModel.SetCameraAxis(0, negative: true);
                break;
            case Key.NumPad1: _viewModel.SetCameraAxis(0); break;
            case Key.NumPad3
                when (e.KeyModifiers & KeyModifiers.Control) != 0:
                _viewModel.SetCameraAxis(2, negative: true);
                break;
            case Key.NumPad3: _viewModel.SetCameraAxis(2); break;
            case Key.NumPad7
                when (e.KeyModifiers & KeyModifiers.Control) != 0:
                _viewModel.SetCameraAxis(1, negative: true);
                break;
            case Key.NumPad7: _viewModel.SetCameraAxis(1); break;
            case Key.NumPad0
                when (e.KeyModifiers & KeyModifiers.Control) != 0:
                _viewModel.ToggleCameraView();
                break;
            case Key.NumPad0: _viewModel.FrameAll(); break;
            case Key.NumPad2: _viewModel.OrbitCamera(0f, -15f); break;
            case Key.NumPad4: _viewModel.OrbitCamera(-15f, 0f); break;
            case Key.NumPad6: _viewModel.OrbitCamera(15f, 0f); break;
            case Key.NumPad8: _viewModel.OrbitCamera(0f, 15f); break;
            case Key.NumPad5: _viewModel.ToggleProjection(); break;
            case Key.Divide: _viewModel.ToggleLocalView(); break;
            case Key.M when e.KeyModifiers == KeyModifiers.None:
                _viewModel.ToggleMeasure();
                break;
            case Key.O when e.KeyModifiers == KeyModifiers.None:
                _viewModel.ToggleProportionalEditing();
                break;
            case Key.Z when e.KeyModifiers == KeyModifiers.Shift:
                _viewModel.CycleShading();
                break;
            case Key.Escape:
                _viewModel.SetDelta(string.Empty);
                CancelGizmoDrag();
                _source?.ReleaseCameraInput();
                _viewModel.ExitMeasure();
                break;
            case Key.X: _viewModel.CycleSpace(); break;
            default: return;
        }

        e.Handled = true;
    }

    /// <summary>
    /// Keyboard state machine for a live transform: X/Y/Z constrain the axis,
    /// digits build a typed value, Enter commits, Esc clears the value first.
    /// </summary>
    private bool HandleGizmoKey(KeyEventArgs e)
    {
        switch (e.Key)
        {
            case Key.X: return ToggleGizmoConstraint(0, e.KeyModifiers);
            case Key.Y: return ToggleGizmoConstraint(1, e.KeyModifiers);
            case Key.Z: return ToggleGizmoConstraint(2, e.KeyModifiers);
            case Key.Enter:
                CommitGizmoDrag();
                return true;
            case Key.Back:
                if (_gizmoNumeric.Length > 0)
                {
                    _gizmoNumeric = _gizmoNumeric[..^1];
                    RefreshGizmoPreview();
                }
                return true;
            case Key.Escape:
                if (_gizmoNumeric.Length > 0)
                {
                    _gizmoNumeric = string.Empty;
                    RefreshGizmoPreview();
                }
                else
                {
                    CancelGizmoDrag();
                }
                return true;
            case Key.Q:
            case Key.W:
            case Key.E:
            case Key.R:
            case Key.F:
            case Key.Home:
            case Key.NumPad0:
            case Key.NumPad1:
            case Key.NumPad3:
            case Key.NumPad7:
            case Key.Divide:
                // Tool and camera shortcuts must not fire mid-transform; the
                // drag owns the keyboard until it commits or cancels.
                return true;
        }

        var ch = NumberChar(e.Key);
        if (ch is null)
            return false;
        if (TransformDragPolicy.TryAppendNumber(_gizmoNumeric, ch.Value, out var next))
        {
            _gizmoNumeric = next;
            RefreshGizmoPreview();
        }
        return true;
    }

    private bool ToggleGizmoConstraint(int axis, KeyModifiers modifiers)
    {
        // Shift excludes the named axis (move/scale in the other plane);
        // rotation has no meaningful two-axis form, so it stays axis-only.
        var plane = (modifiers & KeyModifiers.Shift) != 0 &&
                    _viewModel?.Tool != SceneViewportTool.Rotate;
        (_gizmoConstraintAxis, _gizmoConstraintPlane) =
            TransformDragPolicy.ToggleConstraint(
                _gizmoConstraintAxis, _gizmoConstraintPlane, axis, plane);
        RefreshGizmoPreview();
        return true;
    }

    private void RefreshGizmoPreview()
    {
        if (_gizmoDragging)
            UpdateGizmoDrag(_gizmoLastPointer, _gizmoModifiers);
    }

    private static char? NumberChar(Key key)
    {
        if (key is >= Key.D0 and <= Key.D9)
            return (char)('0' + ((int)key - (int)Key.D0));
        if (key is >= Key.NumPad0 and <= Key.NumPad9)
            return (char)('0' + ((int)key - (int)Key.NumPad0));
        return key switch
        {
            Key.OemPeriod or Key.Decimal => '.',
            Key.OemComma => ',',
            Key.OemMinus or Key.Subtract => '-',
            _ => null,
        };
    }

    private void OnCanvasKeyUp(object? sender, KeyEventArgs e)
    {
        switch (e.Key)
        {
            case Key.W: _source?.CameraKey('w', false); break;
            case Key.A: _source?.CameraKey('a', false); break;
            case Key.S: _source?.CameraKey('s', false); break;
            case Key.D: _source?.CameraKey('d', false); break;
            case Key.E: _source?.CameraKey('e', false); break;
            case Key.Q: _source?.CameraKey('q', false); break;
            case Key.Up: _source?.CameraArrow(0, false); break;
            case Key.Down: _source?.CameraArrow(1, false); break;
            case Key.Left: _source?.CameraArrow(2, false); break;
            case Key.Right: _source?.CameraArrow(3, false); break;
            case Key.C:
                _circleSelectArmed = false;
                _circlePainting = false;
                HideProportionalFalloffRing();
                break;
            default: return;
        }

        e.Handled = true;
    }

    // ── Chrome handlers ──────────────────────────────────────────────────

    private void OnSelectToolClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ActivateTool("viewport.tool.select");

    private void OnMoveToolClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ActivateTool("viewport.tool.move");

    private void OnRotateToolClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ActivateTool("viewport.tool.rotate");

    private void OnScaleToolClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ActivateTool("viewport.tool.scale");

    /// <summary>
    /// Activates an extension tool rendered from the registry strip. The
    /// descriptor travels as the button's data context; the registry resolves
    /// the id again so a stale tile cannot run a tool that was unregistered.
    /// </summary>
    private void OnExtensionToolClick(object? sender, RoutedEventArgs e)
    {
        if (sender is Button { DataContext: ViewportToolDescriptor tool })
            _viewModel?.ActivateTool(tool.Id);
    }

    private void OnSpaceClick(object? sender, RoutedEventArgs e)
        => _viewModel?.CycleSpace();

    private void OnResetCursorClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ResetCursor();

    private void OnClearMeasureClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ClearMeasure();

    private void OnRemoveLastMeasureClick(object? sender, RoutedEventArgs e)
        => _viewModel?.RemoveLastMeasure();

    private void OnRemoveMeasureClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is not null
            && sender is Button { DataContext: ViewportMeasureSegment segment })
        {
            _viewModel.RemoveMeasure(segment);
        }
    }

    private void OnSaveBookmarkClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SaveCameraBookmark();

    private void OnApplyBookmarkClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ApplySelectedCameraBookmark();

    private void OnDeleteBookmarkClick(object? sender, RoutedEventArgs e)
        => _viewModel?.DeleteSelectedCameraBookmark();

    private void OnSnapClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ToggleSnap();

    private void OnCycleShadingClick(object? sender, RoutedEventArgs e)
        => _viewModel?.CycleShading();

    private void OnApplyIblSourceClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ApplyIblSource();

    private void OnAnimationRestartClick(object? sender, RoutedEventArgs e)
        => _viewModel?.RestartAnimationTransport();

    private void OnApplyMeshEditMoveClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ApplyMeshEditMove();

    private void OnDeleteMeshSelectionClick(object? sender, RoutedEventArgs e)
        => _viewModel?.DeleteMeshSelection();

    private void OnExtrudeMeshSelectionClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ExtrudeMeshSelection();

    private void OnSaveMeshEditsClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SaveMeshEdits();

    private void OnSplitMeshEdgesClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SplitMeshEdges();

    private void OnGrowMeshSelectionClick(object? sender, RoutedEventArgs e)
        => _viewModel?.GrowMeshSelection();

    private void OnSelectLinkedMeshClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SelectLinkedMeshSelection();

    private void OnSelectEdgeLoopClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SelectEdgeLoop();

    private void OnLoopCutMeshEdgesClick(object? sender, RoutedEventArgs e)
        => _viewModel?.LoopCutMeshEdges();

    private void OnDeleteLooseVerticesClick(object? sender, RoutedEventArgs e)
        => _viewModel?.DeleteLooseVertices();

    private void OnUndoMeshEditClick(object? sender, RoutedEventArgs e)
        => _viewModel?.UndoMeshEdit();

    private void OnRedoMeshEditClick(object? sender, RoutedEventArgs e)
        => _viewModel?.RedoMeshEdit();

    private async void OnScreenshotClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null)
            return;
        var frame = _lastPresentedFrame;
        if (frame is null)
        {
            _viewModel.SetDelta(NovaStrings.Get("viewport.screenshot.noframe"));
            return;
        }
        var png = ViewportFramePngEncoder.Encode(frame);
        if (png is null)
        {
            _viewModel.SetDelta(NovaStrings.Get("viewport.screenshot.failed"));
            return;
        }
        if (TopLevel.GetTopLevel(this)?.StorageProvider is not { } storage)
            return;
        var file = await storage.SaveFilePickerAsync(new FilePickerSaveOptions
        {
            Title = NovaStrings.Get("viewport.screenshot.title"),
            SuggestedFileName = $"viewport-{frame.FrameId}.png",
            DefaultExtension = "png",
            ShowOverwritePrompt = true,
            FileTypeChoices =
            [
                new FilePickerFileType("PNG")
                {
                    Patterns = ["*.png"],
                },
            ],
        });
        if (file is null)
            return;
        try
        {
            await using var stream = await file.OpenWriteAsync();
            await stream.WriteAsync(png);
            _viewModel.SetDelta(NovaStrings.Format(
                "viewport.screenshot.saved", file.Name));
        }
        catch (Exception ex) when (ex is IOException or
                                       UnauthorizedAccessException)
        {
            _viewModel.SetDelta(NovaStrings.Get("viewport.screenshot.failed"));
        }
    }

    private async void OnBrowseIblSourceClick(object? sender, RoutedEventArgs e)
    {
        if (_viewModel is null ||
            TopLevel.GetTopLevel(this)?.StorageProvider is not { } storage)
            return;

        var files = await storage.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = NovaStrings.Get("viewport.ibl.browse"),
            AllowMultiple = false,
            FileTypeFilter =
            [
                new FilePickerFileType("HDR")
                {
                    Patterns = ["*.hdr"],
                },
            ],
        });
        if (files.Count > 0 && files[0].TryGetLocalPath() is { } path)
            _viewModel.IblSourceDraft = path;
    }

    private void OnBakeNavMeshClick(object? sender, RoutedEventArgs e)
        => _viewModel?.BakeNavMesh();

    private void OnCameraViewClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ToggleCameraView();

    private void BeginRename()
    {
        if (ViewModel is not { SelectedNode: { } node } || node.Id.IsEmpty
            || !ViewModel.CanRenameSelection)
            return;
        RenameEditor.Text = node.Name;
        RenameOverlay.IsVisible = true;
        RenameEditor.Focus();
        RenameEditor.SelectAll();
    }

    private void CommitRename()
    {
        if (!RenameOverlay.IsVisible)
            return;
        RenameOverlay.IsVisible = false;
        ViewModel?.RenameSelected(RenameEditor.Text ?? string.Empty);
        ViewportCanvas.Focus();
    }

    private void CancelRename()
    {
        RenameOverlay.IsVisible = false;
        ViewportCanvas.Focus();
    }

    private void OnRenameEditorKeyDown(object? sender, KeyEventArgs e)
    {
        switch (e.Key)
        {
            case Key.Enter:
                CommitRename();
                e.Handled = true;
                break;
            case Key.Escape:
                CancelRename();
                e.Handled = true;
                break;
        }
    }

    private void OnRenameEditorLostFocus(object? sender, RoutedEventArgs e)
    {
        // Clicking another chrome surface commits like the inspector; Esc and
        // Enter already close the overlay so this becomes a no-op then.
        CommitRename();
    }

    private void OnAxisXClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SetCameraAxis(0);

    private void OnAxisYClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SetCameraAxis(1);

    private void OnAxisZClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SetCameraAxis(2);

    private void OnAxisTripodClicked(object? sender, AxisTripodEventArgs e)
        => _viewModel?.SetCameraAxis(e.Axis);

    private void OnViewCubeFaceClicked(object? sender, ViewCubeFaceEventArgs e)
        => _viewModel?.SetCameraAxis(e.Axis, e.Negative);

    private void OnAxisTripodOrbitDragged(object? sender, AxisTripodOrbitEventArgs e)
    {
        if (e.Roll)
        {
            _viewModel?.RollCamera(ViewportOrbitDrag.ResolveRoll(e.DeltaX));
            return;
        }

        var (yawDelta, pitchDelta) = ViewportOrbitDrag.Resolve(e.DeltaX, e.DeltaY);
        _viewModel?.OrbitCamera(yawDelta, pitchDelta);
    }
}
