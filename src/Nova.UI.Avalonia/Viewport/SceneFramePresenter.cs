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

        if (_bitmap is null
            || _bitmapSize != size
            || Math.Abs(_bitmapScale - scale) > 0.0001d)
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

        // GL rows start bottom-left; Avalonia's WriteableBitmap is top-left.
        using (var framebuffer = _bitmap.Lock())
        {
            var rowBytes = frame.Width * 4;
            for (var y = 0; y < frame.Height; y++)
            {
                var sourceRow = frame.Height - 1 - y;
                Marshal.Copy(
                    frame.Rgba,
                    sourceRow * rowBytes,
                    framebuffer.Address + y * framebuffer.RowBytes,
                    rowBytes);
            }
        }

        Target.InvalidateVisual();
        DisplayedFrameId = frame.FrameId;
        return true;
    }
}
