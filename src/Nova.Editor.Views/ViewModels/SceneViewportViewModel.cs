using Nova.Editor.Services;
using Nova.Editor.Services.Viewport;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Viewport;
using Avalonia.Threading;
using System.Diagnostics;

namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// State behind the floating viewport chrome: tool, space, snap, grid/overlay
/// toggles, camera FOV and telemetry. Everything is capability-gated — the
/// view binds to this and never sends an op the ABI does not have.
/// </summary>
public sealed class SceneViewportViewModel : ObservableObject
{
    private readonly EditorWorkspace _workspace;
    private SceneViewportTool _tool = SceneViewportTool.Select;
    private SceneViewportSpace _space = SceneViewportSpace.World;
    private bool _snapEnabled;
    private float _snapStep = 0.25f;
    private bool _gridVisible = true;
    private int _overlayMask = 1;
    private float _fieldOfView = 60f;
    private bool _orthographic;
    private float _cameraYaw;
    private float _cameraPitch;
    private float _cameraDistance = 10f;
    private float _orthographicSize = 5f;
    private float _flySpeed = 1f;
    private string _renderMode = "Shaded";
    private double _widthDip;
    private string _fpsText = "—";
    private string _frameTimeText = "—";
    private string _drawCallsText = "—";
    private string _deltaText = string.Empty;
    private bool _showPictureInPicture;
    private readonly DispatcherTimer _runtimePump;
    private long _lastRuntimePumpTimestamp;

    public SceneViewportViewModel(EditorWorkspace workspace)
    {
        _workspace = workspace ?? throw new ArgumentNullException(nameof(workspace));
        _workspace.SceneProjectionChanged += (_, _) =>
        {
            Raise(nameof(SupportsSceneSelectionMapping));
            Raise(nameof(IsLive));
            Raise(nameof(CanShowPictureInPicture));
            if (!IsLive && _showPictureInPicture)
                ShowPictureInPicture = false;
        };
        Layout = SceneViewportOverlayLayout.Compute(0d, Capabilities);
        _runtimePump = new DispatcherTimer(
            TimeSpan.FromMilliseconds(16),
            DispatcherPriority.Background,
            (_, _) => PumpRuntime());
        _runtimePump.Stop();
        SyncSourceState();
    }

    public ISceneViewportCapabilities Capabilities
        => _workspace.ViewportFrameSource?.Capabilities ?? SceneViewportCapabilities.Offline;

    public bool IsLive => _workspace.ViewportFrameSource is { IsAvailable: true };

    public bool CanShowPictureInPicture =>
        IsLive && Capabilities.SupportsPictureInPicture;

    public bool ShowPictureInPicture
    {
        get => _showPictureInPicture;
        set
        {
            var enabled = value && CanShowPictureInPicture;
            if (!Set(ref _showPictureInPicture, enabled))
                return;
            _workspace.ViewportFrameSource?.SetGameView(enabled, 480, 270);
            Raise(nameof(CanShowPictureInPicture));
        }
    }

    public void TogglePictureInPicture()
        => ShowPictureInPicture = !ShowPictureInPicture;

    public string BackendName => _workspace.ViewportFrameSource?.BackendName ?? "offline";

    public string SourceLabel => IsLive
        ? NovaStrings.Format("viewport.source.live", BackendName)
        : NovaStrings.Get("viewport.source.offline");

    public event EventHandler? TransportChanged;

    public TransportState TransportState
        => _workspace.ViewportFrameSource?.TransportState ?? TransportState.Stopped;

    public bool IsPlaying => TransportState == TransportState.Playing;

    public bool IsPaused => TransportState == TransportState.Paused;

    public bool CanPlay => IsLive && Capabilities.SupportsTransport && !IsPlaying;

    public bool CanPause => IsLive && Capabilities.SupportsTransport && IsPlaying;

    public bool CanStep => IsLive && Capabilities.SupportsTransport && IsPaused;

    public string TransportError => _workspace.ViewportFrameSource?.TransportError ?? string.Empty;

    public void Play()
    {
        _workspace.ViewportFrameSource?.Play();
        RaiseTransport();
    }

    public void Pause()
    {
        _workspace.ViewportFrameSource?.Pause();
        RaiseTransport();
    }

    public void Step()
    {
        _workspace.ViewportFrameSource?.Step(1f / 60f);
        RaiseTransport();
    }

    public void StopTransport()
    {
        _workspace.ViewportFrameSource?.StopTransport();
        RaiseTransport();
    }

