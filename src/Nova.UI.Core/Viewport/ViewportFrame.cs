using System.Buffers.Binary;
using System.Threading;

namespace Nova.UI.Core.Viewport;

/// <summary>
/// Monotonic generation token for a reusable frame buffer. Each successful
/// fetch advances the token; every previously acquired lease becomes stale.
/// </summary>
public sealed class ViewportFrameGeneration
{
    private long _current;

    public ulong Current => unchecked((ulong)Volatile.Read(ref _current));

    public ulong Advance()
        => unchecked((ulong)Interlocked.Increment(ref _current));
}

/// <summary>
/// One decoded presentation frame in Avalonia top-left row order. The RGBA
/// buffer may be reused by the transport; check <see cref="IsLeaseValid"/> or
/// hold a <see cref="ViewportFrameLease"/> before retaining borrowed pixels.
/// </summary>
public sealed class ViewportFrame
{
    private readonly ViewportFrameGeneration? _generationSource;

    public ViewportFrame(
        ulong frameId,
        int width,
        int height,
        byte[] rgba,
        int rgbaOffset = 0,
        ulong generation = 0,
        ViewportFrameGeneration? generationSource = null)
    {
        ArgumentNullException.ThrowIfNull(rgba);
        FrameId = frameId;
        Width = width;
        Height = height;
        Rgba = rgba;
        RgbaOffset = rgbaOffset;
        Generation = generation;
        _generationSource = generationSource;
    }

    public ulong FrameId { get; }
    public int Width { get; }
    public int Height { get; }
    public byte[] Rgba { get; }

    /// <summary>
    /// Byte offset of the first pixel inside <see cref="Rgba"/>. Async frames
    /// already arrive top-left from the host, so they can reference the packet
    /// in place instead of paying a full-buffer reorder copy.
    /// </summary>
    public int RgbaOffset { get; }

    /// <summary>
    /// Frame-buffer generation captured when this frame was decoded. Owned
    /// buffers stay valid forever; borrowed shared buffers are tied to a
    /// <see cref="ViewportFrameGeneration"/> source.
    /// </summary>
    public ulong Generation { get; }

    /// <summary>
    /// True while this frame still refers to the current contents of its
    /// backing buffer (always true for frames with an owned RGBA buffer).
    /// </summary>
    public bool IsLeaseValid
        => _generationSource is null || _generationSource.Current == Generation;

    /// <summary>Creates an ownership-guarded view over this frame's pixels.</summary>
    public ViewportFrameLease AcquireLease() => new(this);

    public ViewportFrame WithMetadata(ViewportFrameMetadata metadata)
        => new(FrameId, Width, Height, Rgba, RgbaOffset, Generation,
            _generationSource)
        {
            Metadata = metadata,
        };

    /// <summary>Exact metadata fetched with this frame when the host supports it.</summary>
    public ViewportFrameMetadata? Metadata { get; init; }
}

/// <summary>
/// Borrowed view over a <see cref="ViewportFrame"/>. Once the producer
/// advances the buffer generation (or the lease is disposed), the pixels must
/// no longer be read through this lease.
/// </summary>
public sealed class ViewportFrameLease : IDisposable
{
    private readonly ViewportFrame _frame;
    private readonly ulong _generation;
    private bool _disposed;

    internal ViewportFrameLease(ViewportFrame frame)
    {
        ArgumentNullException.ThrowIfNull(frame);
        _frame = frame;
        _generation = frame.Generation;
    }

    public ViewportFrame Frame => _frame;
    public ulong Generation => _generation;

    public bool IsValid
        => !_disposed && _frame.Generation == _generation
           && _frame.FrameId != 0 && _frame.IsLeaseValid;

    public bool TryGetFrame(out ViewportFrame? frame)
    {
        if (!IsValid)
        {
            frame = null;
            return false;
        }
        frame = _frame;
        return true;
    }

    public void Dispose() => _disposed = true;
}

/// <summary>
/// Decodes the frozen <c>GET_PRESENTATION_FRAME</c> packet:
/// <c>width(int32) | height(int32) | frame_id(uint64) | RGBA8 rows</c>.
/// Validation is strict so a truncated or oversized packet never reaches the
/// bitmap writer.
/// </summary>
public static class ViewportFrameCodec
{
    public const int HeaderBytes = 16;
    public const int MaxWidth = 3840;
    public const int MaxHeight = 2160;

    public static bool TryDecode(
        byte[]? buffer,
        int length,
        out ViewportFrame? frame,
        out string? error,
        byte[]? reuse = null,
        ulong generation = 0,
        ViewportFrameGeneration? generationSource = null)
    {
        frame = null;
        if (!TryReadHeader(buffer, length, out var width, out var height,
                out var frameId, out var payload, out error))
        {
            return false;
        }

        var rgba = reuse is { } cached && cached.Length == payload
            ? cached
            : new byte[payload];

        // GL readback is bottom-left; Avalonia WriteableBitmap is top-left.
        // Flip here (managed Buffer.BlockCopy) so the presenter can issue one
        // whole-buffer Marshal.Copy in the common stride == width*4 case.
        var rowBytes = width * 4;
        for (var y = 0; y < height; y++)
        {
            Buffer.BlockCopy(
                buffer!,
                HeaderBytes + (height - 1 - y) * rowBytes,
                rgba,
                y * rowBytes,
                rowBytes);
        }
        frame = new ViewportFrame(frameId, width, height, rgba, 0,
            generation, generationSource);
        return true;
    }

    /// <summary>
    /// Decodes a packet the native host already wrote in top-left row order.
    /// The returned frame references <paramref name="buffer"/> and therefore
    /// must be presented before the next fetch reuses that packet.
    /// </summary>
    public static bool TryDecodeTopLeft(
        byte[]? buffer,
        int length,
        out ViewportFrame? frame,
        out string? error,
        ulong generation = 0,
        ViewportFrameGeneration? generationSource = null)
    {
        frame = null;
        if (!TryReadHeader(buffer, length, out var width, out var height,
                out var frameId, out _, out error))
        {
            return false;
        }

        frame = new ViewportFrame(
            frameId, width, height, buffer!, HeaderBytes,
            generation, generationSource);
        return true;
    }

    private static bool TryReadHeader(
        byte[]? buffer,
        int length,
        out int width,
        out int height,
        out ulong frameId,
        out int payload,
        out string? error)
    {
        width = 0;
        height = 0;
        frameId = 0;
        payload = 0;
        error = null;

        if (buffer is null || length < HeaderBytes)
        {
            error = "packet is shorter than the header";
            return false;
        }

        if (length > buffer.Length)
        {
            error = "declared length exceeds the buffer";
            return false;
        }

        width = BinaryPrimitives.ReadInt32LittleEndian(buffer.AsSpan(0, 4));
        height = BinaryPrimitives.ReadInt32LittleEndian(buffer.AsSpan(4, 4));
        frameId = BinaryPrimitives.ReadUInt64LittleEndian(buffer.AsSpan(8, 8));

        if (width <= 0 || height <= 0 || width > MaxWidth || height > MaxHeight)
        {
            error = $"frame size {width}x{height} is outside the packet capacity";
            return false;
        }

        if (frameId == 0)
        {
            error = "frame_id must be non-zero";
            return false;
        }

        var bytes = (long)width * height * 4;
        if (length < HeaderBytes + bytes)
        {
            error = $"packet is truncated: need {HeaderBytes + bytes} bytes, got {length}";
            return false;
        }

        payload = (int)bytes;
        return true;
    }
}
