using System;
using AvaloniaEditor.Native;
using AvaloniaEditor.Services;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

[TestClass]
public sealed class RegionPickResultTests
{
    private static void WriteU32(byte[] buffer, int offset, uint value)
    {
        buffer[offset] = (byte)value;
        buffer[offset + 1] = (byte)(value >> 8);
        buffer[offset + 2] = (byte)(value >> 16);
        buffer[offset + 3] = (byte)(value >> 24);
    }

    private static void WriteU64(byte[] buffer, int offset, ulong value)
    {
        WriteU32(buffer, offset, (uint)value);
        WriteU32(buffer, offset + 4, (uint)(value >> 32));
    }

    [TestMethod]
    public void CompletedRegionPacketDecodesStableEntityIds()
    {
        var packet = new byte[RegionPickResult.HeaderBytes + 2 * RegionPickResult.EntityBytes];
        WriteU32(packet, RegionPickResult.OffsetStructSize, (uint)RegionPickResult.HeaderBytes);
        WriteU32(packet, RegionPickResult.OffsetVersion, 1);
        WriteU64(packet, RegionPickResult.OffsetRequestSequence, 42);
        WriteU64(packet, RegionPickResult.OffsetViewportId, 1);
        WriteU64(packet, RegionPickResult.OffsetFrameId, 100);
        WriteU64(packet, RegionPickResult.OffsetSurfaceGeneration, 3);
        WriteU64(packet, RegionPickResult.OffsetSceneGeneration, 5);
        WriteU32(packet, RegionPickResult.OffsetStatus, EditorBridgeApi.EngineHostRegionPickCompleted);
        WriteU32(packet, RegionPickResult.OffsetTotalCount, 2);
        WriteU32(packet, RegionPickResult.OffsetWrittenCount, 2);
        WriteU64(packet, RegionPickResult.HeaderBytes, 7);
        WriteU64(packet, RegionPickResult.HeaderBytes + RegionPickResult.EntityBytes, 9);

        Assert.IsTrue(RegionPickResult.TryDecode(packet, packet.Length, out var result, out string error),
            error);
        Assert.IsNotNull(result);
        Assert.AreEqual((ulong)100, result.FrameId);
        Assert.AreEqual((ulong)42, result.RequestSequence);
        Assert.AreEqual((ulong)1, result.ViewportId);
        Assert.AreEqual((ulong)3, result.SurfaceGeneration);
        Assert.AreEqual((ulong)5, result.SceneGeneration);
        Assert.IsTrue(result.IsCompleted);
        Assert.AreEqual(2, result.EntityIds.Count);
        Assert.AreEqual((ulong)7, result.EntityIds[0]);
        Assert.AreEqual((ulong)9, result.EntityIds[1]);
    }

    [TestMethod]
    public void IncompleteOrUnsortedRegionPacketFailsClosed()
    {
        var packet = new byte[RegionPickResult.HeaderBytes + 2 * RegionPickResult.EntityBytes];
        WriteU32(packet, RegionPickResult.OffsetStructSize, (uint)RegionPickResult.HeaderBytes);
        WriteU32(packet, RegionPickResult.OffsetVersion, 1);
        WriteU64(packet, RegionPickResult.OffsetFrameId, 100);
        WriteU32(packet, RegionPickResult.OffsetStatus, EditorBridgeApi.EngineHostRegionPickCompleted);
        WriteU32(packet, RegionPickResult.OffsetTotalCount, 2);
        WriteU32(packet, RegionPickResult.OffsetWrittenCount, 0);
        WriteU64(packet, RegionPickResult.HeaderBytes, 9);
        WriteU64(packet, RegionPickResult.HeaderBytes + RegionPickResult.EntityBytes, 7);

        Assert.IsFalse(RegionPickResult.TryDecode(packet, packet.Length, out _, out string error));
        StringAssert.Contains(error, "incomplete");

        WriteU32(packet, RegionPickResult.OffsetWrittenCount, 2);
        Assert.IsFalse(RegionPickResult.TryDecode(packet, packet.Length, out _, out error));
        StringAssert.Contains(error, "sorted");
    }
}
