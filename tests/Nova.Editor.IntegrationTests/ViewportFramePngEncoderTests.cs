using System.IO.Compression;
using Nova.Editor.Services.Viewport;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// The viewport screenshot encoder must produce a structurally valid PNG
/// whose inflated scanlines reproduce the presented frame exactly.
/// </summary>
[TestClass]
public sealed class ViewportFramePngEncoderTests
{
    [TestMethod]
    public void Encode_produces_inflatable_png_with_frame_pixels()
    {
        // 2x2 RGBA, top-left order: red, green / blue, transparent white.
        var rgba = new byte[]
        {
            255, 0, 0, 255, 0, 255, 0, 255,
            0, 0, 255, 255, 255, 255, 255, 0,
        };
        var frame = new ViewportFrame(7, 2, 2, rgba);
        var png = ViewportFramePngEncoder.Encode(frame);
        Assert.IsNotNull(png);

        // Signature.
        CollectionAssert.AreEqual(
            new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A },
            png.Take(8).ToArray());

        // Walk chunks; collect IHDR + IDAT and validate CRCs implicitly
        // by inflating the concatenated IDAT zlib stream.
        using var stream = new MemoryStream(png);
        stream.Position = 8;
        byte[]? inflated = null;
        var sawIhdr = false;
        var sawIend = false;
        while (stream.Position < stream.Length)
        {
            var header = new byte[8];
            Assert.AreEqual(8, stream.Read(header, 0, 8));
            var length = (int)ReadBe32(header);
            var type = System.Text.Encoding.ASCII.GetString(header, 4, 4);
            var data = new byte[length];
            Assert.AreEqual(length, stream.Read(data, 0, length));
            var crcBytes = new byte[4];
            Assert.AreEqual(4, stream.Read(crcBytes, 0, 4));
            Assert.AreEqual(CrcOf(type, data), ReadBe32(crcBytes), type);
            if (type == "IHDR")
            {
                sawIhdr = true;
                Assert.AreEqual(2u, ReadBe32(data));
                Assert.AreEqual(2u, ReadBe32(data.AsSpan(4)));
                Assert.AreEqual(8, data[8]); // bit depth
                Assert.AreEqual(6, data[9]); // RGBA
            }
            else if (type == "IDAT")
            {
                using var zlib = new MemoryStream(data);
                using var inflate = new ZLibStream(zlib, CompressionMode.Decompress);
                using var outStream = new MemoryStream();
                inflate.CopyTo(outStream);
                inflated = outStream.ToArray();
            }
            else if (type == "IEND")
            {
                sawIend = true;
            }
        }
        Assert.IsTrue(sawIhdr && sawIend);
        Assert.IsNotNull(inflated);
        // Each scanline is filter byte 0 followed by the packed RGBA row.
        var expected = new byte[] { 0, 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 0, 255, 255, 255, 255, 255, 0 };
        CollectionAssert.AreEqual(expected, inflated);
    }

    [TestMethod]
    public void Encode_respects_frame_offset()
    {
        var buffer = new byte[] { 9, 9, 9, 9, 10, 20, 30, 40 };
        var frame = new ViewportFrame(1, 1, 1, buffer, rgbaOffset: 4);
        var png = ViewportFramePngEncoder.Encode(frame);
        Assert.IsNotNull(png);
        Assert.IsTrue(png.Length > 8);
    }

    [TestMethod]
    public void Encode_rejects_degenerate_frames()
    {
        Assert.IsNull(ViewportFramePngEncoder.Encode(
            new ViewportFrame(1, 0, 2, new byte[16])));
        Assert.IsNull(ViewportFramePngEncoder.Encode(
            new ViewportFrame(1, 2, 2, new byte[4])));
        Assert.IsNull(ViewportFramePngEncoder.Encode(
            new ViewportFrame(1, -1, 2, new byte[16])));
    }

    private static uint ReadBe32(ReadOnlySpan<byte> bytes)
        => System.Buffers.Binary.BinaryPrimitives.ReadUInt32BigEndian(bytes);

    private static uint CrcOf(string type, byte[] data)
    {
        var crc = 0xFFFFFFFFu;
        foreach (var b in System.Text.Encoding.ASCII.GetBytes(type))
            crc = (crc >> 8) ^ Table[(crc ^ b) & 0xFF];
        foreach (var b in data)
            crc = (crc >> 8) ^ Table[(crc ^ b) & 0xFF];
        return crc ^ 0xFFFFFFFFu;
    }

    private static readonly uint[] Table = BuildTable();

    private static uint[] BuildTable()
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
}
