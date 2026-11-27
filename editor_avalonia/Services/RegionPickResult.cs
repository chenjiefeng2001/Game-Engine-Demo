using System;
using System.Collections.Generic;
using AvaloniaEditor.Native;

namespace AvaloniaEditor.Services;

/// <summary>
/// v1.23 Region Pick result decoded from
/// <c>RegionPickResultHeader</c> + <c>RegionPickEntity[]</c>.
/// Entity IDs are stable Scene Entity IDs, independent of GameObject ID /
/// attachment ordering.
/// </summary>
public sealed class RegionPickResult
{
    public const int HeaderBytes = 64;
    public const int EntityBytes = 8;
    public const int MaxEntities = 4096;

    public const int OffsetStructSize = 0;
    public const int OffsetVersion = 4;
    public const int OffsetRequestSequence = 8;
    public const int OffsetViewportId = 16;
    public const int OffsetFrameId = 24;
    public const int OffsetSurfaceGeneration = 32;
    public const int OffsetSceneGeneration = 40;
    public const int OffsetStatus = 48;
    public const int OffsetTotalCount = 52;
    public const int OffsetWrittenCount = 56;
    public const int OffsetReserved = 60;

    private RegionPickResult(
        uint structSize,
        uint version,
        ulong requestSequence,
        ulong viewportId,
        ulong frameId,
        ulong surfaceGeneration,
        ulong sceneGeneration,
        uint status,
        uint totalCount,
        uint writtenCount,
        IReadOnlyList<ulong> entityIds)
    {
        StructSize = structSize;
        Version = version;
        RequestSequence = requestSequence;
        ViewportId = viewportId;
        FrameId = frameId;
        SurfaceGeneration = surfaceGeneration;
        SceneGeneration = sceneGeneration;
        Status = status;
        TotalCount = totalCount;
        WrittenCount = writtenCount;
        EntityIds = entityIds;
    }

    public uint StructSize { get; }
    public uint Version { get; }
    public ulong RequestSequence { get; }
    public ulong ViewportId { get; }
    public ulong FrameId { get; }
    public ulong SurfaceGeneration { get; }
    public ulong SceneGeneration { get; }
    public uint Status { get; }
    public uint TotalCount { get; }
    public uint WrittenCount { get; }
    public IReadOnlyList<ulong> EntityIds { get; }

    public bool IsCompleted => Status == EditorBridgeApi.EngineHostRegionPickCompleted;
    public bool IsStale => Status == EditorBridgeApi.EngineHostRegionPickStale;
    public bool IsFailed => Status == EditorBridgeApi.EngineHostRegionPickFailed;
    public bool IsOverflow => Status == EditorBridgeApi.EngineHostRegionPickOverflow;

    internal readonly record struct Header(
        uint StructSize,
        uint Version,
        ulong RequestSequence,
        ulong ViewportId,
        ulong FrameId,
        ulong SurfaceGeneration,
        ulong SceneGeneration,
        uint Status,
        uint TotalCount,
        uint WrittenCount,
        uint Reserved);

    internal static bool TryDecodeHeader(byte[] buffer, int length, out Header header, out string error)
    {
        header = default;
        error = string.Empty;
        if (buffer is null) { error = "null buffer"; return false; }
        if (length < HeaderBytes)
        {
            error = $"region header too short: got {length}B, expected {HeaderBytes}B";
            return false;
        }

        uint structSize = ReadU32(buffer, OffsetStructSize);
        uint version = ReadU32(buffer, OffsetVersion);
        if (structSize != HeaderBytes)
        {
            error = $"region struct_size mismatch: got {structSize}, expected {HeaderBytes}";
            return false;
        }
        if (version != 1)
        {
            error = $"region version mismatch: got {version}, expected 1";
            return false;
        }

        uint status = ReadU32(buffer, OffsetStatus);
        if (status > EditorBridgeApi.EngineHostRegionPickOverflow)
        {
            error = $"unknown region pick status {status}";
            return false;
        }

        ulong frameId = ReadU64(buffer, OffsetFrameId);
        if (frameId == 0)
        {
            error = "region frame_id must correspond to a completed frame, got 0";
            return false;
        }

        uint total = ReadU32(buffer, OffsetTotalCount);
        uint written = ReadU32(buffer, OffsetWrittenCount);
        if (total > MaxEntities)
        {
            error = $"region total_count exceeds safety cap: {total} > {MaxEntities}";
            return false;
        }
        if (written > total)
        {
            error = $"region written_count {written} exceeds total_count {total}";
            return false;
        }
        if (status == EditorBridgeApi.EngineHostRegionPickOverflow && written != 0)
        {
            error = "overflow region result must not deliver entity IDs";
            return false;
        }

        header = new Header(
            structSize,
            version,
            ReadU64(buffer, OffsetRequestSequence),
            ReadU64(buffer, OffsetViewportId),
            frameId,
            ReadU64(buffer, OffsetSurfaceGeneration),
            ReadU64(buffer, OffsetSceneGeneration),
            status,
            total,
            written,
            0);
        return true;
    }