    public void RaiseTransport()
    {
        if (IsPlaying && !_runtimePump.IsEnabled)
        {
            _lastRuntimePumpTimestamp = Stopwatch.GetTimestamp();
            _runtimePump.Start();
        }
        else if (!IsPlaying)
        {
            _runtimePump.Stop();
        }
        Raise(nameof(TransportState));
        Raise(nameof(IsPlaying));
        Raise(nameof(IsPaused));
        Raise(nameof(CanPlay));
        Raise(nameof(CanPause));
        Raise(nameof(CanStep));
        Raise(nameof(TransportError));
        TransportChanged?.Invoke(this, EventArgs.Empty);
    }

    /// <summary>
    /// Runtime pumping is owned by the shell, not by Scene-panel visibility.
    /// The panel only presents the frames produced here.
    /// </summary>
    private void PumpRuntime()
    {
        if (!IsPlaying)
        {
            _runtimePump.Stop();
            return;
        }
        var now = Stopwatch.GetTimestamp();
        var delta = (now - _lastRuntimePumpTimestamp) /
                    (double)Stopwatch.Frequency;
        _lastRuntimePumpTimestamp = now;
        if (delta <= 0d || delta > 0.25d) delta = 1d / 60d;
        _workspace.ViewportFrameSource?.TryPump(delta);
    }

    public SceneViewportTool Tool
    {
        get => _tool;
        set
        {
            if (!Set(ref _tool, value))
                return;

            Raise(nameof(ToolLabel));
            Raise(nameof(IsSelectTool));
            Raise(nameof(IsMoveTool));
            Raise(nameof(IsRotateTool));
            Raise(nameof(IsScaleTool));
        }
    }

    public string ToolLabel => NovaStrings.Get(Tool switch
    {
        SceneViewportTool.Move => "viewport.tool.move",
        SceneViewportTool.Rotate => "viewport.tool.rotate",
        SceneViewportTool.Scale => "viewport.tool.scale",
        _ => "viewport.tool.select",
    });

    public SceneViewportSpace Space
    {
        get => _space;
        set
        {
            if (!Set(ref _space, value))
                return;
            Raise(nameof(SpaceLabel));
            Raise(nameof(SpaceIcon));
            Raise(nameof(IsWorldSpace));
            Raise(nameof(IsLocalSpace));
        }
    }

    public string SpaceLabel => Space == SceneViewportSpace.World
        ? NovaStrings.Get("viewport.space.world")
        : NovaStrings.Get("viewport.space.local");

    public NovaIconKind SpaceIcon => Space == SceneViewportSpace.World
        ? NovaIconKind.World
        : NovaIconKind.Local;

    public bool IsWorldSpace => Space == SceneViewportSpace.World;

    public bool IsLocalSpace => Space == SceneViewportSpace.Local;

    public bool IsSelectTool => Tool == SceneViewportTool.Select;

    public bool IsMoveTool => Tool == SceneViewportTool.Move;

    public bool IsRotateTool => Tool == SceneViewportTool.Rotate;

    public bool IsScaleTool => Tool == SceneViewportTool.Scale;

    public bool SnapEnabled
    {
        get => _snapEnabled;
        set
        {
            if (!Set(ref _snapEnabled, value))
                return;
            Raise(nameof(SnapLabel));
        }
    }

    public float SnapStep
    {
        get => _snapStep;
        set
        {
            if (!Set(ref _snapStep, value))
                return;
            Raise(nameof(SnapLabel));
        }
    }

    public string SnapLabel => NovaStrings.Format("viewport.snap.step", SnapStep);

    public string MoveToolTip => ToolTipFor("viewport.tool.move.tip");

    public string RotateToolTip => ToolTipFor("viewport.tool.rotate.tip");

    public string ScaleToolTip => ToolTipFor("viewport.tool.scale.tip");

    public string SpaceToolTip => ToolTipFor("viewport.space.tip");

    public string SnapToolTip => ToolTipFor("viewport.snap.tip");

    private string ToolTipFor(string actionKey)
        => Capabilities.SupportsGizmoState
            ? NovaStrings.Get(actionKey)
            : NovaStrings.Get("viewport.tool.unavailable");

    public bool GridVisible
    {
        get => _gridVisible;
        set
        {
            if (!Set(ref _gridVisible, value))
                return;
            _workspace.ViewportFrameSource?.SetGrid(value, 1f, 0.5f);
        }
    }

    public int OverlayMask
    {
        get => _overlayMask;
        set
        {
            if (!Set(ref _overlayMask, value))
                return;
            _workspace.ViewportFrameSource?.SetOverlays(value);
        }
    }

    public bool ShowOriginOverlay
    {
        get => (_overlayMask & 1) != 0;
        set => OverlayMask = value ? _overlayMask | 1 : _overlayMask & ~1;
    }

