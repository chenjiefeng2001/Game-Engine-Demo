using System.Numerics;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using Nova.Editor.Services;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Docking;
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
    private readonly SceneViewportSchedule _schedule = new();
    private IViewportFrameSource? _source;
    private SceneViewportViewModel? _viewModel;
    private TopLevel? _topLevel;
    private Window? _window;
    private ViewportResizeRequest _lastResize;
    private TimeSpan _lastFrameTime;
    private ViewportFrame? _lastPresentedFrame;
    private bool _disposed;

    private bool _orbiting;
    private Point _lastPointer;
    private Point _pickOrigin;
    private bool _pickArmed;
    private int _pickPendingFrames;
    private bool _marqueeArmed;
    private Point _marqueeOrigin;
    private Point _marqueeCurrent;
    private int _marqueePendingFrames;
    private bool _marqueeAdditive;
    private bool _marqueeToggle;
    private bool _gizmoDragging;
    private GizmoHit _gizmoHit;
    private Point _gizmoStartPointer;
    private Vector3 _gizmoPivot;
    private SceneNode? _gizmoPrimary;
    private readonly List<(SceneNode Node, float[] Start)> _gizmoTargets = [];
    private readonly float[] _viewProjection = new float[16];

    public ScenePanelView() => InitializeComponent();

    public ScenePanelView(EditorShellViewModel viewModel) : this()
    {
        ViewModel = viewModel;
        _viewModel = viewModel.Scene;
        DataContext = _viewModel;

        var viewport = viewModel.Workspace.Viewport;
        viewport.AvailabilityChanged += OnViewportAvailabilityChanged;

        _source = viewModel.Workspace.ViewportFrameSource;
        _presenter.Target = ViewportImage;
        _gameViewPresenter.Target = GameViewImage;

        ViewportGrid.ViewportLayoutChanged += OnViewportLayoutChanged;
        ViewportCanvas.PointerPressed += OnCanvasPointerPressed;
        ViewportCanvas.PointerMoved += OnCanvasPointerMoved;
        ViewportCanvas.PointerReleased += OnCanvasPointerReleased;
        ViewportCanvas.PointerExited += OnCanvasPointerExited;
        ViewportCanvas.PointerCaptureLost += OnCanvasPointerCaptureLost;
        ViewportCanvas.PointerWheelChanged += OnCanvasWheel;
        ViewportCanvas.KeyDown += OnCanvasKeyDown;
        ViewportCanvas.KeyUp += OnCanvasKeyUp;
        ViewportCanvas.Focusable = true;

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

    public ulong DisplayedFrameId => _presenter.DisplayedFrameId;

    Control IDockPanelView.Content => this;

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        _schedule.Stop();
        _presenter.Reset();

        ViewportGrid.ViewportLayoutChanged -= OnViewportLayoutChanged;
        ViewportCanvas.PointerPressed -= OnCanvasPointerPressed;
        ViewportCanvas.PointerMoved -= OnCanvasPointerMoved;
        ViewportCanvas.PointerReleased -= OnCanvasPointerReleased;
        ViewportCanvas.PointerExited -= OnCanvasPointerExited;
        ViewportCanvas.PointerCaptureLost -= OnCanvasPointerCaptureLost;
        ViewportCanvas.PointerWheelChanged -= OnCanvasWheel;
        ViewportCanvas.KeyDown -= OnCanvasKeyDown;
        ViewportCanvas.KeyUp -= OnCanvasKeyUp;
        PropertyChanged -= OnViewPropertyChanged;

        if (ViewModel is not null)
            ViewModel.Workspace.Viewport.AvailabilityChanged -= OnViewportAvailabilityChanged;

        foreach (var binding in _bindings)
            binding.Dispose();
        _bindings.Clear();
        DataContext = null;
        _viewModel = null;
        _source = null;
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
        if (_window is not null)
            _window.Deactivated -= OnWindowDeactivated;
        _window = null;
        _topLevel = null;
        _source?.ReleaseCameraInput();
        base.OnDetachedFromVisualTree(e);
    }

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

        var tick = _schedule.Evaluate(IsEffectivelyVisible, _disposed, _source.LastFrameId);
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
        }

        _lastFrameTime = timestamp;

        if (_source.Capabilities.SupportsAsyncReadback)
        {
            if (_source.TryFetchFrameAsync(out var asyncFrame, out var pending) &&
                asyncFrame is not null)
                Present(asyncFrame, async: true);
            // Pending retains the last complete image; there is no stale re-send.
        }
        else if (_source.TryFetchFrame(out var frame) && frame is not null)
        {
            Present(frame, async: false);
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
                    ViewModel.Workspace.Selection.Select(managedId);
                }
                else
                {
                    _source.SetSelection(new[] { sceneEntityId });
                }
                _pickPendingFrames = 0;
            }
            else if (outcome == ViewportPickOutcome.Miss)
            {
                ViewModel?.Workspace.Selection.Clear();
                _source.SetSelection(Array.Empty<ulong>());
                _pickPendingFrames = 0;
            }
            else if (outcome != ViewportPickOutcome.Pending)
            {
                // Outside/Invalid/NotReady/Fault are terminal and must not
                // consume the previous selection or spin forever.
                _pickPendingFrames = 0;
                _viewModel?.SetDelta(NovaStrings.Get("viewport.pick.unavailable"));
            }
            else
            {
                --_pickPendingFrames;
            }
        }

        if (_marqueePendingFrames > 0 && _source.Capabilities.SupportsRegionPick)
        {
            var region = _source.TryFetchRegionPick();
            if (region.Outcome == ViewportRegionPickOutcome.Completed)
            {
                ApplyMarqueeSelection(region.EntityIds);
                _viewModel?.SetDelta(NovaStrings.Format(
                    "viewport.marquee.result", region.EntityIds.Length));
                _marqueePendingFrames = 0;
            }
            else if (region.Outcome != ViewportRegionPickOutcome.Pending)
            {
                // Stale/Failed/Overflow/Fault are terminal; keep the previous
                // selection and report once rather than spinning forever.
                _marqueePendingFrames = 0;
                _viewModel?.SetDelta(NovaStrings.Get("viewport.marquee.unavailable"));
            }
            else
            {
                --_marqueePendingFrames;
            }
        }

        // v1.26 op 80: real per-frame submission count from the host. The
        // non-destructive read keeps the in-engine HUD's reset untouched.
        int? drawCalls = _lastPresentedFrame?.Metadata is { } metadata
            ? (int)metadata.DrawCalls
            : _source.TryGetDrawCalls(out var drawCallCount) ? drawCallCount : null;
        _viewModel?.UpdateMetrics(_source.LastFrameSeconds, drawCalls);
        ViewModel?.Workspace.SceneProjection?.Poll();
        _viewModel?.RefreshCameraSnapshot();

        ScheduleNextFrame();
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

    public void RefreshViewportReadout() => ReportGeometry();

    private void ReportGeometry()
    {
        if (_disposed)
            return;

        var canvas = ViewportGrid.CanvasRegion;
        var (dip, pixels) = ViewportReadout.Canvas(canvas, ViewportGrid.RenderScaling);

        ViewportSizeText.Text = dip;
        ViewportPixelText.Text = pixels;

        UpdateFrameSize();
        _viewModel?.SetWidth(canvas.Width);
    }

    private void UpdateFrameSize()
    {
        if (_disposed)
            return;

        var canvas = ViewportGrid.CanvasRegion;
        var request = ViewportSizing.ToPhysical(
            canvas.Width, canvas.Height, ViewportGrid.RenderScaling);

        if (ViewportSizing.NeedsResize(_lastResize, request))
        {
            _source?.TryResize(request.Width, request.Height);
            _lastResize = request;
        }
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

    private void OnCanvasPointerPressed(object? sender, PointerPressedEventArgs e)
    {
        var point = e.GetCurrentPoint(ViewportCanvas);
        var alt = e.KeyModifiers.HasFlag(KeyModifiers.Alt);
        var orbit = point.Properties.IsRightButtonPressed
                    || point.Properties.IsMiddleButtonPressed
                    || (alt && point.Properties.IsLeftButtonPressed);

        ViewportCanvas.Focus();
        _source?.CameraModifiers(alt, e.KeyModifiers.HasFlag(KeyModifiers.Shift));

        if (orbit)
        {
            _orbiting = true;
            _lastPointer = point.Position;
            if (point.Properties.IsRightButtonPressed) _source?.CameraButton(1, true);
            if (point.Properties.IsMiddleButtonPressed) _source?.CameraButton(2, true);
            if (alt && point.Properties.IsLeftButtonPressed) _source?.CameraButton(0, true);
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (point.Properties.IsLeftButtonPressed && TryBeginGizmoDrag(point.Position))
        {
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (point.Properties.IsLeftButtonPressed &&
            _source is { Capabilities.SupportsRegionPick: true } &&
            !_pickArmed)
        {
            _marqueeArmed = true;
            _marqueeOrigin = point.Position;
            _marqueeCurrent = point.Position;
            _marqueeAdditive = e.KeyModifiers.HasFlag(KeyModifiers.Shift);
            _marqueeToggle = e.KeyModifiers.HasFlag(KeyModifiers.Control);
            e.Pointer.Capture(ViewportCanvas);
            e.Handled = true;
            return;
        }

        if (point.Properties.IsLeftButtonPressed && _source is { Capabilities.SupportsPick: true })
        {
            _source.CameraButton(0, true);
            _pickOrigin = point.Position;
            _pickArmed = true;
        }
    }

    private bool TryBeginGizmoDrag(Point position)
    {
        if (_source is null || _viewModel is null || ViewModel is not { } shell ||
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
        if (!_source.TryGetEditorViewProjection(_viewProjection))
            return false;

        var scale = (float)ViewportGrid.RenderScaling;
        var width = (float)(ViewportCanvas.Bounds.Width * scale);
        var height = (float)(ViewportCanvas.Bounds.Height * scale);
        var pivot = TransformGizmoMath.Pivot(nodes);
        var primaryWorld = TransformGizmoMath.WorldTransform(primary);
        var localSpace = _viewModel.Space == SceneViewportSpace.Local ||
                         _viewModel.Tool == SceneViewportTool.Scale;
        if (!TransformGizmoMath.TryBuildAxes(_viewProjection, pivot,
                primaryWorld.Rotation, localSpace, width, height, out var axes) ||
            !TransformGizmoMath.TryHit(axes,
                new Vector2((float)position.X * scale, (float)position.Y * scale),
                scale, out var hit))
        {
            return false;
        }

        _gizmoDragging = true;
        _gizmoPrimary = primary;
        _gizmoPivot = pivot;
        _gizmoHit = hit;
        _gizmoStartPointer = position;
        _gizmoTargets.Clear();
        foreach (var node in nodes)
            _gizmoTargets.Add((node, TransformGizmoMath.ReadTransform(node)));
        _viewModel.SetDelta(string.Empty);
        return true;
    }

    private void UpdateGizmoDrag(Point position)
    {
        if (!_gizmoDragging || _gizmoPrimary is not { } primary ||
            _viewModel is null || ViewModel is not { } shell)
            return;
        var scale = (float)ViewportGrid.RenderScaling;
        var pointer = new Vector2((float)position.X * scale,
            (float)position.Y * scale);
        var start = new Vector2((float)_gizmoStartPointer.X * scale,
            (float)_gizmoStartPointer.Y * scale);
        var delta = pointer - start;

        var localSpace = _viewModel.Space == SceneViewportSpace.Local ||
                         _viewModel.Tool == SceneViewportTool.Scale;
        var primaryWorld = TransformGizmoMath.WorldTransform(primary);
        if (!TransformGizmoMath.TryBuildAxes(_viewProjection, _gizmoPivot,
                primaryWorld.Rotation, localSpace,
                (float)(ViewportCanvas.Bounds.Width * scale),
                (float)(ViewportCanvas.Bounds.Height * scale),
                out var axes))
        {
            CancelGizmoDrag();
            return;
        }

        var snap = _viewModel.SnapEnabled;
        var snapStep = _viewModel.Tool switch
        {
            SceneViewportTool.Rotate => 15f,
            SceneViewportTool.Scale => 0.1f,
            _ => _viewModel.SnapStep,
        };
        var center = _gizmoHit.IsCenter;
        var axis = _gizmoHit.Axis;
        var worldAxis = center ? axes.WorldZ : axes.WorldAxis(axis);
        var screenDirection = center
            ? Vector2.Normalize(new Vector2(0f, -1f))
            : _gizmoHit.ScreenDirection;
        if (_viewModel.Tool == SceneViewportTool.Rotate)
        {
            var degrees = TransformGizmoMath.RotateDegrees(delta, screenDirection);
            if (snap && snapStep > 0f)
                degrees = MathF.Round(degrees / snapStep) * snapStep;
            foreach (var (node, nodeStart) in _gizmoTargets)
            {
                TransformGizmoMath.WritePreview(node, nodeStart);
                TransformGizmoMath.WritePreview(node,
                    TransformGizmoMath.RotateAroundPivot(node, _gizmoPivot,
                        worldAxis, degrees));
            }
            _viewModel.SetDelta(center
                ? $"All {degrees:+0.0;-0.0}°"
                : $"{AxisName(axis)} {degrees:+0.0;-0.0}°");
        }
        else if (_viewModel.Tool == SceneViewportTool.Scale)
        {
            var factor = TransformGizmoMath.ScaleFactor(delta, screenDirection);
            if (snap && snapStep > 0f)
                factor = Math.Max(TransformGizmoMath.MinimumScaleFactor,
                    MathF.Round(factor / snapStep) * snapStep);
            foreach (var (node, nodeStart) in _gizmoTargets)
            {
                TransformGizmoMath.WritePreview(node, nodeStart);
                TransformGizmoMath.WritePreview(node,
                    TransformGizmoMath.ScaleAroundPivot(node, _gizmoPivot,
                        Math.Max(0, axis), worldAxis, factor, center));
            }
            _viewModel.SetDelta(center ? $"All ×{factor:0.###}" : $"{AxisName(axis)} ×{factor:0.###}");
        }
        else
        {
            Vector3 worldDelta;
            if (center)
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
            else
            {
                var units = TransformGizmoMath.TranslateUnits(delta, screenDirection);
                worldDelta = worldAxis * units;
            }
            if (snap)
                worldDelta = TransformGizmoMath.SnapWorldDelta(
                    _gizmoPivot, worldDelta, snapStep);
            foreach (var (node, nodeStart) in _gizmoTargets)
            {
                TransformGizmoMath.WritePreview(node, nodeStart);
                TransformGizmoMath.WritePreview(node,
                    TransformGizmoMath.TranslateWorld(node, worldDelta));
            }
            _viewModel.SetDelta(center
                ? $"X {worldDelta.X:+0.###;-0.###}  Y {worldDelta.Y:+0.###;-0.###}"
                : $"{AxisName(axis)} {Vector3.Dot(worldDelta, worldAxis):+0.###;-0.###}");
        }
        shell.Workspace.Document.MarkChanged();
    }

    private void CommitGizmoDrag()
    {
        if (!_gizmoDragging || _viewModel is null || ViewModel is not { } shell)
        {
            EndGizmoDrag();
            return;
        }
        var keys = new[]
        {
            "position.x", "position.y", "position.z",
            "rotation.x", "rotation.y", "rotation.z",
            "scale.x", "scale.y", "scale.z",
        };
        var commands = new List<IUndoableCommand>();
        foreach (var (node, nodeStart) in _gizmoTargets)
        {
            var end = TransformGizmoMath.ReadTransform(node);
            TransformGizmoMath.WritePreview(node, nodeStart);
            for (var index = 0; index < keys.Length; index++)
            {
                var startValue = (double)nodeStart[index];
                var finish = (double)end[index];
                if (Math.Abs(startValue - finish) < 1e-9) continue;
                commands.Add(new EditPropertyCommand(
                    shell.Workspace.Document, node, keys[index], finish));
            }
        }
        if (commands.Count > 0)
        {
            shell.Workspace.History.Execute(new CompositeCommand(
                "Transform", shell.Workspace.Document.ContextId, commands));
        }
        _viewModel.SetDelta(string.Empty);
        EndGizmoDrag();
    }

    private void CancelGizmoDrag()
    {
        if (_gizmoDragging && _viewModel is not null && ViewModel is { } shell)
        {
            foreach (var (node, nodeStart) in _gizmoTargets)
                TransformGizmoMath.WritePreview(node, nodeStart);
            if (_gizmoTargets.Count > 0)
                shell.Workspace.Document.MarkChanged();
        }
        _viewModel?.SetDelta(string.Empty);
        EndGizmoDrag();
    }

    private void EndGizmoDrag()
    {
        _gizmoDragging = false;
        _gizmoPrimary = null;
        _gizmoTargets.Clear();
    }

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
        var scale = ViewportGrid.RenderScaling;
        _source?.CameraModifiers(
            e.KeyModifiers.HasFlag(KeyModifiers.Alt),
            e.KeyModifiers.HasFlag(KeyModifiers.Shift));
        _source?.CameraHover((float)(point.Position.X * scale),
            (float)(point.Position.Y * scale), inside: true);

        if (_gizmoDragging)
        {
            UpdateGizmoDrag(point.Position);
            return;
        }

        if (_orbiting)
        {
            var delta = point.Position - _lastPointer;
            _lastPointer = point.Position;
            _source?.CameraPointerDelta((float)delta.X, (float)delta.Y);
            return;
        }

        if (_marqueeArmed)
        {
            _marqueeCurrent = point.Position;
            UpdateMarqueeOverlay();
            return;
        }

        if (_pickArmed && Distance(point.Position, _pickOrigin) > 4d)
            _pickArmed = false;
    }

    private void UpdateMarqueeOverlay()
    {
        var x = Math.Min(_marqueeOrigin.X, _marqueeCurrent.X);
        var y = Math.Min(_marqueeOrigin.Y, _marqueeCurrent.Y);
        var width = Math.Abs(_marqueeCurrent.X - _marqueeOrigin.X);
        var height = Math.Abs(_marqueeCurrent.Y - _marqueeOrigin.Y);
        MarqueeOverlay.IsVisible = true;
        MarqueeOverlay.Margin = new Thickness(x, y, 0, 0);
        MarqueeOverlay.Width = width;
        MarqueeOverlay.Height = height;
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
        _orbiting = false;
        _pickArmed = false;
        _pickPendingFrames = 0;
        _marqueeArmed = false;
        _marqueePendingFrames = 0;
        MarqueeOverlay.IsVisible = false;
        _source?.ReleaseCameraInput();
        _viewModel?.SetDelta(string.Empty);
    }

    private void OnCanvasPointerReleased(object? sender, PointerReleasedEventArgs e)
    {
        if (_gizmoDragging)
        {
            CommitGizmoDrag();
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

        if (_marqueeArmed)
        {
            _marqueeArmed = false;
            MarqueeOverlay.IsVisible = false;
            var scale = ViewportGrid.RenderScaling;
            var x0 = (float)(Math.Min(_marqueeOrigin.X, _marqueeCurrent.X) * scale);
            var y0 = (float)(Math.Min(_marqueeOrigin.Y, _marqueeCurrent.Y) * scale);
            var x1 = (float)(Math.Max(_marqueeOrigin.X, _marqueeCurrent.X) * scale);
            var y1 = (float)(Math.Max(_marqueeOrigin.Y, _marqueeCurrent.Y) * scale);
            if (x1 - x0 >= 3f && y1 - y0 >= 3f &&
                _source is { Capabilities.SupportsRegionPick: true } &&
                _source.RequestRegionPick(x0, y0, x1, y1))
            {
                _marqueePendingFrames = 8;
            }
            e.Pointer.Capture(null);
            e.Handled = true;
            return;
        }

        if (_pickArmed && _source is { Capabilities.SupportsPick: true })
        {
            var scale = ViewportGrid.RenderScaling;
            var position = e.GetPosition(ViewportCanvas);
            var accepted = _source.RequestPick(
                (float)(position.X * scale),
                (float)(position.Y * scale));
            _source.CameraButton(0, false);
            _pickPendingFrames = accepted ? 30 : 0;
            if (!accepted)
                _viewModel?.SetDelta(NovaStrings.Get("viewport.pick.busy"));
        }
        else
        {
            _source?.CameraButton(0, false);
        }

        _pickArmed = false;
        _viewModel?.SetDelta(string.Empty);
    }

    private void OnCanvasWheel(object? sender, PointerWheelEventArgs e)
    {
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

        switch (e.Key)
        {
            case Key.Q: _viewModel.SetTool(SceneViewportTool.Select); _source?.CameraKey('q', true); break;
            case Key.W: _viewModel.SetTool(SceneViewportTool.Move); if (e.KeyModifiers.HasFlag(KeyModifiers.Control)) _source?.CameraKey('w', true); break;
            case Key.E: _viewModel.SetTool(SceneViewportTool.Rotate); if (e.KeyModifiers.HasFlag(KeyModifiers.Control)) _source?.CameraKey('e', true); break;
            case Key.R: _viewModel.SetTool(SceneViewportTool.Scale); break;
            case Key.A: _source?.CameraKey('a', true); break;
            case Key.S: _source?.CameraKey('s', true); break;
            case Key.D: _source?.CameraKey('d', true); break;
            case Key.Up: _source?.CameraArrow(0, true); break;
            case Key.Down: _source?.CameraArrow(1, true); break;
            case Key.Left: _source?.CameraArrow(2, true); break;
            case Key.Right: _source?.CameraArrow(3, true); break;
            case Key.Escape:
                _viewModel.SetDelta(string.Empty);
                CancelGizmoDrag();
                _source?.ReleaseCameraInput();
                break;
            case Key.Space: _viewModel.CycleSpace(); break;
            default: return;
        }

        e.Handled = true;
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
            default: return;
        }

        e.Handled = true;
    }

    // ── Chrome handlers ──────────────────────────────────────────────────

    private void OnSelectToolClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SetTool(SceneViewportTool.Select);

    private void OnMoveToolClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SetTool(SceneViewportTool.Move);

    private void OnRotateToolClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SetTool(SceneViewportTool.Rotate);

    private void OnScaleToolClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SetTool(SceneViewportTool.Scale);

    private void OnSpaceClick(object? sender, RoutedEventArgs e)
        => _viewModel?.CycleSpace();

    private void OnSnapClick(object? sender, RoutedEventArgs e)
        => _viewModel?.ToggleSnap();

    private void OnAxisXClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SetCameraAxis(0);

    private void OnAxisYClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SetCameraAxis(1);

    private void OnAxisZClick(object? sender, RoutedEventArgs e)
        => _viewModel?.SetCameraAxis(2);

    private void OnAxisTripodClicked(object? sender, AxisTripodEventArgs e)
        => _viewModel?.SetCameraAxis(e.Axis);
}
