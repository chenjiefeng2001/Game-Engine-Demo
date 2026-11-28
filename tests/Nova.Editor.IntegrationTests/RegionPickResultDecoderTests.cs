using System.Buffers.Binary;
using Nova.Editor.Native;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Strict decoding of the frozen op-75 region packet. No ABI op is added or
/// changed by these tests; they pin the 64-byte header and 8-byte entity array
/// contract that the managed marquee depends on.
/// </summary>
[TestClass]
public sealed class RegionPickResultDecoderTests
{
    private static byte[] Packet(uint status, ulong frameId, params ulong[] ids)
    {
        var buffer = new byte[RegionPickResultDecoder.HeaderBytes +
                              ids.Length * RegionPickResultDecoder.EntityBytes];
        BinaryPrimitives.WriteUInt32LittleEndian(buffer, RegionPickResultDecoder.HeaderBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(buffer.AsSpan(4), 1);
        BinaryPrimitives.WriteUInt64LittleEndian(buffer.AsSpan(24), frameId);
        BinaryPrimitives.WriteUInt32LittleEndian(buffer.AsSpan(48), status);
        BinaryPrimitives.WriteUInt32LittleEndian(buffer.AsSpan(52), (uint)ids.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(buffer.AsSpan(56), (uint)ids.Length);
        for (var i = 0; i < ids.Length; ++i)
            BinaryPrimitives.WriteUInt64LittleEndian(
                buffer.AsSpan(RegionPickResultDecoder.HeaderBytes + i * RegionPickResultDecoder.EntityBytes),
                ids[i]);
        return buffer;
    }

    [TestMethod]
    public void Completed_region_packet_decodes_stable_entity_ids()
    {
        var packet = Packet(EditorBridgeApi.RegionPickCompleted, 100, 7, 9);
        Assert.IsTrue(RegionPickResultDecoder.TryDecode(packet, packet.Length, out var result, out var error), error);
        Assert.AreEqual(ViewportRegionPickOutcome.Completed, result.Outcome);
        Assert.AreEqual(100UL, result.FrameId);
        CollectionAssert.AreEqual(new ulong[] { 7, 9 }, result.EntityIds);
    }

    [TestMethod]
    public void Non_completed_statuses_are_terminal_without_entities()
    {
        foreach (var status in new[] { EditorBridgeApi.RegionPickStale,
                                      EditorBridgeApi.RegionPickFailed,
                                      EditorBridgeApi.RegionPickOverflow })
        {
            var packet = Packet(status, 55);
            Assert.IsTrue(RegionPickResultDecoder.TryDecode(packet, packet.Length, out var result, out var error), error);
            Assert.AreNotEqual(ViewportRegionPickOutcome.Completed, result.Outcome);
            Assert.AreEqual(55UL, result.FrameId);
            Assert.AreEqual(0, result.EntityIds.Length);
        }
    }

    [TestMethod]
    public void Truncated_or_mismatched_packet_fails_closed()
    {
        var packet = Packet(EditorBridgeApi.RegionPickCompleted, 100, 7, 9);
        Assert.IsFalse(RegionPickResultDecoder.TryDecode(packet, 65, out _, out var error));
        StringAssert.Contains(error, "incomplete");

        BinaryPrimitives.WriteUInt32LittleEndian(packet.AsSpan(52), 3);
        Assert.IsFalse(RegionPickResultDecoder.TryDecode(packet, packet.Length, out _, out error));
        StringAssert.Contains(error, "incomplete");

        var bad = Packet(EditorBridgeApi.RegionPickCompleted, 100, 9, 7);
        Assert.IsFalse(RegionPickResultDecoder.TryDecode(bad, bad.Length, out _, out error));
        StringAssert.Contains(error, "ascending");
    }

    [TestMethod]
    public void Unknown_header_or_status_fails_closed()
    {
        var packet = Packet(EditorBridgeApi.RegionPickCompleted, 100, 7);
        BinaryPrimitives.WriteUInt32LittleEndian(packet, 32);
        Assert.IsFalse(RegionPickResultDecoder.TryDecode(packet, packet.Length, out _, out var error));
        StringAssert.Contains(error, "size");

        packet = Packet(999, 100);
        Assert.IsFalse(RegionPickResultDecoder.TryDecode(packet, packet.Length, out _, out error));
        StringAssert.Contains(error, "status");
    }
}
