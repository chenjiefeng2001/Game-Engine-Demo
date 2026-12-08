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
public sealed class SharedTexturePresenter : IDisposable
{
    private const string SharedHandleType =
        KnownPlatformGraphicsExternalImageHandleTypes.D3D11TextureGlobalSharedHandle;

    private Control? _host;
    private ICompositionGpuInterop? _interop;
    private CompositionDrawingSurface? _surface;
    private CompositionSurfaceVisual? _visual;
    private ICompositionImportedGpuImage? _image;
    private uint _importedGeneration;
    private ulong _importedHandle;
    private ulong _lastPresentedFrameId;
    private bool _initializing;
    private bool _disposed;
    private volatile bool _failed;
    private int _updateInFlight;
    private string? _failureReason;

    public bool IsReady
        => !_disposed && !_failed && _interop is not null && _surface is not null
           && _visual is not null;

    public bool IsFailed => _failed;

    public string? FailureReason => _failureReason;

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
        if (_disposed || _failed || IsReady || _initializing)
            return false;
        if (!Dispatcher.UIThread.CheckAccess())
            return false;
        if (host.GetVisualRoot() is null)
            return false;

        _host = host;
        _initializing = true;
        _ = InitializeAsync(host);
        return true;
    }

    private async Task InitializeAsync(Control host)
    {
        try
        {
            var element = ElementComposition.GetElementVisual(host);
            if (element is null)
            {
                _failureReason = "host has no composition visual";
                _failed = true;
                return;
            }

            var compositor = element.Compositor;
            var interop = await compositor.TryGetCompositionGpuInterop();
            if (_disposed)
                return;

            if (interop is null)
            {
                _failureReason = "compositor has no GPU interop";
                _failed = true;
                return;
            }

            if (interop.IsLost)
            {
                _failureReason = "GPU interop device is lost";
                _failed = true;
                return;
            }

            if (!HasImportCapabilities(
                    interop.SupportedImageHandleTypes,
                    interop.GetSynchronizationCapabilities(SharedHandleType)))
            {
                _failureReason = "compositor cannot import keyed-mutex D3D11 textures";
                _failed = true;
                return;
            }

            var surface = compositor.CreateDrawingSurface();
            var visual = compositor.CreateSurfaceVisual();
            visual.Surface = surface;
            visual.Size = new Vector(
                Math.Max(1d, host.Bounds.Width),
                Math.Max(1d, host.Bounds.Height));

            _interop = interop;
            _surface = surface;
            _visual = visual;
            ElementComposition.SetElementChildVisual(host, visual);
        }
        catch (Exception ex)
        {
            _failureReason = ex.GetType().Name;
            _failed = true;
        }
        finally
        {
            _initializing = false;
        }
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
        if (_disposed || _failed || !IsReady)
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
                DisposeImported(previous);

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
            _failureReason = ex.GetType().Name;
            _failed = true;
            return false;
        }
    }

    private void ObserveUpdate(Task task)
    {
        Interlocked.Exchange(ref _updateInFlight, 0);
        if (task.IsCompletedSuccessfully)
            return;

        _failureReason = task.Exception?.GetBaseException().GetType().Name
            ?? "composition update was canceled";
        _failed = true;
        _ = task.Exception;
    }

    public void Dispose()
    {
        if (_disposed)
            return;
        if (!Dispatcher.UIThread.CheckAccess())
        {
            Dispatcher.UIThread.Post(Dispose);
            return;
        }

        _disposed = true;
        FreeComposition();
    }

    /// <summary>
    /// Releases the imported image and detaches the composition visual while
    /// keeping the presenter reusable. Used when the native producer reports
    /// that the shared texture is no longer valid and the panel must fall back
    /// to the readback image.
    /// </summary>
    public void Reset()
    {
        if (_disposed)
            return;
        if (!Dispatcher.UIThread.CheckAccess())
        {
            Dispatcher.UIThread.Post(Reset);
            return;
        }

        FreeComposition();
        _failed = false;
        _failureReason = null;
    }

    private void FreeComposition()
    {
        var host = _host;
        var visual = _visual;
        _visual = null;
        if (host is not null && visual is not null)
            ElementComposition.SetElementChildVisual(host, null);

        var image = _image;
        _image = null;
        DisposeImported(image);

        _surface?.Dispose();
        _surface = null;
        _interop = null;
        _host = null;
        _importedGeneration = 0;
        _importedHandle = 0;
        _lastPresentedFrameId = 0;
    }

    private void DisposeImported(ICompositionImportedGpuImage? image)
    {
        if (image is null)
            return;
        try
        {
            _ = image.DisposeAsync().AsTask();
        }
        catch (Exception)
        {
            // A lost device or a detached compositor is already terminal for
            // this import; the PBO path remains the honest fallback.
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
