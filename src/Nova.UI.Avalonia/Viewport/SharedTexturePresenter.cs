using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Platform;
using Avalonia.Rendering.Composition;
using Avalonia.Threading;
using Avalonia.VisualTree;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Avalonia.Viewport;

/// <summary>Explicit lifecycle state of the shared-texture compositor path.</summary>
public enum SharedTexturePresenterState
{
    Created,
    Importing,
    Active,
    Retiring,
    Disposed,
    Failed,
}

/// <summary>
/// Imports the native D3D11 keyed-mutex presentation texture into Avalonia's
/// compositor. The import is deliberately capability-driven: the compositor
/// must advertise the legacy global shared handle and keyed-mutex
/// synchronization, otherwise <see cref="IsReady"/> stays false and the caller
/// keeps presenting RGBA readback frames.
///
/// The producer publishes key 1 and expects the consumer to take key 1 and
/// release key 0 for each new frame. Only a frame id that advanced is submitted,
/// so a stale poll can never block the render thread on the keyed mutex.
/// </summary>
public sealed class SharedTexturePresenter : IDisposable, IAsyncDisposable
{
    private const string SharedHandleType =
        KnownPlatformGraphicsExternalImageHandleTypes.D3D11TextureGlobalSharedHandle;

    private readonly object _gate = new();
    private readonly List<Task> _retiringTasks = [];
    private Control? _host;
    private ICompositionGpuInterop? _interop;
    private CompositionDrawingSurface? _surface;
    private CompositionSurfaceVisual? _visual;
    private ICompositionImportedGpuImage? _image;
    private uint _importedGeneration;
    private ulong _importedHandle;
    private ulong _lastPresentedFrameId;
    private int _stateValue;
    private int _updateInFlight;
    private long _compositionGeneration;
    private Task? _initializeTask;
    private Task? _updateTask;
    private string? _failureReason;
    private string? _lastDiagnostic;

    public SharedTexturePresenterState State
        => (SharedTexturePresenterState)Volatile.Read(ref _stateValue);

    /// <summary>Timeout applied while <see cref="DisposeAsync"/> drains GPU work.</summary>
    public TimeSpan DisposeTimeout { get; set; } = TimeSpan.FromSeconds(5);

    /// <summary>Optional diagnostic sink (for tests and host logging).</summary>
    public Action<string>? DiagnosticLog { get; set; }

    public string? LastDiagnostic => Volatile.Read(ref _lastDiagnostic);

    public bool IsReady
    {
        get
        {
            lock (_gate)
            {
                return State == SharedTexturePresenterState.Active &&
                       _interop is not null && _surface is not null &&
                       _visual is not null;
            }
        }
    }

    public bool IsFailed => State == SharedTexturePresenterState.Failed;

    public string? FailureReason
    {
        get
        {
            lock (_gate)
                return _failureReason;
        }
    }

    public ulong DisplayedFrameId => _lastPresentedFrameId;

    /// <summary>
    /// True when the native snapshot can be presented as a GPU texture. This is
    /// intentionally stricter than <c>Available</c>: a zero frame id means the
    /// producer exists but has not published a frame yet.
    /// </summary>
    public static bool IsUsableSnapshot(PresentationSharedTextureSnapshot snapshot)
        => snapshot.Available
           && snapshot.Backend == 3
           && snapshot.Status == 0
           && snapshot.Handle != 0
           && snapshot.FrameId != 0
           && snapshot.Width > 0
           && snapshot.Height > 0
           && TryMapFormat(snapshot.Format, out _);

    /// <summary>
    /// Import requires the compositor to understand the exact handle type and
    /// keyed-mutex synchronization used by the native producer.
    /// </summary>
    public static bool HasImportCapabilities(
        IReadOnlyList<string> supportedImageHandleTypes,
        CompositionGpuImportedImageSynchronizationCapabilities synchronization)
        => supportedImageHandleTypes.Contains(SharedHandleType)
           && synchronization.HasFlag(
               CompositionGpuImportedImageSynchronizationCapabilities.KeyedMutex);

