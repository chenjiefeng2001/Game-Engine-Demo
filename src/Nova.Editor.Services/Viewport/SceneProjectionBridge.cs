using System.Text.Json;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Selection;
using Nova.UI;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Keeps the native edit scene synchronized with the authoritative managed
/// document. Full snapshots are used on attach/scene switch; incremental patches
/// are used for edits. A revision gap or failed patch falls back to a full
/// snapshot instead of guessing.
/// </summary>
public sealed class SceneProjectionBridge : IDisposable
{
    private readonly SceneDocument _document;
    private readonly IViewportFrameSource _source;
    private readonly SelectionService _selection;
    private readonly EditorLogService _log;
    private readonly Action<string, string>? _reportError;
    private Dictionary<ulong, string> _previousEntities = new();
    private long _pendingRevision;
    private ulong _projectionGeneration;
    private bool _dirty;
    private bool _lastProjectionWasFull;
    private int _retryCooldown;
    private bool _disposed;
    private IReadOnlySet<UiId>? _visibleEntities;

    public SceneProjectionBridge(
        SceneDocument document,
        IViewportFrameSource source,
        SelectionService selection,
        EditorLogService log,
        Action<string, string>? reportError = null)
    {
        _document = document ?? throw new ArgumentNullException(nameof(document));
        _source = source ?? throw new ArgumentNullException(nameof(source));
        _selection = selection ?? throw new ArgumentNullException(nameof(selection));
        _log = log ?? throw new ArgumentNullException(nameof(log));
        _reportError = reportError;
        Identity = new SceneProjectionIdentity();
        _document.Changed += OnDocumentChanged;
        _selection.Changed += OnSelectionChanged;
        SyncFull();
    }

    public SceneProjectionIdentity Identity { get; }
    public long LastAppliedRevision { get; private set; }
    public uint LastAppliedEntityCount { get; private set; }
    public string? LastError { get; private set; }
    public ulong ProjectionGeneration => _projectionGeneration;
    public bool IsSynchronized => !_dirty && _pendingRevision == 0 && LastError is null;

    public event EventHandler? PollCompleted;

    /// <summary>
    /// Transient Local View isolation. Passing null restores every entity.
    /// Visibility is forced in the projection only; the document, undo history,
    /// selection and saved scene are never modified.
    /// </summary>
    public void SetIsolation(IReadOnlySet<UiId>? visibleEntities)
    {
        if (_disposed)
            return;
        if (ReferenceEquals(_visibleEntities, visibleEntities))
            return;
        _visibleEntities = visibleEntities;
        SyncFull();
    }

    public bool IsIsolating => _visibleEntities is not null;

    public void SyncFull()
    {
        if (_disposed) return;
        _pendingRevision = 0;
        _projectionGeneration++;
        _lastProjectionWasFull = true;
        _previousEntities = SceneProjectionSerializer.BuildEntityMap(
            _document, Identity, _visibleEntities);
        var json = SceneProjectionSerializer.SerializeFull(
            _document, Identity, _document.Revision, _projectionGeneration,
            _visibleEntities);
        if (!_source.ApplySceneProjection(json))
        {
            LastError = "native host rejected full snapshot";
            _retryCooldown = 60;
            ReportProjectionError(LastError);
            _dirty = true;
            return;
        }
        LastError = null;
        _pendingRevision = _document.Revision;
        _dirty = false;
        PushSelection();
    }

    /// <summary>
    /// Called after each frame pump. Acknowledges the applied revision and sends
    /// the next coalesced patch when the document changed while one was pending.
    /// </summary>
    public void Poll()
    {
        if (_disposed) return;
        if (_pendingRevision == 0)
        {
            if (_dirty && LastError is not null)
            {
                if (--_retryCooldown <= 0)
                {
                    _retryCooldown = 60;
                    SyncFull();
                }
            }
            return;
        }
        if (!_source.TryGetSceneProjectionState(out var state)) return;

        if (state.Error is { } error)
        {
            LastError = error;
            _retryCooldown = 60;
            _pendingRevision = 0;
            _dirty = true;
            ReportProjectionError($"native execution failed: {error}");
            if (!_lastProjectionWasFull)
                SyncFull();
            return;
        }
        if (state.AppliedRevision < _pendingRevision) return;
        if (state.AppliedRevision > _pendingRevision ||
            state.ProjectionGeneration != _projectionGeneration)
        {
            // The host advanced outside this bridge: rebuild identity and state.
            SyncFull();
            return;
        }

        LastAppliedRevision = state.AppliedRevision;
        LastAppliedEntityCount = state.EntityCount;
        LastError = null;
        _pendingRevision = 0;
        PollCompleted?.Invoke(this, EventArgs.Empty);
        if (!_dirty || _document.Revision <= LastAppliedRevision)
        {
            _dirty = false;
            return;
        }

        var target = _document.Revision;
        var json = SceneProjectionSerializer.SerializePatch(
            _document, Identity, _previousEntities,
            LastAppliedRevision, target, _projectionGeneration,
            _visibleEntities);
        if (!_source.ApplySceneProjection(json))
        {
            ReportProjectionError("patch rejected; retrying full snapshot");
            SyncFull();
            return;
        }
        _previousEntities = SceneProjectionSerializer.BuildEntityMap(
            _document, Identity, _visibleEntities);
        _pendingRevision = target;
        _dirty = false;
    }