    public bool ShowBoundsOverlay
    {
        get => (_overlayMask & 2) != 0;
        set => OverlayMask = value ? _overlayMask | 2 : _overlayMask & ~2;
    }

    public bool ShowColliderOverlay
    {
        get => (_overlayMask & 4) != 0;
        set => OverlayMask = value ? _overlayMask | 4 : _overlayMask & ~4;
    }

    public float FieldOfView
    {
        get => _fieldOfView;
        set
        {
            var clamped = Math.Clamp(value, 20f, 120f);
            if (!Set(ref _fieldOfView, clamped))
                return;
            if (_workspace.ViewportFrameSource is { } source && source.TryGetCamera(out var camera))
                source.TrySetCamera(camera.WithFieldOfView(clamped));
        }
    }

    public bool Orthographic
    {
        get => _orthographic;
        set
        {
            if (!Set(ref _orthographic, value))
                return;
            if (_workspace.ViewportFrameSource is { } source && source.TryGetCamera(out var camera))
                source.TrySetCamera(camera.WithProjection(
                    value ? ViewportCameraState.ProjectionOrthographic : ViewportCameraState.ProjectionPerspective));
            Raise(nameof(ProjectionLabel));
        }
    }

    public float CameraYaw
    {
        get => _cameraYaw;
        private set => Set(ref _cameraYaw, value);
    }

    public float CameraPitch
    {
        get => _cameraPitch;
        private set => Set(ref _cameraPitch, value);
    }

    public float CameraDistance
    {
        get => _cameraDistance;
        private set => Set(ref _cameraDistance, value);
    }

    public float OrthographicSize
    {
        get => _orthographicSize;
        private set => Set(ref _orthographicSize, value);
    }

    public float FlySpeed
    {
        get => _flySpeed;
        set
        {
            if (!Set(ref _flySpeed, value))
                return;

            // v1.26 op 81: the camera parameter is native state, not UI state.
            // Clamp to the ABI-accepted range so the UI cannot show a value the
            // host rejected.
            if (Capabilities.SupportsFlySpeed &&
                _workspace.ViewportFrameSource is { } source)
            {
                var clamped = Math.Clamp(value, 0.05f, 100f);
                if (source.SetFlySpeed(clamped) && Math.Abs(clamped - value) > 1e-4f)
                {
                    _flySpeed = clamped;
                    Raise(nameof(FlySpeed));
                }
            }
        }
    }

    public IReadOnlyList<string> RenderModes => SceneViewportRenderMode.Names;

    public string RenderMode
    {
        get => _renderMode;
        set
        {
            if (!Set(ref _renderMode, value))
                return;

            // v1.26 op 78: presentation-only, applied to the next native frame.
            if (Capabilities.SupportsRenderModes &&
                _workspace.ViewportFrameSource is { } source)
            {
                source.SetViewMode(SceneViewportRenderMode.ToViewMode(value));
            }
        }
    }

    public string ProjectionLabel => Orthographic
        ? NovaStrings.Get("viewport.projection.ortho")
        : NovaStrings.Get("viewport.projection.perspective");

    public bool SupportsViewMode => Capabilities.SupportsRenderModes;

    public bool SupportsDrawCalls => Capabilities.SupportsDrawCallStats;

    public bool SupportsCameraState => Capabilities.SupportsCameraState;

    public bool SupportsGizmoState => Capabilities.SupportsGizmoState;

    public bool SupportsSceneSelectionMapping => _workspace.SceneProjection is not null;

    public bool SupportsFlySpeed => Capabilities.SupportsFlySpeed;

    /// <summary>
    /// Pushes the current grid/overlay defaults into a newly attached frame
    /// source. The view model is created after the engine host, so without this
    /// the native defaults (grid off) would silently win over the UI state.
    /// </summary>
    public void SyncSourceState()
    {
        if (_workspace.ViewportFrameSource is not { } source)
            return;

        if (source.Capabilities.SupportsGrid)
            source.SetGrid(_gridVisible, 1f, 0.5f);
        if (source.Capabilities.SupportsOverlays)
            source.SetOverlays(_overlayMask);
        if (source.Capabilities.SupportsRenderModes)
            source.SetViewMode(SceneViewportRenderMode.ToViewMode(_renderMode));
        // Fly speed is a native camera parameter: adopt the host value when it
        // can be read; otherwise seed the host with the UI default so the panel
        // and the camera cannot disagree.
        if (source.Capabilities.SupportsFlySpeed &&
            !source.TryGetFlySpeed(out _))
        {
            source.SetFlySpeed(_flySpeed);
        }
        if (!source.Capabilities.SupportsPictureInPicture && _showPictureInPicture)
            ShowPictureInPicture = false;
        Raise(nameof(CanShowPictureInPicture));
        RefreshCameraSnapshot();
    }