    /// <summary>
    /// Starts compositor interop discovery for <paramref name="host"/>. Safe to
    /// call from every frame; initialization runs at most once and only when
    /// the host is attached to a visual tree.
    /// </summary>
    public bool TryStart(Control host)
    {
        ArgumentNullException.ThrowIfNull(host);
        if (!Dispatcher.UIThread.CheckAccess())
            return false;
        if (host.GetVisualRoot() is null)
            return false;

        lock (_gate)
        {
            if (State != SharedTexturePresenterState.Created)
                return false;
            _host = host;
            var generation = ++_compositionGeneration;
            TransitionTo(SharedTexturePresenterState.Importing);
            var task = InitializeAsync(host, generation);
            _initializeTask = task;
            ObserveFaults(task);
        }
        return true;
    }

    private void TransitionTo(SharedTexturePresenterState state)
        => Volatile.Write(ref _stateValue, (int)state);

    private async Task InitializeAsync(Control host, long generation)
    {
        try
        {
            var element = ElementComposition.GetElementVisual(host);
            if (element is null)
            {
                FailIfCurrent(generation, "host has no composition visual");
                return;
            }

            var compositor = element.Compositor;
            var interop = await compositor.TryGetCompositionGpuInterop();
            if (!IsCurrentGeneration(generation))
                return;

            if (interop is null)
            {
                FailIfCurrent(generation, "compositor has no GPU interop");
                return;
            }

            if (interop.IsLost)
            {
                FailIfCurrent(generation, "GPU interop device is lost");
                return;
            }

            if (!HasImportCapabilities(
                    interop.SupportedImageHandleTypes,
                    interop.GetSynchronizationCapabilities(SharedHandleType)))
            {
                FailIfCurrent(generation,
                    "compositor cannot import keyed-mutex D3D11 textures");
                return;
            }

            var surface = compositor.CreateDrawingSurface();
            var visual = compositor.CreateSurfaceVisual();
            visual.Surface = surface;
            visual.Size = new Vector(
                Math.Max(1d, host.Bounds.Width),
                Math.Max(1d, host.Bounds.Height));

            var committed = false;
            lock (_gate)
            {
                if (IsCurrentGenerationLocked(generation) &&
                    State == SharedTexturePresenterState.Importing)
                {
                    _interop = interop;
                    _surface = surface;
                    _visual = visual;
                    _failureReason = null;
                    TransitionTo(SharedTexturePresenterState.Active);
                    committed = true;
                }
            }
            if (!committed)
            {
                surface.Dispose();
                return;
            }
            ElementComposition.SetElementChildVisual(host, visual);
        }
        catch (Exception ex)
        {
            FailIfCurrent(generation, ex.GetType().Name);
        }
    }

    private bool IsCurrentGeneration(long generation)
    {
        lock (_gate)
            return IsCurrentGenerationLocked(generation);
    }

    private bool IsCurrentGenerationLocked(long generation)
        => _compositionGeneration == generation &&
           State is not (SharedTexturePresenterState.Retiring or
               SharedTexturePresenterState.Disposed or
               SharedTexturePresenterState.Failed);

    private void FailIfCurrent(long generation, string reason)
    {
        var apply = false;
        lock (_gate)
        {
            if (IsCurrentGenerationLocked(generation) &&
                State != SharedTexturePresenterState.Failed)
            {
                _failureReason = reason;
                TransitionTo(SharedTexturePresenterState.Failed);
                apply = true;
            }
        }
        if (apply)
            ReportDiagnostic("shared texture failed: " + reason);
    }

    private void Fail(string reason)
    {
        var apply = false;
        lock (_gate)
        {
            if (State is SharedTexturePresenterState.Created
                or SharedTexturePresenterState.Importing
                or SharedTexturePresenterState.Active)
            {
                _failureReason = reason;
                TransitionTo(SharedTexturePresenterState.Failed);
                apply = true;
            }
        }
        if (apply)
            ReportDiagnostic("shared texture failed: " + reason);
    }

