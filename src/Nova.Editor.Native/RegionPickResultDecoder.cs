using System.Buffers.Binary;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.Native;

/// <summary>
/// Strict decoder for the frozen ABI v1.23 region pick packet: a 64-byte
/// header followed by 8-byte stable Scene Entity ID entries. No bridge op is
/// added or changed here; this only interprets op 75's payload.
/// </summary>
internal static class RegionPickResultDecoder
{
    internal const int HeaderBytes = EditorBridgeApi.RegionPickHeaderBytes;
    internal const int EntityBytes = EditorBridgeApi.RegionPickEntityBytes;

    internal static bool TryDecode(
        byte[] buffer,
        int bytesRead,
        out ViewportRegionPickResult result,
        out string error)
    {
        result = default;
        error = string.Empty;

        if (buffer is null || bytesRead < HeaderBytes)
        {
            error = "incomplete region pick header";
            return false;
        }

        var span = buffer.AsSpan(0, bytesRead);
        var structSize = BinaryPrimitives.ReadUInt32LittleEndian(span);
        var version = BinaryPrimitives.ReadUInt32LittleEndian(span[4..]);
        if (structSize != HeaderBytes)
        {
            error = $"unexpected region header size {structSize}";
            return false;
        }
        if (version != 1)
        {
            error = $"unsupported region header version {version}";
            return false;
        }

        var frameId = BinaryPrimitives.ReadUInt64LittleEndian(span[24..]);
        var status = BinaryPrimitives.ReadUInt32LittleEndian(span[48..]);
        var total = BinaryPrimitives.ReadUInt32LittleEndian(span[52..]);
        var written = BinaryPrimitives.ReadUInt32LittleEndian(span[56..]);

        var outcome = status switch
        {
            EditorBridgeApi.RegionPickCompleted => ViewportRegionPickOutcome.Completed,
            EditorBridgeApi.RegionPickStale => ViewportRegionPickOutcome.Stale,
            EditorBridgeApi.RegionPickFailed => ViewportRegionPickOutcome.Failed,
            EditorBridgeApi.RegionPickOverflow => ViewportRegionPickOutcome.Overflow,
            _ => ViewportRegionPickOutcome.Fault,
        };
        if (outcome == ViewportRegionPickOutcome.Fault)
        {
            error = $"unknown region pick status {status}";
            return false;
        }
        if (outcome != ViewportRegionPickOutcome.Completed)
        {
            result = new(outcome, frameId, Array.Empty<ulong>());
            return true;
        }

        if (total != written)
        {
            error = "incomplete region pick entities";
            return false;
        }
        if (total > EditorBridgeApi.RegionPickMaxEntities)
        {
            error = "region pick entity count exceeds ABI limit";
            return false;
        }

        var expected = HeaderBytes + checked((int)total) * EntityBytes;
        if (bytesRead < expected)
        {
            error = "incomplete region pick entities";
            return false;
        }

        var ids = new ulong[written];
        for (var i = 0; i < ids.Length; ++i)
            ids[i] = BinaryPrimitives.ReadUInt64LittleEndian(
                span[(HeaderBytes + i * EntityBytes)..]);

        // Frozen hardware contract: entries are sorted ascending; a mismatch
        // indicates a corrupt or reinterpreted packet and must fail closed.
        for (var i = 1; i < ids.Length; ++i)
        {
            if (ids[i] <= ids[i - 1])
            {
                error = "region pick entities are not strictly ascending";
                return false;
            }
        }

        result = new(ViewportRegionPickOutcome.Completed, frameId, ids);
        return true;
    }
}
