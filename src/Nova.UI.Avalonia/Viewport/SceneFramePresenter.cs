using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Avalonia.Viewport;

/// <summary>
/// Presents engine frames into an Avalonia <see cref="Image"/>.
///
/// The DPI contract is the same one the legacy presenter proved: the bitmap is
/// created at <c>96 × renderScaling</c> so its natural size equals the canvas
/// DIP size and <c>Stretch=None</c> maps 1:1 without clipping. Unlike the old
/// implementation, the bitmap is **reused in place** while size and scale are
/// stable; it is only reallocated when either actually changes.
/// </summary>
public sealed class SceneFramePresenter
{
    private WriteableBitmap? _bitmap;
    private PixelSize _bitmapSize;
    private double _bitmapScale;

    public Image? Target { get; set; }

    public int BitmapAllocations { get; private set; }

    public ulong DisplayedFrameId { get; private set; }

    public bool HasFrame => _bitmap is not null;

    /// <summary>Drops the current surface (viewport detached or backend lost).</summary>
    public void Reset()
    {
        if (Target is not null)
            Target.Source = null;
        _bitmap = null;
        _bitmapSize = default;
        _bitmapScale = 0d;
        DisplayedFrameId = 0;
    }

    /// <summary>
    /// True when the reusable bitmap cannot serve the incoming frame: the
    /// surface does not exist yet, its pixel size changed, or the render
    /// scaling moved enough to alter the DIP contract. Exposed so the reuse
    /// rule is regression-tested without a live render backend.
    /// </summary>
    public static bool RequiresReallocation(
        PixelSize? currentSize, double currentScale,
        PixelSize size, double scale)
        => currentSize is null
           || currentSize.Value != size
           || Math.Abs(currentScale - scale) > 0.0001d;

    /// <summary>
    /// Writes one frame. Returns false for a stale frame id or a missing target;
    /// callers must not treat that as an error.
    /// </summary>
    public bool Present(ViewportFrame frame, double renderScaling)
    {
        ArgumentNullException.ThrowIfNull(frame);

        if (Target is null)
            return false;

        // Frames are strictly monotonic; a late packet must never win.
        if (frame.FrameId <= DisplayedFrameId)
            return false;

        var scale = double.IsFinite(renderScaling) && renderScaling > 0d ? renderScaling : 1d;
        var size = new PixelSize(frame.Width, frame.Height);

        if (RequiresReallocation(
                _bitmap is null ? null : _bitmapSize, _bitmapScale, size, scale))
        {
            _bitmap = new WriteableBitmap(
                size,
                new Vector(96d * scale, 96d * scale),
                PixelFormat.Rgba8888,
                AlphaFormat.Unpremul);
            _bitmapSize = size;
            _bitmapScale = scale;
            BitmapAllocations++;
            Target.Source = _bitmap;
        }

        // ViewportFrameCodec already flips GL's bottom-left rows. The common
        // stride-equals-width*4 case is therefore one whole-buffer copy.
        using (var framebuffer = _bitmap.Lock())
        {
            var rowBytes = frame.Width * 4;
            if (framebuffer.RowBytes == rowBytes)
            {
                Marshal.Copy(
                    frame.Rgba, 0, framebuffer.Address, frame.Rgba.Length);
            }
            else
            {
                for (var y = 0; y < frame.Height; y++)
                {
                    Marshal.Copy(
                        frame.Rgba,
                        y * rowBytes,
                        framebuffer.Address + y * framebuffer.RowBytes,
                        rowBytes);
                }
            }
        }

        Target.InvalidateVisual();
        DisplayedFrameId = frame.FrameId;
        return true;
    }
}