    /// <summary>
    /// Submits one published frame. Returns false for a stale frame id, an
    /// in-flight update, or a producer that no longer satisfies the contract.
    /// The keyed mutex is acquired with key 1 and released with key 0, matching
    /// the native producer.
    /// </summary>
    public bool TryPresent(
        PresentationSharedTextureSnapshot snapshot,
        double renderScaling)
    {
        if (State != SharedTexturePresenterState.Active || !IsReady)
            return false;
        if (!IsUsableSnapshot(snapshot))
            return false;
        if (Volatile.Read(ref _updateInFlight) != 0)
            return false;
        if (snapshot.FrameId <= _lastPresentedFrameId)
            return false;
        if (!TryMapFormat(snapshot.Format, out var format))
            return false;

        var scale = double.IsFinite(renderScaling) && renderScaling > 0d
            ? renderScaling
            : 1d;
        if (_visual is not null)
        {
            _visual.Size = new Vector(
                snapshot.Width / scale,
                snapshot.Height / scale);
        }

        try
        {
            var needsImport = _image is null
                || _importedGeneration != snapshot.Generation
                || _importedHandle != snapshot.Handle;
            if (needsImport)
            {
                var previous = _image;
                _image = null;
                if (previous is not null)
                    StartDisposeImported(previous);

                _image = _interop!.ImportImage(
                    new SharedHandle((nint)(long)snapshot.Handle),
                    new PlatformGraphicsExternalImageProperties
                    {
                        Width = (int)snapshot.Width,
                        Height = (int)snapshot.Height,
                        Format = format,
                        // The producer copies the GL presentation texture row
                        // for row, so the D3D11 texture keeps GL's bottom-left
                        // row order. Declaring it as top-left would flip the
                        // viewport vertically on the compositor.
                        TopLeftOrigin = false,
                    });
                _importedGeneration = snapshot.Generation;
                _importedHandle = snapshot.Handle;
            }

            // Mark in-flight before posting the server job so the next UI tick
            // cannot queue a second update against the same keyed mutex.
            Interlocked.Exchange(ref _updateInFlight, 1);
            _lastPresentedFrameId = snapshot.FrameId;
            var task = _surface!.UpdateWithKeyedMutexAsync(_image!, 1u, 0u);
            lock (_gate)
                _updateTask = task;
            task.ContinueWith(
                ObserveUpdate,
                CancellationToken.None,
                TaskContinuationOptions.ExecuteSynchronously,
                TaskScheduler.Default);
            return true;
        }
        catch (Exception ex)
        {
            Interlocked.Exchange(ref _updateInFlight, 0);
            Fail(ex.GetType().Name);
            return false;
        }
    }

    private void ObserveUpdate(Task task)
    {
        Interlocked.Exchange(ref _updateInFlight, 0);
        lock (_gate)
        {
            if (ReferenceEquals(_updateTask, task))
                _updateTask = null;
        }
        if (task.IsCompletedSuccessfully)
            return;

        var reason = task.Exception?.GetBaseException().GetType().Name
            ?? "composition update was canceled";
        _ = task.Exception;
        if (State is SharedTexturePresenterState.Retiring
            or SharedTexturePresenterState.Disposed)
        {
            ReportDiagnostic("shared texture update faulted during retire: " + reason);
            return;
        }
        Fail(reason);
    }

    public void Dispose()
    {
        var task = DisposeAsync().AsTask();
        if (task.IsFaulted)
            _ = task.Exception;
        else if (!task.IsCompleted)
            ObserveFaults(task);
    }

    public ValueTask DisposeAsync() => new(DisposeAsyncCore());