    /// <summary>Read-only camera snapshot for the axis tripod; never writes back.</summary>
    public void RefreshCameraSnapshot()
    {
        if (_workspace.ViewportFrameSource is not { } source)
            return;

        if (source.Capabilities.SupportsFlySpeed &&
            source.TryGetFlySpeed(out var flySpeed) &&
            Math.Abs(_flySpeed - flySpeed) > 1e-4f)
        {
            _flySpeed = flySpeed;
            Raise(nameof(FlySpeed));
        }

        if (!source.TryGetCamera(out var camera))
            return;

        CameraYaw = camera.Yaw;
        CameraPitch = camera.Pitch;
        CameraDistance = camera.Distance > 0f ? camera.Distance : _cameraDistance;
        OrthographicSize = camera.OrthographicSize > 0f ? camera.OrthographicSize : _orthographicSize;
        if (Math.Abs(_fieldOfView - camera.FieldOfView) > 1e-3f)
            _fieldOfView = camera.FieldOfView;
        if (_orthographic != camera.IsOrthographic)
            _orthographic = camera.IsOrthographic;
        Raise(nameof(FieldOfView));
        Raise(nameof(Orthographic));
        Raise(nameof(ProjectionLabel));
    }

    public SceneViewportOverlayLayout Layout { get; private set; }

    public string FpsText => _fpsText;

    public string FrameTimeText => _frameTimeText;

    public string DrawCallsText => _drawCallsText;

    public string DeltaText => _deltaText;

    public double WidthDip => _widthDip;

    /// <summary>Recomputes the responsive capsule layout (never overlaps).</summary>
    public void SetWidth(double widthDip)
    {
        _widthDip = widthDip;
        var layout = SceneViewportOverlayLayout.Compute(widthDip, Capabilities);
        if (layout != Layout)
        {
            Layout = layout;
            Raise(nameof(Layout));
        }
    }

    public void UpdateMetrics(double frameSeconds, int? drawCalls)
    {
        if (double.IsFinite(frameSeconds) && frameSeconds > 0d)
        {
            var fps = 1d / frameSeconds;
            _fpsText = string.Format(System.Globalization.CultureInfo.InvariantCulture, "{0:0} FPS", fps);
            _frameTimeText = string.Format(System.Globalization.CultureInfo.InvariantCulture, "{0:0.0} ms", frameSeconds * 1000d);
        }

        _drawCallsText = drawCalls is { } value
            ? value.ToString(System.Globalization.CultureInfo.InvariantCulture)
            : "—";

        Raise(nameof(FpsText));
        Raise(nameof(FrameTimeText));
        Raise(nameof(DrawCallsText));
    }

    /// <summary>Live transform delta while a gizmo drag is in progress.</summary>
    public void SetDelta(string? text)
    {
        var value = text ?? string.Empty;
        if (value == _deltaText)
            return;
        _deltaText = value;
        Raise(nameof(DeltaText));
        Raise(nameof(HasDelta));
    }

    public bool HasDelta => !string.IsNullOrEmpty(_deltaText);

    public void CycleSpace()
        => Space = Space == SceneViewportSpace.World ? SceneViewportSpace.Local : SceneViewportSpace.World;

    public void SetTool(SceneViewportTool tool)
    {
        // Only used when the backend actually has a gizmo op; otherwise the
        // chrome is disabled and the local state must not pretend otherwise.
        Tool = tool != SceneViewportTool.Select && !Capabilities.SupportsGizmoState
            ? SceneViewportTool.Select
            : tool;
    }

    public void ToggleSnap() => SnapEnabled = !SnapEnabled;

    public void SetCameraAxis(int axis)
    {
        if (!Capabilities.SupportsCameraState)
            return;

        var yaw = axis switch { 0 => 0f, 2 => 90f, _ => 0f };
        var pitch = axis == 1 ? -89.9f : 0f;

        if (_workspace.ViewportFrameSource is { } source &&
            source.TryGetCamera(out var camera))
        {
            var next = camera with
            {
                Projection = ViewportCameraState.ProjectionOrthographic,
                Yaw = yaw,
                Pitch = pitch,
            };
            source.TrySetCamera(next);
            CameraYaw = yaw;
            CameraPitch = pitch;
            _orthographic = true;
            Raise(nameof(Orthographic));
            Raise(nameof(ProjectionLabel));
        }
        else
        {
            Orthographic = true;
        }

        SetDelta(NovaStrings.Format("viewport.axis.preview", axis switch { 0 => "X", 1 => "Y", _ => "Z" }));
    }
}
