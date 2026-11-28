namespace Nova.UI.Core.Viewport;

/// <summary>Editor transport state for the attached runtime host.</summary>
public enum TransportState
{
    Stopped,
    Starting,
    Playing,
    Pausing,
    Paused,
    Stopping,
}

/// <summary>
/// What the current native viewport transport can actually do. The inventory in
/// <c>docs/ui-spec/viewport-capabilities.md</c> is the authority: a capability is
/// true only when an existing ABI v1.25 op/export backs it. UI hides or greys
/// out everything else instead of widening the bridge.
/// </summary>
public interface ISceneViewportCapabilities
{
    string BackendName { get; }
    bool SupportsFrames { get; }
    bool SupportsResize { get; }
    bool SupportsCameraInput { get; }
    bool SupportsCameraState { get; }
    bool SupportsPick { get; }
    bool SupportsRegionPick { get; }
    bool SupportsGrid { get; }
    bool SupportsOverlays { get; }
    bool SupportsHudDirty { get; }
    bool SupportsGizmoState { get; }
    bool SupportsRenderModes { get; }
    bool SupportsPictureInPicture { get; }
    bool SupportsDrawCallStats { get; }
    bool SupportsFlySpeed { get; }
    bool SupportsTransport { get; }

    /// <summary>
    /// True only when fetched entity ids can be mapped onto this shell's
    /// document. The Nova managed document is not the native scene yet, so the
    /// marquee gesture stays disabled instead of pretending to select.
    /// </summary>
    bool SupportsSceneSelectionMapping { get; }
    bool SupportsSceneSave { get; }
    bool SupportsAsyncReadback { get; }
}

public sealed record SceneViewportCapabilities(
    string BackendName,
    bool SupportsFrames,
    bool SupportsResize,
    bool SupportsCameraInput,
    bool SupportsCameraState,
    bool SupportsPick,
    bool SupportsRegionPick,
    bool SupportsGrid,
    bool SupportsOverlays,
    bool SupportsHudDirty,
    bool SupportsGizmoState,
    bool SupportsRenderModes,
    bool SupportsPictureInPicture,
    bool SupportsDrawCallStats,
    bool SupportsFlySpeed,
    bool SupportsSceneSelectionMapping = false,
    bool SupportsTransport = false,
    bool SupportsSceneSave = false,
    bool SupportsAsyncReadback = false) : ISceneViewportCapabilities
{
    /// <summary>No engine attached: the panel renders the offline placeholder.</summary>
    public static SceneViewportCapabilities Offline { get; } = new(
        BackendName: "offline",
        SupportsFrames: false,
        SupportsResize: false,
        SupportsCameraInput: false,
        SupportsCameraState: false,
        SupportsPick: false,
        SupportsRegionPick: false,
        SupportsGrid: false,
        SupportsOverlays: false,
        SupportsHudDirty: false,
        SupportsGizmoState: false,
        SupportsRenderModes: false,
        SupportsPictureInPicture: false,
        SupportsDrawCallStats: false,
        SupportsFlySpeed: false,
        SupportsSceneSelectionMapping: false,
        SupportsTransport: false,
        SupportsSceneSave: false,
        SupportsAsyncReadback: false);

    /// <summary>
    /// Frozen mapping for the EngineHost path (ABI v1.27 / 86 ops). Kept as a
    /// constant so the UI contract cannot drift when a store or a test flips.
    /// </summary>
    public static SceneViewportCapabilities EngineHost { get; } = new(
        BackendName: "engine-host",
        SupportsFrames: true,
        SupportsResize: true,
        SupportsCameraInput: true,
        SupportsCameraState: true,
        SupportsPick: true,
        SupportsRegionPick: true,
        SupportsGrid: true,
        SupportsOverlays: true,
        // EngineHost has no HudDirty op; only the legacy EditorSession stats do.
        SupportsHudDirty: false,
        // Gizmo mode/space/snap use the managed VP4 math and real transform
        // commands; no legacy EditorSession handle is involved.
        SupportsGizmoState: true,
        // v1.26 ops 78/79: view mode is real presentation state.
        SupportsRenderModes: true,
        // v1.28 ops 86/87: independent Game View/PiP surface.
        SupportsPictureInPicture: true,
        // v1.26 op 80: non-destructive draw-call readback.
        SupportsDrawCallStats: true,
        // v1.26 ops 81/82: EditorCamera fly speed.
        SupportsFlySpeed: true,
        // v1.27 ops 83..85: managed scene projection and frame metadata.
        SupportsSceneSelectionMapping: true,
        // EngineHost_Play / Stop / Reload / PumpOneFrame exist in ABI v1.25.
        SupportsTransport: true,
        // Existing op 18 persists the acknowledged native scene projection.
        SupportsSceneSave: true,
        // GET_PRESENTATION_FRAME arg0=2 uses the bounded PBO/fence readback.
        SupportsAsyncReadback: true);

    /// <summary>
    /// Picks the frozen EngineHost profile only for a transport that reports the
    /// v1.28 op count; anything older falls back to the offline profile.
    /// </summary>
    public static SceneViewportCapabilities FromAbi(int abiVersion, int opCount)
        => abiVersion >= ((1 << 16) | 29) && opCount >= 90 ? EngineHost
         : abiVersion >= ((1 << 16) | 28) && opCount >= 88 ? EngineHost
         : Offline;

}