    private async Task DisposeAsyncCore()
    {
        Task? initializeTask;
        Task? updateTask;
        Task[] retiring;
        lock (_gate)
        {
            if (State == SharedTexturePresenterState.Disposed)
                return;
            if (State != SharedTexturePresenterState.Retiring)
            {
                _compositionGeneration++;
                TransitionTo(SharedTexturePresenterState.Retiring);
            }
            initializeTask = _initializeTask;
            updateTask = _updateTask;
            retiring = _retiringTasks.ToArray();
        }

        var pending = new List<Task>();
        if (initializeTask is not null)
            pending.Add(initializeTask);
        if (updateTask is not null)
            pending.Add(updateTask);
        pending.AddRange(retiring);
        if (pending.Count > 0)
            await WaitWithTimeoutAsync(pending, "pending GPU work").ConfigureAwait(false);

        if (HasCompositionResources() && !Dispatcher.UIThread.CheckAccess())
            await InvokeOnUiThreadAsync(FinishDisposeOnUiAsync).ConfigureAwait(false);
        else
            await FinishDisposeOnUiAsync().ConfigureAwait(false);
    }

    private bool HasCompositionResources()
    {
        lock (_gate)
            return _host is not null || _visual is not null ||
                   _image is not null || _surface is not null;
    }

    private static async Task InvokeOnUiThreadAsync(Func<Task> action)
    {
        if (Dispatcher.UIThread.CheckAccess())
        {
            await action().ConfigureAwait(false);
            return;
        }
        var completion = new TaskCompletionSource(
            TaskCreationOptions.RunContinuationsAsynchronously);
        Dispatcher.UIThread.Post(async () =>
        {
            try
            {
                await action();
                completion.TrySetResult();
            }
            catch (Exception ex)
            {
                completion.TrySetException(ex);
            }
        });
        await completion.Task.ConfigureAwait(false);
    }

    private async Task FinishDisposeOnUiAsync()
    {
        var detached = DetachComposition();
        DetachVisual(detached.Host, detached.Visual);
        var pending = new List<Task>();
        if (detached.Image is not null)
        {
            var imageTask = StartDisposeImported(detached.Image);
            if (imageTask is not null)
                pending.Add(imageTask);
        }
        try
        {
            detached.Surface?.Dispose();
        }
        catch (Exception ex)
        {
            ReportDiagnostic("shared texture surface dispose failed: " +
                ex.GetType().Name);
        }

        lock (_gate)
        {
            foreach (var task in _retiringTasks)
            {
                if (!pending.Contains(task))
                    pending.Add(task);
            }
            _retiringTasks.Clear();
        }
        if (pending.Count > 0)
            await WaitWithTimeoutAsync(pending, "imported texture disposal")
                .ConfigureAwait(false);

        lock (_gate)
        {
            _initializeTask = null;
            _updateTask = null;
            _compositionGeneration++;
            TransitionTo(SharedTexturePresenterState.Disposed);
        }
    }

    /// <summary>
    /// Releases the imported image and detaches the composition visual while
    /// keeping the presenter reusable. Used when the native producer reports
    /// that the shared texture is no longer valid and the panel must fall back
    /// to the readback image.
    /// </summary>
    public void Reset()
    {
        if (!Dispatcher.UIThread.CheckAccess())
        {
            Dispatcher.UIThread.Post(Reset);
            return;
        }
        lock (_gate)
        {
            if (State is SharedTexturePresenterState.Disposed
                or SharedTexturePresenterState.Retiring)
                return;
            _compositionGeneration++;
            TransitionTo(SharedTexturePresenterState.Retiring);
        }

        var detached = DetachComposition();
        DetachVisual(detached.Host, detached.Visual);
        if (detached.Image is not null)
            StartDisposeImported(detached.Image);
        try
        {
            detached.Surface?.Dispose();
        }
        catch (Exception ex)
        {
            ReportDiagnostic("shared texture surface dispose failed: " +
                ex.GetType().Name);
        }

        lock (_gate)
        {
            _initializeTask = null;
            _updateTask = null;
            _failureReason = null;
            TransitionTo(SharedTexturePresenterState.Created);
        }
    }

