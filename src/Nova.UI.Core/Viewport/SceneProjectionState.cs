namespace Nova.UI.Core.Viewport;

/// <summary>Exact scene revision and generations used to produce a frame.</summary>
public readonly record struct ViewportFrameMetadata(
    ulong FrameId,
    long DocumentRevision,
    ulong ProjectionGeneration,
    ulong SceneGeneration,
    ulong SurfaceGeneration,
    uint ViewportId,
    uint DrawCalls,
    uint EntityCount);

/// <summary>Last scene projection revision acknowledged by the native host.</summary>
public readonly record struct SceneProjectionState(
    long AppliedRevision,
    ulong ProjectionGeneration,
    ulong SceneGeneration,
    uint EntityCount,
    string? Error = null);
