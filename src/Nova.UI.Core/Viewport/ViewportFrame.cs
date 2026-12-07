using System.Buffers.Binary;

namespace Nova.UI.Core.Viewport;

/// <summary>
/// One decoded presentation frame in Avalonia top-left row order. The RGBA
/// buffer is reused by the transport where possible; consumers must not retain
/// it beyond the current present.
/// </summary>
public sealed class ViewportFrame
{
    public ViewportFrame(
        ulong frameId,
        int width,
        int height,
        byte[] rgba,
        int rgbaOffset = 0)
    {
        ArgumentNullException.ThrowIfNull(rgba);
        FrameId = frameId;
        Width = width;
        Height = height;
        Rgba = rgba;
        RgbaOffset = rgbaOffset;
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

    /// <summary>Exact metadata fetched with this frame when the host supports it.</summary>
    public ViewportFrameMetadata? Metadata { get; init; }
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
        byte[]? reuse = null)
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
        frame = new ViewportFrame(frameId, width, height, rgba);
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
        out string? error)
    {
        frame = null;
        if (!TryReadHeader(buffer, length, out var width, out var height,
                out var frameId, out _, out error))
        {
            return false;
        }

        frame = new ViewportFrame(
            frameId, width, height, buffer!, HeaderBytes);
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
