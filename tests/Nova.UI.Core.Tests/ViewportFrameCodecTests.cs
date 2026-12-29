using System.Buffers.Binary;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class ViewportFrameCodecTests
{
    [TestMethod]
    public void Decode_reuses_the_supplied_rgba_buffer_and_flips_to_top_left()
    {
        const int width = 2;
        const int height = 2;
        var packet = new byte[ViewportFrameCodec.HeaderBytes + width * height * 4];
        BinaryPrimitives.WriteInt32LittleEndian(packet.AsSpan(0, 4), width);
        BinaryPrimitives.WriteInt32LittleEndian(packet.AsSpan(4, 4), height);
        BinaryPrimitives.WriteUInt64LittleEndian(packet.AsSpan(8, 8), 7);

        // GL row order: bottom row first (red), then top row (blue).
        packet[16] = 255; packet[17] = 0; packet[18] = 0; packet[19] = 255;
        packet[20] = 255; packet[21] = 0; packet[22] = 0; packet[23] = 255;
        packet[24] = 0; packet[25] = 0; packet[26] = 255; packet[27] = 255;
        packet[28] = 0; packet[29] = 0; packet[30] = 255; packet[31] = 255;

        var reuse = new byte[width * height * 4];
        Assert.IsTrue(ViewportFrameCodec.TryDecode(
            packet, packet.Length, out var frame, out var error, reuse));
        Assert.IsNull(error);
        Assert.IsNotNull(frame);
        Assert.AreSame(reuse, frame!.Rgba);
        Assert.AreEqual(0, frame.Rgba[0], "top-left row must come first");
        Assert.AreEqual(0, frame.Rgba[1]);
        Assert.AreEqual(255, frame.Rgba[2]);
        Assert.AreEqual(255, frame.Rgba[8], "bottom row follows the top row");
        Assert.AreEqual(0, frame.Rgba[9]);
        Assert.AreEqual(0, frame.Rgba[10]);
    }

    [TestMethod]
    public void TopLeft_decode_references_the_packet_payload_without_reordering()
    {
        const int width = 2;
        const int height = 2;
        var packet = new byte[ViewportFrameCodec.HeaderBytes + width * height * 4];
        BinaryPrimitives.WriteInt32LittleEndian(packet.AsSpan(0, 4), width);
        BinaryPrimitives.WriteInt32LittleEndian(packet.AsSpan(4, 4), height);
        BinaryPrimitives.WriteUInt64LittleEndian(packet.AsSpan(8, 8), 9);

        // v1.36 host already wrote Avalonia top-left order: red row, then blue.
        packet[16] = 255; packet[17] = 0; packet[18] = 0; packet[19] = 255;
        packet[20] = 255; packet[21] = 0; packet[22] = 0; packet[23] = 255;
        packet[24] = 0; packet[25] = 0; packet[26] = 255; packet[27] = 255;
        packet[28] = 0; packet[29] = 0; packet[30] = 255; packet[31] = 255;

        Assert.IsTrue(ViewportFrameCodec.TryDecodeTopLeft(
            packet, packet.Length, out var frame, out var error));
        Assert.IsNull(error);
        Assert.IsNotNull(frame);
        Assert.AreSame(packet, frame!.Rgba);
        Assert.AreEqual(ViewportFrameCodec.HeaderBytes, frame.RgbaOffset);
        Assert.AreEqual(255, frame.Rgba[frame.RgbaOffset], "red row stays first");
        Assert.AreEqual(0, frame.Rgba[frame.RgbaOffset + 8], "blue row stays second");
        Assert.AreEqual(255, frame.Rgba[frame.RgbaOffset + 10]);
    }

    private static byte[] MakePacket(int width, int height, ulong frameId)
    {
        var packet = new byte[ViewportFrameCodec.HeaderBytes + width * height * 4];
        BinaryPrimitives.WriteInt32LittleEndian(packet.AsSpan(0, 4), width);
        BinaryPrimitives.WriteInt32LittleEndian(packet.AsSpan(4, 4), height);
        BinaryPrimitives.WriteUInt64LittleEndian(packet.AsSpan(8, 8), frameId);
        for (var i = ViewportFrameCodec.HeaderBytes; i < packet.Length; i++)
            packet[i] = (byte)(i & 0xFF);
        return packet;
    }

    [TestMethod]
    public void Steady_state_decodes_reuse_one_rgba_buffer()
    {
        // Frame-transport budget: after the first allocation, same-size
        // decodes must reuse the supplied buffer (zero new RGBA arrays).
        var packet = MakePacket(64, 32, 1);
        Assert.IsTrue(ViewportFrameCodec.TryDecode(
            packet, packet.Length, out var first, out _));
        var buffer = first!.Rgba;
        for (ulong id = 2; id <= 32; id++)
        {
            var next = MakePacket(64, 32, id);
            Assert.IsTrue(ViewportFrameCodec.TryDecode(
                next, next.Length, out var frame, out _, buffer));
            Assert.AreSame(buffer, frame!.Rgba,
                $"frame {id} must reuse the steady-state buffer");
            Assert.AreEqual(id, frame.FrameId);
        }
    }

    [TestMethod]
    public void Resize_allocates_once_then_reuses_again()
    {
        var small = MakePacket(64, 32, 1);
        Assert.IsTrue(ViewportFrameCodec.TryDecode(
            small, small.Length, out var first, out _));
        var smallBuffer = first!.Rgba;

        var big = MakePacket(96, 48, 2);
        Assert.IsTrue(ViewportFrameCodec.TryDecode(
            big, big.Length, out var grown, out _, smallBuffer));
        Assert.AreNotSame(smallBuffer, grown!.Rgba,
            "a larger frame cannot reuse the smaller buffer");
        var bigBuffer = grown.Rgba;

        var big2 = MakePacket(96, 48, 3);
        Assert.IsTrue(ViewportFrameCodec.TryDecode(
            big2, big2.Length, out var again, out _, bigBuffer));
        Assert.AreSame(bigBuffer, again!.Rgba);
    }

    [TestMethod]
    public void TopLeft_decodes_never_allocate_a_payload_buffer()
    {
        var packet = MakePacket(64, 32, 11);
        for (ulong id = 11; id <= 20; id++)
        {
            var current = MakePacket(64, 32, id);
            Assert.IsTrue(ViewportFrameCodec.TryDecodeTopLeft(
                current, current.Length, out var frame, out _));
            Assert.AreSame(current, frame!.Rgba);
            Assert.AreEqual(ViewportFrameCodec.HeaderBytes, frame.RgbaOffset);
        }
    }

    [TestMethod]
    public void Frame_generation_invalidates_borrowed_leases_on_new_decode()
    {
        var generation = new ViewportFrameGeneration();
        var firstPacket = MakePacket(4, 2, 21);
        var firstGeneration = generation.Advance();
        Assert.IsTrue(ViewportFrameCodec.TryDecodeTopLeft(
            firstPacket, firstPacket.Length, out var first, out _,
            firstGeneration, generation));
        Assert.IsNotNull(first);
        using var firstLease = first!.AcquireLease();
        Assert.IsTrue(firstLease.IsValid);
        Assert.IsTrue(firstLease.TryGetFrame(out var leased));
        Assert.AreSame(first, leased);

        var secondPacket = MakePacket(4, 2, 22);
        var secondGeneration = generation.Advance();
        Assert.IsTrue(ViewportFrameCodec.TryDecodeTopLeft(
            secondPacket, secondPacket.Length, out var second, out _,
            secondGeneration, generation));
        Assert.IsNotNull(second);

        Assert.IsFalse(first.IsLeaseValid);
        Assert.IsFalse(firstLease.IsValid);
        Assert.IsFalse(firstLease.TryGetFrame(out var stale));
        Assert.IsNull(stale);
        using var secondLease = second!.AcquireLease();
        Assert.IsTrue(secondLease.IsValid);
        Assert.AreEqual(secondGeneration, secondLease.Generation);
        secondLease.Dispose();
        Assert.IsFalse(secondLease.IsValid);
    }

    [TestMethod]
    public void WithMetadata_preserves_generation_and_lease_validity()
    {
        var generation = new ViewportFrameGeneration();
        var packet = MakePacket(2, 2, 41);
        var token = generation.Advance();
        Assert.IsTrue(ViewportFrameCodec.TryDecodeTopLeft(
            packet, packet.Length, out var frame, out _, token, generation));
        Assert.IsNotNull(frame);
        var withMetadata = frame!.WithMetadata(new ViewportFrameMetadata(
            41, 0, 2, 2, 0, 1, 0, 0));
        Assert.AreEqual(token, withMetadata.Generation);
        using var lease = withMetadata.AcquireLease();
        Assert.IsTrue(lease.IsValid);
        generation.Advance();
        Assert.IsFalse(lease.IsValid);
    }

    [TestMethod]
    public void Owned_frames_stay_valid_without_a_generation_source()
    {
        var packet = MakePacket(4, 2, 31);
        Assert.IsTrue(ViewportFrameCodec.TryDecode(
            packet, packet.Length, out var frame, out _));
        Assert.IsNotNull(frame);
        using var lease = frame!.AcquireLease();
        Assert.IsTrue(lease.IsValid);
        Assert.IsTrue(frame.IsLeaseValid);
    }

    [TestMethod]
    public void TopLeft_decode_rejects_a_truncated_packet()
    {
        var packet = new byte[ViewportFrameCodec.HeaderBytes + 4];
        BinaryPrimitives.WriteInt32LittleEndian(packet.AsSpan(0, 4), 2);
        BinaryPrimitives.WriteInt32LittleEndian(packet.AsSpan(4, 4), 2);
        BinaryPrimitives.WriteUInt64LittleEndian(packet.AsSpan(8, 8), 5);

        Assert.IsFalse(ViewportFrameCodec.TryDecodeTopLeft(
            packet, packet.Length, out var frame, out var error));
        Assert.IsNull(frame);
        Assert.IsNotNull(error);
    }
}
