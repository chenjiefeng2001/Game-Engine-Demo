using System.IO.Compression;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Services.Viewport;

/// <summary>
/// Encodes a presented viewport frame to PNG bytes for screenshot export.
/// The frame is the readback RGBA payload in top-left row order (the same
/// bytes the presenter shows), packed at Width*4 per row. Returns null for
/// degenerate frames instead of fabricating an image.
/// </summary>
public static class ViewportFramePngEncoder
{
    private static readonly uint[] CrcTable = BuildCrcTable();

    public static byte[]? Encode(ViewportFrame frame)
    {
        ArgumentNullException.ThrowIfNull(frame);
        if (frame.Width <= 0 || frame.Height <= 0)
            return null;
        var rowBytes = (long)frame.Width * 4;
        var payloadBytes = rowBytes * frame.Height;
        if (payloadBytes <= 0 ||
            frame.RgbaOffset < 0 ||
            frame.RgbaOffset + payloadBytes > frame.Rgba.Length)
            return null;

        // Filtered scanlines: filter type 0 byte + packed RGBA row.
        using var filtered = new MemoryStream();
        var filter = new byte[1 + frame.Width * 4];
        for (var y = 0; y < frame.Height; y++)
        {
            filter[0] = 0;
            Array.Copy(frame.Rgba, frame.RgbaOffset + y * rowBytes,
                filter, 1, frame.Width * 4);
            filtered.Write(filter, 0, filter.Length);
        }

        // zlib wrapper around raw DEFLATE, per RFC 1950.
        using var compressed = new MemoryStream();
        compressed.WriteByte(0x78);
        compressed.WriteByte(0x9C);
        using (var deflate = new DeflateStream(compressed,
                   CompressionLevel.Optimal, leaveOpen: true))
        {
            var raw = filtered.ToArray();
            deflate.Write(raw, 0, raw.Length);
        }
        var adler = Adler32(filtered.ToArray());
        Span<byte> adlerBytes = stackalloc byte[4];
        System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(
            adlerBytes, adler);
        compressed.Write(adlerBytes);

        using var png = new MemoryStream();
        png.Write(new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A });
        var ihdr = new byte[13];
        System.Buffers.Binary.BinaryPrimitives.WriteInt32BigEndian(ihdr, frame.Width);
        System.Buffers.Binary.BinaryPrimitives.WriteInt32BigEndian(
            ihdr.AsSpan(4), frame.Height);
        ihdr[8] = 8;  // bit depth
        ihdr[9] = 6;  // color type RGBA
        ihdr[10] = 0; // compression
        ihdr[11] = 0; // filter
        ihdr[12] = 0; // interlace
        WriteChunk(png, "IHDR", ihdr);
        WriteChunk(png, "IDAT", compressed.ToArray());
        WriteChunk(png, "IEND", Array.Empty<byte>());
        return png.ToArray();
    }

    private static void WriteChunk(Stream stream, string type, byte[] data)
    {
        Span<byte> header = stackalloc byte[8];
        System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(
            header, (uint)data.Length);
        var typeBytes = System.Text.Encoding.ASCII.GetBytes(type);
        typeBytes.CopyTo(header[4..]);
        stream.Write(header);
        stream.Write(data, 0, data.Length);
        var crc = Crc32(typeBytes);
        crc = UpdateCrc(crc, data);
        Span<byte> crcBytes = stackalloc byte[4];
        System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(
            crcBytes, crc ^ 0xFFFFFFFFu);
        stream.Write(crcBytes);
    }

    private static uint[] BuildCrcTable()
    {
        var table = new uint[256];
        for (uint i = 0; i < 256; i++)
        {
            var c = i;
            for (var k = 0; k < 8; k++)
                c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        return table;
    }

    private static uint Crc32(ReadOnlySpan<byte> data) =>
        UpdateCrc(0xFFFFFFFFu, data);

    private static uint UpdateCrc(uint crc, ReadOnlySpan<byte> data)
    {
        foreach (var b in data)
            crc = CrcTable[(crc ^ b) & 0xFF] ^ (crc >> 8);
        return crc;
    }

    private static uint Adler32(ReadOnlySpan<byte> data)
    {
        const uint mod = 65521;
        uint a = 1, b = 0;
        foreach (var by in data)
        {
            a = (a + by) % mod;
            b = (b + a) % mod;
        }
        return (b << 16) | a;
    }
}
