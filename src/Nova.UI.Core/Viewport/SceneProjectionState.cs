namespace Nova.UI.Core.Viewport;

/// <summary>v1.43 per-frame submission counters (indexed triangle draws only).</summary>
public readonly record struct ViewportRenderStats(
    uint DrawCalls,
    uint Triangles,
    uint Vertices,
    uint EntityCount);

/// <summary>
/// v1.44 real production IBL state. <paramref name="Active"/> means the renderer
/// is sampling a baked irradiance/prefilter/BRDF set; <paramref name="Baked"/>
/// records whether a bake ever succeeded; <paramref name="Enabled"/> is the
/// authored toggle. <paramref name="SourcePath"/> is the Radiance .hdr the
/// native baker attempted, or empty before the production path initializes.
/// </summary>
public readonly record struct ViewportEnvironmentState(
    bool Active,
    bool Enabled,
    bool Baked,
    string SourcePath);

/// <summary>Exact scene revision and generations used to produce a frame.</summary>
public readonly record struct ViewportFrameMetadata(
    ulong FrameId,
    long DocumentRevision,
    ulong ProjectionGeneration,
    ulong SceneGeneration,
    ulong SurfaceGeneration,
    uint ViewportId,
    uint DrawCalls,
    uint EntityCount,
    ViewportRenderStats? RenderStats = null);

/// <summary>Last scene projection revision acknowledged by the native host.</summary>
public readonly record struct SceneProjectionState(
    long AppliedRevision,
    ulong ProjectionGeneration,
    ulong SceneGeneration,
    uint EntityCount,
    string? Error = null);