    public static bool TryDecode(byte[] buffer, int length,
                                 out RegionPickResult? result, out string error)
    {
        result = null;
        if (!TryDecodeHeader(buffer, length, out Header header, out error)) return false;

        if (header.WrittenCount != header.TotalCount)
        {
            error = $"region result is incomplete: written {header.WrittenCount} != total {header.TotalCount}";
            return false;
        }
        int required = HeaderBytes + (int)header.TotalCount * EntityBytes;
        if (length < required)
        {
            error = $"region packet too short: got {length}B, expected {required}B";
            return false;
        }

        var ids = new List<ulong>((int)header.TotalCount);
        for (int i = 0; i < header.TotalCount; ++i)
        {
            ulong id = ReadU64(buffer, HeaderBytes + i * EntityBytes);
            if (id == 0)
            {
                error = $"region entity_id at index {i} must be >= 1";
                return false;
            }
            ids.Add(id);
        }
        for (int i = 1; i < ids.Count; ++i)
        {
            if (ids[i] <= ids[i - 1])
            {
                error = "region entity IDs must be strictly sorted and deduplicated";
                return false;
            }
        }

        result = new RegionPickResult(
            header.StructSize, header.Version, header.RequestSequence,
            header.ViewportId, header.FrameId, header.SurfaceGeneration,
            header.SceneGeneration, header.Status, header.TotalCount,
            header.WrittenCount, ids);
        return true;
    }

    internal static RegionPickResult FromHeader(Header header)
        => new(header.StructSize, header.Version, header.RequestSequence,
               header.ViewportId, header.FrameId, header.SurfaceGeneration,
               header.SceneGeneration, header.Status, header.TotalCount,
               header.WrittenCount, Array.Empty<ulong>());

    private static uint ReadU32(byte[] b, int o)
        => (uint)(b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24));

    private static ulong ReadU64(byte[] b, int o)
        => ReadU32(b, o) | ((ulong)ReadU32(b, o + 4) << 32);

    public override string ToString()
        => $"RegionPickResult(status={Status}, frameId={FrameId}, "
         + $"requestSequence={RequestSequence}, count={TotalCount})";
}

public sealed class RegionPickFetchResult
{
    private RegionPickFetchResult(bool hasResult, RegionPickResult? result,
                                  int status, int stage)
    {
        HasResult = hasResult;
        Result = result;
        Status = status;
        Stage = stage;
    }

    public bool HasResult { get; }
    public RegionPickResult? Result { get; }
    public int Status { get; }
    public int Stage { get; }

    public bool IsNotReady => Status == EditorBridgeApi.EngineHostStatusInvalidState
                              && Stage == EditorBridgeApi.EngineHostStageEdit;

    public bool IsInvalidatedByTeardown => Status == EditorBridgeApi.EngineHostStatusInvalidState
                                          && Stage == EditorBridgeApi.EngineHostStageShutdown;

    public static RegionPickFetchResult NoResult(int status, int stage)
        => new(false, null, status, stage);

    public static RegionPickFetchResult New(RegionPickResult result, int status)
        => new(true, result, status, EditorBridgeApi.EngineHostStageEdit);
}