    private (Control? Host, CompositionSurfaceVisual? Visual,
        ICompositionImportedGpuImage? Image,
        CompositionDrawingSurface? Surface) DetachComposition()
    {
        lock (_gate)
        {
            var result = (_host, _visual, _image, _surface);
            _visual = null;
            _image = null;
            _surface = null;
            _interop = null;
            _host = null;
            _importedGeneration = 0;
            _importedHandle = 0;
            _lastPresentedFrameId = 0;
            return result;
        }
    }

    private static void DetachVisual(
        Control? host, CompositionSurfaceVisual? visual)
    {
        if (host is not null && visual is not null)
            ElementComposition.SetElementChildVisual(host, null);
    }

    private Task? StartDisposeImported(ICompositionImportedGpuImage? image)
    {
        if (image is null)
            return null;
        Task disposeTask;
        try
        {
            disposeTask = image.DisposeAsync().AsTask();
        }
        catch (Exception ex)
        {
            ReportDiagnostic("shared texture import dispose failed: " +
                ex.GetType().Name);
            return null;
        }
        lock (_gate)
            _retiringTasks.Add(disposeTask);
        ObserveFaults(disposeTask);
        _ = disposeTask.ContinueWith(
            completed =>
            {
                lock (_gate)
                    _retiringTasks.Remove(completed);
                if (completed.IsFaulted)
                {
                    ReportDiagnostic("shared texture import dispose faulted: " +
                        (completed.Exception?.GetBaseException().GetType().Name
                         ?? "unknown"));
                }
                else if (completed.IsCanceled)
                {
                    ReportDiagnostic("shared texture import dispose was canceled");
                }
            },
            CancellationToken.None,
            TaskContinuationOptions.ExecuteSynchronously,
            TaskScheduler.Default);
        return disposeTask;
    }

    private async Task WaitWithTimeoutAsync(
        IReadOnlyList<Task> tasks, string description)
    {
        if (tasks.Count == 0)
            return;
        var all = Task.WhenAll(tasks);
        ObserveFaults(all);
        if (!all.IsCompleted)
        {
            var timeout = DisposeTimeout > TimeSpan.Zero
                ? DisposeTimeout
                : TimeSpan.FromSeconds(5);
            var delay = Task.Delay(timeout);
            var completed = await Task.WhenAny(all, delay).ConfigureAwait(false);
            if (completed != all)
            {
                ReportDiagnostic(
                    $"shared texture dispose timed out after {timeout.TotalMilliseconds:0}ms waiting for {description}");
                return;
            }
        }
        try
        {
            await all.ConfigureAwait(false);
        }
        catch (Exception ex)
        {
            ReportDiagnostic($"shared texture {description} faulted: " +
                ex.GetBaseException().GetType().Name);
        }
    }

    private static void ObserveFaults(Task? task)
    {
        if (task is null)
            return;
        _ = task.ContinueWith(
            static completed => _ = completed.Exception,
            CancellationToken.None,
            TaskContinuationOptions.OnlyOnFaulted |
                TaskContinuationOptions.ExecuteSynchronously,
            TaskScheduler.Default);
    }

    private void ReportDiagnostic(string message)
    {
        Volatile.Write(ref _lastDiagnostic, message);
        try
        {
            DiagnosticLog?.Invoke(message);
        }
        catch
        {
            // Diagnostics must never break the render path.
        }
    }

    private static bool TryMapFormat(
        uint format, out PlatformGraphicsExternalImageFormat mapped)
    {
        switch (format)
        {
            case 0:
                mapped = PlatformGraphicsExternalImageFormat.R8G8B8A8UNorm;
                return true;
            case 1:
                mapped = PlatformGraphicsExternalImageFormat.B8G8R8A8UNorm;
                return true;
            default:
                mapped = default;
                return false;
        }
    }

    private sealed class SharedHandle(nint handle) : IPlatformHandle
    {
        public nint Handle { get; } = handle;

        public string HandleDescriptor { get; } = SharedHandleType;
    }
}
