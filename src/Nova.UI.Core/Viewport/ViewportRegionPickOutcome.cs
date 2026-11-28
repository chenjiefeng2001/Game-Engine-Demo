namespace Nova.UI.Core.Viewport;

/// <summary>
/// Status of a region pick request against the native ID surface. Mirrors the
/// frozen ABI v1.23 region result header; no new bridge op is involved.
/// </summary>
public enum ViewportRegionPickOutcome
{
    Pending,
    Completed,
    Stale,
    Failed,
    Overflow,
    Fault,
}

/// <summary>
/// One completed region pick result. Entity ids are stable Scene Entity IDs,
/// already translated by the native host from its 32-bit pick tokens.
/// </summary>
public readonly record struct ViewportRegionPickResult(
    ViewportRegionPickOutcome Outcome,
    ulong FrameId,
    ulong[] EntityIds);