    /// <summary>
    /// Drives the native host directly until an exact full snapshot is applied.
    /// Used by Save Scene so synchronization never depends on a visible panel.
    /// </summary>
    public bool TrySynchronize(Func<double, bool> pump, int maxPumps, out string? error)
    {
        error = null;
        if (_disposed)
        {
            error = "scene projection is disposed";
            return false;
        }
        if (pump is null || maxPumps <= 0)
        {
            error = "scene projection synchronization requires a pump callback";
            return false;
        }

        for (var i = 0; _pendingRevision != 0 && i < maxPumps; ++i)
        {
            if (!pump(1d / 60d))
            {
                error = "native host did not advance while draining scene projection";
                return false;
            }
            Poll();
            if (LastError is { } drainError)
            {
                error = drainError;
                return false;
            }
        }
        if (_pendingRevision != 0)
        {
            error = "timed out draining scene projection";
            return false;
        }

        var targetRevision = _document.Revision;
        SyncFull();
        if (LastError is { } fullError)
        {
            error = fullError;
            return false;
        }

        var expectedEntities = (uint)Math.Max(0, _document.AllNodes().Count() - 1);
        for (var i = 0; i < maxPumps; ++i)
        {
            if (_document.Revision != targetRevision)
            {
                error = "scene document changed during save synchronization";
                return false;
            }
            if (!pump(1d / 60d))
            {
                error = "native host did not advance while applying scene projection";
                return false;
            }
            Poll();
            if (LastError is { } applyError)
            {
                error = applyError;
                return false;
            }
            if (IsSynchronized && LastAppliedRevision == targetRevision &&
                LastAppliedEntityCount == expectedEntities)
            {
                error = null;
                return true;
            }
        }

        error = "timed out waiting for exact scene projection acknowledgment";
        return false;
    }

    public bool TryGetManagedId(ulong nativeId, out UiId id)
        => Identity.TryGetManagedId(nativeId, out id);

    public bool TryGetNativeId(UiId id, out ulong nativeId)
        => Identity.TryGetNativeId(id, out nativeId);

    private void ReportProjectionError(string message)
    {
        _log.Error($"scene projection: {message}");
        _reportError?.Invoke("scene.projection", message);
    }

    private void OnDocumentChanged(object? sender, EventArgs e)
    {
        if (_disposed) return;
        if (_pendingRevision != 0)
        {
            _dirty = true;
            return;
        }
        SendPatch();
    }

    private void SendPatch()
    {
        _lastProjectionWasFull = false;
        var target = _document.Revision;
        var json = SceneProjectionSerializer.SerializePatch(
            _document, Identity, _previousEntities,
            LastAppliedRevision, target, _projectionGeneration,
            _visibleEntities);
        if (!_source.ApplySceneProjection(json))
        {
            LastError = "native host rejected patch";
            _retryCooldown = 60;
            ReportProjectionError($"{LastError}; retrying full snapshot");
            SyncFull();
            return;
        }
        LastError = null;
        _previousEntities = SceneProjectionSerializer.BuildEntityMap(
            _document, Identity, _visibleEntities);
        _pendingRevision = target;
    }

    private void OnSelectionChanged(object? sender, SelectionChangedEventArgs e)
        => PushSelection();

    private void PushSelection()
    {
        // The native gizmo uses the first selected object's basis for Local
        // space, so preserve the active/primary item at index 0.
        var ordered = new List<UiId>();
        if (_selection.SelectedId is { } primary)
            ordered.Add(primary);
        foreach (var id in _selection.SelectedIds)
        {
            if (id != _selection.SelectedId)
                ordered.Add(id);
        }

        var nativeIds = new List<ulong>();
        foreach (var id in ordered)
        {
            if (Identity.TryGetNativeId(id, out var nativeId))
                nativeIds.Add(nativeId);
        }
        _source.SetSelection(nativeIds);
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        _document.Changed -= OnDocumentChanged;
        _selection.Changed -= OnSelectionChanged;
    }
}
