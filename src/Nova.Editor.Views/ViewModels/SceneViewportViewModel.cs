using Nova.Editor.Services;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Selection;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.Viewport;
using Nova.UI;
using Nova.UI.Avalonia.Icons;
using Nova.UI.Core.Localization;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Viewport;
using Avalonia;
using Avalonia.Input;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using System.Collections.ObjectModel;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Diagnostics;
using System.Globalization;
using System.Numerics;

namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// State behind the floating viewport chrome: tool, space, snap, grid/overlay
/// toggles, camera FOV and telemetry. Everything is capability-gated — the
/// view binds to this and never sends an op the ABI does not have.
/// </summary>
public sealed class SceneViewportViewModel : ObservableObject, IDisposable
{
    private readonly EditorWorkspace _workspace;
    private readonly EventHandler _onSceneProjectionChanged;
    private readonly EventHandler<SelectionChangedEventArgs> _onSelectionChanged;
    private readonly EventHandler _onDocumentChanged;
    private readonly EventHandler _onDocumentTopologyChanged;
    private AssetMeshBoundsProvider? _meshBoundsProvider;
    private AssetCatalog? _meshBoundsCatalog;
    private readonly ViewportToolRegistry _toolRegistry =
        ViewportToolRegistry.CreateDefault();
    private SceneViewportTool _tool = SceneViewportTool.Select;
    private ViewportToolDescriptor? _activeExtensionTool;
    private SceneViewportSpace _space = SceneViewportSpace.World;
    private SceneViewportPivotMode _pivotMode = SceneViewportPivotMode.Median;
    private ViewportCameraBookmark? _selectedCameraBookmark;
    private Vector3? _surfaceNormal;
    private Vector3? _vertexNormal;
    private SceneViewportNormalSource _normalSource = SceneViewportNormalSource.Face;
    private SceneViewportSelectionShape _selectionShape =
        SceneViewportSelectionShape.Box;
    private bool _selectThrough;
    private bool _encloseSelection;
    private Vector3? _surfacePoint;
    private double _cursorX;
    private double _cursorY;
    private double _cursorZ;
    private bool _localView;
    private string? _tagFilter;
    private long _visibilityVersion;
    private long _appliedVisibilityVersion = -1;
    private HashSet<UiId>? _visibilitySet;
    private long _visibilitySetVersion = -1;
    private SceneProjectionBridge? _appliedProjection;
    private int _layoutMode;
    private int _activeViewportSlot = 1;
    private bool _quadViewSeeded;
    private double _quadSplitX = 0.5d;
    private double _quadSplitY = 0.5d;
    private bool _cameraViewActive;
    private double _cameraViewAspect = 16d / 9d;
    private ViewportCameraSnapshot? _cameraBeforeView;
    private bool _measureActive;
    private Vector3? _measureStart;
    private Vector3? _measureVertex;
    private Vector3? _measureEnd;
    private SceneViewportMeasureMode _measureMode = SceneViewportMeasureMode.Distance;
    private bool _applyingWorkspaceViewportState;
    private bool _snapEnabled;
    private float _snapStep = 0.25f;
    private SceneViewportSnapMode _snapMode = SceneViewportSnapMode.Absolute;
    private float _rotationSnapDegrees = 15f;
    private float _scaleSnapStep = 0.1f;
    private bool _proportionalEditing;
    private float _proportionalRadius = 1f;
    private SceneViewportFalloff _proportionalFalloff =
        SceneViewportFalloff.Smooth;
    private bool _gridVisible = true;
    private float _gridCellSize = 1f;
    private float _gridOpacity = 0.5f;
    private SceneViewportGridPlane _gridPlane = SceneViewportGridPlane.XZ;
    // Origin + camera frustums + light icons are on by default so the editor
    // scene is readable without hunting through Show Flags first.
    private const int DefaultOverlayMask = 1 | 8 | 16;

    /// <summary>Matches the layout validator so live and saved lists agree.</summary>
    public const int MaxCompletedMeasurements = 64;
    private int _overlayMask = DefaultOverlayMask;
    private string? _selectedWeightBone;
    private readonly ObservableCollection<string> _weightBoneChoices = [];
    private float _overlayOpacity = ViewportOverlayStyle.DefaultOpacity;
    private string _overlayTint = ViewportOverlayStyle.DefaultTintName;
    private float _overlayMarkerScale =
        ViewportOverlayStyle.DefaultMarkerScale;
    private float _overlayLineWidth = ViewportOverlayStyle.DefaultLineWidth;
    private float _fieldOfView = 60f;
    private bool _orthographic;
    private bool _autoPerspective;
    private bool _cameraSyncInitialized;
    private readonly ViewportCameraTransition _cameraTransition = new();
    private bool _smoothView;
    private float _cameraYaw;
    private float _cameraPitch;
    private float _cameraRoll;
    private bool _turntableOrbit = true;
    private float _cameraDistance = 10f;
    private float _orthographicSize = 5f;
    private float _nearPlane = 0.1f;
    private float _farPlane = 1000f;
    private float _flySpeed = 1f;
    private string _renderMode = "Shaded";
    private bool _ssaoEnabled;
    private float _ssaoStrength = 1f;
    private bool _iblEnabled = true;
    private string _iblStatus = string.Empty;
    private bool _shadowEnabled;
    private string _shadowStatus = string.Empty;
    private bool _vertexInspectEnabled;
    private string _vertexInspectStatus = string.Empty;
    private SceneNode? _inspectedNode;
    private MeshVertexData? _inspectedVertex;
    private int _inspectedVertexIndex = -1;
    private bool _meshEditEnabled;
    private MeshElementMode _meshEditMode = MeshElementMode.Vertex;
    private SceneNode? _meshEditNode;
    private readonly HashSet<int> _meshEditVertices = [];
    private readonly HashSet<(int, int)> _meshEditEdges = [];
    private readonly HashSet<int> _meshEditFaces = [];
    private readonly Dictionary<int, Vector3> _meshEditOffsets = [];
    private SceneNode? _meshEditCacheNode;
    private List<MeshVertexData>? _meshEditCachedVertices;
    private List<int>? _meshEditCachedIndices;
    private readonly MeshEditHistory<MeshEditSnapshot> _meshEditHistory = new();

    private sealed record MeshEditSnapshot(
        List<MeshVertexData> Vertices, List<int> Indices,
        Dictionary<int, Vector3> Offsets);
    private string _meshEditStatus = string.Empty;
    private float _meshEditDeltaX;
    private float _meshEditDeltaY;
    private float _meshEditDeltaZ;
    private bool _animationScrubEnabled;
    private float _animationScrubTime;
    private float _animationScrubDuration;
    private bool _animationTransportPlaying;
    private bool _animationTransportLoop;
    private float _animationTransportSpeed = 1.0f;
    private IReadOnlyList<AnimationClipChoice> _animationClips =
        Array.Empty<AnimationClipChoice>();
    private int _animationClipActiveIndex = -1;
    private float _renderExposure = 1.0f;
    private string _iblSourcePath = string.Empty;
    private string _iblSourceDraft = string.Empty;
    private double _widthDip;
    private string _fpsText = "—";
    private string _frameTimeText = "—";
    private string _drawCallsText = "—";
    private string _trianglesText = "—";
    private string _verticesText = "—";
    private int? _nativeEntityCount;
    private string _deltaText = string.Empty;
    private bool _showPictureInPicture;
    private bool _gameDebugMenuOpen;
    private bool _showNavigationHints = true;
    private bool _navigationHintsFocused;
    private readonly DispatcherTimer _runtimePump;
    private long _lastRuntimePumpTimestamp;
    private string? _playError;
    private bool _disposed;

    public SceneViewportViewModel(EditorWorkspace workspace)
    {
        _workspace = workspace ?? throw new ArgumentNullException(nameof(workspace));
        _onSceneProjectionChanged = (_, _) =>
        {
            Raise(nameof(SupportsSceneSelectionMapping));
            Raise(nameof(IsLive));
            Raise(nameof(CanShowPictureInPicture));
            Raise(nameof(CanOpenGameDebugMenu));
            Raise(nameof(NavigationHintsVisible));
            if (!IsLive)
            {
                ShowPictureInPicture = false;
                CloseGameDebugMenu();
            }
            // A source swap rebuilds the projection bridge, which starts with
            // no isolation set. Re-apply the tag/local filter so a live host
            // never shows entities the user explicitly filtered out.
            ApplyVisibilityFilter();
            // v1.47: the bone list and the active filter belong to the new
            // scene, so rebuild the picker and re-send the selection.
            RefreshWeightBoneChoices();
            PushWeightBone();
            // v1.59: native ids may only become resolvable once the
            // projection identity is rebuilt; refresh clips then too.
            RefreshAnimationClips();
        };
        _onSelectionChanged = (_, _) =>
        {
            // The Bounding Box Center pivot is a managed AABB result pushed
            // through the native cursor channel. Without this refresh the
            // drawn gizmo would stay at the previous selection's center.
            if (PivotMode == SceneViewportPivotMode.Bounds)
                PushGizmoState();
            if (_localView)
            {
                InvalidateVisibility();
                ApplyVisibilityFilter();
            }
            Raise(nameof(SelectedText));
            Raise(nameof(SceneCountsText));
            // v1.59: clip choices belong to the primary selection.
            RefreshAnimationClips();
            if (_meshEditNode is not null &&
                (_workspace.Selection.SelectedId is not { } selected ||
                 !selected.Equals(_meshEditNode.Id)))
                ClearMeshEditSelection();
        };
        _onDocumentChanged = (_, _) =>
        {
            // Tag edits arrive as ordinary property changes. Bump the revision
            // so the next apply rebuilds the visible set; the work stays O(1)
            // until something actually asks for it.
            if (_tagFilter is not null)
            {
                InvalidateVisibility();
                ApplyVisibilityFilter();
            }
            MarkNavMeshStale();
        };
        _onDocumentTopologyChanged = (_, _) =>
        {
            RefreshTagFilterOptions();
            if (_tagFilter is not null)
            {
                InvalidateVisibility();
                ApplyVisibilityFilter();
            }
            // No native frame yet (offline) means the object readout is derived
            // from the document, so structural edits must refresh it.
            Raise(nameof(ObjectsText));
            Raise(nameof(SelectedText));
            Raise(nameof(SceneCountsText));
            MarkNavMeshStale();
        };
        _workspace.SceneProjectionChanged += _onSceneProjectionChanged;
        _workspace.Selection.Changed += _onSelectionChanged;
        _workspace.Document.Changed += _onDocumentChanged;
        _workspace.Document.TopologyChanged += _onDocumentTopologyChanged;
        Layout = SceneViewportOverlayLayout.Compute(0d, Capabilities);
        _runtimePump = new DispatcherTimer(
            TimeSpan.FromMilliseconds(16),
            DispatcherPriority.Background,
            (_, _) => PumpRuntime());
        _runtimePump.Stop();
        SyncSourceState();
        RefreshTagFilterOptions();
        _toolRegistry.Changed += OnToolRegistryChanged;
        ApplyWorkspaceViewportState(_workspace.Layout.Viewport);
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
            Raise(nameof(CanOpenGameDebugMenu));
            if (!enabled)
                CloseGameDebugMenu();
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

    public bool CanResume => IsLive && Capabilities.SupportsTransport && IsPaused;

    public bool CanStop =>
        IsLive && Capabilities.SupportsTransport &&
        TransportState is TransportState.Playing or TransportState.Paused;

    /// <summary>
    /// The game debug menu is a runtime surface: it is available while the
    /// runtime is active or the Game View picture-in-picture is showing.
    /// </summary>
    public bool CanOpenGameDebugMenu =>
        IsLive && (ShowPictureInPicture || IsPlaying || IsPaused);

    /// <summary>Whether the runtime debug flyout is open.</summary>
    public bool GameDebugMenuOpen
    {
        get => _gameDebugMenuOpen;
        set
        {
            var open = value && CanOpenGameDebugMenu;
            Set(ref _gameDebugMenuOpen, open);
        }
    }

    public string TransportLabel => TransportState switch
    {
        TransportState.Playing => NovaStrings.Get("transport.playing"),
        TransportState.Paused => NovaStrings.Get("transport.paused"),
        TransportState.Starting => NovaStrings.Get("transport.starting"),
        TransportState.Pausing => NovaStrings.Get("transport.pausing"),
        TransportState.Stopping => NovaStrings.Get("transport.stopping"),
        _ => NovaStrings.Get("transport.stopped"),
    };

    public void ToggleGameDebugMenu()
        => GameDebugMenuOpen = !GameDebugMenuOpen;

    public void CloseGameDebugMenu()
        => GameDebugMenuOpen = false;

    public string TransportError => _playError ?? _workspace.ViewportFrameSource?.TransportError ?? string.Empty;

    public bool Play()
    {
        if (_workspace.ViewportFrameSource is not { } source)
            return false;
        if (source.TransportState != TransportState.Paused)
        {
            if (_workspace.SceneProjection is not { } projection)
            {
                _playError = NovaStrings.Format("transport.play.projection-failed",
                    NovaStrings.Get("transport.play.projection-unavailable"));
                _workspace.ReportError("transport.play", _playError);
                RaiseTransport();
                return false;
            }

            if (!projection.TrySynchronize(delta => source.TryPump(delta), 120, out var projectionError))
            {
                _playError = NovaStrings.Format("transport.play.projection-failed",
                    projectionError ?? NovaStrings.Get("transport.play.projection-unknown"));
                _workspace.ReportError("transport.play", _playError);
                RaiseTransport();
                return false;
            }
        }

        _playError = null;
        if (!source.Play())
        {
            var diagnostic = source.TransportError
                ?? NovaStrings.Get("transport.play.native-rejected");
            _playError = NovaStrings.Format("transport.play.failed", diagnostic);
            _workspace.ReportError("transport.play", _playError);
            RaiseTransport();
            return false;
        }

        if (_workspace.LastErrorCode is "transport.play" or "scene.projection")
            _workspace.ClearError();
        RaiseTransport();
        return true;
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
        Raise(nameof(CanResume));
        Raise(nameof(CanStop));
        Raise(nameof(CanOpenGameDebugMenu));
        Raise(nameof(TransportLabel));
        Raise(nameof(TransportError));
        if (!CanOpenGameDebugMenu)
            CloseGameDebugMenu();
        TransportChanged?.Invoke(this, EventArgs.Empty);
    }

    /// <summary>
    /// Runtime pumping is owned by the shell, not by Scene-panel visibility.
    /// The panel only presents the frames produced here.
    /// </summary>
    public void Dispose()
    {
        if (_disposed)
            return;
        _disposed = true;
        _runtimePump.Stop();
        _workspace.SceneProjectionChanged -= _onSceneProjectionChanged;
        _workspace.Selection.Changed -= _onSelectionChanged;
        _workspace.Document.Changed -= _onDocumentChanged;
        _workspace.Document.TopologyChanged -= _onDocumentTopologyChanged;
        _toolRegistry.Changed -= OnToolRegistryChanged;
    }

    private void PumpRuntime()
    {
        if (_disposed || !IsPlaying)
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

            _activeExtensionTool = null;
            Raise(nameof(ToolLabel));
            Raise(nameof(IsSelectTool));
            Raise(nameof(IsMoveTool));
            Raise(nameof(IsRotateTool));
            Raise(nameof(IsScaleTool));
            PushGizmoState();
            PushCustomGizmoState();
        }
    }

    public string ToolLabel => NovaStrings.Get(Tool switch
    {
        SceneViewportTool.Move => "viewport.tool.move",
        SceneViewportTool.Rotate => "viewport.tool.rotate",
        SceneViewportTool.Scale => "viewport.tool.scale",
        _ => "viewport.tool.select",
    });

    /// <summary>
    /// Single source of truth for viewport tools. The four transform tools are
    /// registered up front; extensions can add non-transform tools with
    /// <see cref="RegisterTool"/>. The toolbar and shortcuts read this registry
    /// instead of a hard-coded enum switch.
    /// </summary>
    public ViewportToolRegistry ToolRegistry => _toolRegistry;

    public IReadOnlyList<ViewportToolDescriptor> Tools => _toolRegistry.Tools;

    /// <summary>
    /// Registered extension tools, in registration order. Entries may be
    /// callback-only, transform-backed native-gizmo aliases, or both.
    /// </summary>
    public ObservableCollection<ViewportToolDescriptor> ExtensionTools { get; } = [];

    public bool HasExtensionTools => ExtensionTools.Count > 0;

    public bool RegisterTool(ViewportToolDescriptor tool)
        => _toolRegistry.Register(tool);

    public bool UnregisterTool(string id) => _toolRegistry.Unregister(id);

    /// <summary>Activates a registered tool by id; unknown ids are ignored.</summary>
    public bool ActivateTool(string id)
    {
        var tool = _toolRegistry.Find(id);
        if (tool is null)
            return false;
        ActivateTool(tool);
        return true;
    }

    /// <summary>Dispatches a keyboard shortcut to a registered tool.</summary>
    public bool TryActivateToolByShortcut(Key key, KeyModifiers modifiers)
    {
        var tool = _toolRegistry.FindByShortcut(key, modifiers);
        if (tool is null)
            return false;
        ActivateTool(tool);
        return true;
    }

    private void ActivateTool(ViewportToolDescriptor tool)
    {
        if (tool.IsBuiltIn)
            _activeExtensionTool = null;
        if (tool.Transform is { } transform)
            SetTool(transform);
        if (!tool.IsBuiltIn)
            _activeExtensionTool = tool;
        tool.Activate?.Invoke(this);
        PushCustomGizmoState();
    }

    /// <summary>
    /// v1.65: re-evaluates the active extension tool's custom native gizmo
    /// shape (op 128). Extension pointer handlers call this after mutating the
    /// state their Gizmo provider reads so the native visual follows drags.
    /// </summary>
    public void RefreshCustomGizmo() => PushCustomGizmoState();

    /// <summary>
    /// v1.65: routes a pointer event to the active extension tool's optional
    /// Pointer handler for custom drag semantics. Returns false when no
    /// extension pointer handler is active (built-in tools continue through
    /// the built-in gizmo path).
    /// </summary>
    public bool TryHandleCustomToolPointer(
        ViewportToolPointerPhase phase,
        Vector2 position,
        float viewportWidth,
        float viewportHeight,
        float[] viewProjection,
        KeyModifiers modifiers)
    {
        if (_activeExtensionTool?.Pointer is not { } handler)
            return false;
        handler(this, new ViewportToolPointerEvent(
            phase, position, viewportWidth, viewportHeight,
            viewProjection, modifiers));
        return true;
    }

    private void PushCustomGizmoState()
    {
        if (_workspace.ViewportFrameSource is not { } source ||
            !source.Capabilities.SupportsCustomGizmo)
        {
            return;
        }
        string? payload = null;
        if (_activeExtensionTool?.Gizmo is { } provider)
        {
            try
            {
                payload = ViewportToolGizmoSerializer.Serialize(provider(this));
            }
            catch
            {
                payload = null;
            }
        }
        source.SetCustomGizmo(payload);
    }

    private void OnToolRegistryChanged(object? sender, EventArgs e)
    {
        ExtensionTools.Clear();
        foreach (var tool in _toolRegistry.Tools)
        {
            if (!tool.IsBuiltIn)
                ExtensionTools.Add(tool);
        }
        if (_activeExtensionTool is not null &&
            _toolRegistry.Find(_activeExtensionTool.Id) is null)
        {
            _activeExtensionTool = null;
            PushCustomGizmoState();
        }
        Raise(nameof(HasExtensionTools));
    }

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
            Raise(nameof(IsViewSpace));
            Raise(nameof(IsGimbalSpace));
            Raise(nameof(IsNormalSpace));
            Raise(nameof(IsNonWorldSpace));
            PushGizmoState();
        }
    }

    public string SpaceLabel => Space switch
    {
        SceneViewportSpace.Local => NovaStrings.Get("viewport.space.local"),
        SceneViewportSpace.View => NovaStrings.Get("viewport.space.view"),
        SceneViewportSpace.Gimbal => NovaStrings.Get("viewport.space.gimbal"),
        SceneViewportSpace.Normal => NovaStrings.Get("viewport.space.normal"),
        _ => NovaStrings.Get("viewport.space.world"),
    };

    public NovaIconKind SpaceIcon => Space switch
    {
        SceneViewportSpace.Local => NovaIconKind.Local,
        SceneViewportSpace.View => NovaIconKind.Eye,
        SceneViewportSpace.Gimbal => NovaIconKind.Gizmo,
        SceneViewportSpace.Normal => NovaIconKind.Layers,
        _ => NovaIconKind.World,
    };

    public bool IsWorldSpace => Space == SceneViewportSpace.World;

    public bool IsLocalSpace => Space == SceneViewportSpace.Local;

    public bool IsViewSpace => Space == SceneViewportSpace.View;

    public bool IsGimbalSpace => Space == SceneViewportSpace.Gimbal;

    public bool IsNormalSpace => Space == SceneViewportSpace.Normal;

    public bool IsNonWorldSpace => Space != SceneViewportSpace.World;

    /// <summary>Latest CPU pick surface normal; null when no mesh was hit.</summary>
    public Vector3? SurfaceNormal => _surfaceNormal;

    /// <summary>Latest CPU pick hit point, used by Surface snapping.</summary>
    public Vector3? SurfacePoint => _surfacePoint;

    /// <summary>Nearest vertex normal from the v1.32 snap detail.</summary>
    public Vector3? VertexNormal => _vertexNormal;

    /// <summary>Face (triangle) or Vertex normal source for Normal orientation.</summary>
    public SceneViewportNormalSource NormalSource
    {
        get => _normalSource;
        set
        {
            if (!Set(ref _normalSource, value))
                return;
            Raise(nameof(NormalSource));
            if (Space == SceneViewportSpace.Normal)
                PushGizmoState();
        }
    }

    public IReadOnlyList<SceneViewportNormalSource> NormalSources { get; } =
    [
        SceneViewportNormalSource.Face,
        SceneViewportNormalSource.Vertex,
    ];

    /// <summary>Marquee shape: Box (native region pick), Lasso or Circle.</summary>
    public SceneViewportSelectionShape SelectionShape
    {
        get => _selectionShape;
        set => Set(ref _selectionShape, value);
    }

    public IReadOnlyList<SceneViewportSelectionShape> SelectionShapes { get; } =
    [
        SceneViewportSelectionShape.Box,
        SceneViewportSelectionShape.Lasso,
        SceneViewportSelectionShape.Circle,
    ];

    /// <summary>
    /// When true, marquee selection uses projected scene positions and ignores
    /// depth occlusion (Blender-style through selection).
    /// </summary>
    public bool SelectThrough
    {
        get => _selectThrough;
        set => Set(ref _selectThrough, value);
    }

    /// <summary>
    /// Marquee membership rule. Contact keeps the native depth-tested "any
    /// pixel inside the region" behavior; Enclose additionally requires the
    /// projected selection AABB to sit fully inside the region (Blender
    /// enclose-style box select).
    /// </summary>
    public bool EncloseSelection
    {
        get => _encloseSelection;
        set => Set(ref _encloseSelection, value);
    }

    /// <summary>The normal used by Normal orientation for the current source.</summary>
    public Vector3? NormalOrientationNormal =>
        _normalSource == SceneViewportNormalSource.Vertex
            ? _vertexNormal ?? _surfaceNormal
            : _surfaceNormal;

    public void SetSurfaceNormal(Vector3? normal)
        => SetSurfaceHit(_surfacePoint, normal);

    public void SetVertexNormal(Vector3? normal)
    {
        Vector3? sanitized = normal is { } value &&
                        float.IsFinite(value.X) && float.IsFinite(value.Y) &&
                        float.IsFinite(value.Z) && value.LengthSquared() > 1e-8f
            ? Vector3.Normalize(value)
            : null;
        if (sanitized == _vertexNormal)
            return;
        _vertexNormal = sanitized;
        Raise(nameof(VertexNormal));
        Raise(nameof(NormalOrientationNormal));
        if (Space == SceneViewportSpace.Normal)
            PushGizmoState();
    }

    public void SetSurfaceHit(Vector3? point, Vector3? normal)
    {
        _surfaceNormal = normal is { } value &&
                         float.IsFinite(value.X) && float.IsFinite(value.Y) &&
                         float.IsFinite(value.Z) && value.LengthSquared() > 1e-8f
            ? Vector3.Normalize(value)
            : null;
        _surfacePoint = point is { } hit &&
                        float.IsFinite(hit.X) && float.IsFinite(hit.Y) &&
                        float.IsFinite(hit.Z)
            ? hit
            : null;
        Raise(nameof(SurfaceNormal));
        Raise(nameof(SurfacePoint));
        Raise(nameof(NormalOrientationNormal));
        if (Space == SceneViewportSpace.Normal)
            PushGizmoState();
    }

    public SceneViewportPivotMode PivotMode
    {
        get => _pivotMode;
        set
        {
            if (!Set(ref _pivotMode, value))
                return;
            Raise(nameof(PivotLabel));
            PushGizmoState();
        }
    }

    public IReadOnlyList<SceneViewportPivotMode> PivotModes { get; } =
    [
        SceneViewportPivotMode.Median,
        SceneViewportPivotMode.Active,
        SceneViewportPivotMode.Individual,
        SceneViewportPivotMode.Bounds,
        SceneViewportPivotMode.Cursor,
    ];

    public string PivotLabel => PivotModeDisplayName(PivotMode);

    /// <summary>
    /// Localized display name for a pivot mode. Shared by the toolbar label and
    /// the pivot dropdown so "Bounds"/"Cursor" do not leak raw enum names.
    /// </summary>
    public static string PivotModeDisplayName(SceneViewportPivotMode mode)
        => mode switch
        {
            SceneViewportPivotMode.Active =>
                NovaStrings.Get("viewport.pivot.active"),
            SceneViewportPivotMode.Individual =>
                NovaStrings.Get("viewport.pivot.individual"),
            SceneViewportPivotMode.Bounds =>
                NovaStrings.Get("viewport.pivot.bounds"),
            SceneViewportPivotMode.Cursor =>
                NovaStrings.Get("viewport.pivot.cursor"),
            _ => NovaStrings.Get("viewport.pivot.median"),
        };

    public double CursorX
    {
        get => _cursorX;
        set => SetCursorCoordinate(ref _cursorX, value, nameof(CursorX));
    }

    public double CursorY
    {
        get => _cursorY;
        set => SetCursorCoordinate(ref _cursorY, value, nameof(CursorY));
    }

    public double CursorZ
    {
        get => _cursorZ;
        set => SetCursorCoordinate(ref _cursorZ, value, nameof(CursorZ));
    }

    public Vector3 CursorPosition =>
        new((float)_cursorX, (float)_cursorY, (float)_cursorZ);

    public void ResetCursor()
    {
        _cursorX = 0d;
        _cursorY = 0d;
        _cursorZ = 0d;
        Raise(nameof(CursorX));
        Raise(nameof(CursorY));
        Raise(nameof(CursorZ));
        Raise(nameof(CursorPosition));
        PushGizmoState();
        PersistWorkspaceViewportState();
    }

    /// <summary>
    /// Moves the authored 3D cursor to the selection's world AABB center. This
    /// is the inverse of "Selection to 3D Cursor": authoring state, not a scene
    /// edit, so it never enters the undo stack. Without a selection the cursor
    /// stays put and the status bar reports why.
    /// </summary>
    public bool SnapCursorToSelection()
    {
        var nodes = SelectedSceneNodes();
        if (nodes.Length == 0)
        {
            SetDelta(NovaStrings.Get(
                "viewport.cursor.to-selected.requires-selection"));
            return false;
        }

        var center = TryComputeSelectionBounds(nodes, out var min, out var max)
            ? SelectionBounds.Center(min, max)
            : TransformGizmoMath.Pivot(nodes);
        SetCursorPosition(center);
        SetDelta(NovaStrings.Get("viewport.cursor.to-selected.done"));
        return true;
    }

    /// <summary>
    /// Moves the cursor to the active (primary) selection's world origin, the
    /// Blender "Cursor to Active" pairing. Unlike <see cref="SnapCursorToSelection"/>
    /// it uses the object pivot rather than the bounds center, so offset-pivot
    /// meshes land their pivot on the cursor. Authoring state, no undo entry.
    /// </summary>
    public bool SnapCursorToActive()
    {
        var active = ResolveActiveSceneNode();
        if (active is null)
        {
            SetDelta(NovaStrings.Get(
                "viewport.cursor.to-active.requires-selection"));
            return false;
        }

        SetCursorPosition(TransformGizmoMath.WorldTransform(active).Position);
        SetDelta(NovaStrings.Get("viewport.cursor.to-active.done"));
        return true;
    }

    /// <summary>
    /// Moves the cursor to the median of the selected world origins — the
    /// mean of <see cref="TransformGizmoMath.WorldTransform"/> positions,
    /// Blender's "median point" of the selection. Unlike
    /// <see cref="SnapCursorToSelection"/> this never consults bounds, so the
    /// result is identical whether or not mesh bounds are available, and it
    /// differs from the AABB center whenever geometry is offset from the
    /// object pivots. Authoring state, no undo entry.
    /// </summary>
    public bool SnapCursorToMedianOrigins()
    {
        var nodes = SelectedSceneNodes();
        if (nodes.Length == 0)
        {
            SetDelta(NovaStrings.Get(
                "viewport.cursor.to-median.requires-selection"));
            return false;
        }

        SetCursorPosition(TransformGizmoMath.Pivot(nodes));
        SetDelta(NovaStrings.Get("viewport.cursor.to-median.done"));
        return true;
    }

    /// <summary>
    /// Snaps the authored cursor to the viewport grid's base cell, the Blender
    /// "Cursor to Grid" pairing. Uses the visible grid size rather than the
    /// transform snap step so the result matches the lines on screen. Authoring
    /// state, no undo entry.
    /// </summary>
    public bool SnapCursorToGrid()
    {
        var step = GridCellSize;
        SetCursorPosition(new Vector3(
            MathF.Round((float)_cursorX / (float)step) * (float)step,
            MathF.Round((float)_cursorY / (float)step) * (float)step,
            MathF.Round((float)_cursorZ / (float)step) * (float)step));
        SetDelta(NovaStrings.Get("viewport.cursor.to-grid.done"));
        return true;
    }

    private SceneNode[] SelectedSceneNodes() => _workspace.Selection.SelectedIds
        .Select(_workspace.Document.Find)
        .Where(node => node is not null &&
            !ReferenceEquals(node, _workspace.Document.Root))
        .Select(node => node!)
        .ToArray();

    /// <summary>
    /// The primary selection, or the first selected node when the primary id
    /// points at the scene root (e.g. after a group select).
    /// </summary>
    private SceneNode? ResolveActiveSceneNode()
    {
        var root = _workspace.Document.Root;
        if (_workspace.Selection.SelectedId is { } primary
            && _workspace.Document.Find(primary) is { } active
            && !ReferenceEquals(active, root))
        {
            return active;
        }
        return SelectedSceneNodes().FirstOrDefault();
    }

    private void SetCursorPosition(Vector3 position)
    {
        _cursorX = position.X;
        _cursorY = position.Y;
        _cursorZ = position.Z;
        Raise(nameof(CursorX));
        Raise(nameof(CursorY));
        Raise(nameof(CursorZ));
        Raise(nameof(CursorPosition));
        PushGizmoState();
        PersistWorkspaceViewportState();
    }

    /// <summary>
    /// Transient Local View: only the selected subtrees render. Implemented as
    /// a projection-only visibility override, so the document, undo history and
    /// saved scene are untouched. Exiting restores every entity.
    /// </summary>
    public bool LocalView
    {
        get => _localView;
        set
        {
            if (value == _localView)
                return;
            if (value)
                EnterLocalView();
            else
                ExitLocalView();
        }
    }

    public string LocalViewLabel => NovaStrings.Get("viewport.local-view.toggle");

    public void ToggleLocalView() => LocalView = !LocalView;

    /// <summary>
    /// Managed-only view filter: keep only entities whose <c>entity.tag</c>
    /// matches. The projection already owns per-entity renderer visibility, so
    /// this reuses the Local View isolation channel instead of pretending to be
    /// a native layer system. Tags are flat, so every node whose own tag
    /// matches stays visible and the rest are hidden.
    /// </summary>
    public string? TagFilter
    {
        get => _tagFilter;
        set
        {
            var tag = string.IsNullOrWhiteSpace(value) ? null : value;
            if (string.Equals(_tagFilter, tag, StringComparison.Ordinal))
                return;
            _tagFilter = tag;
            InvalidateVisibility();
            ApplyVisibilityFilter();
            Raise(nameof(TagFilter));
            Raise(nameof(SelectedTagFilterOption));
            SetDelta(tag is null
                ? NovaStrings.Get("viewport.tag-filter.clear")
                : NovaStrings.Format("viewport.tag-filter.active", tag));
        }
    }

    public IReadOnlyList<ViewportTagFilterOption> TagFilterOptions =>
        _tagFilterOptions;

    private readonly ObservableCollection<ViewportTagFilterOption>
        _tagFilterOptions = [];

    public ViewportTagFilterOption? SelectedTagFilterOption
    {
        get => _tagFilterOptions.FirstOrDefault(
            option => string.Equals(option.Tag, _tagFilter,
                StringComparison.Ordinal));
        set => TagFilter = value?.Tag;
    }

    /// <summary>
    /// Rebuilds the dropdown from the tags actually present in the document.
    /// Called on topology changes and whenever View Options opens, so the list
    /// never advertises a tag that no entity uses.
    /// </summary>
    public void RefreshTagFilterOptions()
    {
        var tags = new SortedSet<string>(StringComparer.Ordinal);
        foreach (var node in _workspace.Document.AllNodes())
        {
            if (ReferenceEquals(node, _workspace.Document.Root))
                continue;
            tags.Add(TagOf(node));
        }

        if (_tagFilter is not null && !tags.Contains(_tagFilter))
        {
            // The last entity carrying this tag disappeared; showing an empty
            // viewport would be a confusing surprise, so fall back to all tags.
            TagFilter = null;
        }

        var desired = new List<ViewportTagFilterOption>
        {
            new(NovaStrings.Get("viewport.tag-filter.all"), null),
        };
        desired.AddRange(tags.Select(tag =>
            new ViewportTagFilterOption(tag, tag)));

        var unchanged = desired.Count == _tagFilterOptions.Count;
        if (unchanged)
        {
            for (var i = 0; i < desired.Count; i++)
            {
                if (!string.Equals(
                        _tagFilterOptions[i].Tag, desired[i].Tag,
                        StringComparison.Ordinal))
                {
                    unchanged = false;
                    break;
                }
            }
        }
        if (!unchanged)
        {
            _tagFilterOptions.Clear();
            foreach (var option in desired)
                _tagFilterOptions.Add(option);
        }
        Raise(nameof(SelectedTagFilterOption));
    }

    private void EnterLocalView()
    {
        if (_workspace.SceneProjection is null)
        {
            SetDelta(NovaStrings.Get("viewport.local-view.unavailable"));
            Raise(nameof(LocalView));
            return;
        }

        var selected = _workspace.Selection.SelectedIds
            .Select(_workspace.Document.Find)
            .Where(node => node is not null)
            .Select(node => node!)
            .ToArray();
        if (selected.Length == 0)
        {
            SetDelta(NovaStrings.Get("viewport.local-view.requires-selection"));
            Raise(nameof(LocalView));
            return;
        }

        _localView = true;
        InvalidateVisibility();
        Raise(nameof(LocalView));
        var visible = ApplyVisibilityFilter();
        SetDelta(NovaStrings.Format(
            "viewport.local-view.active", visible?.Count ?? 0));
    }

    private void ExitLocalView()
    {
        _localView = false;
        InvalidateVisibility();
        Raise(nameof(LocalView));
        ApplyVisibilityFilter();
        SetDelta(_tagFilter is null
            ? NovaStrings.Get("viewport.local-view.exit")
            : NovaStrings.Format(
                "viewport.tag-filter.active", _tagFilter));
    }

    /// <summary>
    /// Pushes the effective visible set (tag filter, local view, or their
    /// intersection) through the bridge's isolation channel. Re-applied every
    /// time the bridge instance or the set revision changes, which also covers
    /// a source swap that resets the native projection.
    /// </summary>
    private HashSet<UiId>? ApplyVisibilityFilter()
    {
        var projection = _workspace.SceneProjection;
        if (projection is null)
            return CurrentVisibilitySet();
        if (_appliedProjection == projection &&
            _appliedVisibilityVersion == _visibilityVersion)
            return CurrentVisibilitySet();

        var set = CurrentVisibilitySet();
        if (set is null)
        {
            if (_appliedProjection is not null)
                projection.SetIsolation(null);
            _appliedProjection = null;
        }
        else
        {
            projection.SetIsolation(set);
            _appliedProjection = projection;
        }
        _appliedVisibilityVersion = _visibilityVersion;
        return set;
    }

    private HashSet<UiId>? CurrentVisibilitySet()
    {
        if (_visibilitySetVersion == _visibilityVersion)
            return _visibilitySet;

        var local = _localView ? LocalViewSet() : null;
        var tag = _tagFilter is null ? null : TagSet(_tagFilter);
        HashSet<UiId>? result;
        if (local is not null && tag is not null)
        {
            local.IntersectWith(tag);
            result = local;
        }
        else
        {
            result = tag ?? local;
        }
        _visibilitySet = result;
        _visibilitySetVersion = _visibilityVersion;
        return result;
    }

    private HashSet<UiId>? LocalViewSet()
    {
        var selected = _workspace.Selection.SelectedIds
            .Select(_workspace.Document.Find)
            .Where(node => node is not null)
            .Select(node => node!)
            .ToArray();
        return selected.Length == 0
            ? null
            : SceneViewportGizmoPolicy.LocalViewVisibleSet(selected);
    }

    private HashSet<UiId> TagSet(string tag)
    {
        var set = new HashSet<UiId>();
        foreach (var node in _workspace.Document.AllNodes())
        {
            if (ReferenceEquals(node, _workspace.Document.Root))
                continue;
            if (!string.Equals(TagOf(node), tag, StringComparison.Ordinal))
                continue;
            // Tagging a collection root keeps its whole subtree visible. The
            // flat filter used to drop children that carried a different tag,
            // which made a tagged hierarchy look empty in the viewport.
            set.Add(node.Id);
            foreach (var descendant in node.Descendants())
                set.Add(descendant.Id);
        }
        return set;
    }

    private static string TagOf(SceneNode node)
    {
        var tag = node.GetProperty("entity.tag") as string;
        return string.IsNullOrWhiteSpace(tag) ? "Untagged" : tag;
    }

    private void InvalidateVisibility()
    {
        _visibilityVersion++;
        _visibilitySet = null;
    }

    private void SetCursorCoordinate(
        ref double field, double value, string propertyName)
    {
        if (!double.IsFinite(value))
            return;
        var clamped = Math.Clamp(value, -100000d, 100000d);
        if (Math.Abs(field - clamped) < 1e-9)
            return;
        field = clamped;
        Raise(propertyName);
        Raise(nameof(CursorPosition));
        if (PivotMode == SceneViewportPivotMode.Cursor)
            PushGizmoState();
        PersistWorkspaceViewportState();
    }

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
            PersistWorkspaceViewportState();
        }
    }

    public float SnapStep
    {
        get => _snapStep;
        set
        {
            if (!float.IsFinite(value))
                return;
            var clamped = Math.Clamp(value, 0.01f, 10f);
            if (!Set(ref _snapStep, clamped))
                return;
            Raise(nameof(SnapLabel));
            PersistWorkspaceViewportState();
        }
    }

    public SceneViewportSnapMode SnapMode
    {
        get => _snapMode;
        set
        {
            if (!Set(ref _snapMode, value))
                return;
            Raise(nameof(SnapModeLabel));
            PersistWorkspaceViewportState();
        }
    }

    public IReadOnlyList<SceneViewportSnapMode> SnapModes { get; } =
    [
        SceneViewportSnapMode.Absolute,
        SceneViewportSnapMode.Incremental,
        SceneViewportSnapMode.Surface,
        SceneViewportSnapMode.Vertex,
        SceneViewportSnapMode.Edge,
        SceneViewportSnapMode.Face,
    ];

    public string SnapModeLabel => SnapModeDisplayName(SnapMode);

    /// <summary>
    /// Localized display name for a snap mode. Shared by the toolbar label and
    /// the snap-mode dropdown so the list does not fall back to raw enum names.
    /// </summary>
    public static string SnapModeDisplayName(SceneViewportSnapMode mode)
        => mode switch
        {
            SceneViewportSnapMode.Incremental =>
                NovaStrings.Get("viewport.snap.mode.incremental"),
            SceneViewportSnapMode.Surface =>
                NovaStrings.Get("viewport.snap.mode.surface"),
            SceneViewportSnapMode.Vertex =>
                NovaStrings.Get("viewport.snap.mode.vertex"),
            SceneViewportSnapMode.Edge =>
                NovaStrings.Get("viewport.snap.mode.edge"),
            SceneViewportSnapMode.Face =>
                NovaStrings.Get("viewport.snap.mode.face"),
            _ => NovaStrings.Get("viewport.snap.mode.absolute"),
        };

    public float RotationSnapDegrees
    {
        get => _rotationSnapDegrees;
        set
        {
            if (!float.IsFinite(value))
                return;
            if (!Set(ref _rotationSnapDegrees, Math.Clamp(value, 1f, 90f)))
                return;
            PersistWorkspaceViewportState();
        }
    }

    public float ScaleSnapStep
    {
        get => _scaleSnapStep;
        set
        {
            if (!float.IsFinite(value))
                return;
            if (!Set(ref _scaleSnapStep, Math.Clamp(value, 0.01f, 2f)))
                return;
            PersistWorkspaceViewportState();
        }
    }

    public string SnapLabel => NovaStrings.Format("viewport.snap.step", SnapStep);

    /// <summary>
    /// Object-mode proportional editing. Session state, like the hierarchy tag
    /// filter: the toggle is not part of the saved layout, but the radius and
    /// curve apply to the next Move drag immediately.
    /// </summary>
    public bool ProportionalEditing
    {
        get => _proportionalEditing;
        set
        {
            if (!Set(ref _proportionalEditing, value))
                return;
            Raise(nameof(ProportionalLabel));
        }
    }

    public float ProportionalRadius
    {
        get => _proportionalRadius;
        set
        {
            if (!float.IsFinite(value))
                return;
            var clamped = Math.Clamp(value,
                ProportionalEditingPolicy.MinimumRadius,
                ProportionalEditingPolicy.MaximumRadius);
            if (!Set(ref _proportionalRadius, clamped))
                return;
            Raise(nameof(ProportionalLabel));
        }
    }

    public SceneViewportFalloff ProportionalFalloff
    {
        get => _proportionalFalloff;
        set
        {
            if (!Set(ref _proportionalFalloff, value))
                return;
            Raise(nameof(ProportionalFalloffLabel));
        }
    }

    public IReadOnlyList<SceneViewportFalloff> ProportionalFalloffs { get; } =
    [
        SceneViewportFalloff.Constant,
        SceneViewportFalloff.Linear,
        SceneViewportFalloff.Smooth,
        SceneViewportFalloff.Sharp,
        SceneViewportFalloff.Sphere,
        SceneViewportFalloff.Root,
    ];

    public string ProportionalLabel =>
        NovaStrings.Format("viewport.proportional.label", ProportionalRadius);

    public string ProportionalFalloffLabel =>
        ProportionalFalloffDisplayName(ProportionalFalloff);

    /// <summary>
    /// Localized display name for a falloff curve. Shared by the curve dropdown
    /// and the tool option label so neither exposes raw enum identifiers.
    /// </summary>
    public static string ProportionalFalloffDisplayName(
        SceneViewportFalloff falloff)
        => falloff switch
        {
            SceneViewportFalloff.Constant =>
                NovaStrings.Get("viewport.falloff.constant"),
            SceneViewportFalloff.Linear =>
                NovaStrings.Get("viewport.falloff.linear"),
            SceneViewportFalloff.Sharp =>
                NovaStrings.Get("viewport.falloff.sharp"),
            SceneViewportFalloff.Sphere =>
                NovaStrings.Get("viewport.falloff.sphere"),
            SceneViewportFalloff.Root =>
                NovaStrings.Get("viewport.falloff.root"),
            _ => NovaStrings.Get("viewport.falloff.smooth"),
        };

    public void ToggleProportionalEditing()
        => ProportionalEditing = !ProportionalEditing;

    /// <summary>
    /// Wheel adjustment of the falloff radius during a transform drag. The
    /// policy owns the curve and the clamps; the setter owns the notification,
    /// so the slider and label follow a mid-drag wheel exactly like an
    /// authored radius change.
    /// </summary>
    public void AdjustProportionalRadius(float wheelDelta)
        => ProportionalRadius =
            ProportionalEditingPolicy.AdjustRadius(ProportionalRadius, wheelDelta);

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
            PushGrid();
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>
    /// Base world-space grid cell size. The native renderer doubles this as the
    /// camera pulls back, so the value is a floor rather than the visible
    /// spacing at every distance. Clamped to the same 0.01..1000 range the
    /// bridge enforces instead of sending values it will silently reject.
    /// </summary>
    public double GridCellSize
    {
        get => _gridCellSize;
        set
        {
            var cell = float.IsFinite((float)value) ? (float)value : 1f;
            cell = Math.Clamp(cell, 0.01f, 1000f);
            if (!Set(ref _gridCellSize, cell))
                return;
            PushGrid();
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>Grid line opacity in 0..1; the bridge clamps the same way.</summary>
    public double GridOpacity
    {
        get => _gridOpacity;
        set
        {
            var opacity = float.IsFinite((float)value) ? (float)value : 0.5f;
            opacity = Math.Clamp(opacity, 0f, 1f);
            if (!Set(ref _gridOpacity, opacity))
                return;
            PushGrid();
            PersistWorkspaceViewportState();
        }
    }

    public SceneViewportGridPlane GridPlane
    {
        get => _gridPlane;
        set
        {
            if (!Set(ref _gridPlane, value))
                return;
            if (_gridVisible)
                PushGrid();
            PersistWorkspaceViewportState();
        }
    }

    private void PushGrid()
        => _workspace.ViewportFrameSource?.SetGrid(
            _gridVisible, _gridCellSize, _gridOpacity, (int)_gridPlane);

    public IReadOnlyList<SceneViewportGridPlane> GridPlanes { get; } =
    [
        SceneViewportGridPlane.XZ,
        SceneViewportGridPlane.XY,
        SceneViewportGridPlane.YZ,
    ];

    public int OverlayMask
    {
        get => _overlayMask;
        set
        {
            if (!Set(ref _overlayMask, value))
                return;
            ApplyOverlayStyle();
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>
    /// v1.37 overlay opacity multiplier. 0 hides the debug overlays without
    /// clearing their mask; the native style is presentation-only.
    /// </summary>
    public float OverlayOpacity
    {
        get => _overlayOpacity;
        set
        {
            var clamped = Math.Clamp(
                value,
                ViewportOverlayStyle.MinOpacity,
                ViewportOverlayStyle.MaxOpacity);
            if (!Set(ref _overlayOpacity, clamped))
                return;
            ApplyOverlayStyle();
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>
    /// v1.37 named tint preset. Tints multiply the per-overlay author colors,
    /// so the origin/light/camera semantics remain distinguishable.
    /// </summary>
    public string OverlayTint
    {
        get => _overlayTint;
        set
        {
            var normalized = ViewportOverlayStyle.IsKnownTint(value)
                ? value
                : ViewportOverlayStyle.DefaultTintName;
            if (!Set(ref _overlayTint, normalized))
                return;
            Raise(nameof(SelectedOverlayTint));
            ApplyOverlayStyle();
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>
    /// v1.37 scale for screen-constant marker crosses. Bounds/frusta keep their
    /// authored sizes; only icon markers grow or shrink.
    /// </summary>
    public float OverlayMarkerScale
    {
        get => _overlayMarkerScale;
        set
        {
            var clamped = Math.Clamp(
                value,
                ViewportOverlayStyle.MinMarkerScale,
                ViewportOverlayStyle.MaxMarkerScale);
            if (!Set(ref _overlayMarkerScale, clamped))
                return;
            ApplyOverlayStyle();
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>
    /// v1.39 overlay line width in physical pixels. Native clamps it to the
    /// driver's aliased line-width range, so asking for a width the hardware
    /// cannot draw never produces invalid GL state.
    /// </summary>
    public float OverlayLineWidth
    {
        get => _overlayLineWidth;
        set
        {
            var clamped = Math.Clamp(
                value,
                ViewportOverlayStyle.MinLineWidth,
                ViewportOverlayStyle.MaxLineWidth);
            if (!Set(ref _overlayLineWidth, clamped))
                return;
            ApplyOverlayStyle();
            PersistWorkspaceViewportState();
        }
    }

    public IReadOnlyList<OverlayTintOption> OverlayTints { get; } =
        ViewportOverlayStyle.Tints
            .Select(tint => new OverlayTintOption(
                tint.Name, OverlayTintLabel(tint.Name)))
            .ToArray();

    /// <summary>
    /// Literal per-tint lookups so the catalog coverage test can see every key;
    /// a composed key string would look dead and drift out of the catalog.
    /// </summary>
    private static string OverlayTintLabel(string name) => name switch
    {
        "Warm" => NovaStrings.Get("viewport.overlay.tint.warm"),
        "Cool" => NovaStrings.Get("viewport.overlay.tint.cool"),
        "Green" => NovaStrings.Get("viewport.overlay.tint.green"),
        _ => NovaStrings.Get("viewport.overlay.tint.neutral"),
    };

    public OverlayTintOption SelectedOverlayTint
    {
        get
        {
            foreach (var option in OverlayTints)
            {
                if (string.Equals(option.Name, _overlayTint,
                        StringComparison.Ordinal))
                {
                    return option;
                }
            }

            return OverlayTints[0];
        }
        set
        {
            if (!string.IsNullOrWhiteSpace(value.Name))
                OverlayTint = value.Name;
        }
    }

    public bool SupportsOverlayStyle => Capabilities.SupportsOverlayStyle;

    /// <summary>v1.38 tangent and UV-seam mask bits.</summary>
    public bool SupportsMeshAttributeOverlays =>
        Capabilities.SupportsMeshAttributeOverlays;

    /// <summary>v1.39 extended op-77 payload with an overlay line width.</summary>
    public bool SupportsOverlayLineWidth =>
        Capabilities.SupportsOverlayLineWidth;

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

    public bool ShowCameraFrustumOverlay
    {
        get => (_overlayMask & 8) != 0;
        set => OverlayMask = value ? _overlayMask | 8 : _overlayMask & ~8;
    }

    public bool ShowLightOverlay
    {
        get => (_overlayMask & 16) != 0;
        set => OverlayMask = value ? _overlayMask | 16 : _overlayMask & ~16;
    }

    /// <summary>Selection outline is a default-on overlay; bit 5 hides it.</summary>
    public bool ShowSelectionOverlay
    {
        get => (_overlayMask & 32) == 0;
        set => OverlayMask = value ? _overlayMask & ~32 : _overlayMask | 32;
    }

    /// <summary>Mesh vertex normals (bit 6), independent of the selection bit.</summary>
    public bool ShowNormalOverlay
    {
        get => (_overlayMask & 64) != 0;
        set => OverlayMask = value ? _overlayMask | 64 : _overlayMask & ~64;
    }

    /// <summary>
    /// Parent/child relationship lines (bit 7). Drawn by the native overlay
    /// pass from each entity's world origin to its parent's world origin.
    /// </summary>
    public bool ShowRelationshipOverlay
    {
        get => (_overlayMask & 128) != 0;
        set => OverlayMask = value ? _overlayMask | 128 : _overlayMask & ~128;
    }

    /// <summary>
    /// Empty-object axis crosses (bit 8). Native side draws a small
    /// screen-constant cross at every active entity without a renderable,
    /// collider, light or camera component.
    /// </summary>
    public bool ShowEmptyOverlay
    {
        get => (_overlayMask & 256) != 0;
        set => OverlayMask = value ? _overlayMask | 256 : _overlayMask & ~256;
    }

    /// <summary>
    /// Per-vertex tangent and bitangent lines (bit 9). Native side skips
    /// vertices whose mesh has no authored tangent, so the overlay never invents
    /// a direction for OBJ or tangent-less glTF assets.
    /// </summary>
    public bool ShowTangentOverlay
    {
        get => (_overlayMask & 512) != 0;
        set => OverlayMask = value ? _overlayMask | 512 : _overlayMask & ~512;
    }

    /// <summary>
    /// UV seam edges (bit 10). Native side compares the UVs of 3D edges shared
    /// by multiple triangles; boundary edges and single triangles are not seams.
    /// </summary>
    public bool ShowUvSeamOverlay
    {
        get => (_overlayMask & 1024) != 0;
        set => OverlayMask = value ? _overlayMask | 1024 : _overlayMask & ~1024;
    }

    /// <summary>
    /// v1.45: real skeleton pose (bit 11). Native draws each visible
    /// SkinningComponent's bones from the current pose; hosts older than v1.45
    /// ignore the bit, so the option is gated by the capability.
    /// </summary>
    public bool SupportsSkeletonOverlays => Capabilities.SupportsSkeletonOverlays;

    public bool ShowSkeletonOverlay
    {
        get => (_overlayMask & 2048) != 0;
        set => OverlayMask = value ? _overlayMask | 2048 : _overlayMask & ~2048;
    }

    /// <summary>
    /// v1.46: real per-vertex bone weights (bit 12). Native samples each
    /// visible SkinnedMesh and colours the maximum influence blue (0) to red
    /// (1); hosts older than v1.46 ignore the bit, so it is capability-gated.
    /// </summary>
    public bool SupportsWeightOverlays => Capabilities.SupportsWeightOverlays;

    public bool ShowWeightOverlay
    {
        get => (_overlayMask & 4096) != 0;
        set
        {
            if (value && SupportsWeightBoneFilter)
                RefreshWeightBoneChoices();
            OverlayMask = value ? _overlayMask | 4096 : _overlayMask & ~4096;
        }
    }

    /// <summary>
    /// v1.50: light probe influence spheres (bit 13). Baked probes draw in
    /// the accent color and unbaked ones muted; hosts older than v1.50
    /// ignore the bit, so the option is capability-gated.
    /// </summary>
    public bool SupportsLightProbes => Capabilities.SupportsLightProbes;

    public bool ShowLightProbeOverlay
    {
        get => (_overlayMask & 8192) != 0;
        set => OverlayMask = value ? _overlayMask | 8192 : _overlayMask & ~8192;
    }

    /// <summary>
    /// v1.51: flat navmesh (bit 14). The native host bakes the grid from
    /// mesh bounds and draws its walkable boundary plus the last found path;
    /// older hosts ignore the bit, so the option is capability-gated.
    /// </summary>
    public bool SupportsNavMesh => Capabilities.SupportsNavMesh;

    public bool ShowNavMeshOverlay
    {
        get => (_overlayMask & 16384) != 0;
        set => OverlayMask = value ? _overlayMask | 16384 : _overlayMask & ~16384;
    }

    /// <summary>
    /// v1.47: op 97 lists the visible skeletons' bone names. The picker only
    /// appears when the host exposes the filter, so a v1.46 host keeps the
    /// v1.46 max-influence overlay without a dead dropdown.
    /// </summary>
    public bool SupportsWeightBoneFilter => Capabilities.SupportsWeightBoneFilter;

    public IReadOnlyList<string> WeightBoneChoices => _weightBoneChoices;

    /// <summary>
    /// The bone the weight overlay is filtered to. The first entry is the
    /// localized "All bones (max influence)" label, which maps to the native
    /// empty name; every other entry is a real bone from op 97.
    /// </summary>
    public string SelectedWeightBone
    {
        get => _selectedWeightBone ?? WeightBoneAllLabel;
        set
        {
            var name = string.Equals(value, WeightBoneAllLabel,
                StringComparison.Ordinal)
                ? null
                : value;
            if (string.Equals(_selectedWeightBone, name, StringComparison.Ordinal))
                return;
            _selectedWeightBone = name;
            PushWeightBone();
            Raise(nameof(SelectedWeightBone));
            SetDelta(name is null
                ? NovaStrings.Get("viewport.weights.all-bones")
                : NovaStrings.Format("viewport.weights.selected", name));
        }
    }

    private static string WeightBoneAllLabel =>
        NovaStrings.Get("viewport.weights.all-bones");

    /// <summary>
    /// Rebuilds the bone picker from the live host. Called when the scene
    /// projection changes and whenever the weights overlay turns on, so the
    /// list never advertises a bone the current skeletons do not own.
    /// </summary>
    public void RefreshWeightBoneChoices()
    {
        _weightBoneChoices.Clear();
        if (!SupportsWeightBoneFilter)
            return;
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.TryGetSkinningBones(out var bones))
            return;

        _weightBoneChoices.Add(WeightBoneAllLabel);
        foreach (var bone in bones)
            _weightBoneChoices.Add(bone);

        // A selection the new scene no longer contains falls back to the
        // honest max-influence view instead of filtering by a missing bone.
        if (_selectedWeightBone is not null &&
            !bones.Contains(_selectedWeightBone, StringComparer.Ordinal))
        {
            _selectedWeightBone = null;
            PushWeightBone();
            Raise(nameof(SelectedWeightBone));
        }
    }

    private void PushWeightBone()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsWeightBoneFilter)
            return;
        source.SetWeightBone(_selectedWeightBone);
    }

    public float FieldOfView
    {
        get => _fieldOfView;
        set
        {
            var clamped = Math.Clamp(value, 20f, 120f);
            if (!Set(ref _fieldOfView, clamped))
                return;
            if (TryReadActiveCamera(out var camera))
                TryWriteActiveCamera(camera.WithFieldOfView(clamped));
        }
    }

    public bool Orthographic
    {
        get => _orthographic;
        set
        {
            if (!Set(ref _orthographic, value))
                return;
            if (TryReadActiveCamera(out var camera))
            {
                TryWriteActiveCamera(camera.WithProjection(
                    value ? ViewportCameraState.ProjectionOrthographic : ViewportCameraState.ProjectionPerspective));
            }
            Raise(nameof(ProjectionLabel));
        }
    }

    /// <summary>
    /// Blender-style auto perspective preference. Off by default so explicit
    /// projection choices are never silently changed; when enabled, orbiting
    /// off an axis view returns to perspective and orbiting onto one returns
    /// to orthographic.
    /// </summary>
    public bool AutoPerspective
    {
        get => _autoPerspective;
        set => Set(ref _autoPerspective, value);
    }

    /// <summary>
    /// On: turntable orbit, where horizontal drag spins the view around world
    /// up. Off: trackball orbit, where the drag axes follow the current screen
    /// orientation and a pitched view can tumble instead of spinning in place.
    /// The preference is persisted with the viewport authoring state.
    /// </summary>
    public bool TurntableOrbit
    {
        get => _turntableOrbit;
        set
        {
            if (!Set(ref _turntableOrbit, value))
                return;
            PersistWorkspaceViewportState();
        }
    }

    public float NearPlane
    {
        get => _nearPlane;
        set
        {
            var clamped = Math.Clamp(value, 0.01f, Math.Max(0.02f, _farPlane - 0.01f));
            if (!Set(ref _nearPlane, clamped))
                return;
            WriteClipPlanes(clamped, _farPlane);
        }
    }

    public float FarPlane
    {
        get => _farPlane;
        set
        {
            var clamped = Math.Clamp(value, _nearPlane + 0.01f, 1_000_000f);
            if (!Set(ref _farPlane, clamped))
                return;
            WriteClipPlanes(_nearPlane, clamped);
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

    public float CameraRoll
    {
        get => _cameraRoll;
        set
        {
            var clamped = Math.Clamp(value, -180f, 180f);
            if (!Set(ref _cameraRoll, clamped))
                return;
            if (TryReadActiveCamera(out var camera))
            {
                TryWriteActiveCamera(camera with { Roll = clamped });
            }
        }
    }

    public float CameraDistance
    {
        get => _cameraDistance;
        private set => Set(ref _cameraDistance, value);
    }

    public bool SmoothView
    {
        get => _smoothView;
        set => Set(ref _smoothView, value);
    }

    /// <summary>
    /// True while the viewport is aligned to a scene camera. The view uses this
    /// to draw the Passepartout shade outside the camera's film frame.
    /// </summary>
    public bool CameraViewActive
    {
        get => _cameraViewActive;
        private set => Set(ref _cameraViewActive, value);
    }

    /// <summary>Film aspect of the camera that owns the current camera view.</summary>
    public double CameraViewAspect => _cameraViewAspect;

    public bool IsCameraTransitionActive => _cameraTransition.IsActive;

    /// <summary>Drives the active Frame/Focus/Camera-View transition.</summary>
    public void AdvanceCameraTransition(double deltaSeconds)
    {
        if (!_cameraTransition.TrySample(deltaSeconds, out var snapshot))
            return;
        TryWriteActiveCameraSnapshot(snapshot);
        if (!_cameraTransition.IsActive)
            RefreshCameraSnapshot();
    }

    private bool ApplyCameraSnapshot(ViewportCameraSnapshot snapshot)
    {
        if (_workspace.ViewportFrameSource is not { } source)
            return false;
        if (!SmoothView)
            return TryWriteActiveCameraSnapshot(snapshot);

        var from = TryReadActiveCameraSnapshot(out var current)
            ? current
            : snapshot;
        _cameraTransition.Start(from, snapshot, 0.18d);
        Raise(nameof(IsCameraTransitionActive));
        return true;
    }

    // ── v1.34 quad view: navigation targets the active pane ────────────
    // Slot 1 aliases the live camera, so the default single-view path keeps
    // using the existing TryGetCamera/TrySetCamera calls. Slots 2..4 read and
    // write full snapshots through the additive no-op ABI exports.

    private bool TryReadActiveCamera(out ViewportCameraState camera)
    {
        camera = default;
        if (_workspace.ViewportFrameSource is not { } source)
            return false;
        if (_activeViewportSlot <= 1)
            return source.TryGetCamera(out camera);
        if (!source.TryGetViewportCameraSnapshot(_activeViewportSlot,
                out var snapshot))
        {
            return false;
        }
        camera = SnapshotToCameraState(snapshot);
        return true;
    }

    private bool TryWriteActiveCamera(ViewportCameraState camera)
    {
        if (_workspace.ViewportFrameSource is not { } source)
            return false;
        if (_activeViewportSlot <= 1)
            return source.TrySetCamera(camera);
        if (!source.TryGetViewportCameraSnapshot(_activeViewportSlot,
                out var snapshot))
        {
            return false;
        }
        return source.TrySetViewportCameraSnapshot(_activeViewportSlot,
            snapshot with
            {
                Projection = camera.Projection,
                FieldOfView = camera.FieldOfView,
                OrthographicSize = camera.OrthographicSize,
                Yaw = camera.Yaw,
                Pitch = camera.Pitch,
                Distance = camera.Distance,
                Roll = camera.Roll,
            });
    }

    private bool TryReadActiveCameraSnapshot(out ViewportCameraSnapshot snapshot)
    {
        snapshot = default;
        if (_workspace.ViewportFrameSource is not { } source)
            return false;
        return _activeViewportSlot <= 1
            ? source.TryGetCameraSnapshot(out snapshot)
            : source.TryGetViewportCameraSnapshot(_activeViewportSlot,
                out snapshot);
    }

    private bool TryWriteActiveCameraSnapshot(ViewportCameraSnapshot snapshot)
        => _workspace.ViewportFrameSource is { } source &&
           (_activeViewportSlot <= 1
               ? source.TrySetCameraSnapshot(snapshot)
               : source.TrySetViewportCameraSnapshot(_activeViewportSlot,
                   snapshot));

    private static ViewportCameraState SnapshotToCameraState(
        ViewportCameraSnapshot snapshot)
        => new(snapshot.Projection, snapshot.FieldOfView,
            snapshot.OrthographicSize, snapshot.Yaw, snapshot.Pitch,
            snapshot.Distance, snapshot.Roll);

    public float OrthographicSize
    {
        get => _orthographicSize;
        set
        {
            var clamped = Math.Clamp(value, 0.1f, 500f);
            if (!Set(ref _orthographicSize, clamped))
                return;
            if (TryReadActiveCamera(out var camera))
            {
                TryWriteActiveCamera(camera.WithOrthographicSize(clamped));
            }
        }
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

            // v1.57: hosts without the Rendered mode reject value 23 at the
            // boundary; stay on Shaded instead of showing a lying label.
            if (value == "Rendered" && !Capabilities.SupportsRenderedView)
            {
                Set(ref _renderMode, "Shaded", nameof(RenderMode));
                value = "Shaded";
            }

            // v1.26 op 78: presentation-only, applied to the next native frame.
            if (Capabilities.SupportsRenderModes &&
                _workspace.ViewportFrameSource is { } source)
            {
                source.SetViewMode(SceneViewportRenderMode.ToViewMode(value));
            }
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>v1.42: op 93 can enable depth-based AO on the Shaded channel.</summary>
    public bool SupportsSSAO => Capabilities.SupportsSSAO;

    /// <summary>
    /// Screen-space ambient occlusion applied to the Shaded channel only. The
    /// native pass reuses the depth-curvature cavity buffer; debug channels
    /// (Cavity/AO) keep their own fixed full strength.
    /// </summary>
    public bool SsaoEnabled
    {
        get => _ssaoEnabled;
        set
        {
            if (!Set(ref _ssaoEnabled, value))
                return;
            ApplySSAO();
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>AO strength in [0,1]; 1 is the strongest occlusion.</summary>
    public float SsaoStrength
    {
        get => _ssaoStrength;
        set
        {
            var clamped = Math.Clamp(value, 0f, 1f);
            if (!Set(ref _ssaoStrength, clamped))
                return;
            ApplySSAO();
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>v1.44: op 95/96 expose and toggle the real baked IBL.</summary>
    public bool SupportsIBL => Capabilities.SupportsIBL;

    /// <summary>v1.48: op 99 rebakes IBL from a chosen Radiance .hdr.</summary>
    public bool SupportsIBLSource => Capabilities.SupportsIBLSource;

    /// <summary>
    /// Authored IBL toggle. The native host is authoritative and global, so the
    /// setter pushes the flag and then re-reads the real state instead of
    /// echoing the requested value.
    /// </summary>
    public bool IblEnabled
    {
        get => _iblEnabled;
        set
        {
            var previous = _iblEnabled;
            if (!Set(ref _iblEnabled, value))
                return;
            // The native host is authoritative. If it rejects the toggle, revert
            // instead of leaving the checkbox ahead of the real renderer state.
            if (Capabilities.SupportsIBL && !ApplyIBL())
                Set(ref _iblEnabled, previous, nameof(IblEnabled));
        }
    }

    /// <summary>v1.53: op 109/110 production shadow toggle surface.</summary>
    public bool SupportsShadow => Capabilities.SupportsShadow;

    /// <summary>
    /// Authored shadow toggle. The native host is authoritative, so the
    /// setter pushes the flag and then re-reads the real state instead of
    /// echoing the requested value.
    /// </summary>
    public bool ShadowEnabled
    {
        get => _shadowEnabled;
        set
        {
            var previous = _shadowEnabled;
            if (!Set(ref _shadowEnabled, value))
                return;
            if (Capabilities.SupportsShadow && !ApplyShadow())
                Set(ref _shadowEnabled, previous, nameof(ShadowEnabled));
        }
    }

    /// <summary>
    /// Honest status line: Casting when a valid depth mapper renders
    /// shadows, Off when the toggle is disabled, Unavailable when the GPU
    /// mapper path is missing.
    /// </summary>
    public string ShadowStatus => _shadowStatus;

    public bool HasShadowStatus => !string.IsNullOrEmpty(_shadowStatus);

    /// <summary>
    /// Read-only vertex inspection toggle (session-only, not persisted).
    /// While on, a viewport click that hits a mesh selects the nearest
    /// source vertex for readout; nothing is ever written back.
    /// </summary>
    public bool VertexInspectEnabled
    {
        get => _vertexInspectEnabled;
        set
        {
            if (!Set(ref _vertexInspectEnabled, value))
                return;
            if (!value)
                ClearVertexInspect();
        }
    }

    public string VertexInspectStatus => _vertexInspectStatus;

    public bool HasVertexInspectStatus =>
        !string.IsNullOrEmpty(_vertexInspectStatus);

    private bool IsInspectedNodeLive => _inspectedNode is not null &&
        _inspectedVertex is not null && IsDescendantOfDocumentRoot(_inspectedNode);

    public bool HasInspectedVertex => IsInspectedNodeLive;

    /// <summary>World position of the inspected vertex through the node's
    /// current transform, or null when nothing valid is inspected.</summary>
    public Vector3? InspectedVertexWorld
    {
        get
        {
            if (!IsInspectedNodeLive)
                return null;
            var world = TransformGizmoMath.WorldTransform(_inspectedNode!);
            return world.Position + Vector3.Transform(
                _inspectedVertex!.Position * world.Scale, world.Rotation);
        }
    }

    private bool IsDescendantOfDocumentRoot(SceneNode node)
    {
        for (var current = node; current is not null; current = current.Parent)
        {
            if (ReferenceEquals(current, _workspace.Document.Root))
                return true;
        }
        return false;
    }

    private void SetVertexInspectStatus(string status)
    {
        if (Set(ref _vertexInspectStatus, status, nameof(VertexInspectStatus)))
            Raise(nameof(HasVertexInspectStatus));
    }

    private void ResetInspectedVertex()
    {
        _inspectedNode = null;
        _inspectedVertex = null;
        _inspectedVertexIndex = -1;
        Raise(nameof(HasInspectedVertex));
        Raise(nameof(InspectedVertexWorld));
    }

    /// <summary>Clears the inspected vertex and its readout.</summary>
    public void ClearVertexInspect()
    {
        ResetInspectedVertex();
        SetVertexInspectStatus(string.Empty);
    }

    /// <summary>
    /// Finds the source vertex nearest to a pane-local screen point on the
    /// picked node. Read-only: selection, document and undo are untouched.
    /// </summary>
    public bool InspectVertexAt(SceneNode node, Vector2 screenPoint,
        float[] viewProjection, float paneWidth, float paneHeight)
    {
        if (!_vertexInspectEnabled)
            return false;
        ResetInspectedVertex();
        _ = MeshBoundsProvider; // ensures the concrete provider exists
        if (_meshBoundsProvider is null ||
            !_meshBoundsProvider.TryLoadMeshVertices(node, out var vertices))
        {
            SetVertexInspectStatus(
                NovaStrings.Get("viewport.vertexinspect.unavailable"));
            return false;
        }
        var world = TransformGizmoMath.WorldTransform(node);
        var worldPositions = new Vector3[vertices.Count];
        for (var i = 0; i < vertices.Count; i++)
        {
            worldPositions[i] = world.Position + Vector3.Transform(
                vertices[i].Position * world.Scale, world.Rotation);
        }
        if (!TransformGizmoMath.TryFindNearestVertex(worldPositions,
                viewProjection, paneWidth, paneHeight, screenPoint, 24f,
                out var index))
        {
            SetVertexInspectStatus(
                NovaStrings.Get("viewport.vertexinspect.none"));
            return false;
        }
        _inspectedNode = node;
        _inspectedVertex = vertices[index];
        _inspectedVertexIndex = index;
        Raise(nameof(HasInspectedVertex));
        Raise(nameof(InspectedVertexWorld));
        var vertex = vertices[index];
        SetVertexInspectStatus(NovaStrings.Format(
            "viewport.vertexinspect.selected",
            index,
            vertex.Position.X, vertex.Position.Y, vertex.Position.Z,
            vertex.Normal.X, vertex.Normal.Y, vertex.Normal.Z,
            vertex.Uv.X, vertex.Uv.Y));
        return true;
    }

    /// <summary>Mesh element picking mode while mesh edit is enabled.</summary>
    public enum MeshElementMode
    {
        Vertex,
        Edge,
        Face,
    }

    /// <summary>
    /// Session-scoped mesh editing: click-pick elements on the selected
    /// mesh and move them by a local delta. Moves mutate the runtime
    /// mesh in memory; they reach the asset file only through the
    /// explicit Save action (op 125). They are not part of document
    /// undo. Mutually exclusive with the read-only vertex probe.
    /// </summary>
    public bool MeshEditEnabled
    {
        get => _meshEditEnabled;
        set
        {
            if (!Set(ref _meshEditEnabled, value))
                return;
            Raise(nameof(MeshEditSaveVisible));
            if (value)
            {
                if (_vertexInspectEnabled)
                    VertexInspectEnabled = false;
            }
            else
            {
                ClearMeshEditSelection();
            }
        }
    }

    public MeshElementMode MeshEditMode => _meshEditMode;

    public bool MeshEditVertexMode
    {
        get => _meshEditMode == MeshElementMode.Vertex;
        set => SetMeshEditMode(value, MeshElementMode.Vertex);
    }

    public bool MeshEditEdgeMode
    {
        get => _meshEditMode == MeshElementMode.Edge;
        set => SetMeshEditMode(value, MeshElementMode.Edge);
    }

    public bool MeshEditFaceMode
    {
        get => _meshEditMode == MeshElementMode.Face;
        set => SetMeshEditMode(value, MeshElementMode.Face);
    }

    private void SetMeshEditMode(bool on, MeshElementMode mode)
    {
        if (!on || _meshEditMode == mode)
            return;
        _meshEditMode = mode;
        Raise(nameof(MeshEditVertexMode));
        Raise(nameof(MeshEditEdgeMode));
        Raise(nameof(MeshEditFaceMode));
        Raise(nameof(MeshEditSelectedCount));
        UpdateMeshEditStatus();
    }

    public int MeshEditSelectedCount => _meshEditMode switch
    {
        MeshElementMode.Edge => _meshEditEdges.Count,
        MeshElementMode.Face => _meshEditFaces.Count,
        _ => _meshEditVertices.Count,
    };

    public bool HasMeshEditSelection => MeshEditSelectedCount > 0;

    public string MeshEditStatus => _meshEditStatus;

    public bool HasMeshEditStatus =>
        !string.IsNullOrEmpty(_meshEditStatus);

    /// <summary>Node owning the current element selection (edit mode).</summary>
    public SceneNode? MeshEditNode => _meshEditNode;

    public float MeshEditDeltaX
    {
        get => _meshEditDeltaX;
        set => Set(ref _meshEditDeltaX, value);
    }

    public float MeshEditDeltaY
    {
        get => _meshEditDeltaY;
        set => Set(ref _meshEditDeltaY, value);
    }

    public float MeshEditDeltaZ
    {
        get => _meshEditDeltaZ;
        set => Set(ref _meshEditDeltaZ, value);
    }

    public bool SupportsMeshEdit => Capabilities.SupportsMeshEdit;

    public bool SupportsMeshSave => Capabilities.SupportsMeshSave;

    public bool SupportsMeshUndo => Capabilities.SupportsMeshUndo;

    public bool CanUndoMeshEdit => _meshEditHistory.CanUndo;

    public bool CanRedoMeshEdit => _meshEditHistory.CanRedo;

    private void RaiseMeshEditHistoryState()
    {
        Raise(nameof(CanUndoMeshEdit));
        Raise(nameof(CanRedoMeshEdit));
    }

    private MeshEditSnapshot CaptureMeshEditSnapshot()
        => new(new List<MeshVertexData>(_meshEditCachedVertices!),
            new List<int>(_meshEditCachedIndices!),
            new Dictionary<int, Vector3>(_meshEditOffsets));

    private void RecordMeshEditUndo(MeshEditSnapshot before)
    {
        _meshEditHistory.Record(before);
        RaiseMeshEditHistoryState();
    }

    /// <summary>Save button visibility: edit mode on and host can write back.</summary>
    public bool MeshEditSaveVisible => _meshEditEnabled && SupportsMeshSave;

    private void SetMeshEditStatus(string status)
    {
        if (Set(ref _meshEditStatus, status, nameof(MeshEditStatus)))
            Raise(nameof(HasMeshEditStatus));
    }

    private void UpdateMeshEditStatus()
    {
        SetMeshEditStatus(_meshEditMode switch
        {
            MeshElementMode.Edge => NovaStrings.Format(
                "viewport.meshedit.selected-edge", MeshEditSelectedCount),
            MeshElementMode.Face => NovaStrings.Format(
                "viewport.meshedit.selected-face", MeshEditSelectedCount),
            _ => NovaStrings.Format(
                "viewport.meshedit.selected-vertex", MeshEditSelectedCount),
        });
    }

    /// <summary>Clears element selection (and applied-move offsets).</summary>
    public void ClearMeshEditSelection()
    {
        _meshEditVertices.Clear();
        _meshEditEdges.Clear();
        _meshEditFaces.Clear();
        _meshEditOffsets.Clear();
        _meshEditNode = null;
        _meshEditCacheNode = null;
        _meshEditCachedVertices = null;
        _meshEditCachedIndices = null;
        _meshEditHistory.Clear();
        RaiseMeshEditHistoryState();
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        SetMeshEditStatus(string.Empty);
    }

    /// <summary>
    /// Picks the mesh element under a screen point in the current mode.
    /// Additive toggles the element; non-additive replaces the mode's
    /// selection. Vertex picks also move the inspect marker.
    /// </summary>
    public bool PickMeshElementAt(SceneNode node, Vector2 screenPoint,
        float[] viewProjection, float paneWidth, float paneHeight,
        bool additive)
    {
        if (!_meshEditEnabled)
            return false;
        if (!ReferenceEquals(_meshEditNode, node))
            ClearMeshEditSelection();
        _meshEditNode = node;
        if (!TryLoadMeshEditGeometry(out var vertices, out var indices))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.unavailable"));
            return false;
        }
        var world = TransformGizmoMath.WorldTransform(node);
        var worldPositions = new Vector3[vertices.Count];
        for (var i = 0; i < vertices.Count; i++)
        {
            worldPositions[i] = world.Position + Vector3.Transform(
                vertices[i].Position * world.Scale, world.Rotation);
        }
        var picked = false;
        switch (_meshEditMode)
        {
            case MeshElementMode.Vertex:
                if (TransformGizmoMath.TryFindNearestVertex(worldPositions,
                        viewProjection, paneWidth, paneHeight, screenPoint,
                        24f, out var vertexIndex))
                {
                    if (!additive)
                        _meshEditVertices.Clear();
                    if (!_meshEditVertices.Add(vertexIndex) && additive)
                        _meshEditVertices.Remove(vertexIndex);
                    _inspectedNode = node;
                    _inspectedVertex = vertices[vertexIndex];
                    _inspectedVertexIndex = vertexIndex;
                    Raise(nameof(HasInspectedVertex));
                    Raise(nameof(InspectedVertexWorld));
                    picked = true;
                }
                break;
            case MeshElementMode.Edge:
                if (indices.Count == 0)
                {
                    SetMeshEditStatus(NovaStrings.Get(
                        "viewport.meshedit.notriangles"));
                    return false;
                }
                if (TransformGizmoMath.TryFindNearestEdge(worldPositions,
                        indices, viewProjection, paneWidth, paneHeight,
                        screenPoint, 24f, out var edge))
                {
                    if (!additive)
                        _meshEditEdges.Clear();
                    if (!_meshEditEdges.Add(edge) && additive)
                        _meshEditEdges.Remove(edge);
                    picked = true;
                }
                break;
            default:
                if (indices.Count == 0)
                {
                    SetMeshEditStatus(NovaStrings.Get(
                        "viewport.meshedit.notriangles"));
                    return false;
                }
                if (TransformGizmoMath.TryFindNearestFace(worldPositions,
                        indices, viewProjection, paneWidth, paneHeight,
                        screenPoint, 24f, out var faceIndex))
                {
                    if (!additive)
                        _meshEditFaces.Clear();
                    if (!_meshEditFaces.Add(faceIndex) && additive)
                        _meshEditFaces.Remove(faceIndex);
                    picked = true;
                }
                break;
        }
        if (!picked)
        {
            SetMeshEditStatus(NovaStrings.Get("viewport.meshedit.none"));
            return false;
        }
        _meshEditNode = node;
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        UpdateMeshEditStatus();
        return true;
    }

    /// <summary>
    /// Applies the local-space delta to every vertex of the current
    /// element selection through op 121. Session-only: positions are
    /// mutated on the runtime mesh, never written back to the asset.
    /// </summary>
    public bool ApplyMeshEditMove()
    {
        if (!_meshEditEnabled || _meshEditNode is null ||
            !HasMeshEditSelection)
            return false;
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsMeshEdit)
            return false;
        if (!TryResolveMeshEditGeometry(out var vertices, out var indices,
                out var sceneId))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.unavailable"));
            return false;
        }
        var delta = new Vector3(_meshEditDeltaX, _meshEditDeltaY,
            _meshEditDeltaZ);
        if (!TryBuildMeshEditMoves(delta, vertices, indices,
                out var moves, out var affected, out var weights,
                proportional: true))
            return false;
        var before = CaptureMeshEditSnapshot();
        if (moves.Count == 0 ||
            !source.SetMeshVertexPositions(sceneId, moves))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.move-failed"));
            return false;
        }
        RecordMeshEditUndo(before);
        foreach (var index in affected)
        {
            var offset = _meshEditOffsets.TryGetValue(index, out var off)
                ? off
                : Vector3.Zero;
            var weight = weights.TryGetValue(index, out var w) ? w : 1.0f;
            _meshEditOffsets[index] = offset + delta * weight;
        }
        SetMeshEditStatus(NovaStrings.Format("viewport.meshedit.moved",
            moves.Count));
        return true;
    }

    private bool TryBuildMeshEditMoves(Vector3 localDelta,
        IReadOnlyList<MeshVertexData> vertices, IReadOnlyList<int> indices,
        out List<(int Index, Vector3 Position)> moves,
        out HashSet<int> affected, out Dictionary<int, float> weights,
        bool proportional)
    {
        affected = new HashSet<int>();
        switch (_meshEditMode)
        {
            case MeshElementMode.Vertex:
                affected.UnionWith(_meshEditVertices);
                break;
            case MeshElementMode.Edge:
                foreach (var (a, b) in _meshEditEdges)
                {
                    affected.Add(a);
                    affected.Add(b);
                }
                break;
            default:
                foreach (var face in _meshEditFaces)
                {
                    if (face * 3 + 2 < indices.Count)
                    {
                        affected.Add(indices[face * 3]);
                        affected.Add(indices[face * 3 + 1]);
                        affected.Add(indices[face * 3 + 2]);
                    }
                }
                break;
        }
        weights = new Dictionary<int, float>();
        foreach (var index in affected)
            weights[index] = 1.0f;
        if (proportional && ProportionalEditing && affected.Count > 0)
        {
            // Falloff neighbors: unselected vertices within the radius
            // (local units) of the nearest affected vertex, weighted by
            // the shared proportional-editing curve.
            var radius = ProportionalRadius;
            var radiusSq = radius * radius;
            var coreFinal = new List<Vector3>();
            foreach (var index in affected)
            {
                if (index < 0 || index >= vertices.Count)
                    continue;
                coreFinal.Add(CommittedLocalPosition(vertices, index));
            }
            for (var i = 0; i < vertices.Count; i++)
            {
                if (affected.Contains(i))
                    continue;
                var finalPos = CommittedLocalPosition(vertices, i);
                var bestSq = float.MaxValue;
                foreach (var core in coreFinal)
                {
                    var dSq = (finalPos - core).LengthSquared();
                    if (dSq < bestSq)
                        bestSq = dSq;
                }
                if (bestSq >= radiusSq)
                    continue;
                var weight = ProportionalEditingPolicy.Weight(
                    MathF.Sqrt(bestSq), radius, ProportionalFalloff);
                if (weight <= 0f)
                    continue;
                affected.Add(i);
                weights[i] = weight;
            }
        }
        moves = new List<(int, Vector3)>();
        foreach (var index in affected)
        {
            if (index < 0 || index >= vertices.Count)
                continue;
            var offset = _meshEditOffsets.TryGetValue(index, out var off)
                ? off
                : Vector3.Zero;
            var weight = weights.TryGetValue(index, out var w) ? w : 1.0f;
            moves.Add((index, vertices[index].Position + offset +
                localDelta * weight));
        }
        return moves.Count > 0;
    }

    private Vector3 CommittedLocalPosition(
        IReadOnlyList<MeshVertexData> vertices, int index)
    {
        var offset = _meshEditOffsets.TryGetValue(index, out var off)
            ? off
            : Vector3.Zero;
        return vertices[index].Position + offset;
    }

    /// <summary>
    /// Geometry cache for the edit session: loaded once per node from
    /// the provider, then mirrored through topology edits so picks and
    /// moves keep addressing the runtime mesh the host mutated.
    /// </summary>
    private bool TryLoadMeshEditGeometry(
        out IReadOnlyList<MeshVertexData> vertices,
        out IReadOnlyList<int> indices)
    {
        vertices = Array.Empty<MeshVertexData>();
        indices = Array.Empty<int>();
        if (_meshEditNode is null)
            return false;
        if (ReferenceEquals(_meshEditCacheNode, _meshEditNode) &&
            _meshEditCachedVertices is not null &&
            _meshEditCachedIndices is not null)
        {
            vertices = _meshEditCachedVertices;
            indices = _meshEditCachedIndices;
            return true;
        }
        _ = MeshBoundsProvider;
        if (_meshBoundsProvider is null ||
            !_meshBoundsProvider.TryLoadMeshTriangles(_meshEditNode,
                out var loadedVertices, out var loadedIndices))
            return false;
        _meshEditCachedVertices = new List<MeshVertexData>(loadedVertices);
        _meshEditCachedIndices = new List<int>(loadedIndices);
        _meshEditCacheNode = _meshEditNode;
        vertices = _meshEditCachedVertices;
        indices = _meshEditCachedIndices;
        return true;
    }

    private bool TryResolveMeshEditGeometry(
        out IReadOnlyList<MeshVertexData> vertices,
        out IReadOnlyList<int> indices, out ulong sceneId)
    {
        vertices = Array.Empty<MeshVertexData>();
        indices = Array.Empty<int>();
        sceneId = 0;
        if (!TryLoadMeshEditGeometry(out vertices, out indices))
            return false;
        return _workspace.SceneProjection is { } projection &&
               projection.TryGetNativeId(_meshEditNode!.Id, out sceneId) &&
               sceneId != 0;
    }

    /// <summary>
    /// World positions of the current selection's expanded vertices
    /// (provider base + committed offsets through the node transform),
    /// plus their centroid. Used for drag anchoring and markers.
    /// </summary>
    public bool TryGetMeshEditSelectionWorld(out int[] indices,
        out Vector3[] worldPositions, out Vector3 centroid)
    {
        indices = Array.Empty<int>();
        worldPositions = Array.Empty<Vector3>();
        centroid = default;
        if (!_meshEditEnabled || _meshEditNode is null ||
            !HasMeshEditSelection)
            return false;
        if (!TryResolveMeshEditGeometry(out var vertices, out var triIndices,
                out _))
            return false;
        if (!TryBuildMeshEditMoves(Vector3.Zero, vertices, triIndices,
                out var moves, out _, out _, proportional: false))
            return false;
        var world = TransformGizmoMath.WorldTransform(_meshEditNode);
        indices = new int[moves.Count];
        worldPositions = new Vector3[moves.Count];
        var sum = Vector3.Zero;
        for (var i = 0; i < moves.Count; i++)
        {
            indices[i] = moves[i].Index;
            worldPositions[i] = world.Position + Vector3.Transform(
                moves[i].Position * world.Scale, world.Rotation);
            sum += worldPositions[i];
        }
        centroid = sum / Math.Max(1, moves.Count);
        return moves.Count > 0;
    }

    /// <summary>
    /// Drag preview: sends absolute positions including the drag delta
    /// without committing offsets. Returns false when unsupported.
    /// </summary>
    public bool PreviewMeshEditMove(Vector3 localDelta)
    {
        if (!_meshEditEnabled || !HasMeshEditSelection)
            return false;
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsMeshEdit)
            return false;
        if (!TryResolveMeshEditGeometry(out var vertices, out var indices,
                out var sceneId))
            return false;
        if (!TryBuildMeshEditMoves(localDelta, vertices, indices,
                out var moves, out _, out _, proportional: true))
            return false;
        return source.SetMeshVertexPositions(sceneId, moves);
    }

    /// <summary>Commits a previewed drag delta into the offset ledger.</summary>
    public void CommitMeshEditMove(Vector3 localDelta)
    {
        if (!_meshEditEnabled || _meshEditNode is null)
            return;
        if (!TryLoadMeshEditGeometry(out var vertices, out var triIndices))
            return;
        if (!TryBuildMeshEditMoves(Vector3.Zero, vertices, triIndices,
                out _, out var affected, out var weights,
                proportional: true))
            return;
        if (localDelta == Vector3.Zero)
        {
            UpdateMeshEditStatus();
            return;
        }
        var before = CaptureMeshEditSnapshot();
        foreach (var index in affected)
        {
            var offset = _meshEditOffsets.TryGetValue(index, out var off)
                ? off
                : Vector3.Zero;
            var weight = weights.TryGetValue(index, out var w) ? w : 1.0f;
            _meshEditOffsets[index] = offset + localDelta * weight;
        }
        RecordMeshEditUndo(before);
        UpdateMeshEditStatus();
    }

    /// <summary>Re-sends committed positions, undoing any preview.</summary>
    public void CancelMeshEditPreview()
    {
        if (!_meshEditEnabled || !HasMeshEditSelection)
            return;
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsMeshEdit)
            return;
        if (!TryResolveMeshEditGeometry(out var vertices, out var indices,
                out var sceneId))
            return;
        if (TryBuildMeshEditMoves(Vector3.Zero, vertices, indices,
                out var moves, out _, out _, proportional: true))
            source.SetMeshVertexPositions(sceneId, moves);
    }

    /// <summary>
    /// Deletes the current selection's topology through ops 122/123:
    /// faces (Face mode, or faces touching selected edges in Edge mode)
    /// or vertices (Vertex mode). The managed geometry cache mirrors
    /// the native mutation; offsets remap/drop accordingly.
    /// </summary>
    public bool DeleteMeshSelection()
    {
        if (!_meshEditEnabled || _meshEditNode is null ||
            !HasMeshEditSelection)
            return false;
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsMeshEdit)
            return false;
        if (!TryResolveMeshEditGeometry(out var vertices, out var indices,
                out var sceneId))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.unavailable"));
            return false;
        }
        var beforeDelete = CaptureMeshEditSnapshot();
        var cachedVerts = _meshEditCachedVertices!;
        var cachedIndices = _meshEditCachedIndices!;
        var faceCount = indices.Count / 3;
        List<int> deleteFaces = [];
        List<int> deleteVertices = [];
        switch (_meshEditMode)
        {
            case MeshElementMode.Vertex:
                deleteVertices = _meshEditVertices
                    .Where(i => i >= 0 && i < vertices.Count)
                    .OrderBy(i => i).ToList();
                break;
            case MeshElementMode.Edge:
                for (var f = 0; f < faceCount; f++)
                {
                    var corners = new[]
                    {
                        indices[f * 3], indices[f * 3 + 1], indices[f * 3 + 2],
                    };
                    var hit = false;
                    for (var e = 0; e < 3 && !hit; e++)
                    {
                        var a = Math.Min(corners[e], corners[(e + 1) % 3]);
                        var b = Math.Max(corners[e], corners[(e + 1) % 3]);
                        hit = _meshEditEdges.Contains((a, b));
                    }
                    if (hit)
                        deleteFaces.Add(f);
                }
                break;
            default:
                deleteFaces = _meshEditFaces
                    .Where(f => f >= 0 && f < faceCount)
                    .OrderBy(f => f).ToList();
                break;
        }
        var ok = false;
        var deletedCount = 0;
        if (_meshEditMode == MeshElementMode.Vertex)
        {
            if (deleteVertices.Count == 0)
                return false;
            ok = source.DeleteMeshVertices(sceneId, deleteVertices);
            if (ok)
            {
                deletedCount = deleteVertices.Count;
                var deleteSet = new HashSet<int>(deleteVertices);
                var newIndices = MeshTopology.DeleteVertices(
                    cachedIndices, cachedVerts.Count, deleteSet,
                    out var remap);
                var newVerts = new List<MeshVertexData>();
                var newOffsets = new Dictionary<int, Vector3>();
                for (var i = 0; i < cachedVerts.Count; i++)
                {
                    if (remap[i] < 0)
                        continue;
                    newVerts.Add(cachedVerts[i]);
                    if (_meshEditOffsets.TryGetValue(i, out var off))
                        newOffsets[remap[i]] = off;
                }
                cachedIndices.Clear();
                cachedIndices.AddRange(newIndices);
                _meshEditCachedVertices = newVerts;
                _meshEditOffsets.Clear();
                foreach (var (k, v) in newOffsets)
                    _meshEditOffsets[k] = v;
            }
        }
        else
        {
            if (deleteFaces.Count == 0)
                return false;
            ok = source.DeleteMeshFaces(sceneId, deleteFaces);
            if (ok)
            {
                deletedCount = deleteFaces.Count;
                var newIndices = MeshTopology.DeleteFaces(cachedIndices,
                    new HashSet<int>(deleteFaces));
                cachedIndices.Clear();
                cachedIndices.AddRange(newIndices);
            }
        }
        if (!ok)
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.topology-failed"));
            return false;
        }
        RecordMeshEditUndo(beforeDelete);
        _meshEditVertices.Clear();
        _meshEditEdges.Clear();
        _meshEditFaces.Clear();
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        SetMeshEditStatus(_meshEditMode == MeshElementMode.Vertex
            ? NovaStrings.Format("viewport.meshedit.deleted-vertices",
                deletedCount)
            : NovaStrings.Format("viewport.meshedit.deleted-faces",
                deletedCount));
        return true;
    }

    /// <summary>
    /// Extrudes selected faces by the delta fields (Face mode only)
    /// through op 124; the geometry cache mirrors caps and sides.
    /// </summary>
    public bool ExtrudeMeshSelection()
    {
        if (!_meshEditEnabled || _meshEditNode is null ||
            _meshEditMode != MeshElementMode.Face ||
            _meshEditFaces.Count == 0)
        {
            if (_meshEditEnabled && _meshEditMode != MeshElementMode.Face)
                SetMeshEditStatus(NovaStrings.Get(
                    "viewport.meshedit.extrude-face-only"));
            return false;
        }
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsMeshEdit)
            return false;
        if (!TryResolveMeshEditGeometry(out var vertices, out var indices,
                out var sceneId))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.unavailable"));
            return false;
        }
        var offset = new Vector3(_meshEditDeltaX, _meshEditDeltaY,
            _meshEditDeltaZ);
        if (offset == Vector3.Zero)
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.topology-failed"));
            return false;
        }
        var faces = _meshEditFaces
            .Where(f => f >= 0 && f * 3 + 2 < indices.Count)
            .OrderBy(f => f).ToList();
        var beforeExtrude = CaptureMeshEditSnapshot();
        if (faces.Count == 0 ||
            !source.ExtrudeMeshFaces(sceneId, faces, offset))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.topology-failed"));
            return false;
        }
        var cachedVerts = _meshEditCachedVertices!;
        var cachedIndices = _meshEditCachedIndices!;
        var sourceVerts = cachedVerts.ToArray();
        var snapshotIndices = cachedIndices.ToArray();
        _ = MeshTopology.ExtrudeFaces(
            sourceVerts.Select(v => v.Position).ToArray(), cachedIndices,
            faces, offset);
        var appendedRecords = new List<MeshVertexData>();
        foreach (var face in faces)
        {
            for (var c = 0; c < 3; c++)
            {
                var srcIndex = snapshotIndices[face * 3 + c];
                appendedRecords.Add(sourceVerts[srcIndex] with
                {
                    Position = sourceVerts[srcIndex].Position + offset,
                });
            }
        }
        cachedVerts.AddRange(appendedRecords);
        RecordMeshEditUndo(beforeExtrude);
        _meshEditFaces.Clear();
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        SetMeshEditStatus(NovaStrings.Format(
            "viewport.meshedit.extruded", faces.Count));
        return true;
    }

    /// <summary>
    /// Selects mesh elements whose representative point (vertex position,
    /// edge midpoint, face centroid; offsets applied) projects inside the
    /// pane-local screen rectangle. Additive unions, toggle flips,
    /// otherwise the selection is replaced. Occlusion is not tested
    /// (Blender-style box select without occlude).
    /// </summary>
    public bool SelectMeshElementsInRect(Vector2 min, Vector2 max,
        float[]? viewProjection, float paneWidth, float paneHeight,
        bool additive, bool toggle)
    {
        if (viewProjection is null)
            return false;
        if (!TryBuildMeshEditCandidates(out var points, out var vertexIds,
                out var edgeKeys, out var faceIds))
            return false;
        var hits = new List<int>();
        _ = TransformGizmoMath.TryFindPointsInRect(viewProjection, points,
            paneWidth, paneHeight, min, max, hits);
        ApplyMeshEditCandidateHits(hits, vertexIds, edgeKeys, faceIds,
            additive, toggle);
        return true;
    }

    /// <summary>
    /// Circle select: unions every element whose representative point
    /// projects within the brush radius (pane pixels) of the center.
    /// Painting semantics: always additive.
    /// </summary>
    public bool SelectMeshElementsInCircle(Vector2 center, float radius,
        float[]? viewProjection, float paneWidth, float paneHeight)
    {
        if (viewProjection is null)
            return false;
        if (!TryBuildMeshEditCandidates(out var points, out var vertexIds,
                out var edgeKeys, out var faceIds))
            return false;
        var hits = new List<int>();
        _ = TransformGizmoMath.TryFindPointsInCircle(viewProjection, points,
            paneWidth, paneHeight, center, radius, hits);
        ApplyMeshEditCandidateHits(hits, vertexIds, edgeKeys, faceIds,
            additive: true, toggle: false);
        return true;
    }

    private bool TryBuildMeshEditCandidates(out List<Vector3> points,
        out List<int> vertexIds, out List<(int A, int B)> edgeKeys,
        out List<int> faceIds)
    {
        var localPoints = new List<Vector3>();
        points = localPoints;
        vertexIds = [];
        edgeKeys = [];
        faceIds = [];
        if (!_meshEditEnabled || _meshEditNode is null)
            return false;
        if (!TryLoadMeshEditGeometry(out var vertices, out var indices))
            return false;
        var world = TransformGizmoMath.WorldTransform(_meshEditNode);
        Vector3 Final(int i)
        {
            var offset = _meshEditOffsets.TryGetValue(i, out var off)
                ? off
                : Vector3.Zero;
            return world.Position + Vector3.Transform(
                (vertices[i].Position + offset) * world.Scale,
                world.Rotation);
        }
        void AddPoint(Vector3 localFinalSum, int count)
        {
            var local = localFinalSum / count;
            localPoints.Add(world.Position + Vector3.Transform(
                local * world.Scale, world.Rotation));
        }
        switch (_meshEditMode)
        {
            case MeshElementMode.Vertex:
                for (var i = 0; i < vertices.Count; i++)
                {
                    localPoints.Add(Final(i));
                    vertexIds.Add(i);
                }
                break;
            case MeshElementMode.Edge:
                // Edge candidates are the distinct undirected edges.
                var seen = new HashSet<(int, int)>();
                for (var f = 0; f + 2 < indices.Count; f += 3)
                {
                    for (var e = 0; e < 3; e++)
                    {
                        var a = indices[f + e];
                        var b = indices[f + (e + 1) % 3];
                        if (a < 0 || b < 0 || a >= vertices.Count ||
                            b >= vertices.Count)
                            continue;
                        var key = (Math.Min(a, b), Math.Max(a, b));
                        if (!seen.Add(key))
                            continue;
                        edgeKeys.Add(key);
                        var localA = vertices[a].Position +
                            (_meshEditOffsets.TryGetValue(a, out var oa)
                                ? oa : Vector3.Zero);
                        var localB = vertices[b].Position +
                            (_meshEditOffsets.TryGetValue(b, out var ob)
                                ? ob : Vector3.Zero);
                        AddPoint(localA + localB, 2);
                    }
                }
                break;
            default:
                for (var f = 0; f + 2 < indices.Count; f += 3)
                {
                    var a = indices[f];
                    var b = indices[f + 1];
                    var c = indices[f + 2];
                    if (a < 0 || b < 0 || c < 0 || a >= vertices.Count ||
                        b >= vertices.Count || c >= vertices.Count)
                        continue;
                    faceIds.Add(f / 3);
                    var sum = Vector3.Zero;
                    foreach (var i in new[] { a, b, c })
                    {
                        sum += vertices[i].Position +
                            (_meshEditOffsets.TryGetValue(i, out var off)
                                ? off : Vector3.Zero);
                    }
                    AddPoint(sum, 3);
                }
                break;
        }
        return true;
    }

    private void ApplyMeshEditCandidateHits(List<int> hits,
        List<int> vertexIds, List<(int A, int B)> edgeKeys, List<int> faceIds,
        bool additive, bool toggle)
    {
        if (!additive && !toggle)
        {
            _meshEditVertices.Clear();
            _meshEditEdges.Clear();
            _meshEditFaces.Clear();
        }
        switch (_meshEditMode)
        {
            case MeshElementMode.Vertex:
                foreach (var hit in hits)
                    if (hit < vertexIds.Count)
                        ToggleOrAdd(_meshEditVertices, vertexIds[hit], toggle);
                break;
            case MeshElementMode.Edge:
                foreach (var hit in hits)
                    if (hit < edgeKeys.Count)
                        ToggleOrAdd(_meshEditEdges, edgeKeys[hit], toggle);
                break;
            default:
                foreach (var hit in hits)
                    if (hit < faceIds.Count)
                        ToggleOrAdd(_meshEditFaces, faceIds[hit], toggle);
                break;
        }
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        UpdateMeshEditStatus();
    }

    private static void ToggleOrAdd<T>(HashSet<T> set, T item, bool toggle)
    {
        if (toggle)
        {
            if (!set.Remove(item))
                set.Add(item);
        }
        else
        {
            set.Add(item);
        }
    }

    /// <summary>
    /// Grows the current element selection by one ring (mode-aware):
    /// vertices/edges/faces adjacent through shared faces or edges.
    /// Pure VM-side selection; no native traffic.
    /// </summary>
    public bool GrowMeshSelection()
    {
        if (!_meshEditEnabled || _meshEditNode is null ||
            !HasMeshEditSelection)
            return false;
        if (!TryLoadMeshEditGeometry(out _, out var indices))
            return false;
        switch (_meshEditMode)
        {
            case MeshElementMode.Vertex:
                _meshEditVertices.UnionWith(
                    MeshTopology.ExpandVertices(indices, _meshEditVertices));
                break;
            case MeshElementMode.Edge:
                _meshEditEdges.UnionWith(
                    MeshTopology.ExpandEdges(indices, _meshEditEdges));
                break;
            default:
                _meshEditFaces.UnionWith(
                    MeshTopology.ExpandFaces(indices, _meshEditFaces));
                break;
        }
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        UpdateMeshEditStatus();
        return true;
    }

    /// <summary>
    /// Replaces the selection with the connected component of its
    /// smallest element (mode-aware), mirroring Blender's Select Linked.
    /// Pure VM-side selection; no native traffic.
    /// </summary>
    public bool SelectLinkedMeshSelection()
    {
        if (!_meshEditEnabled || _meshEditNode is null ||
            !HasMeshEditSelection)
            return false;
        if (!TryLoadMeshEditGeometry(out _, out var indices))
            return false;
        switch (_meshEditMode)
        {
            case MeshElementMode.Vertex:
                var vertexSeed = _meshEditVertices.Min();
                var vertexComponent = MeshTopology.ConnectedVertices(
                    indices, new HashSet<int> { vertexSeed });
                _meshEditVertices.Clear();
                _meshEditVertices.UnionWith(vertexComponent);
                break;
            case MeshElementMode.Edge:
                var edgeSeed = _meshEditEdges.Min();
                var edgeComponent = MeshTopology.ConnectedEdges(indices,
                    new HashSet<(int, int)> { edgeSeed });
                _meshEditEdges.Clear();
                _meshEditEdges.UnionWith(edgeComponent);
                break;
            default:
                var faceSeed = _meshEditFaces.Min();
                var faceComponent = MeshTopology.ConnectedFaces(indices,
                    new HashSet<int> { faceSeed });
                _meshEditFaces.Clear();
                _meshEditFaces.UnionWith(faceComponent);
                break;
        }
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        UpdateMeshEditStatus();
        return true;
    }

    /// <summary>
    /// Replaces the edge selection with the edge loop through its
    /// smallest edge (face-strip walk in both directions).
    /// </summary>
    public bool SelectEdgeLoop()
    {
        if (!_meshEditEnabled || _meshEditNode is null ||
            _meshEditMode != MeshElementMode.Edge ||
            _meshEditEdges.Count == 0)
            return false;
        if (!TryLoadMeshEditGeometry(out _, out var indices))
            return false;
        var loop = MeshTopology.FindEdgeLoop(indices, _meshEditEdges.Min());
        _meshEditEdges.Clear();
        _meshEditEdges.UnionWith(loop);
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        UpdateMeshEditStatus();
        return true;
    }

    /// <summary>
    /// Deletes vertices not referenced by any remaining face (loose
    /// vertices) through op 123, mirroring the compaction in the
    /// geometry cache and offset ledger.
    /// </summary>
    public bool DeleteLooseVertices()
    {
        if (!_meshEditEnabled || _meshEditNode is null)
            return false;
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsMeshEdit)
            return false;
        if (!TryResolveMeshEditGeometry(out var vertices, out var indices,
                out var sceneId))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.unavailable"));
            return false;
        }
        var referenced = new HashSet<int>();
        foreach (var index in indices)
            referenced.Add(index);
        var loose = new List<int>();
        for (var i = 0; i < vertices.Count; i++)
            if (!referenced.Contains(i))
                loose.Add(i);
        if (loose.Count == 0)
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.no-loose"));
            return false;
        }
        var before = CaptureMeshEditSnapshot();
        if (!source.DeleteMeshVertices(sceneId, loose))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.topology-failed"));
            return false;
        }
        var cachedVerts = _meshEditCachedVertices!;
        var cachedIndices = _meshEditCachedIndices!;
        var newIndices = MeshTopology.DeleteVertices(cachedIndices,
            cachedVerts.Count, new HashSet<int>(loose), out var remap);
        var newVerts = new List<MeshVertexData>();
        var newOffsets = new Dictionary<int, Vector3>();
        for (var i = 0; i < cachedVerts.Count; i++)
        {
            if (remap[i] < 0)
                continue;
            newVerts.Add(cachedVerts[i]);
            if (_meshEditOffsets.TryGetValue(i, out var off))
                newOffsets[remap[i]] = off;
        }
        cachedIndices.Clear();
        cachedIndices.AddRange(newIndices);
        _meshEditCachedVertices = newVerts;
        _meshEditOffsets.Clear();
        foreach (var (k, v) in newOffsets)
            _meshEditOffsets[k] = v;
        RecordMeshEditUndo(before);
        _meshEditVertices.Clear();
        _meshEditEdges.Clear();
        _meshEditFaces.Clear();
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        SetMeshEditStatus(NovaStrings.Format(
            "viewport.meshedit.deleted-vertices", loose.Count));
        return true;
    }

    /// <summary>
    /// Splits selected edges at their midpoints through op 127 (Edge
    /// mode only); the geometry cache and offset ledger mirror the
    /// native retriangulation.
    /// </summary>
    public bool SplitMeshEdges()
    {
        if (!_meshEditEnabled || _meshEditNode is null ||
            _meshEditMode != MeshElementMode.Edge ||
            _meshEditEdges.Count == 0)
        {
            if (_meshEditEnabled && _meshEditMode != MeshElementMode.Edge)
                SetMeshEditStatus(NovaStrings.Get(
                    "viewport.meshedit.split-edge-only"));
            return false;
        }
        return TrySplitMeshEdges(_meshEditEdges);
    }

    /// <summary>
    /// Loop cut: splits the whole edge loop through the smallest
    /// selected edge in one step (one undo snapshot).
    /// </summary>
    public bool LoopCutMeshEdges()
    {
        if (!_meshEditEnabled || _meshEditNode is null ||
            _meshEditMode != MeshElementMode.Edge ||
            _meshEditEdges.Count == 0)
        {
            if (_meshEditEnabled && _meshEditMode != MeshElementMode.Edge)
                SetMeshEditStatus(NovaStrings.Get(
                    "viewport.meshedit.split-edge-only"));
            return false;
        }
        if (!TryLoadMeshEditGeometry(out _, out var indices))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.unavailable"));
            return false;
        }
        var loop = MeshTopology.FindEdgeLoop(indices, _meshEditEdges.Min());
        return TrySplitMeshEdges(loop);
    }

    private bool TrySplitMeshEdges(
        IEnumerable<(int A, int B)> selectedEdges)
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsMeshEdit)
            return false;
        if (!TryResolveMeshEditGeometry(out var vertices, out var indices,
                out var sceneId))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.unavailable"));
            return false;
        }
        var edges = selectedEdges
            .Where(e => e.A >= 0 && e.B >= 0 &&
                        e.A < vertices.Count && e.B < vertices.Count)
            .OrderBy(e => e.A).ThenBy(e => e.B).ToList();
        if (edges.Count == 0)
            return false;
        var before = CaptureMeshEditSnapshot();
        if (!source.SplitMeshEdges(sceneId, edges))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.topology-failed"));
            return false;
        }
        var cachedVerts = _meshEditCachedVertices!;
        var cachedIndices = _meshEditCachedIndices!;
        var appended = MeshTopology.SplitEdges(cachedVerts, cachedIndices,
            new HashSet<(int, int)>(edges), _meshEditOffsets,
            out var appendedOffsets);
        cachedVerts.AddRange(appended);
        foreach (var (k, v) in appendedOffsets)
            _meshEditOffsets[k] = v;
        RecordMeshEditUndo(before);
        _meshEditEdges.Clear();
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        SetMeshEditStatus(NovaStrings.Format(
            "viewport.meshedit.split", edges.Count));
        return true;
    }

    /// <summary>
    /// Restores the geometry snapshot taken before the last committed
    /// edit (op 126 whole-geometry replace). Session-only: the stack
    /// lives in the VM and is not part of document undo.
    /// </summary>
    public bool UndoMeshEdit()
        => TryRestoreMeshEditSnapshot(undo: true);

    public bool RedoMeshEdit()
        => TryRestoreMeshEditSnapshot(undo: false);

    private bool TryRestoreMeshEditSnapshot(bool undo)
    {
        if (!_meshEditEnabled || _meshEditNode is null)
            return false;
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsMeshUndo)
            return false;
        if (undo ? !CanUndoMeshEdit : !CanRedoMeshEdit)
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.undo-failed"));
            return false;
        }
        if (!TryResolveMeshEditGeometry(out _, out _, out var sceneId))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.unavailable"));
            return false;
        }
        var current = CaptureMeshEditSnapshot();
        var target = current;
        bool popped;
        if (undo)
        {
            popped = _meshEditHistory.TryPopUndo(out var undoTarget, current);
            if (popped)
                target = undoTarget;
        }
        else
        {
            popped = _meshEditHistory.TryPopRedo(out var redoTarget, current);
            if (popped)
                target = redoTarget;
        }
        if (!popped)
            return false;
        var positions = new Vector3[target.Vertices.Count];
        var normals = new Vector3[target.Vertices.Count];
        var uvs = new Vector2[target.Vertices.Count];
        for (var i = 0; i < target.Vertices.Count; i++)
        {
            var offset = target.Offsets.TryGetValue(i, out var off)
                ? off
                : Vector3.Zero;
            positions[i] = target.Vertices[i].Position + offset;
            normals[i] = target.Vertices[i].Normal;
            uvs[i] = target.Vertices[i].Uv;
        }
        if (!source.ReplaceMeshGeometry(sceneId, positions, normals, uvs,
                target.Indices))
        {
            // Roll the stacks back so the user can retry: popping the
            // opposite stack returns `target` to the source stack and
            // drops the `current` transfer.
            if (undo)
                _ = _meshEditHistory.TryPopRedo(out _, target);
            else
                _ = _meshEditHistory.TryPopUndo(out _, target);
            RaiseMeshEditHistoryState();
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.undo-failed"));
            return false;
        }
        _meshEditCachedVertices = new List<MeshVertexData>(target.Vertices);
        _meshEditCachedIndices = new List<int>(target.Indices);
        _meshEditOffsets.Clear();
        foreach (var (k, v) in target.Offsets)
            _meshEditOffsets[k] = v;
        _meshEditVertices.Clear();
        _meshEditEdges.Clear();
        _meshEditFaces.Clear();
        Raise(nameof(MeshEditSelectedCount));
        Raise(nameof(HasMeshEditSelection));
        RaiseMeshEditHistoryState();
        SetMeshEditStatus(undo
            ? NovaStrings.Get("viewport.meshedit.undone")
            : NovaStrings.Get("viewport.meshedit.redone"));
        return true;
    }

    /// <summary>
    /// Writes the session mesh edits back to the committed mesh asset
    /// (op 125 + revision publish). After saving, the asset on disk
    /// matches the runtime mesh; the geometry cache stays valid.
    /// </summary>
    public bool SaveMeshEdits()
    {
        if (!_meshEditEnabled || _meshEditNode is null)
            return false;
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsMeshSave)
            return false;
        if (_workspace.SceneProjection is not { } projection ||
            !projection.TryGetNativeId(_meshEditNode.Id, out var sceneId) ||
            sceneId == 0)
            return false;
        if (!source.SaveMeshAsset(sceneId))
        {
            SetMeshEditStatus(
                NovaStrings.Get("viewport.meshedit.save-failed"));
            return false;
        }
        SetMeshEditStatus(NovaStrings.Get("viewport.meshedit.saved"));
        return true;
    }

    /// <summary>
    /// Honest status line: Active when the renderer samples baked IBL, Off when
    /// the toggle is disabled, Unavailable when no bake exists or the GPU path
    /// is missing.
    /// </summary>
    public string IblStatus => _iblStatus;

    /// <summary>The Radiance .hdr the native baker attempted, when reported.</summary>
    public string IblSourcePath => _iblSourcePath;

    public bool HasIblStatus => !string.IsNullOrEmpty(_iblStatus);

    /// <summary>
    /// Editable copy of <see cref="IblSourcePath"/> for the View Options source
    /// field. It follows the native source until the user edits it; applying
    /// pushes it through op 99 and re-reads the resulting bake state.
    /// </summary>
    public string IblSourceDraft
    {
        get => _iblSourceDraft;
        set
        {
            if (!Set(ref _iblSourceDraft, value ?? string.Empty))
                return;
            Raise(nameof(CanSetIblSource));
        }
    }

    /// <summary>
    /// True when the edited draft names a different source than the one the
    /// baker last attempted, on a host that can rebake (v1.48+).
    /// </summary>
    public bool CanSetIblSource => SupportsIBLSource
        && !string.IsNullOrWhiteSpace(_iblSourceDraft)
        && !string.Equals(
            _iblSourceDraft.Trim(), _iblSourcePath, StringComparison.Ordinal);

    /// <summary>
    /// Rebakes IBL from <see cref="IblSourceDraft"/> on the native host, then
    /// adopts whatever state the host reports — including baked=0 when the
    /// file cannot be baked, so the status line stays honest.
    /// </summary>
    public bool ApplyIblSource()
    {
        if (!CanSetIblSource)
            return false;
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.SetEnvironmentSource(IblSourceDraft.Trim()))
            return false;
        RefreshEnvironmentState();
        return true;
    }

    /// <summary>v1.49: op 100 renders the material preview sphere.</summary>
    public bool SupportsMaterialPreview => Capabilities.SupportsMaterialPreview;

    /// <summary>
    /// Bakes the light probe on one managed node (op 101 via its native
    /// scene id). The capture stays on the GPU; success is reported through
    /// the status line and the overlay turns the probe accent-colored.
    /// </summary>
    public bool BakeLightProbe(SceneNode node)
    {
        ArgumentNullException.ThrowIfNull(node);
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsLightProbes ||
            !node.HasComponent(SceneComponentTypes.LightProbe) ||
            _workspace.SceneProjection is not { } projection ||
            !projection.TryGetNativeId(node.Id, out var sceneId) ||
            sceneId == 0 ||
            !source.BakeLightProbe(sceneId))
        {
            SetDelta(NovaStrings.Get("viewport.lightprobe.bake-failed"));
            return false;
        }
        SetDelta(NovaStrings.Get("viewport.lightprobe.baked"));
        return true;
    }

    private string _navMeshStatusText =
        NovaStrings.Get("viewport.navmesh.not-baked");
    private uint _navMeshWalkableCells;
    private bool _navMeshBaked;
    private bool _navMeshStale;
    private float _navMeshCellSize = 0.5f;
    private float _navMeshAgentRadius = 0.35f;
    private float _navMeshAgentHeight = 1.8f;

    /// <summary>
    /// Honest bake summary read back from the native host. Once the document
    /// changes after a bake the grid is stale until the next bake, and the
    /// status line says so instead of presenting old counts as current.
    /// </summary>
    public string NavMeshStatusText => _navMeshStale
        ? NovaStrings.Get("viewport.navmesh.stale")
        : _navMeshStatusText;

    private void MarkNavMeshStale()
    {
        if (!_navMeshBaked || _navMeshStale)
            return;
        _navMeshStale = true;
        Raise(nameof(NavMeshStatusText));
    }

    /// <summary>
    /// (Re)builds the flat navmesh from the scene's mesh bounds (op 103),
    /// then adopts the host-reported walkable count. A scene without mesh
    /// bounds fails closed and reports the failure in the status line.
    /// </summary>
    /// <summary>Navmesh grid cell size in world units (0.05..10).</summary>
    public float NavMeshCellSize
    {
        get => _navMeshCellSize;
        set
        {
            if (!float.IsFinite(value)) return;
            if (!Set(ref _navMeshCellSize, Math.Clamp(value, 0.05f, 10f)))
                return;
            MarkNavMeshStale();
        }
    }

    /// <summary>Navmesh agent radius in world units (0..10).</summary>
    public float NavMeshAgentRadius
    {
        get => _navMeshAgentRadius;
        set
        {
            if (!float.IsFinite(value)) return;
            if (!Set(ref _navMeshAgentRadius, Math.Clamp(value, 0f, 10f)))
                return;
            MarkNavMeshStale();
        }
    }

    /// <summary>Navmesh agent height in world units (0.1..10).</summary>
    public float NavMeshAgentHeight
    {
        get => _navMeshAgentHeight;
        set
        {
            if (!float.IsFinite(value)) return;
            if (!Set(ref _navMeshAgentHeight, Math.Clamp(value, 0.1f, 10f)))
                return;
            MarkNavMeshStale();
        }
    }

    public bool BakeNavMesh()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsNavMesh ||
            !source.BakeNavMesh(_navMeshCellSize, _navMeshAgentRadius,
                _navMeshAgentHeight))
        {
            SetDelta(NovaStrings.Get("viewport.navmesh.bake-failed"));
            return false;
        }
        RefreshNavMeshState();
        SetDelta(NovaStrings.Format("viewport.navmesh.baked",
            _navMeshWalkableCells));
        return true;
    }

    /// <summary>Output lines recorded from Lua editor scripts (newest last).</summary>
    public ObservableCollection<ScriptLogEntryViewModel> ScriptLogEntries { get; } = [];

    public bool HasScriptLogEntries => ScriptLogEntries.Count > 0;

    public bool HasNoScriptLogEntries => !HasScriptLogEntries;

    public void ClearScriptLog()
    {
        ScriptLogEntries.Clear();
        Raise(nameof(HasScriptLogEntries));
        Raise(nameof(HasNoScriptLogEntries));
    }

    private void AppendScriptLog(string message)
    {
        if (ScriptLogEntries.Count >= 500)
            ScriptLogEntries.RemoveAt(0);
        ScriptLogEntries.Add(new ScriptLogEntryViewModel(
            message,
            System.DateTime.Now.ToString("HH:mm:ss",
                System.Globalization.CultureInfo.InvariantCulture)));
        Raise(nameof(HasScriptLogEntries));
        Raise(nameof(HasNoScriptLogEntries));
    }

    public void RefreshNavMeshState()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsNavMesh ||
            !source.TryGetNavMeshState(out var built, out var walkable))
            return;
        _navMeshBaked = built;
        if (built)
            _navMeshStale = false;
        _navMeshWalkableCells = built ? walkable : 0;
        var text = built
            ? NovaStrings.Format("viewport.navmesh.baked", walkable)
            : NovaStrings.Get("viewport.navmesh.not-baked");
        if (Set(ref _navMeshStatusText, text))
            Raise(nameof(NavMeshStatusText));
    }

    /// <summary>
    /// Finds a navmesh path from the active object's origin to the 3D cursor
    /// (ops 104/105). The stored path is drawn by overlay bit 14; the status
    /// line reports the waypoint count or the honest failure.
    /// </summary>
    public bool FindPathToCursor()
    {
        var source = _workspace.ViewportFrameSource;
        var active = ResolveActiveSceneNode();
        if (source is null || !source.Capabilities.SupportsNavMesh ||
            active is null ||
            !source.TryFindNavMeshPath(
                TransformGizmoMath.WorldTransform(active).Position,
                CursorPosition, out var path))
        {
            SetDelta(NovaStrings.Get("viewport.navmesh.path-failed"));
            return false;
        }
        SetDelta(NovaStrings.Format("viewport.navmesh.path-found", path.Length));
        return true;
    }

    /// <summary>v1.52: op 107/108 execute sandboxed Lua editor scripts.</summary>
    public bool SupportsEditorScripts => Capabilities.SupportsEditorScripts;

    /// <summary>
    /// Runs a Lua editor script by project-relative asset path: the native
    /// host records its editor operations in a sandbox, then this method
    /// applies them to the managed document as one transaction (selection
    /// changes are editor state; transforms join a single undo entry). A
    /// script error applies nothing.
    /// </summary>
    public bool RunEditorScript(string relativePath)
    {
        var source = _workspace.ViewportFrameSource;
        var record = _workspace.AssetCatalog?.FindByRelativePath(relativePath);
        if (source is null || !source.Capabilities.SupportsEditorScripts ||
            record is null)
        {
            SetDelta(NovaStrings.Get("viewport.script.failed"));
            return false;
        }

        var active = ResolveActiveSceneNode();
        var seedName = active?.Name;
        Vector3? seedPosition = active is null
            ? null
            : TransformGizmoMath.WorldTransform(active).Position;
        if (!source.ExecuteEditorScript(record.FullPath, seedName, seedPosition,
                BuildScriptSnapshotChunk()))
        {
            // Surface the script's own error text when the host recorded one.
            if (source.TryGetEditorScriptResult(out var errorJson) &&
                TryReadScriptError(errorJson, out var errorText))
                SetDelta(errorText);
            else
                SetDelta(NovaStrings.Get("viewport.script.failed"));
            return false;
        }
        if (!source.TryGetEditorScriptResult(out var json))
        {
            SetDelta(NovaStrings.Get("viewport.script.failed"));
            return false;
        }
        return ApplyEditorScriptResult(json);
    }

    /// <summary>
    /// Builds the read-only `editor_snapshot` Lua table (node name -> world
    /// position) seeded before the script runs, so scripts can branch on
    /// current scene state without a synchronous query channel. Oversized
    /// snapshots are dropped (the script then sees no table).
    /// </summary>
    private string BuildScriptSnapshotChunk()
    {
        var builder = new System.Text.StringBuilder("editor_snapshot = {");
        foreach (var node in _workspace.Document.Root.Descendants())
        {
            var position = TransformGizmoMath.WorldTransform(node).Position;
            builder.Append('[')
                .Append(JsonSerializer.Serialize(node.Name))
                .Append("]={x=")
                .Append(position.X.ToString("R", CultureInfo.InvariantCulture))
                .Append(",y=")
                .Append(position.Y.ToString("R", CultureInfo.InvariantCulture))
                .Append(",z=")
                .Append(position.Z.ToString("R", CultureInfo.InvariantCulture))
                .Append('}');
            builder.Append(',');
            if (builder.Length > 60000)
                return string.Empty;
        }
        builder.Append('}');
        return builder.ToString();
    }

    private static bool TryReadScriptError(string json, out string error)
    {
        error = string.Empty;
        try
        {
            using var parsed = JsonDocument.Parse(json);
            if (parsed.RootElement.TryGetProperty("error", out var element) &&
                element.ValueKind == JsonValueKind.String)
            {
                error = element.GetString() ?? string.Empty;
                return error.Length > 0;
            }
        }
        catch (JsonException)
        {
            // Fall through with no readable error.
        }
        return false;
    }

    /// <summary>
    /// Applies a recorded editor-script result. All node references are
    /// resolved before anything mutates, so an unknown name aborts the whole
    /// script instead of half-applying it.
    /// </summary>
    public bool ApplyEditorScriptResult(string json)
    {
        var document = _workspace.Document;
        try
        {
            using var parsed = JsonDocument.Parse(json);
            var root = parsed.RootElement;
            if (!root.TryGetProperty("ok", out var ok) || !ok.GetBoolean() ||
                !root.TryGetProperty("ops", out var ops) ||
                ops.ValueKind != JsonValueKind.Array)
            {
                SetDelta(NovaStrings.Get("viewport.script.failed"));
                return false;
            }

            static string? OpKind(JsonElement op) =>
                op.TryGetProperty("op", out var kindElement) &&
                kindElement.ValueKind == JsonValueKind.String
                    ? kindElement.GetString()
                    : null;

            static string? OpName(JsonElement op) =>
                op.TryGetProperty("name", out var nameElement) &&
                nameElement.ValueKind == JsonValueKind.String
                    ? nameElement.GetString()
                    : null;

            bool FailScript()
            {
                SetDelta(NovaStrings.Get("viewport.script.failed"));
                return false;
            }

            // Pass 1: validate every op against a simulated name set (creates
            // add, deletes remove) so an unknown target aborts the whole
            // script before anything mutates.
            var knownNames = new HashSet<string>(
                document.Root.Descendants().Select(node => node.Name),
                StringComparer.Ordinal);
            foreach (var op in ops.EnumerateArray())
            {
                switch (OpKind(op))
                {
                    case "select":
                    case "setPosition":
                        if (OpName(op) is not { } target ||
                            !knownNames.Contains(target))
                            return FailScript();
                        break;
                    case "createEntity":
                        if (OpName(op) is not { Length: > 0 } created ||
                            !knownNames.Add(created))
                            return FailScript();
                        break;
                    case "deleteEntity":
                        if (OpName(op) is not { } deleted ||
                            !knownNames.Remove(deleted))
                            return FailScript();
                        break;
                    case "moveSelected":
                    case "frameSelected":
                    case "log":
                        break;
                    default:
                        return FailScript();
                }
            }

            // Pass 2: apply in order. Structural ops execute immediately so
            // later ops can reference created nodes; transforms join one
            // composite undo entry at the end.
            SceneNode? FindByName(string name) =>
                document.Root.Descendants().FirstOrDefault(
                    node => string.Equals(node.Name, name,
                        StringComparison.Ordinal));

            var createdNodes = new Dictionary<string, SceneNode>(
                StringComparer.Ordinal);
            SceneNode? Resolve(string name) =>
                createdNodes.TryGetValue(name, out var createdNode)
                    ? createdNode
                    : FindByName(name);

            var commands = new List<IUndoableCommand>();
            var selections = new List<SceneNode>();
            var frameSelected = false;
            string? lastLog = null;
            var applied = 0;
            foreach (var op in ops.EnumerateArray())
            {
                switch (OpKind(op))
                {
                    case "select":
                        selections.Add(Resolve(OpName(op)!)!);
                        applied++;
                        break;
                    case "createEntity":
                        {
                            var name = OpName(op)!;
                            var node = SceneNodeSchema.CreateNode(
                                new UiId("entity." + Guid.NewGuid().ToString("N")),
                                name, "Entity");
                            _workspace.History.Execute(new AddNodeCommand(
                                document, document.Root, node));
                            createdNodes[name] = node;
                            applied++;
                            break;
                        }
                    case "deleteEntity":
                        {
                            var node = Resolve(OpName(op)!)!;
                            createdNodes.Remove(node.Name);
                            _workspace.DeleteNode(node.Id);
                            applied++;
                            break;
                        }
                    case "setPosition":
                        {
                            var node = Resolve(OpName(op)!)!;
                            AddPositionCommands(node,
                                op.GetProperty("x").GetDouble(),
                                op.GetProperty("y").GetDouble(),
                                op.GetProperty("z").GetDouble(), commands);
                            applied++;
                            break;
                        }
                    case "moveSelected":
                        {
                            var delta = new Vector3(
                                (float)op.GetProperty("dx").GetDouble(),
                                (float)op.GetProperty("dy").GetDouble(),
                                (float)op.GetProperty("dz").GetDouble());
                            foreach (var id in _workspace.Selection.SelectedIds)
                            {
                                var node = document.Find(id);
                                if (node is null ||
                                    ReferenceEquals(node, document.Root))
                                    continue;
                                AddTransformCommands(node,
                                    TransformGizmoMath.TranslateWorld(node, delta),
                                    commands);
                            }
                            applied++;
                            break;
                        }
                    case "frameSelected":
                        frameSelected = true;
                        applied++;
                        break;
                    case "log":
                        lastLog = op.TryGetProperty("message", out var message)
                            ? message.GetString()
                            : null;
                        if (lastLog is not null)
                        {
                            _workspace.Log.Info(lastLog);
                            AppendScriptLog(lastLog);
                        }
                        break;
                    default:
                        return FailScript();
                }
            }

            if (selections.Count > 0)
            {
                _workspace.Selection.SetSelection(
                    selections.Select(node => node.Id),
                    selections[^1].Id);
            }
            if (commands.Count > 0)
            {
                _workspace.History.Execute(new CompositeCommand(
                    "Editor Script", document.ContextId, commands));
            }
            if (frameSelected)
                FocusSelected();

            var text = NovaStrings.Format("viewport.script.applied", applied);
            SetDelta(lastLog is null ? text : text + " · " + lastLog);
            return true;
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException
                                       or FormatException or OverflowException)
        {
            SetDelta(NovaStrings.Get("viewport.script.failed"));
            return false;
        }
    }

    private void AddPositionCommands(SceneNode node, double x, double y,
        double z, List<IUndoableCommand> commands)
    {
        AddPositionCommand(node, "position.x", x, commands);
        AddPositionCommand(node, "position.y", y, commands);
        AddPositionCommand(node, "position.z", z, commands);
    }

    private void AddPositionCommand(SceneNode node, string key, double value,
        List<IUndoableCommand> commands)
    {
        if (!node.HasProperty(key) ||
            Math.Abs((double)(node.GetProperty(key) ?? 0d) - value) < 1e-9)
            return;
        commands.Add(new EditPropertyCommand(
            _workspace.Document, node, key, value));
    }

    private void AddTransformCommands(SceneNode node,
        TransformSnapshot end, List<IUndoableCommand> commands)
    {
        var start = TransformGizmoMath.ReadTransform(node);
        string[] keys =
        [
            "position.x", "position.y", "position.z",
            "rotation.x", "rotation.y", "rotation.z",
            "scale.x", "scale.y", "scale.z",
        ];
        for (var index = 0; index < keys.Length; index++)
        {
            if (!start.HasProperty(index) || !end.HasProperty(index)) continue;
            var finish = end[index];
            if (Math.Abs(start[index] - finish) < 1e-9) continue;
            commands.Add(new EditPropertyCommand(
                _workspace.Document, node, keys[index], finish));
        }
    }

    /// <summary>
    /// Renders the preview sphere for a committed Material asset through the
    /// frame source (op 100). Returns false — and no data — on hosts without
    /// the op or when the asset cannot bind; the asset panel then keeps its
    /// text-only preview instead of a fabricated thumbnail. Bitmap creation
    /// stays in the view layer, which owns the render interface.
    /// </summary>
    public bool TryRenderMaterialPreview(string relativePath,
        out MaterialPreviewData? preview, double yawDegrees = 0d)
    {
        preview = null;
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsMaterialPreview ||
            string.IsNullOrWhiteSpace(relativePath) ||
            !double.IsFinite(yawDegrees))
            return false;
        if (!source.TryRenderMaterialPreview(
                relativePath, out var width, out var height, out var rgba,
                (float)yawDegrees))
            return false;
        preview = new MaterialPreviewData(width, height, rgba);
        return true;
    }

    /// <summary>
    /// Flips bottom-up GL rows into top-down order. Pure byte work so the
    /// row order can be regression-tested without a render interface.
    /// Returns an empty array for empty or undersized payloads instead of
    /// guessing dimensions.
    /// </summary>
    public static byte[] FlipRowsRgba(int width, int height, byte[] rgba)
    {
        if (width <= 0 || height <= 0 || rgba is null ||
            rgba.Length < (long)width * height * 4)
            return Array.Empty<byte>();

        var flipped = new byte[width * height * 4];
        var rowBytes = width * 4;
        for (var y = 0; y < height; y++)
        {
            Array.Copy(rgba, (height - 1 - y) * rowBytes,
                flipped, y * rowBytes, rowBytes);
        }
        return flipped;
    }

    /// <summary>
    /// Converts bottom-up RGBA rows (GL readback order) into a top-down
    /// bitmap. Returns null for empty or undersized payloads. Call from the
    /// UI thread in the real application, where the render interface exists.
    /// </summary>
    public static Bitmap? CreatePreviewBitmap(int width, int height, byte[] rgba)
    {
        var flipped = FlipRowsRgba(width, height, rgba);
        if (flipped.Length == 0)
            return null;

        var bitmap = new WriteableBitmap(
            new PixelSize(width, height),
            new Avalonia.Vector(96d, 96d),
            PixelFormat.Rgba8888,
            AlphaFormat.Unpremul);
        var rowBytes = width * 4;
        using (var framebuffer = bitmap.Lock())
        {
            if (framebuffer.RowBytes == rowBytes)
            {
                Marshal.Copy(flipped, 0, framebuffer.Address, flipped.Length);
            }
            else
            {
                for (var y = 0; y < height; y++)
                {
                    Marshal.Copy(
                        flipped, y * rowBytes,
                        framebuffer.Address + y * framebuffer.RowBytes,
                        rowBytes);
                }
            }
        }
        return bitmap;
    }

    /// <summary>
    /// Adopts the native IBL state. Native is authoritative because the bake is
    /// global to the engine host; UI state must not overwrite it on attach.
    /// </summary>
    public void RefreshEnvironmentState()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsIBL)
            return;
        if (!source.TryGetEnvironmentState(out var state))
            return;

        Set(ref _iblEnabled, state.Enabled, nameof(IblEnabled));
        var status = state.Active
            ? NovaStrings.Get("viewport.lighting.ibl.active")
            : state.Enabled
                ? NovaStrings.Get("viewport.lighting.ibl.unavailable")
                : NovaStrings.Get("viewport.lighting.ibl.disabled");
        if (Set(ref _iblStatus, status, nameof(IblStatus)))
            Raise(nameof(HasIblStatus));
        var previousSource = _iblSourcePath;
        Set(ref _iblSourcePath, state.SourcePath ?? string.Empty,
            nameof(IblSourcePath));
        // The draft follows the native source until the user edits it; a
        // diverged draft (an unsaved new path) is never clobbered by a
        // state refresh.
        if (string.Equals(_iblSourceDraft, previousSource, StringComparison.Ordinal)
            || string.IsNullOrEmpty(_iblSourceDraft))
        {
            IblSourceDraft = _iblSourcePath;
        }
        Raise(nameof(CanSetIblSource));
    }

    public string ProjectionLabel => Orthographic
        ? NovaStrings.Get("viewport.projection.ortho")
        : NovaStrings.Get("viewport.projection.perspective");

    /// <summary>
    /// Quick shading switch used by the chrome button and Shift+Z. It cycles
    /// only modes the renderer actually produces; any diagnostic or PBR channel
    /// snaps back to Shaded first, then advances through the common trio.
    /// </summary>
    public void CycleShading()
    {
        if (!Capabilities.SupportsRenderModes)
            return;
        var next = _renderMode switch
        {
            "Shaded" => "Wireframe",
            "Wireframe" => "Unlit",
            _ => "Shaded",
        };
        RenderMode = next;
        SetDelta(NovaStrings.Format("viewport.shading.current", next));
    }

    public bool SupportsViewMode => Capabilities.SupportsRenderModes;

    public bool SupportsDrawCalls => Capabilities.SupportsDrawCallStats;

    /// <summary>v1.43: op-94 triangle/vertex counters are available.</summary>
    public bool SupportsRenderStats => Capabilities.SupportsRenderStats;

    public bool SupportsCameraState => Capabilities.SupportsCameraState;

    public bool SupportsGizmoState => Capabilities.SupportsGizmoState;

    public bool SupportsSceneSelectionMapping => _workspace.SceneProjection is not null;

    public bool SupportsFlySpeed => Capabilities.SupportsFlySpeed;

    public bool SupportsViewportLayout => Capabilities.SupportsViewportLayout;

    /// <summary>v1.40: the host accepts columns/rows layout ids.</summary>
    public bool SupportsTwoPaneLayout => Capabilities.SupportsTwoPaneLayout;

    /// <summary>True when the current layout composes more than one pane.</summary>
    public bool IsMultiPane => _layoutMode != ViewportPaneLayout.LayoutSingle;

    /// <summary>v1.40: the vertical splitter exists in quad and columns.</summary>
    public bool ShowsVerticalSplit =>
        _layoutMode is ViewportPaneLayout.LayoutQuad
            or ViewportPaneLayout.LayoutColumns;

    /// <summary>v1.40: the horizontal splitter exists in quad and rows.</summary>
    public bool ShowsHorizontalSplit =>
        _layoutMode is ViewportPaneLayout.LayoutQuad
            or ViewportPaneLayout.LayoutRows;

    /// <summary>
    /// v1.40: concrete presentation layout (0 single, 1 quad, 2 columns,
    /// 3 rows). Columns/rows stay gated on the host capability; requesting an
    /// unsupported id falls back to the nearest supported layout instead of
    /// writing a value the native export rejects.
    /// </summary>
    public int ViewportLayoutMode
    {
        get => _layoutMode;
        set
        {
            var requested = Math.Clamp(value, ViewportPaneLayout.LayoutSingle,
                ViewportPaneLayout.LayoutRows);
            if (requested is ViewportPaneLayout.LayoutColumns
                    or ViewportPaneLayout.LayoutRows
                && !SupportsTwoPaneLayout)
            {
                requested = ViewportPaneLayout.LayoutQuad;
            }
            if (requested != ViewportPaneLayout.LayoutSingle
                && !SupportsViewportLayout)
            {
                requested = ViewportPaneLayout.LayoutSingle;
            }
            if (!Set(ref _layoutMode, requested, nameof(ViewportLayoutMode)))
                return;
            var maxSlot = MaxViewportSlot;
            if (_activeViewportSlot > maxSlot)
            {
                _activeViewportSlot = maxSlot;
                Raise(nameof(ActiveViewportSlot));
            }
            if (requested != ViewportPaneLayout.LayoutSingle)
            {
                // Passepartout is a single-pane overlay; a composed layout does
                // not have one unambiguous camera frame.
                ExitCameraView();
                SeedLayoutCameras();
            }
            Raise(nameof(QuadView));
            Raise(nameof(IsMultiPane));
            Raise(nameof(ShowsVerticalSplit));
            Raise(nameof(ShowsHorizontalSplit));
            Raise(nameof(ViewportLayoutLabel));
            Raise(nameof(ActiveViewportSlots));
            PushViewportLayout();
            PushViewportSplit();
            RefreshCameraSnapshot();
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>v1.34: compatibility alias for the quad layout.</summary>
    public bool QuadView
    {
        get => _layoutMode == ViewportPaneLayout.LayoutQuad;
        set
        {
            if (value)
            {
                ViewportLayoutMode = ViewportPaneLayout.LayoutQuad;
            }
            else if (_layoutMode == ViewportPaneLayout.LayoutQuad)
            {
                ViewportLayoutMode = ViewportPaneLayout.LayoutSingle;
            }
        }
    }

    public static string ViewportLayoutDisplayName(int mode)
        => mode switch
        {
            ViewportPaneLayout.LayoutQuad =>
                NovaStrings.Get("viewport.layout.quad"),
            ViewportPaneLayout.LayoutColumns =>
                NovaStrings.Get("viewport.layout.columns"),
            ViewportPaneLayout.LayoutRows =>
                NovaStrings.Get("viewport.layout.rows"),
            _ => NovaStrings.Get("viewport.layout.single"),
        };

    public string ViewportLayoutLabel =>
        ViewportLayoutDisplayName(_layoutMode);

    /// <summary>
    /// Presentation menu entries. Every entry is real for the frozen M2 ABI;
    /// the v1.40 two-pane ids stay hidden unless the host advertises them.
    /// </summary>
    public IReadOnlyList<int> ViewportLayoutModes =>
        !SupportsViewportLayout ? [ViewportPaneLayout.LayoutSingle]
        : SupportsTwoPaneLayout
            ? [
                ViewportPaneLayout.LayoutSingle,
                ViewportPaneLayout.LayoutQuad,
                ViewportPaneLayout.LayoutColumns,
                ViewportPaneLayout.LayoutRows,
              ]
            : [ViewportPaneLayout.LayoutSingle, ViewportPaneLayout.LayoutQuad];

    /// <summary>
    /// v1.34: pane that receives camera navigation. 1 is top-left, 2 top-right,
    /// 3 bottom-left, 4 bottom-right. Slot 1 aliases the live camera.
    /// </summary>
    public int ActiveViewportSlot
    {
        get => _activeViewportSlot;
        set
        {
            var clamped = Math.Clamp(value, 1, MaxViewportSlot);
            if (!Set(ref _activeViewportSlot, clamped))
                return;
            PushViewportLayout();
            RefreshCameraSnapshot();
            PersistWorkspaceViewportState();
        }
    }

    public const int ViewportSlotCount = 4;

    private int MaxViewportSlot =>
        _layoutMode is ViewportPaneLayout.LayoutColumns
            or ViewportPaneLayout.LayoutRows
            ? 2
            : ViewportSlotCount;

    public IReadOnlyList<int> ActiveViewportSlots =>
        MaxViewportSlot == 2 ? [1, 2] : [1, 2, 3, 4];

    /// <summary>v1.35: the native host exposes asymmetric split exports.</summary>
    public bool SupportsViewportSplit => Capabilities.SupportsViewportSplit;

    /// <summary>
    /// v1.35: width fraction of the vertical quad splitter, clamped to the
    /// native 0.1..0.9 contract.
    /// </summary>
    public double QuadSplitX
    {
        get => _quadSplitX;
        set => SetSplitRatio(ref _quadSplitX, value, nameof(QuadSplitX));
    }

    /// <summary>v1.35: height fraction of the horizontal quad splitter.</summary>
    public double QuadSplitY
    {
        get => _quadSplitY;
        set => SetSplitRatio(ref _quadSplitY, value, nameof(QuadSplitY));
    }

    private void SetSplitRatio(ref double field, double value, string propertyName)
    {
        var clamped = double.IsFinite(value)
            ? Math.Clamp(value, ViewportPaneLayout.MinSplit, ViewportPaneLayout.MaxSplit)
            : 0.5d;
        if (!Set(ref field, clamped, propertyName))
            return;
        PushViewportSplit();
        PersistWorkspaceViewportState();
    }

    private void PushViewportSplit()
    {
        if (!SupportsViewportSplit ||
            _workspace.ViewportFrameSource is not { } source)
        {
            return;
        }
        source.TrySetViewportSplit((float)_quadSplitX, (float)_quadSplitY);
    }

    private void PushViewportLayout()
    {
        if (!SupportsViewportLayout ||
            _workspace.ViewportFrameSource is not { } source)
        {
            return;
        }
        source.TrySetViewportLayoutMode(_layoutMode, _activeViewportSlot);
    }

    /// <summary>
    /// Seeds panes with standard views the first time a composed layout is
    /// enabled. Quad gets Top/Front/Right on slots 2..4; two-pane layouts copy
    /// the live framing into slot 2. Only the first activation seeds, so a
    /// user-modified pane survives toggling the layout off and on again.
    /// </summary>
    private void SeedLayoutCameras()
    {
        if (_quadViewSeeded ||
            !SupportsViewportLayout ||
            _workspace.ViewportFrameSource is not { } source)
        {
            return;
        }
        if (!source.TryGetCameraSnapshot(out var live) || live.FieldOfView <= 0f)
            return;
        _quadViewSeeded = true;
        if (_layoutMode != ViewportPaneLayout.LayoutQuad)
        {
            source.TrySetViewportCameraSnapshot(2, live);
            return;
        }
        var ortho = ViewportCameraState.ProjectionOrthographic;
        // Angles match SceneViewportViewModel.SetCameraAxis so the seeded panes
        // read as the same Top / Front / Right standard views as Numpad 7/1/3.
        source.TrySetViewportCameraSnapshot(2, live with
        {
            Projection = ortho,
            Yaw = 0f,
            Pitch = -89.9f,
            Roll = 0f,
        });
        source.TrySetViewportCameraSnapshot(3, live with
        {
            Projection = ortho,
            Yaw = 0f,
            Pitch = 0f,
            Roll = 0f,
        });
        source.TrySetViewportCameraSnapshot(4, live with
        {
            Projection = ortho,
            Yaw = 90f,
            Pitch = 0f,
            Roll = 0f,
        });
    }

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
            source.SetGrid(
                _gridVisible, _gridCellSize, _gridOpacity, (int)_gridPlane);
        if (source.Capabilities.SupportsOverlays)
            ApplyOverlayStyle();
        // v1.47: rebuild the bone picker from this host and re-send the saved
        // filter so a restored workspace keeps the same weights view.
        RefreshWeightBoneChoices();
        PushWeightBone();
        PushGizmoState();
        if (source.Capabilities.SupportsRenderModes)
            source.SetViewMode(SceneViewportRenderMode.ToViewMode(_renderMode));
        // v1.42: seed the host AO state so a saved workspace survives restart.
        ApplySSAO();
        // v1.44: adopt the engine-global IBL state instead of forcing the UI
        // default over a bake another viewport already configured.
        RefreshEnvironmentState();
        // v1.53: adopt the engine-global shadow state the same way.
        RefreshShadowState();
        // v1.56: adopt the engine-global scrub state the same way.
        RefreshAnimationScrubState();
        // v1.58: adopt the engine-global transport state the same way.
        RefreshAnimationTransportState();
        RefreshAnimationClips();
        Raise(nameof(SupportsAnimationClipSelection));
        Raise(nameof(SupportsAnimationTransport));
        Raise(nameof(SupportsAnimationScrub));
        Raise(nameof(SupportsRenderedView));
        Raise(nameof(SupportsShadow));
        Raise(nameof(SupportsIBLSource));
        Raise(nameof(CanSetIblSource));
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
        if (SupportsViewportLayout)
        {
            // Adopt the host layout when the native side already has one (for
            // example after a panel rebuild) instead of forcing single view.
            if (source.TryGetViewportLayoutMode(out var mode, out var slot))
            {
                var adopted = mode;
                if (adopted is ViewportPaneLayout.LayoutColumns
                        or ViewportPaneLayout.LayoutRows
                    && !SupportsTwoPaneLayout)
                {
                    adopted = ViewportPaneLayout.LayoutQuad;
                }
                if (_layoutMode != adopted)
                {
                    _layoutMode = adopted;
                    Raise(nameof(ViewportLayoutMode));
                    Raise(nameof(QuadView));
                    Raise(nameof(IsMultiPane));
                    Raise(nameof(ShowsVerticalSplit));
                    Raise(nameof(ShowsHorizontalSplit));
                    Raise(nameof(ViewportLayoutLabel));
                    Raise(nameof(ActiveViewportSlots));
                }
                slot = Math.Clamp(slot, 1, MaxViewportSlot);
                if (_activeViewportSlot != slot)
                {
                    _activeViewportSlot = slot;
                    Raise(nameof(ActiveViewportSlot));
                }
            }
            if (IsMultiPane)
                SeedLayoutCameras();
            PushViewportLayout();
            if (SupportsViewportSplit)
            {
                // Adopt the native ratios when the host already has them (for
                // example after a panel rebuild), else seed the host with the
                // managed default so the splitter cannot drift from the panes.
                if (source.TryGetViewportSplit(out var splitX, out var splitY))
                {
                    var adoptedX = double.IsFinite(splitX)
                        ? Math.Clamp(splitX, ViewportPaneLayout.MinSplit,
                            ViewportPaneLayout.MaxSplit)
                        : 0.5d;
                    var adoptedY = double.IsFinite(splitY)
                        ? Math.Clamp(splitY, ViewportPaneLayout.MinSplit,
                            ViewportPaneLayout.MaxSplit)
                        : 0.5d;
                    if (Math.Abs(_quadSplitX - adoptedX) > 1e-4)
                    {
                        _quadSplitX = adoptedX;
                        Raise(nameof(QuadSplitX));
                    }
                    if (Math.Abs(_quadSplitY - adoptedY) > 1e-4)
                    {
                        _quadSplitY = adoptedY;
                        Raise(nameof(QuadSplitY));
                    }
                }
                else
                {
                    PushViewportSplit();
                }
            }
        }
        Raise(nameof(CanShowPictureInPicture));
        Raise(nameof(NavigationHintsVisible));
        RefreshCameraSnapshot();
    }

    private void PushGizmoState()
    {
        if (_workspace.ViewportFrameSource is not { } source ||
            !source.Capabilities.SupportsGizmoState)
        {
            return;
        }

        // Scale is always oriented on the primary's local axes, matching the
        // managed transform math. Move/Rotate follow the World/Local/View
        // toggle; View uses the editor camera basis.
        var local = SceneViewportGizmoPolicy.UsesLocalAxes(Tool, Space);
        var view = SceneViewportGizmoPolicy.UsesViewAxes(Tool, Space);
        var primaryPivot = PivotMode is SceneViewportPivotMode.Active
            or SceneViewportPivotMode.Individual;
        var cursorPivot = PivotMode == SceneViewportPivotMode.Cursor;
        var gizmoCursor = CursorPosition;
        if (PivotMode == SceneViewportPivotMode.Bounds &&
            TryGetSelectionBoundsCenter(out var boundsCenter))
        {
            // The native cursor-pivot channel is the only explicit pivot the
            // frozen ABI exposes. Reusing it keeps the drawn gizmo on the same
            // AABB center as the managed hit test without adding an op.
            gizmoCursor = boundsCenter;
            cursorPivot = true;
        }
        GizmoBasis? gimbal = null;
        if (SceneViewportGizmoPolicy.UsesNormalAxes(Tool, Space) &&
            NormalOrientationNormal is { } surfaceNormal)
        {
            gimbal = TransformGizmoMath.NormalBasis(surfaceNormal);
        }
        else if (SceneViewportGizmoPolicy.UsesGimbalAxes(Tool, Space) &&
            _workspace.Selection.SelectedId is { } selectedId &&
            _workspace.Document.Find(selectedId) is { } primaryNode)
        {
            gimbal = TransformGizmoMath.GimbalBasis(primaryNode);
        }
        source.SetGizmoCursor(gizmoCursor);
        source.SetGizmoBasis(gimbal);
        source.SetGizmoState((int)Tool, local, view, primaryPivot, cursorPivot);
    }

    /// <summary>
    /// Mesh vertex bounds are available only when a scanned asset catalog is
    /// attached. The provider is recreated if the workspace swaps catalogs, so
    /// its cache never outlives the files it was built from.
    /// </summary>
    private IMeshBoundsProvider? MeshBoundsProvider
    {
        get
        {
            var catalog = _workspace.AssetCatalog;
            if (catalog is null || !catalog.HasRoot)
                return null;
            if (!ReferenceEquals(_meshBoundsCatalog, catalog))
            {
                _meshBoundsCatalog = catalog;
                _meshBoundsProvider = new AssetMeshBoundsProvider(catalog);
            }
            return _meshBoundsProvider;
        }
    }

    /// <summary>
    /// Selection AABB with real mesh vertex extents when the mesh asset can be
    /// resolved; falls back to component metadata for arbitrary/non-OBJ assets.
    /// </summary>
    public bool TryComputeSelectionBounds(IEnumerable<SceneNode> nodes,
        out Vector3 min, out Vector3 max)
        => SelectionBounds.TryCompute(nodes, out min, out max, MeshBoundsProvider);

    public bool TryComputeNodeBounds(SceneNode node, out Vector3 min,
        out Vector3 max)
        => SelectionBounds.TryComputeNode(node, out min, out max,
            MeshBoundsProvider);

    private bool TryGetSelectionBoundsCenter(out Vector3 center)
    {
        center = Vector3.Zero;
        var nodes = _workspace.Selection.SelectedIds
            .Select(_workspace.Document.Find)
            .Where(node => node is not null &&
                !ReferenceEquals(node, _workspace.Document.Root))
            .Select(node => node!)
            .ToArray();
        if (nodes.Length == 0 ||
            !TryComputeSelectionBounds(nodes, out var min, out var max))
            return false;
        center = SelectionBounds.Center(min, max);
        return true;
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

        if (!TryReadActiveCamera(out var camera))
            return;

        // Mouse orbit is owned by the native camera, so auto perspective has to
        // observe the orientation change here instead of inside an input hook.
        // A transition or the first attach is not user orbit intent.
        if (_cameraSyncInitialized && !_cameraTransition.IsActive &&
            ViewportAutoPerspective.DidOrbit(
                _cameraYaw, _cameraPitch, camera.Yaw, camera.Pitch) &&
            ViewportAutoPerspective.ShouldSwitchToPerspective(
                _autoPerspective, camera.IsOrthographic,
                camera.Yaw, camera.Pitch) &&
            TryWriteActiveCamera(camera.WithProjection(
                ViewportCameraState.ProjectionPerspective)))
        {
            camera = camera.WithProjection(
                ViewportCameraState.ProjectionPerspective);
        }

        CameraYaw = camera.Yaw;
        CameraPitch = camera.Pitch;
        Set(ref _cameraRoll, camera.Roll, nameof(CameraRoll));
        CameraDistance = camera.Distance > 0f ? camera.Distance : _cameraDistance;
        _orthographicSize = camera.OrthographicSize > 0f
            ? camera.OrthographicSize
            : _orthographicSize;
        Raise(nameof(OrthographicSize));
        if (Math.Abs(_fieldOfView - camera.FieldOfView) > 1e-3f)
            _fieldOfView = camera.FieldOfView;
        if (_orthographic != camera.IsOrthographic)
            _orthographic = camera.IsOrthographic;
        if (TryReadActiveCameraSnapshot(out var snapshot))
        {
            _nearPlane = snapshot.NearPlane > 0f ? snapshot.NearPlane : _nearPlane;
            _farPlane = snapshot.FarPlane > _nearPlane ? snapshot.FarPlane : _farPlane;
            Raise(nameof(NearPlane));
            Raise(nameof(FarPlane));
        }
        _cameraSyncInitialized = true;
        Raise(nameof(FieldOfView));
        Raise(nameof(Orthographic));
        Raise(nameof(ProjectionLabel));
    }

    private void WriteClipPlanes(float near, float far)
    {
        if (!TryReadActiveCameraSnapshot(out var current))
            return;

        var next = current with { NearPlane = near, FarPlane = far };
        TryWriteActiveCameraSnapshot(next);
    }

    /// <summary>
    /// The numpad hint strip only advertises bindings that can actually fire:
    /// the viewport must hold keyboard focus and the host must expose camera
    /// state. Offline viewports stay silent instead of advertising dead keys.
    /// </summary>
    public bool NavigationHintsVisible =>
        _showNavigationHints && _navigationHintsFocused &&
        Capabilities.SupportsCameraState;

    /// <summary>User preference for the numpad hint strip in the status bar.</summary>
    public bool ShowNavigationHints
    {
        get => _showNavigationHints;
        set
        {
            if (!Set(ref _showNavigationHints, value))
                return;
            Raise(nameof(NavigationHintsVisible));
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>
    /// Called by the panel when keyboard focus enters or leaves the canvas. The
    /// numpad bindings are only armed while the canvas owns focus, so the hint
    /// strip follows the same gate instead of promising inert shortcuts.
    /// </summary>
    public void SetNavigationHintsFocused(bool focused)
    {
        if (_navigationHintsFocused == focused)
            return;
        _navigationHintsFocused = focused;
        Raise(nameof(NavigationHintsVisible));
    }

    public SceneViewportOverlayLayout Layout { get; private set; }

    public string FpsText => _fpsText;

    public string FrameTimeText => _frameTimeText;

    public string DrawCallsText => _drawCallsText;

    public string TrianglesText => _trianglesText;

    public string VerticesText => _verticesText;

    /// <summary>
    /// Scene object count from the presented frame, falling back to the managed
    /// document when no native frame is available so the readout stays honest.
    /// </summary>
    public string ObjectsText =>
        (_nativeEntityCount ?? CountSceneObjects())
        .ToString(CultureInfo.InvariantCulture);

    /// <summary>Live selection count from the managed selection service.</summary>
    public string SelectedText =>
        _workspace.Selection.SelectedIds.Count.ToString(CultureInfo.InvariantCulture);

    /// <summary>Combined "N objects · M selected" readout for the stats capsule.</summary>
    public string SceneCountsText =>
        NovaStrings.Format("viewport.readout.counts", ObjectsText, SelectedText);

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

    public void UpdateMetrics(double frameSeconds, int? drawCalls,
        ViewportRenderStats? renderStats = null, int? entityCount = null)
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
        _trianglesText = renderStats is { } triangles
            ? triangles.Triangles.ToString(System.Globalization.CultureInfo.InvariantCulture)
            : "—";
        _verticesText = renderStats is { } vertices
            ? vertices.Vertices.ToString(System.Globalization.CultureInfo.InvariantCulture)
            : "—";
        _nativeEntityCount = entityCount;

        Raise(nameof(FpsText));
        Raise(nameof(FrameTimeText));
        Raise(nameof(DrawCallsText));
        Raise(nameof(TrianglesText));
        Raise(nameof(VerticesText));
        Raise(nameof(ObjectsText));
        Raise(nameof(SelectedText));
        Raise(nameof(SceneCountsText));
    }

    /// <summary>
    /// Managed node count used when no presented frame carries the native
    /// entity count (offline viewport). The synthetic document root is not a
    /// projected entity, so it is excluded just like the serializer does.
    /// </summary>
    private int CountSceneObjects()
    {
        var count = 0;
        foreach (var _ in _workspace.Document.Root.Descendants())
            ++count;
        return count;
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

    public void CycleSpace() => Space = Space switch
    {
        SceneViewportSpace.World => SceneViewportSpace.Local,
        SceneViewportSpace.Local => SceneViewportSpace.View,
        SceneViewportSpace.View => SceneViewportSpace.Gimbal,
        SceneViewportSpace.Gimbal => SceneViewportSpace.Normal,
        _ => SceneViewportSpace.World,
    };

    public void SetTool(SceneViewportTool tool)
    {
        // Only used when the backend actually has a gizmo op; otherwise the
        // chrome is disabled and the local state must not pretend otherwise.
        Tool = tool != SceneViewportTool.Select && !Capabilities.SupportsGizmoState
            ? SceneViewportTool.Select
            : tool;
    }

    public void ToggleSnap() => SnapEnabled = !SnapEnabled;

    /// <summary>
    /// Frames the current selection. The focus point stays on a single selected
    /// node (so an object does not jump when selected); distance is derived
    /// from the selection extent instead of the old fixed eight units.
    /// </summary>
    public bool FocusSelected()
    {
        if (_workspace.ViewportFrameSource is not { } source ||
            !source.Capabilities.SupportsCameraState)
        {
            return false;
        }

        var selected = _workspace.Selection.SelectedIds
            .Select(_workspace.Document.Find)
            .Where(node => node is not null && !ReferenceEquals(node, _workspace.Document.Root))
            .Select(node => node!)
            .ToArray();
        return selected.Length > 0 && TryFocusNodes(source, selected, includeDescendants: true);
    }

    /// <summary>Frames every editable node in the scene.</summary>
    public bool FrameAll()
    {
        if (_workspace.ViewportFrameSource is not { } source ||
            !source.Capabilities.SupportsCameraState)
        {
            return false;
        }

        var nodes = _workspace.Document.AllNodes()
            .Where(node => !ReferenceEquals(node, _workspace.Document.Root))
            .ToArray();
        return nodes.Length > 0 && TryFocusNodes(source, nodes, includeDescendants: false);
    }

    /// <summary>
    /// Resolves the world transform a drop would use at a viewport point,
    /// including the active snap mode and the 3D-cursor fallback. The drag
    /// preview projects this same point so it cannot promise a different
    /// landing spot than the real drop.
    /// </summary>
    public bool TryResolvePreviewPlacement(double x, double y,
        double renderScale, out Vector3 position, out Vector3 rotation)
    {
        var placement = ResolvePlacement(x, y, renderScale);
        position = placement.Position;
        rotation = placement.Rotation;
        return placement.UsedSurface;
    }

    /// <summary>
    /// Creates a root entity at the surface under a viewport point. Backends
    /// without a CPU ray hit fall back to the authored 3D cursor so the action
    /// never invents a depth or silently fails.
    /// </summary>
    public bool PlaceEntityAt(double x, double y, double renderScale)
    {
        if (!_workspace.CanEditScene)
            return false;

        var placement = ResolvePlacement(x, y, renderScale);
        var result = _workspace.AddEntity(
            position: placement.Position, rotation: placement.Rotation,
            parentId: _workspace.Document.Root.Id);
        return CompletePlacement(result, placement.UsedSurface);
    }

    /// <summary>
    /// Drops an asset into the viewport: creates a new root entity carrying the
    /// asset at the surface under the drop point (or the 3D cursor fallback).
    /// </summary>
    public bool PlaceAssetAt(string relativePath, double x, double y,
        double renderScale)
    {
        if (!_workspace.CanEditScene)
            return false;

        var placement = ResolvePlacement(x, y, renderScale);
        // A prefab asset is a subtree, not a component contract: instantiate it
        // through the prefab catalog and seed the instance transform. Everything
        // else keeps the entity-from-component route.
        var result = _workspace.CanInstantiatePrefabAsset(relativePath)
            ? _workspace.InstantiatePrefabFromAsset(
                relativePath, parentId: _workspace.Document.Root.Id,
                position: placement.Position, rotation: placement.Rotation)
            : _workspace.AddEntityFromAsset(
                relativePath, parentId: _workspace.Document.Root.Id,
                position: placement.Position, rotation: placement.Rotation);
        return CompletePlacement(result, placement.UsedSurface);
    }

    /// <summary>
    /// True when dropping <paramref name="relativePath"/> at a viewport point
    /// is a valid action. A Material override binds to the Mesh entity under
    /// the pointer (it never creates a standalone entity); every other asset
    /// keeps the create-at-surface rule.
    /// </summary>
    public bool CanDropAssetAt(string relativePath, double x, double y,
        double renderScale)
    {
        if (!_workspace.CanEditScene)
            return false;
        if (!IsMaterialAsset(relativePath))
            return _workspace.CanPlaceAsset(relativePath);

        return TryResolveDropTarget(x, y, renderScale, out var nodeId)
            && _workspace.Document.Find(nodeId) is { } node
            && node.HasComponent(SceneComponentTypes.Mesh);
    }

    /// <summary>
    /// Drops an asset into the viewport. A Material replaces the Mesh entity's
    /// override under the pointer in one undo entry (the same routing as the
    /// Hierarchy drop); every other asset creates a new root entity at the
    /// surface hit.
    /// </summary>
    public bool DropAssetAt(string relativePath, double x, double y,
        double renderScale)
    {
        if (!IsMaterialAsset(relativePath))
        {
            return CanDropAssetAt(relativePath, x, y, renderScale)
                && PlaceAssetAt(relativePath, x, y, renderScale);
        }

        if (!_workspace.CanEditScene)
            return false;

        if (!TryResolveDropTarget(x, y, renderScale, out var nodeId)
            || _workspace.Document.Find(nodeId) is not { } node
            || !node.HasComponent(SceneComponentTypes.Mesh))
        {
            SetDelta(NovaStrings.Get("viewport.drop.material-needs-mesh"));
            return false;
        }

        var result = _workspace.AssignMaterialAsset(nodeId, relativePath);
        if (!result.Success)
        {
            SetDelta(result.Message ?? string.Empty);
            return false;
        }

        SetDelta(NovaStrings.Format(
            "viewport.drop.material-assigned",
            Path.GetFileName(relativePath), node.Name));
        return true;
    }

    /// <summary>
    /// True when the asset kind is an assign-only Material override. The
    /// viewport uses this to skip the placement ring: the drop replaces a Mesh
    /// entity's material instead of creating an entity at a surface point.
    /// </summary>
    public static bool IsMaterialAsset(string relativePath)
        => AssetCatalog.Classify(relativePath) == AssetKind.Material;

    /// <summary>
    /// Resolves the managed node under a viewport point through the native
    /// pick detail and the projection identity map. No pick, no projection or
    /// an unmapped native id all fail instead of guessing a target.
    /// </summary>
    private bool TryResolveDropTarget(double x, double y, double renderScale,
        out UiId nodeId)
    {
        nodeId = default;
        if (_workspace.ViewportFrameSource is not { } source
            || !source.Capabilities.SupportsPick)
        {
            return false;
        }

        var pixelX = (float)(x * renderScale);
        var pixelY = (float)(y * renderScale);
        if (!source.TryGetViewportPickDetail(pixelX, pixelY, out var detail)
            || !detail.Valid)
        {
            return false;
        }

        return _workspace.SceneProjection is { } projection
            && projection.TryGetManagedId(detail.NativeEntityId, out nodeId)
            && !nodeId.IsEmpty;
    }

    private readonly record struct Placement(
        Vector3 Position, Vector3 Rotation, bool UsedSurface);

    /// <summary>
    /// Resolves a DIP point to a world placement. The native ray-cast consumes
    /// full-framebuffer pixels and selects the quad pane itself, so the same
    /// conversion works for a single view and every quad pane. A hit also yields
    /// an up axis aligned to the surface normal.
    /// </summary>
    private Placement ResolvePlacement(double x, double y, double renderScale)
    {
        var pixelX = (float)(x * renderScale);
        var pixelY = (float)(y * renderScale);
        if (_workspace.ViewportFrameSource is { } source
            && TryResolveSurfacePoint(source, pixelX, pixelY,
                out var position, out var normal))
        {
            return new Placement(
                position, TransformGizmoMath.AlignmentEuler(normal),
                UsedSurface: true);
        }

        return new Placement(CursorPosition, Vector3.Zero, UsedSurface: false);
    }

    /// <summary>
    /// Resolves a framebuffer pixel to the surface point and normal, honoring
    /// the same snap targets as the ruler/gizmo. Returns false when the backend
    /// cannot pick or the ray hits no geometry.
    /// </summary>
    private bool TryResolveSurfacePoint(IViewportFrameSource source,
        float pixelX, float pixelY, out Vector3 position, out Vector3 normal)
    {
        position = default;
        normal = default;
        if (!source.TryGetViewportPickDetail(pixelX, pixelY, out var detail)
            || !detail.Valid)
        {
            return false;
        }

        position = new Vector3(detail.HitX, detail.HitY, detail.HitZ);
        normal = new Vector3(detail.NormalX, detail.NormalY, detail.NormalZ);
        // Vertex/edge/face targets and the absolute grid move the placed point;
        // surface and incremental modes leave the real hit point unchanged.
        if (SnapEnabled
            && source.TryGetViewportSnapDetail(pixelX, pixelY, out var snap)
            && snap.Valid)
        {
            position = TransformGizmoMath.SnapPickPoint(
                position,
                new Vector3(snap.VertexX, snap.VertexY, snap.VertexZ),
                new Vector3(snap.FaceX, snap.FaceY, snap.FaceZ),
                new Vector3(snap.EdgeAX, snap.EdgeAY, snap.EdgeAZ),
                new Vector3(snap.EdgeBX, snap.EdgeBY, snap.EdgeBZ),
                SnapMode, SnapStep);
        }
        return true;
    }

    private bool CompletePlacement(CommandResult result, bool usedSurface)
    {
        if (!result.Success)
        {
            SetDelta(result.Message ?? string.Empty);
            return false;
        }

        // A live host that can ray-cast but hit no surface (sky/background)
        // places at the 3D cursor; say so instead of implying geometry landed
        // under the click.
        if (!usedSurface &&
            _workspace.ViewportFrameSource?.Capabilities.SupportsPick == true)
        {
            SetDelta(NovaStrings.Get("viewport.place.cursor-fallback"));
        }
        return true;
    }

    /// <summary>
    /// Moves the scene 3D cursor to the surface under a viewport point. The
    /// cursor is authoring state, not a scene edit, so this is intentionally not
    /// part of the undo stack; a no-hit reports instead of inventing depth.
    /// </summary>
    public bool SetCursorAt(double x, double y, double renderScale)
    {
        if (_workspace.ViewportFrameSource is not { } source
            || !source.Capabilities.SupportsPick)
        {
            return false;
        }

        if (!TryResolveSurfacePoint(source,
                (float)(x * renderScale), (float)(y * renderScale),
                out var position, out _))
        {
            SetDelta(NovaStrings.Get("viewport.cursor.no-hit"));
            return false;
        }

        CursorX = position.X;
        CursorY = position.Y;
        CursorZ = position.Z;
        SetDelta(NovaStrings.Format(
            "viewport.cursor.set", position.X, position.Y, position.Z));
        return true;
    }

    private bool TryFocusNodes(
        IViewportFrameSource source,
        IReadOnlyList<SceneNode> roots,
        bool includeDescendants)
    {
        var nodes = roots
            .SelectMany(node => includeDescendants
                ? new[] { node }.Concat(node.Descendants())
                : new[] { node })
            .Distinct()
            .ToArray();
        if (nodes.Length == 0)
            return false;

        ExitCameraView();
        if (!TryComputeSelectionBounds(nodes, out var min, out var max))
            return false;

        // For a single selected root, keep its own origin as the focus (the
        // old behavior); the radius accounts for the real component extents.
        var singleRoot = roots.Count == 1
            ? TransformGizmoMath.WorldTransform(roots[0])
            : default;
        var center = roots.Count == 1
            ? singleRoot.Position
            : SelectionBounds.Center(min, max);
        var radius = SelectionBounds.Radius(min, max);

        var camera = TryReadActiveCamera(out var current)
            ? current
            : new ViewportCameraState(
                ViewportCameraState.ProjectionPerspective, 60f, 5f, 0f, 0f, 8f);
        var near = 0.1f;
        var far = 1000f;
        if (TryReadActiveCameraSnapshot(out var previous))
        {
            near = previous.NearPlane;
            far = previous.FarPlane;
        }

        var halfFov = Math.Clamp(camera.FieldOfView, 20f, 120f) * 0.5f * MathF.PI / 180f;
        var distance = Math.Max(2f, radius / MathF.Tan(halfFov) * 1.6f);
        var orthographicSize = Math.Max(0.5f, radius * 1.6f);
        var snapshot = new ViewportCameraSnapshot(
            camera.Projection,
            center.X,
            center.Y,
            center.Z,
            camera.Yaw,
            camera.Pitch,
            distance,
            camera.FieldOfView,
            orthographicSize,
            near,
            far,
            camera.Roll);
        if (!ApplyCameraSnapshot(snapshot))
            return false;

        _orthographicSize = orthographicSize;
        CameraDistance = distance;
        Raise(nameof(OrthographicSize));
        RefreshCameraSnapshot();
        return true;
    }

    /// <summary>
    /// Aligns the editor view to the selected Camera node. The scene camera's
    /// local +Z is the view direction; focus is placed one camera-distance
    /// ahead so orbiting starts around the visible content.
    /// </summary>
    public bool AlignViewToSelectedCamera()
    {
        if (_workspace.ViewportFrameSource is not { } source ||
            !source.Capabilities.SupportsCameraState)
        {
            return false;
        }

        SceneNode? cameraNode = null;
        foreach (var id in _workspace.Selection.SelectedIds)
        {
            var node = _workspace.Document.Find(id);
            if (node is null)
                continue;
            if (node.Type == SceneComponentTypes.Camera ||
                node.HasComponent(SceneComponentTypes.Camera))
            {
                cameraNode = node;
                break;
            }
        }
        if (cameraNode is null)
        {
            SetDelta(NovaStrings.Get("viewport.camera-view.none"));
            return false;
        }

        var camera = TryReadActiveCamera(out var current)
            ? current
            : new ViewportCameraState(
                ViewportCameraState.ProjectionPerspective, 60f, 5f, 0f, 0f, 10f);
        var near = 0.1f;
        var far = 1000f;
        if (TryReadActiveCameraSnapshot(out var previous))
        {
            near = previous.NearPlane;
            far = previous.FarPlane;
        }
        // Camera View should reproduce the authored scene camera clip planes
        // instead of merely copying the editor navigation defaults.
        if (cameraNode.GetProperty("camera.near") is { } rawNear &&
            (float)Convert.ToDouble(rawNear) is var authoredNear &&
            float.IsFinite(authoredNear) && authoredNear > 0f)
        {
            near = authoredNear;
        }
        if (cameraNode.GetProperty("camera.far") is { } rawFar &&
            (float)Convert.ToDouble(rawFar) is var authoredFar &&
            float.IsFinite(authoredFar) && authoredFar > near)
        {
            far = authoredFar;
        }

        var fov = cameraNode.GetProperty("camera.fov") is { } rawFov
            ? (float)Convert.ToDouble(rawFov)
            : camera.FieldOfView;
        var distance = camera.Distance > 0.1f ? camera.Distance : 10f;
        var world = TransformGizmoMath.WorldTransform(cameraNode);
        if (!TransformGizmoMath.TryCameraView(
                world.Position, world.Rotation, distance, fov,
                out var focus, out var yaw, out var pitch, out var clampedFov))
        {
            SetDelta(NovaStrings.Get("viewport.camera-view.none"));
            return false;
        }

        var snapshot = new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionPerspective,
            focus.X, focus.Y, focus.Z,
            yaw, pitch, distance, clampedFov,
            camera.OrthographicSize, near, far, 0f);
        // Leaving camera view restores this snapshot only when the user toggles
        // camera view off explicitly; navigating away keeps the new view.
        if (!CameraViewActive && TryReadActiveCameraSnapshot(out var previousView))
            _cameraBeforeView = previousView;
        if (!ApplyCameraSnapshot(snapshot))
        {
            _cameraBeforeView = null;
            return false;
        }

        _cameraViewAspect = ReadCameraAspect(cameraNode);
        Raise(nameof(CameraViewAspect));
        CameraViewActive = true;
        _orthographic = false;
        CameraYaw = yaw;
        CameraPitch = pitch;
        CameraDistance = distance;
        Raise(nameof(Orthographic));
        Raise(nameof(ProjectionLabel));
        RefreshCameraSnapshot();
        SetDelta(NovaStrings.Format(
            "viewport.camera-view.done", cameraNode.Name));
        return true;
    }

    /// <summary>
    /// NumPad 0 camera-view toggle. Entering aligns the view to the selected
    /// camera and enables the Passepartout frame; toggling off restores the
    /// camera snapshot captured on entry.
    /// </summary>
    public bool ToggleCameraView()
    {
        if (CameraViewActive)
        {
            ExitCameraView(restorePrevious: true);
            SetDelta(NovaStrings.Get("viewport.camera-view.exit"));
            return true;
        }
        return AlignViewToSelectedCamera();
    }

    /// <summary>
    /// Leaves camera view. Navigation uses <paramref name="restorePrevious"/>
    /// false so the user's orbit/zoom is not undone; the NumPad toggle passes
    /// true to return to the pre-camera-view snapshot.
    /// </summary>
    public void ExitCameraView(bool restorePrevious = false)
    {
        if (!CameraViewActive)
        {
            _cameraBeforeView = null;
            return;
        }

        CameraViewActive = false;
        var previous = _cameraBeforeView;
        _cameraBeforeView = null;
        if (restorePrevious && previous is { } snapshot)
            ApplyCameraSnapshot(snapshot);
    }

    /// <summary>
    /// Reads the scene camera's film aspect from its viewport rectangle
    /// ("x y w h"). Falls back to 16:9 when the property is missing or invalid
    /// so Passepartout never disappears because of a bad payload.
    /// </summary>
    private static double ReadCameraAspect(SceneNode cameraNode)
    {
        if (cameraNode.GetProperty("camera.viewport") is string text)
        {
            var parts = text.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length == 4 &&
                double.TryParse(parts[2], NumberStyles.Float,
                    CultureInfo.InvariantCulture, out var width) &&
                double.TryParse(parts[3], NumberStyles.Float,
                    CultureInfo.InvariantCulture, out var height) &&
                width > 0d && height > 0d)
            {
                return width / height;
            }
        }
        return 16d / 9d;
    }

    // ── Measurement (session-only) ─────────────────────────────────────

    /// <summary>
    /// Ruler mode. While active, left clicks in the viewport pick a surface
    /// point instead of selecting. Distance mode uses two points; angle mode
    /// uses three (ray A end, vertex, ray B end).
    /// </summary>
    public bool MeasureActive
    {
        get => _measureActive;
        set
        {
            if (!Set(ref _measureActive, value))
                return;
            ResetPendingMeasure();
            RaiseMeasureChanged();
            PersistWorkspaceViewportState();
        }
    }

    /// <summary>
    /// Distance or angle ruler gesture. Switching modes drops the half-picked
    /// points but keeps completed annotations, which carry their own kind.
    /// </summary>
    public SceneViewportMeasureMode MeasureMode
    {
        get => _measureMode;
        set
        {
            if (!Set(ref _measureMode, value))
                return;
            ResetPendingMeasure();
            Raise(nameof(MeasureModeLabel));
            Raise(nameof(MeasureHint));
            RaiseMeasureChanged();
        }
    }

    public IReadOnlyList<SceneViewportMeasureMode> MeasureModes { get; } =
    [
        SceneViewportMeasureMode.Distance,
        SceneViewportMeasureMode.Angle,
    ];

    public string MeasureModeLabel => MeasureModeDisplayName(MeasureMode);

    public static string MeasureModeDisplayName(SceneViewportMeasureMode mode)
        => mode == SceneViewportMeasureMode.Angle
            ? NovaStrings.Get("viewport.measure.mode.angle")
            : NovaStrings.Get("viewport.measure.mode.distance");

    public string MeasureHint => MeasureMode == SceneViewportMeasureMode.Angle
        ? NovaStrings.Get("viewport.measure.hint.angle")
        : NovaStrings.Get("viewport.measure.hint");

    public Vector3? MeasureStartWorld => _measureStart;

    public Vector3? MeasureVertexWorld => _measureVertex;

    public Vector3? MeasureEndWorld => _measureEnd;

    public bool MeasureHasStart => _measureStart.HasValue;

    public bool MeasureHasVertex => _measureVertex.HasValue;

    public bool MeasureHasEnd => _measureEnd.HasValue;

    /// <summary>
    /// Ruler mode shows the in-progress points; completed segments stay visible
    /// after leaving ruler mode and across a restart.
    /// </summary>
    public bool MeasureVisible
        => _measureActive || _measureStart.HasValue
            || _measureVertex.HasValue || _measureEnd.HasValue
            || CompletedMeasurements.Count > 0;

    /// <summary>
    /// Distance of the pending segment. A pending vertex marks an angle, so
    /// the ray endpoints are never reported as a straight-line distance; this
    /// also keeps a restored angle from showing a made-up distance when the
    /// session-only mode defaults back to Distance.
    /// </summary>
    public double? MeasureDistance
        => _measureVertex is null
            && _measureStart is { } start && _measureEnd is { } end
            ? Vector3.Distance(start, end)
            : null;

    /// <summary>World-space delta of the current distance segment.</summary>
    public Vector3? MeasureDelta
        => MeasureDistance is not null
            && _measureStart is { } start && _measureEnd is { } end
            ? end - start
            : null;

    public bool HasMeasureDelta => MeasureDelta is not null;

    /// <summary>
    /// Per-axis delta readout for the current segment, shown next to the ruler
    /// controls so dimension work does not require reading the canvas label.
    /// </summary>
    public string MeasureDeltaText
        => MeasureDelta is { } delta
            ? NovaStrings.Format("viewport.measure.delta",
                delta.X, delta.Y, delta.Z)
            : string.Empty;

    /// <summary>
    /// Angle at the pending vertex, only when all three picks exist. The real
    /// picks decide the segment type rather than the session-only mode, so a
    /// restored angle still reads and draws as an angle even though the mode
    /// starts at Distance after a restart.
    /// </summary>
    public double? MeasureAngle
    {
        get
        {
            if (_measureStart is not { } start
                || _measureVertex is not { } vertex
                || _measureEnd is not { } end)
            {
                return null;
            }
            var toStart = start - vertex;
            var toEnd = end - vertex;
            var lengths = toStart.Length() * toEnd.Length();
            if (!float.IsFinite(lengths) || lengths <= 0f)
                return null;
            var cosine = Math.Clamp(
                Vector3.Dot(toStart, toEnd) / lengths, -1f, 1f);
            return Math.Acos(cosine) * (180d / Math.PI);
        }
    }

    public bool HasMeasureAngle => MeasureAngle is not null;

    public string MeasureAngleText
        => MeasureAngle is { } angle
            ? NovaStrings.Format("viewport.measure.angle.value", angle)
            : string.Empty;

    /// <summary>
    /// True while a pending pick or at least one completed annotation exists,
    /// so the clear action is only enabled when it would change something.
    /// </summary>
    public bool HasMeasureAnnotations
        => _measureStart.HasValue || _measureVertex.HasValue
            || _measureEnd.HasValue
            || CompletedMeasurements.Count > 0;

    /// <summary>
    /// True when the annotation list has rows to show. Pending picks are not
    /// list entries, so the list stays hidden until a segment is completed.
    /// </summary>
    public bool HasCompletedMeasurements => CompletedMeasurements.Count > 0;

    /// <summary>
    /// Inverse of <see cref="HasCompletedMeasurements"/> for the empty-state
    /// placeholder. Kept as a property because the panel uses compiled
    /// bindings and does not carry a converter for simple inversions.
    /// </summary>
    public bool HasNoCompletedMeasurements => !HasCompletedMeasurements;

    /// <summary>
    /// Completed ruler annotations. Distance segments store two points; angle
    /// segments also store the shared vertex (layout schema v10). They remain
    /// drawn independently of <see cref="MeasureActive"/>.
    /// </summary>
    public ObservableCollection<ViewportMeasureSegment> CompletedMeasurements
    { get; } = [];

    public void ToggleMeasure() => MeasureActive = !MeasureActive;

    /// <summary>
    /// Adds one picked surface point. Distance completes on the second point;
    /// angle completes on the third (ray A end, vertex, ray B end). The next
    /// pick starts a fresh annotation so measuring stays a continuous gesture.
    /// </summary>
    public bool AddMeasurePoint(Vector3 world)
    {
        if (!_measureActive)
            return false;

        if (_measureMode == SceneViewportMeasureMode.Angle)
        {
            if (_measureStart is null)
                _measureStart = world;
            else if (_measureVertex is null)
                _measureVertex = world;
            else if (_measureEnd is null)
            {
                _measureEnd = world;
                AddCompletedMeasurement(new ViewportMeasureSegment(
                    ViewportMeasurePoint.FromVector(_measureStart.Value),
                    ViewportMeasurePoint.FromVector(world),
                    ViewportMeasurePoint.FromVector(_measureVertex.Value)));
            }
            else
            {
                // Keep the completed annotation and start the next angle.
                _measureStart = world;
                _measureVertex = null;
                _measureEnd = null;
            }
        }
        else if (_measureStart is null)
            _measureStart = world;
        else if (_measureEnd is null)
        {
            _measureEnd = world;
            AddCompletedMeasurement(new ViewportMeasureSegment(
                ViewportMeasurePoint.FromVector(_measureStart.Value),
                ViewportMeasurePoint.FromVector(world)));
        }
        else
        {
            // Keep the completed annotation and start the next distance.
            _measureStart = world;
            _measureVertex = null;
            _measureEnd = null;
        }

        RaiseMeasureChanged();
        PersistWorkspaceViewportState();
        return true;
    }

    /// <summary>
    /// Drops the pending last pick, or the newest completed annotation when no
    /// pick is pending. The remaining completed segment becomes the anchor so
    /// the ruler keeps its active/inactive endpoint invariant.
    /// </summary>
    public bool RemoveLastMeasure()
    {
        if (_measureStart is null && _measureVertex is null
            && _measureEnd is null && CompletedMeasurements.Count == 0)
        {
            return false;
        }

        if (_measureStart is not null && _measureEnd is null)
        {
            // Pending picks: angle drops the vertex first, then the start.
            if (_measureVertex is not null)
                _measureVertex = null;
            else
                _measureStart = null;
        }
        else
        {
            if (CompletedMeasurements.Count > 0)
            {
                CompletedMeasurements.RemoveAt(
                    CompletedMeasurements.Count - 1);
            }
            ApplyPendingFrom(CompletedMeasurements.Count > 0
                ? CompletedMeasurements[^1]
                : null);
        }
        RaiseMeasureChanged();
        PersistWorkspaceViewportState();
        return true;
    }

    /// <summary>
    /// Removes one completed annotation by reference. The annotation list keeps
    /// a stable order, so the row the user clicked can be resolved without
    /// relying on value equality when two segments share the same endpoints.
    /// </summary>
    public bool RemoveMeasure(ViewportMeasureSegment segment)
    {
        for (var index = 0; index < CompletedMeasurements.Count; index++)
        {
            if (ReferenceEquals(CompletedMeasurements[index], segment))
                return RemoveMeasureAt(index);
        }
        return false;
    }

    /// <summary>
    /// Removes the completed annotation at <paramref name="index"/>. Removing
    /// the newest segment re-anchors the pending readout to the previous one;
    /// a half-picked segment that has not completed yet is never disturbed.
    /// </summary>
    public bool RemoveMeasureAt(int index)
    {
        if (index < 0 || index >= CompletedMeasurements.Count)
            return false;

        var wasNewest = index == CompletedMeasurements.Count - 1;
        CompletedMeasurements.RemoveAt(index);
        if (wasNewest && _measureEnd is not null)
        {
            ApplyPendingFrom(CompletedMeasurements.Count > 0
                ? CompletedMeasurements[^1]
                : null);
        }
        RaiseMeasureChanged();
        PersistWorkspaceViewportState();
        return true;
    }

    /// <summary>Removes every completed annotation and the pending segment.</summary>
    public void ClearMeasure()
    {
        if (_measureStart is null && _measureVertex is null
            && _measureEnd is null && CompletedMeasurements.Count == 0)
        {
            return;
        }
        ResetPendingMeasure();
        CompletedMeasurements.Clear();
        RaiseMeasureChanged();
        PersistWorkspaceViewportState();
    }

    /// <summary>Leaves ruler mode and drops the pending/committed segment.</summary>
    public void ExitMeasure() => MeasureActive = false;

    private void AddCompletedMeasurement(ViewportMeasureSegment segment)
    {
        CompletedMeasurements.Add(segment);
        if (CompletedMeasurements.Count <= MaxCompletedMeasurements)
            return;
        // Keep the newest annotations, the same slice the layout validator
        // persists, instead of silently dropping only on save.
        CompletedMeasurements.RemoveAt(0);
    }

    private void ApplyPendingFrom(ViewportMeasureSegment? segment)
    {
        _measureStart = segment?.Start.ToVector();
        _measureVertex = segment?.Vertex?.ToVector();
        _measureEnd = segment?.End.ToVector();
    }

    private void ResetPendingMeasure()
    {
        _measureStart = null;
        _measureVertex = null;
        _measureEnd = null;
    }

    private void RaiseMeasureChanged()
    {
        Raise(nameof(MeasureStartWorld));
        Raise(nameof(MeasureVertexWorld));
        Raise(nameof(MeasureEndWorld));
        Raise(nameof(MeasureHasStart));
        Raise(nameof(MeasureHasVertex));
        Raise(nameof(MeasureHasEnd));
        Raise(nameof(MeasureDistance));
        Raise(nameof(MeasureDelta));
        Raise(nameof(HasMeasureDelta));
        Raise(nameof(MeasureDeltaText));
        Raise(nameof(MeasureAngle));
        Raise(nameof(HasMeasureAngle));
        Raise(nameof(MeasureAngleText));
        Raise(nameof(MeasureVisible));
        Raise(nameof(CompletedMeasurements));
        Raise(nameof(HasCompletedMeasurements));
        Raise(nameof(HasNoCompletedMeasurements));
        Raise(nameof(HasMeasureAnnotations));
    }

    // ── Camera bookmarks (persisted with layout schema v5) ─────────────

    public ObservableCollection<ViewportCameraBookmark> CameraBookmarks { get; } = [];

    public ViewportCameraBookmark? SelectedCameraBookmark
    {
        get => _selectedCameraBookmark;
        set => Set(ref _selectedCameraBookmark, value);
    }

    public bool SaveCameraBookmark()
    {
        if (!TryReadActiveCameraSnapshot(out var snapshot))
        {
            return false;
        }

        var bookmark = new ViewportCameraBookmark(
            NovaStrings.Format("viewport.bookmark.name",
                CameraBookmarks.Count + 1),
            snapshot);
        CameraBookmarks.Add(bookmark);
        SelectedCameraBookmark = bookmark;
        PersistWorkspaceViewportState();
        SetDelta(bookmark.Name);
        return true;
    }

    public bool ApplySelectedCameraBookmark()
    {
        if (SelectedCameraBookmark is not { } bookmark)
        {
            SetDelta(NovaStrings.Get("viewport.bookmark.none"));
            return false;
        }
        if (!TryWriteActiveCameraSnapshot(bookmark.Snapshot))
        {
            return false;
        }

        RefreshCameraSnapshot();
        SetDelta(NovaStrings.Format(
            "viewport.bookmark.applied", bookmark.Name));
        return true;
    }

    public bool DeleteSelectedCameraBookmark()
    {
        if (SelectedCameraBookmark is not { } bookmark)
            return false;
        var index = CameraBookmarks.IndexOf(bookmark);
        if (index < 0)
            return false;
        CameraBookmarks.RemoveAt(index);
        SelectedCameraBookmark = CameraBookmarks.Count == 0
            ? null
            : CameraBookmarks[Math.Min(index, CameraBookmarks.Count - 1)];
        PersistWorkspaceViewportState();
        return true;
    }

    /// <summary>
    /// Restores camera bookmarks and the completed ruler segment from a
    /// workspace layout. Safe to call repeatedly; it is idempotent and does
    /// not schedule another save.
    /// </summary>
    public void ApplyWorkspaceViewportState(ViewportWorkspaceState? state)
    {
        // OnLayoutChanged fires for every dock/layout edit; reloading the same
        // bookmark list would reset the selected bookmark and cause visible
        // churn, so an idempotent guard keeps the current authoring state.
        if (SameViewportState(CaptureWorkspaceViewportState(), state))
            return;

        _applyingWorkspaceViewportState = true;
        try
        {
            CameraBookmarks.Clear();
            if (state?.Bookmarks is { } bookmarks)
            {
                foreach (var bookmark in bookmarks)
                {
                    if (string.IsNullOrWhiteSpace(bookmark.Name))
                        continue;
                    CameraBookmarks.Add(bookmark);
                }
            }

            SelectedCameraBookmark = CameraBookmarks.Count == 0
                ? null
                : CameraBookmarks[^1];

            CompletedMeasurements.Clear();
            var measurements = state?.Measurements;
            if (measurements is { Count: > 0 })
            {
                foreach (var segment in measurements)
                {
                    if (segment is not null)
                        CompletedMeasurements.Add(segment);
                }
            }
            else if (state?.MeasureStart is { } legacyStart
                && state?.MeasureEnd is { } legacyEnd)
            {
                CompletedMeasurements.Add(
                    new ViewportMeasureSegment(legacyStart, legacyEnd));
            }
            if (CompletedMeasurements.Count > 0)
            {
                ApplyPendingFrom(CompletedMeasurements[^1]);
            }
            else
            {
                ResetPendingMeasure();
            }
            Set(ref _turntableOrbit, state?.TurntableOrbit ?? true);

            // Restore the display preferences too. Null fields mean "keep the
            // built-in default", which is also what a cleared layout expresses.
            GridCellSize = state?.GridCellSize ?? 1d;
            GridOpacity = state?.GridOpacity ?? 0.5d;
            GridPlane = (SceneViewportGridPlane)Math.Clamp(
                state?.GridPlane ?? 0, 0, 2);
            GridVisible = state?.GridVisible ?? true;
            OverlayOpacity = state?.OverlayOpacity
                ?? ViewportOverlayStyle.DefaultOpacity;
            OverlayTint = state?.OverlayTint
                ?? ViewportOverlayStyle.DefaultTintName;
            OverlayMarkerScale = state?.OverlayMarkerScale
                ?? ViewportOverlayStyle.DefaultMarkerScale;
            OverlayLineWidth = state?.OverlayLineWidth
                ?? ViewportOverlayStyle.DefaultLineWidth;
            OverlayMask = state?.OverlayMask ?? DefaultOverlayMask;
            RenderMode = SceneViewportRenderMode.IsKnown(state?.RenderMode)
                ? state!.RenderMode!
                : "Shaded";
            SsaoStrength = state?.SsaoStrength ?? 1f;
            SsaoEnabled = state?.SsaoEnabled ?? false;
            ShowNavigationHints = state?.ShowNavigationHints ?? true;
            CursorX = state?.CursorX ?? 0d;
            CursorY = state?.CursorY ?? 0d;
            CursorZ = state?.CursorZ ?? 0d;
            SnapEnabled = state?.SnapEnabled ?? false;
            SnapMode = (SceneViewportSnapMode)Math.Clamp(
                state?.SnapMode ?? 0, 0,
                (int)SceneViewportSnapMode.Face);
            SnapStep = state?.SnapStep ?? 0.25f;
            RotationSnapDegrees = state?.RotationSnapDegrees ?? 15f;
            ScaleSnapStep = state?.ScaleSnapStep ?? 0.1f;

            // Composed presentation comes last: the split ratios and active
            // pane must be in place before enabling the layout, and the layout
            // setter itself ignores unsupported ids.
            QuadSplitX = state?.QuadSplitX ?? 0.5d;
            QuadSplitY = state?.QuadSplitY ?? 0.5d;
            if (state?.SlotCameras is { Count: > 0 } slotCameras
                && SupportsViewportLayout
                && _workspace.ViewportFrameSource is { } source)
            {
                var restored = 0;
                foreach (var camera in slotCameras)
                {
                    if (camera is null ||
                        camera.Slot is < 2 or > ViewportSlotCount)
                    {
                        continue;
                    }
                    if (source.TrySetViewportCameraSnapshot(
                            camera.Slot, camera.Snapshot))
                    {
                        restored++;
                    }
                }
                // Persisted pane cameras replace the one-time Top/Front/Right
                // seed, otherwise enabling quad would overwrite them again.
                if (restored > 0)
                    _quadViewSeeded = true;
            }
            ActiveViewportSlot = state?.ActiveViewportSlot ?? 1;
            ViewportLayoutMode = state?.LayoutMode
                ?? (state?.QuadView == true
                    ? ViewportPaneLayout.LayoutQuad
                    : ViewportPaneLayout.LayoutSingle);
            RaiseMeasureChanged();
        }
        finally
        {
            _applyingWorkspaceViewportState = false;
        }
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

        var leftMeasurements = EffectiveMeasurements(left);
        var rightMeasurements = EffectiveMeasurements(right);
        if (leftMeasurements.Count != rightMeasurements.Count)
            return false;
        for (var i = 0; i < leftMeasurements.Count; i++)
        {
            if (leftMeasurements[i] != rightMeasurements[i])
                return false;
        }

        return left.MeasureStart == right.MeasureStart
            && left.MeasureEnd == right.MeasureEnd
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

    /// <summary>
    /// Normalized states carry the v8 list; a hand-written or legacy state may
    /// still expose only the single v7 pair.
    /// </summary>
    private static IReadOnlyList<ViewportMeasureSegment> EffectiveMeasurements(
        ViewportWorkspaceState state)
    {
        if (state.Measurements is { Count: > 0 } measurements)
            return measurements;
        return state.MeasureStart is { } start && state.MeasureEnd is { } end
            ? [new ViewportMeasureSegment(start, end)]
            : Array.Empty<ViewportMeasureSegment>();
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

    /// <summary>
    /// Snapshot of the authoring state worth persisting. Returns null when
    /// there is nothing to store, so the layout JSON stays free of empty
    /// viewport blocks. Default-valued display and quad-presentation
    /// preferences are omitted for the same reason; half-open ruler segments
    /// are intentionally dropped.
    /// </summary>
    public ViewportWorkspaceState? CaptureWorkspaceViewportState()
    {
        var bookmarks = CameraBookmarks.Where(bookmark => bookmark is not null)
            .ToArray();
        var measurements = CompletedMeasurements.ToArray();
        var hasSegment = measurements.Length > 0;
        var gridVisible = _gridVisible ? (bool?)null : false;
        var gridCellSize = _gridCellSize == 1f ? (float?)null : _gridCellSize;
        var gridOpacity = _gridOpacity == 0.5f ? (float?)null : _gridOpacity;
        var gridPlane = _gridPlane == SceneViewportGridPlane.XZ
            ? (int?)null
            : (int)_gridPlane;
        var overlayMask = _overlayMask == DefaultOverlayMask
            ? (int?)null
            : _overlayMask;
        var overlayOpacity =
            _overlayOpacity == ViewportOverlayStyle.DefaultOpacity
                ? (float?)null
                : _overlayOpacity;
        var overlayTint = _overlayTint == ViewportOverlayStyle.DefaultTintName
            ? null
            : _overlayTint;
        var overlayMarkerScale =
            _overlayMarkerScale == ViewportOverlayStyle.DefaultMarkerScale
                ? (float?)null
                : _overlayMarkerScale;
        var overlayLineWidth =
            _overlayLineWidth == ViewportOverlayStyle.DefaultLineWidth
                ? (float?)null
                : _overlayLineWidth;
        var renderMode = SceneViewportRenderMode.IsKnown(_renderMode)
            && _renderMode != "Shaded"
                ? _renderMode
                : null;
        var ssaoEnabled = _ssaoEnabled ? true : (bool?)null;
        var ssaoStrength = _ssaoStrength == 1f ? (float?)null : _ssaoStrength;
        var navigationHints = _showNavigationHints ? (bool?)null : false;
        var cursorX = _cursorX == 0d ? (float?)null : (float)_cursorX;
        var cursorY = _cursorY == 0d ? (float?)null : (float)_cursorY;
        var cursorZ = _cursorZ == 0d ? (float?)null : (float)_cursorZ;
        var snapEnabled = _snapEnabled ? true : (bool?)null;
        var snapMode = _snapMode == SceneViewportSnapMode.Absolute
            ? (int?)null
            : (int)_snapMode;
        var snapStep = _snapStep == 0.25f ? (float?)null : _snapStep;
        var rotationSnap =
            _rotationSnapDegrees == 15f ? (float?)null : _rotationSnapDegrees;
        var scaleSnap = _scaleSnapStep == 0.1f ? (float?)null : _scaleSnapStep;
        var layoutMode = _layoutMode == ViewportPaneLayout.LayoutSingle
            ? (int?)null
            : _layoutMode;
        var quadView = _layoutMode == ViewportPaneLayout.LayoutQuad
            ? true
            : (bool?)null;
        var activeSlot = IsMultiPane && _activeViewportSlot != 1
            ? (int?)_activeViewportSlot
            : null;
        var quadSplitX = _quadSplitX == 0.5d ? (float?)null : (float)_quadSplitX;
        var quadSplitY = _quadSplitY == 0.5d ? (float?)null : (float)_quadSplitY;
        var slotCameras = CaptureSlotCameras();
        if (bookmarks.Length == 0 && !hasSegment && TurntableOrbit
            && gridVisible is null && gridCellSize is null
            && gridOpacity is null && gridPlane is null
            && overlayMask is null && renderMode is null
            && overlayOpacity is null && overlayTint is null
            && overlayMarkerScale is null && overlayLineWidth is null
            && renderMode is null
            && ssaoEnabled is null && ssaoStrength is null
            && navigationHints is null
            && cursorX is null && cursorY is null && cursorZ is null
            && snapEnabled is null && snapMode is null && snapStep is null
            && rotationSnap is null && scaleSnap is null
            && layoutMode is null
            && quadView is null
            && activeSlot is null && quadSplitX is null
            && quadSplitY is null && slotCameras is null)
        {
            return null;
        }

        return new ViewportWorkspaceState
        {
            Bookmarks = bookmarks.Length == 0 ? null : bookmarks,
            Measurements = hasSegment ? measurements : null,
            MeasureStart = hasSegment ? measurements[^1].Start : null,
            MeasureEnd = hasSegment ? measurements[^1].End : null,
            TurntableOrbit = TurntableOrbit,
            GridVisible = gridVisible,
            GridCellSize = gridCellSize,
            GridOpacity = gridOpacity,
            GridPlane = gridPlane,
            OverlayMask = overlayMask,
            OverlayOpacity = overlayOpacity,
            OverlayTint = overlayTint,
            OverlayMarkerScale = overlayMarkerScale,
            OverlayLineWidth = overlayLineWidth,
            RenderMode = renderMode,
            SsaoEnabled = ssaoEnabled,
            SsaoStrength = ssaoStrength,
            ShowNavigationHints = navigationHints,
            CursorX = cursorX,
            CursorY = cursorY,
            CursorZ = cursorZ,
            SnapEnabled = snapEnabled,
            SnapMode = snapMode,
            SnapStep = snapStep,
            RotationSnapDegrees = rotationSnap,
            ScaleSnapStep = scaleSnap,
            LayoutMode = layoutMode,
            QuadView = quadView,
            ActiveViewportSlot = activeSlot,
            QuadSplitX = quadSplitX,
            QuadSplitY = quadSplitY,
            SlotCameras = slotCameras,
        };
    }

    /// <summary>
    /// Reads the quad pane cameras 2..4 so their angles survive a restart. Slot
    /// 1 is the live editor camera and stays outside this snapshot.
    /// </summary>
    private ViewportSlotCamera[]? CaptureSlotCameras()
    {
        if (!IsMultiPane ||
            !SupportsViewportLayout ||
            _workspace.ViewportFrameSource is not { } source)
        {
            return null;
        }

        var maxSlot = MaxViewportSlot;
        var cameras = new List<ViewportSlotCamera>(maxSlot - 1);
        for (var slot = 2; slot <= maxSlot; slot++)
        {
            if (source.TryGetViewportCameraSnapshot(slot, out var snapshot))
                cameras.Add(new ViewportSlotCamera(slot, snapshot));
        }
        return cameras.Count == 0 ? null : cameras.ToArray();
    }

    /// <summary>
    /// Captures the settled camera configuration. The panel calls this when a
    /// navigation gesture ends, is detached, or is disposed so quad pane
    /// angles are not only stored as a side effect of a display preference.
    /// </summary>
    public void PersistViewportState() => PersistWorkspaceViewportState();

    private void PersistWorkspaceViewportState()
    {
        if (_applyingWorkspaceViewportState)
            return;
        _workspace.UpdateViewportState(CaptureWorkspaceViewportState());
    }

    /// <summary>
    /// Snaps the camera to a standard axis view. <paramref name="negative"/>
    /// selects the opposite side (Ctrl+NumPad 1/3/7), matching the Blender
    /// convention where a plain number looks along the positive axis.
    /// </summary>
    public void SetCameraAxis(int axis, bool negative = false)
    {
        if (!Capabilities.SupportsCameraState)
            return;

        ExitCameraView();
        var yaw = axis switch
        {
            0 => negative ? 180f : 0f,
            2 => negative ? -90f : 90f,
            _ => 0f,
        };
        var pitch = axis == 1 ? (negative ? 89.9f : -89.9f) : 0f;

        if (TryReadActiveCamera(out var camera))
        {
            var next = camera with
            {
                Projection = ViewportCameraState.ProjectionOrthographic,
                Yaw = yaw,
                Pitch = pitch,
                Roll = 0f,
            };
            TryWriteActiveCamera(next);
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

        var glyph = axis switch { 0 => "X", 1 => "Y", _ => "Z" };
        SetDelta(negative
            ? NovaStrings.Format("viewport.axis.preview-opposite", glyph)
            : NovaStrings.Format("viewport.axis.preview", glyph));
    }

    /// <summary>
    /// Steps the camera around the focus point by fixed keyboard deltas
    /// (NumPad 2/4/6/8). Pitch stays inside the same limit the native camera
    /// enforces so keyboard orbit cannot flip the view upside down.
    /// </summary>
    /// <summary>
    /// Orbits the camera by yaw/pitch degree deltas. Turntable mode (the
    /// default) rotates around world up; trackball mode rotates around the
    /// current screen axes and may therefore change roll. Pitch stays inside
    /// the native limit so neither mode can flip the view upside down.
    /// </summary>
    public bool OrbitCamera(float yawDelta, float pitchDelta)
    {
        if (!Capabilities.SupportsCameraState ||
            !float.IsFinite(yawDelta) ||
            !float.IsFinite(pitchDelta) ||
            !TryReadActiveCamera(out var camera))
        {
            return false;
        }

        ExitCameraView();
        float yaw;
        float pitch;
        float roll;
        if (TurntableOrbit)
        {
            yaw = NormalizeDegrees(camera.Yaw + yawDelta);
            pitch = Math.Clamp(camera.Pitch + pitchDelta, -89f, 89f);
            roll = camera.Roll;
        }
        else
        {
            var orientation = ViewportTrackball.Orbit(
                camera.Yaw, camera.Pitch, camera.Roll, yawDelta, pitchDelta);
            yaw = orientation.Yaw;
            pitch = orientation.Pitch;
            roll = orientation.Roll;
        }

        var projection = camera.Projection;
        if (ViewportAutoPerspective.ShouldSwitchToOrthographic(
                _autoPerspective, yaw, pitch))
        {
            projection = ViewportCameraState.ProjectionOrthographic;
        }
        else if (ViewportAutoPerspective.ShouldSwitchToPerspective(
                     _autoPerspective, camera.IsOrthographic, yaw, pitch))
        {
            projection = ViewportCameraState.ProjectionPerspective;
        }
        if (!TryWriteActiveCamera(camera with
        {
            Yaw = yaw,
            Pitch = pitch,
            Roll = roll,
            Projection = projection,
        }))
        {
            return false;
        }

        CameraYaw = yaw;
        CameraPitch = pitch;
        Set(ref _cameraRoll, roll);
        if (projection != camera.Projection)
        {
            _orthographic =
                projection == ViewportCameraState.ProjectionOrthographic;
            Raise(nameof(Orthographic));
            Raise(nameof(ProjectionLabel));
        }
        return true;
    }

    /// <summary>
    /// Applies a camera roll delta (Shift+drag on the axis tripod). Roll is
    /// independent of yaw/pitch, so orbiting and rolling never fight; the
    /// value is wrapped to the same [-180, 180] range the native camera uses.
    /// </summary>
    public bool RollCamera(float rollDelta)
    {
        if (!Capabilities.SupportsCameraState || !float.IsFinite(rollDelta))
            return false;
        if (!TryReadActiveCamera(out var camera))
            return false;

        ExitCameraView();
        var roll = NormalizeDegrees(camera.Roll + rollDelta);
        if (!TryWriteActiveCamera(camera with { Roll = roll }))
            return false;

        Set(ref _cameraRoll, roll);
        SetDelta(NovaStrings.Format(
            "viewport.roll.preview",
            roll.ToString(
                "0.#", System.Globalization.CultureInfo.InvariantCulture)));
        return true;
    }

    /// <summary>NumPad 5: switch between perspective and orthographic.</summary>
    public bool ToggleProjection()
    {
        if (!Capabilities.SupportsCameraState)
            return false;

        ExitCameraView();
        Orthographic = !Orthographic;
        SetDelta(NovaStrings.Get(Orthographic
            ? "viewport.projection.ortho"
            : "viewport.projection.perspective"));
        return true;
    }

    private void ApplyOverlayStyle()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null)
            return;

        if (source.Capabilities.SupportsOverlayStyle)
        {
            source.SetOverlays(_overlayMask, BuildOverlayStyle());
        }
        else
        {
            source.SetOverlays(_overlayMask);
        }
    }

    private void ApplySSAO()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsSSAO)
            return;
        source.SetSSAO(_ssaoEnabled, _ssaoStrength);
    }

    private bool ApplyIBL()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsIBL)
            return false;
        if (!source.SetEnvironmentEnabled(_iblEnabled))
            return false;
        RefreshEnvironmentState();
        return true;
    }

    /// <summary>
    /// Adopts the native shadow state. Native is authoritative because the
    /// depth mapper is global to the engine host; UI state must not
    /// overwrite it on attach.
    /// </summary>
    public void RefreshShadowState()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsShadow)
            return;
        if (!source.TryGetShadowState(out var enabled, out var valid,
                out _))
            return;

        Set(ref _shadowEnabled, enabled, nameof(ShadowEnabled));
        var status = enabled && valid
            ? NovaStrings.Get("viewport.lighting.shadow.casting")
            : enabled
                ? NovaStrings.Get("viewport.lighting.shadow.unavailable")
                : NovaStrings.Get("viewport.lighting.shadow.disabled");
        if (Set(ref _shadowStatus, status, nameof(ShadowStatus)))
            Raise(nameof(HasShadowStatus));
    }

    private bool ApplyShadow()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsShadow)
            return false;
        if (!source.SetShadowEnabled(_shadowEnabled))
            return false;
        RefreshShadowState();
        return true;
    }

    /// <summary>v1.56: op 114/115 edit-mode animation scrubbing surface.</summary>
    public bool SupportsAnimationScrub => Capabilities.SupportsAnimationScrub;

    /// <summary>v1.57: Rendered view mode (op 116 exposure) surface.</summary>
    public bool SupportsRenderedView => Capabilities.SupportsRenderedView;

    /// <summary>
    /// Filmic exposure for the Rendered view mode, clamped to the host's
    /// [0.05, 16] contract and pushed through op 116; other modes ignore it.
    /// </summary>
    public float RenderExposure
    {
        get => _renderExposure;
        set
        {
            var previous = _renderExposure;
            var clamped = Math.Clamp(value, 0.05f, 16f);
            if (!Set(ref _renderExposure, clamped))
                return;
            if (Capabilities.SupportsRenderedView &&
                !ApplyRenderExposure())
                Set(ref _renderExposure, previous, nameof(RenderExposure));
        }
    }

    private bool ApplyRenderExposure()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsRenderedView)
            return false;
        return source.SetRenderExposure(_renderExposure);
    }

    /// <summary>
    /// Authored scrub lock. The native host is authoritative, so the
    /// setter pushes the flag/time and then re-reads the real state.
    /// </summary>
    public bool AnimationScrubEnabled
    {
        get => _animationScrubEnabled;
        set
        {
            var previous = _animationScrubEnabled;
            if (!Set(ref _animationScrubEnabled, value))
                return;
            if (Capabilities.SupportsAnimationScrub && !ApplyAnimationScrub())
                Set(ref _animationScrubEnabled, previous,
                    nameof(AnimationScrubEnabled));
        }
    }

    /// <summary>Scrub time in seconds; edits push through op 114.</summary>
    public float AnimationScrubTime
    {
        get => _animationScrubTime;
        set
        {
            var clamped = Math.Clamp(value, 0f,
                _animationScrubDuration > 0f ? _animationScrubDuration : value);
            if (!Set(ref _animationScrubTime, clamped))
                return;
            if (_animationScrubEnabled && Capabilities.SupportsAnimationScrub)
                ApplyAnimationScrub();
        }
    }

    /// <summary>Longest attached clip duration reported by the host.</summary>
    public float AnimationScrubDuration => _animationScrubDuration;

    /// <summary>
    /// Adopts the native scrub state (toggle, time, longest clip).
    /// </summary>
    public void RefreshAnimationScrubState()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsAnimationScrub)
            return;
        if (!source.TryGetAnimationScrubState(out var enabled,
                out var time, out var duration))
            return;
        Set(ref _animationScrubEnabled, enabled, nameof(AnimationScrubEnabled));
        Set(ref _animationScrubTime, time, nameof(AnimationScrubTime));
        if (Set(ref _animationScrubDuration, duration,
                nameof(AnimationScrubDuration)))
            Raise(nameof(AnimationScrubSliderMaximum));
    }

    /// <summary>Slider maximum; a zero duration disables meaningful scrubbing.</summary>
    public float AnimationScrubSliderMaximum =>
        _animationScrubDuration > 0f ? _animationScrubDuration : 0.01f;

    private bool ApplyAnimationScrub()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsAnimationScrub)
            return false;
        if (!source.SetAnimationScrub(_animationScrubEnabled,
                _animationScrubTime))
            return false;
        RefreshAnimationScrubState();
        // Disabling the scrub lock pauses the native transport; adopt it.
        if (source.Capabilities.SupportsAnimationTransport)
            RefreshAnimationTransportState();
        return true;
    }

    /// <summary>v1.58: op 117/118 edit-mode animation transport surface.</summary>
    public bool SupportsAnimationTransport => Capabilities.SupportsAnimationTransport;

    /// <summary>
    /// Transport playing flag. The native host is authoritative: the
    /// setter pushes op 117 and re-reads the real state (writing scrub
    /// enabled when playing starts, pausing at clip end, etc.).
    /// </summary>
    public bool AnimationTransportPlaying
    {
        get => _animationTransportPlaying;
        set
        {
            var previous = _animationTransportPlaying;
            if (!Set(ref _animationTransportPlaying, value))
                return;
            if (Capabilities.SupportsAnimationTransport &&
                !ApplyAnimationTransport())
                Set(ref _animationTransportPlaying, previous,
                    nameof(AnimationTransportPlaying));
        }
    }

    /// <summary>Loop at clip end instead of stopping (op 117 arg1).</summary>
    public bool AnimationTransportLoop
    {
        get => _animationTransportLoop;
        set
        {
            var previous = _animationTransportLoop;
            if (!Set(ref _animationTransportLoop, value))
                return;
            if (Capabilities.SupportsAnimationTransport &&
                !ApplyAnimationTransport())
                Set(ref _animationTransportLoop, previous,
                    nameof(AnimationTransportLoop));
        }
    }

    /// <summary>
    /// Transport time-scale (op 117 speed, host range (0, 10]). Local
    /// edits clamp into that range; host-reported values are adopted
    /// verbatim on refresh so other clients are never fought.
    /// </summary>
    public float AnimationTransportSpeed
    {
        get => _animationTransportSpeed;
        set
        {
            var previous = _animationTransportSpeed;
            var clamped = Math.Clamp(value, 0.1f, 10.0f);
            if (!Set(ref _animationTransportSpeed, clamped))
                return;
            if (Capabilities.SupportsAnimationTransport &&
                !ApplyAnimationTransport())
                Set(ref _animationTransportSpeed, previous,
                    nameof(AnimationTransportSpeed));
        }
    }

    /// <summary>
    /// Adopts the native transport state (and, through it, the scrub
    /// time/duration) from op 118 + op 115.
    /// </summary>
    public void RefreshAnimationTransportState()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsAnimationTransport)
            return;
        if (!source.TryGetAnimationTransportState(out var playing,
                out var loop, out var speed, out _, out _))
            return;
        Set(ref _animationTransportPlaying, playing,
            nameof(AnimationTransportPlaying));
        Set(ref _animationTransportLoop, loop, nameof(AnimationTransportLoop));
        if (float.IsFinite(speed) && speed > 0f)
            Set(ref _animationTransportSpeed, speed,
                nameof(AnimationTransportSpeed));
        RefreshAnimationScrubState();
    }

    /// <summary>
    /// Restart playback from t=0: enables the scrub lock at time zero
    /// (op 114), then starts the transport (op 117). Returns false on
    /// hosts without the surface; state is re-read from the host.
    /// </summary>
    public bool RestartAnimationTransport()
    {
        if (!Capabilities.SupportsAnimationTransport)
            return false;
        AnimationScrubEnabled = true;
        AnimationScrubTime = 0f;
        AnimationTransportPlaying = true;
        RefreshAnimationTransportState();
        return _animationTransportPlaying;
    }

    private bool ApplyAnimationTransport()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsAnimationTransport)
            return false;
        if (!source.SetAnimationTransport(_animationTransportPlaying,
                _animationTransportLoop, _animationTransportSpeed))
            return false;
        RefreshAnimationTransportState();
        return true;
    }

    /// <summary>v1.59: op 119/120 per-entity clip selection surface.</summary>
    public bool SupportsAnimationClipSelection =>
        Capabilities.SupportsAnimationClipSelection;

    /// <summary>Clips on the primary selection's skinning mesh.</summary>
    public IReadOnlyList<AnimationClipChoice> AnimationClips => _animationClips;

    public bool HasAnimationClips => _animationClips.Count > 0;

    public bool HasNoAnimationClips => _animationClips.Count == 0;

    /// <summary>
    /// Active clip index (-1 = none). Edits push op 120 for the primary
    /// selection and re-read the host's active index.
    /// </summary>
    public int AnimationClipActiveIndex
    {
        get => _animationClipActiveIndex;
        set
        {
            var previous = _animationClipActiveIndex;
            if (value < 0 || value >= _animationClips.Count)
                return;
            if (!Set(ref _animationClipActiveIndex, value))
                return;
            if (Capabilities.SupportsAnimationClipSelection &&
                !ApplyAnimationClipSelection())
                Set(ref _animationClipActiveIndex, previous,
                    nameof(AnimationClipActiveIndex));
        }
    }

    /// <summary>Re-reads the primary selection's clips from op 119.</summary>
    public void RefreshAnimationClips()
    {
        if (!Capabilities.SupportsAnimationClipSelection ||
            _workspace.ViewportFrameSource is not { } source ||
            !TryResolveSelectedSceneId(out var sceneId) ||
            !source.TryGetAnimationClips(sceneId, out var clips,
                out var activeIndex))
        {
            SetAnimationClipsState(Array.Empty<AnimationClipChoice>(), -1);
            return;
        }
        var choices = new AnimationClipChoice[clips.Count];
        for (var i = 0; i < clips.Count; i++)
            choices[i] = new AnimationClipChoice(i, clips[i].Name,
                clips[i].DurationSeconds);
        SetAnimationClipsState(choices,
            activeIndex >= 0 && activeIndex < choices.Length
                ? activeIndex
                : -1);
    }

    private void SetAnimationClipsState(
        IReadOnlyList<AnimationClipChoice> clips, int activeIndex)
    {
        Set(ref _animationClips, clips, nameof(AnimationClips));
        Raise(nameof(HasAnimationClips));
        Raise(nameof(HasNoAnimationClips));
        Set(ref _animationClipActiveIndex, activeIndex,
            nameof(AnimationClipActiveIndex));
    }

    private bool TryResolveSelectedSceneId(out ulong sceneId)
    {
        sceneId = 0;
        if (_workspace.Selection.SelectedId is not { } primary ||
            _workspace.SceneProjection is not { } projection ||
            !projection.TryGetNativeId(primary, out sceneId) ||
            sceneId == 0)
            return false;
        return true;
    }

    private bool ApplyAnimationClipSelection()
    {
        var source = _workspace.ViewportFrameSource;
        if (source is null || !source.Capabilities.SupportsAnimationClipSelection ||
            !TryResolveSelectedSceneId(out var sceneId))
            return false;
        if (!source.SetAnimationClip(sceneId, _animationClipActiveIndex))
            return false;
        RefreshAnimationClips();
        return true;
    }

    public readonly record struct AnimationClipChoice(int Index, string Name,
        float DurationSeconds)
    {
        public string Display => string.Create(
            System.Globalization.CultureInfo.InvariantCulture,
            $"{Name} ({DurationSeconds:0.##}s)");
    }

    private ViewportOverlayStyle BuildOverlayStyle()
        => ViewportOverlayStyle.Create(
            _overlayOpacity, _overlayTint, _overlayMarkerScale,
            Capabilities.SupportsOverlayLineWidth
                ? _overlayLineWidth
                : ViewportOverlayStyle.DefaultLineWidth);

    public readonly record struct OverlayTintOption(string Name, string Label);

    private static float NormalizeDegrees(float degrees)
    {
        var wrapped = degrees % 360f;
        if (wrapped > 180f) wrapped -= 360f;
        if (wrapped < -180f) wrapped += 360f;
        return wrapped;
    }
}
