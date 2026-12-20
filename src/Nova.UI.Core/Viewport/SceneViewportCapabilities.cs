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
    /// <summary>v1.34: single/quad presentation layout over four camera slots.</summary>
    bool SupportsViewportLayout { get; }
    /// <summary>v1.35: asymmetric quad split, gated on the split exports.</summary>
    bool SupportsViewportSplit { get; }
    /// <summary>v1.37: op-77 overlay opacity/tint/marker-scale payload.</summary>
    bool SupportsOverlayStyle { get; }
    /// <summary>v1.38: op-77 tangent and UV-seam mask bits.</summary>
    bool SupportsMeshAttributeOverlays { get; }
    /// <summary>v1.39: op-77 extended payload with an overlay line width.</summary>
    bool SupportsOverlayLineWidth { get; }
    /// <summary>
    /// v1.40: EngineHost_SetViewportLayout accepts the two-pane columns/rows
    /// ids in addition to single/quad. Older hosts reject those values.
    /// </summary>
    bool SupportsTwoPaneLayout { get; }
    /// <summary>
    /// v1.41: op 92 can expose a real D3D11 keyed-mutex texture produced from
    /// the GL presentation frame. The presenter still imports it only when the
    /// Avalonia compositor advertises the global shared handle and keyed-mutex
    /// synchronization; otherwise it keeps the RGBA readback path.
    /// </summary>
    bool SupportsGpuSharedTexture { get; }
    /// <summary>
    /// v1.42: op 93 toggles depth-based screen-space AO on the Shaded channel
    /// and carries its strength. Older hosts reject the op outright.
    /// </summary>
    bool SupportsSSAO { get; }
    /// <summary>
    /// v1.43: op 94 reports the per-frame draw-call/triangle/vertex counters.
    /// Older hosts have no such op, so the stats capsule must stay hidden.
    /// </summary>
    bool SupportsRenderStats { get; }
    /// <summary>
    /// v1.45: op-77 mask bit 11 draws the real skeleton pose from each
    /// SkinningComponent. Older hosts ignore the bit, so the UI must hide it.
    /// </summary>
    bool SupportsSkeletonOverlays { get; }
    /// <summary>
    /// v1.46: op-77 mask bit 12 draws the real per-vertex bone weights of each
    /// SkinnedMesh. Older hosts ignore the bit, so the UI must hide it.
    /// </summary>
    bool SupportsWeightOverlays { get; }
    /// <summary>
    /// v1.47: op 97 lists the visible skeletons' bone names and op 98 filters
    /// overlay bit 12 to one of them. Older hosts have neither, so the bone
    /// picker stays hidden and the overlay keeps its max-influence view.
    /// </summary>
    bool SupportsWeightBoneFilter { get; }
    /// <summary>
    /// v1.44: op 95 reports the real baked-IBL state (active/enabled/baked and
    /// the Radiance HDR source) and op 96 toggles it. Older hosts have neither,
    /// so the lighting controls stay hidden instead of pretending to change
    /// the ambient fallback.
    /// </summary>
    bool SupportsIBL { get; }
    /// <summary>
    /// v1.48: op 99 rebakes the production IBL from a chosen Radiance .hdr.
    /// Older hosts expose only the baked state and toggle (op 95/96), so the
    /// source picker stays hidden instead of dispatching an op they lack.
    /// </summary>
    bool SupportsIBLSource { get; }
    /// <summary>
    /// v1.49: op 100 renders the material preview sphere for a committed
    /// Material asset. Older hosts have no preview pass, so the asset panel
    /// keeps its text-only preview instead of inventing a thumbnail.
    /// </summary>
    bool SupportsMaterialPreview { get; }
    /// <summary>
    /// v1.50: op 101/102 bake and report light probes; overlay bit 13 draws
    /// probe influence spheres. Older hosts have no probe runtime, so the
    /// toggle and bake action stay hidden instead of probing missing ops.
    /// </summary>
    bool SupportsLightProbes { get; }
    /// <summary>
    /// v1.51: ops 103..106 bake/query the flat navmesh; overlay bit 14 draws
    /// its walkable boundary and last path. Older hosts have no nav runtime,
    /// so the toggle and bake action stay hidden.
    /// </summary>
    bool SupportsNavMesh { get; }
    /// <summary>
    /// v1.52: ops 107/108 execute sandboxed Lua editor scripts and return
    /// their recorded operations. Older hosts have no script host, so the
    /// Run action stays hidden instead of dispatching missing ops.
    /// </summary>
    bool SupportsEditorScripts { get; }
    /// <summary>
    /// v1.53: ops 109/110 toggle and query production shadow mapping.
    /// Older hosts have no shadow runtime, so the toggle stays hidden
    /// instead of dispatching missing ops.
    /// </summary>
    bool SupportsShadow { get; }
    /// <summary>
    /// v1.54: ops 111/112 push ephemeral transform overrides during gizmo
    /// drags so the native gizmo tracks the pointer without waiting for
    /// the ack-gated projection patch. Older hosts keep the patch cadence.
    /// </summary>
    bool SupportsTransformOverrides { get; }
    /// <summary>
    /// v1.56: ops 114/115 seek edit-scene skinning poses to an explicit
    /// time for animation scrubbing. Older hosts keep playback-only poses.
    /// </summary>
    bool SupportsAnimationScrub { get; }
    /// <summary>
    /// v1.57: the Rendered view mode (ACES + exposure, op 116). Older hosts
    /// reject the mode value at the boundary, so the toolbar entry and
    /// exposure slider stay hidden there.
    /// </summary>
    bool SupportsRenderedView { get; }
    /// <summary>
    /// v1.58: ops 117/118 drive the edit-mode animation transport
    /// (play/pause/loop over the scrub channel). Default false keeps
    /// non-record implementers source-compatible.
    /// </summary>
    bool SupportsAnimationTransport => false;
    /// <summary>
    /// v1.59: ops 119/120 list and activate one entity's animation
    /// clips. Default false keeps non-record implementers compatible.
    /// </summary>
    bool SupportsAnimationClipSelection => false;
    /// <summary>
    /// v1.60: op 121 moves mesh vertices of one entity (mesh edit mode).
    /// Default false keeps non-record implementers compatible.
    /// </summary>
    bool SupportsMeshEdit => false;
    /// <summary>
    /// v1.62: op 125 writes session mesh edits back to the committed
    /// mesh asset. Default false keeps non-record implementers compatible.
    /// </summary>
    bool SupportsMeshSave => false;
    /// <summary>
    /// v1.63: op 126 restores whole mesh geometry for undo/redo.
    /// Default false keeps non-record implementers compatible.
    /// </summary>
    bool SupportsMeshUndo => false;
    /// <summary>
    /// v1.65: op 128 configures a custom native gizmo shape for extension
    /// tools (depth-aware two-pass drawing). Default false keeps non-record
    /// implementers compatible.
    /// </summary>
    bool SupportsCustomGizmo => false;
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
    bool SupportsAsyncReadback = false,
    bool SupportsViewportLayout = false,
    bool SupportsViewportSplit = false,
    bool SupportsOverlayStyle = false,
    bool SupportsMeshAttributeOverlays = false,
    bool SupportsOverlayLineWidth = false,
    bool SupportsTwoPaneLayout = false,
    bool SupportsGpuSharedTexture = false,
    bool SupportsSSAO = false,
    bool SupportsRenderStats = false,
    bool SupportsSkeletonOverlays = false,
    bool SupportsIBL = false,
    bool SupportsWeightOverlays = false,
    bool SupportsWeightBoneFilter = false,
    bool SupportsIBLSource = false,
    bool SupportsMaterialPreview = false,
    bool SupportsLightProbes = false,
    bool SupportsNavMesh = false,
    bool SupportsEditorScripts = false,
    bool SupportsShadow = false,
    bool SupportsTransformOverrides = false,
    bool SupportsAnimationScrub = false,
    bool SupportsRenderedView = false,
    bool SupportsAnimationTransport = false,
    bool SupportsAnimationClipSelection = false,
    bool SupportsMeshEdit = false,
    bool SupportsMeshSave = false,
    bool SupportsMeshUndo = false,
    bool SupportsCustomGizmo = false) : ISceneViewportCapabilities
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
        SupportsAsyncReadback: false,
        SupportsViewportLayout: false,
        SupportsViewportSplit: false);

    /// <summary>
    /// Frozen mapping for the EngineHost path (ABI v1.28 / 88 ops; v1.31 adds
    /// log v2 only). Kept as a constant so the UI contract cannot drift when a
    /// store or a test flips.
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
    /// v1.35 profile: same frozen EngineHost surface plus quad-view layout and
    /// asymmetric-split exports. Kept separate so a v1.34 host never advertises
    /// the splitter drag even though it already has quad layout.
    /// </summary>
    public static SceneViewportCapabilities EngineHostQuad { get; } = new(
        BackendName: "engine-host",
        SupportsFrames: true,
        SupportsResize: true,
        SupportsCameraInput: true,
        SupportsCameraState: true,
        SupportsPick: true,
        SupportsRegionPick: true,
        SupportsGrid: true,
        SupportsOverlays: true,
        SupportsHudDirty: false,
        SupportsGizmoState: true,
        SupportsRenderModes: true,
        SupportsPictureInPicture: true,
        SupportsDrawCallStats: true,
        SupportsFlySpeed: true,
        SupportsSceneSelectionMapping: true,
        SupportsTransport: true,
        SupportsSceneSave: true,
        SupportsAsyncReadback: true,
        SupportsViewportLayout: true,
        SupportsViewportSplit: true);

    /// <summary>
    /// v1.34 profile: quad layout without the split exports. Used for the
    /// downgrade path so an older host keeps its pane grid but loses the
    /// draggable splitter.
    /// </summary>
    public static SceneViewportCapabilities EngineHostQuadLegacy { get; } =
        EngineHostQuad with { SupportsViewportSplit = false };

    /// <summary>
    /// v1.37 profile: the v1.35 quad surface plus the optional op-77 overlay
    /// style payload. Kept as a separate constant so v1.35/v1.36 hosts keep the
    /// neutral overlay and the style controls stay disabled.
    /// </summary>
    public static SceneViewportCapabilities EngineHostQuadStyled { get; } =
        EngineHostQuad with { SupportsOverlayStyle = true };

    /// <summary>
    /// v1.38 profile: the styled surface plus the op-77 tangent/UV-seam bits.
    /// Kept separate so a v1.37 host keeps the two new toggles disabled instead
    /// of silently ignoring mask bits it does not understand.
    /// </summary>
    public static SceneViewportCapabilities EngineHostQuadMeshOverlays { get; } =
        EngineHostQuadStyled with { SupportsMeshAttributeOverlays = true };

    /// <summary>
    /// v1.39 profile: the mesh-overlay surface plus the op-77 extended style
    /// payload carrying a line width. Kept separate so a v1.38 host keeps the
    /// width control disabled instead of accepting a float it cannot read.
    /// </summary>
    public static SceneViewportCapabilities EngineHostQuadLineWidth { get; } =
        EngineHostQuadMeshOverlays with { SupportsOverlayLineWidth = true };

    /// <summary>
    /// v1.40 profile: the line-width surface plus two-pane columns/rows layout.
    /// Kept separate so a v1.39 host keeps those layout choices disabled
    /// instead of sending ids its SetViewportLayout export rejects.
    /// </summary>
    public static SceneViewportCapabilities EngineHostTwoPane { get; } =
        EngineHostQuadLineWidth with { SupportsTwoPaneLayout = true };

    /// <summary>
    /// v1.41 profile: the two-pane surface plus a real D3D11 shared-texture
    /// producer on op 92. Kept separate so a v1.40 host keeps the GPU import
    /// disabled instead of probing an op that only reports the PBO fallback.
    /// </summary>
    public static SceneViewportCapabilities EngineHostSharedTexture { get; } =
        EngineHostTwoPane with { SupportsGpuSharedTexture = true };

    /// <summary>
    /// v1.42 profile: the shared-texture surface plus op 93 SSAO on Shaded.
    /// Kept separate so a v1.41 host keeps the AO controls disabled instead of
    /// dispatching an op its op count cannot contain.
    /// </summary>
    public static SceneViewportCapabilities EngineHostSSAO { get; } =
        EngineHostSharedTexture with { SupportsSSAO = true };

    /// <summary>
    /// v1.43 profile: the SSAO surface plus op 94 GET_RENDER_STATS. Kept
    /// separate so a v1.42 host keeps the triangle/vertex readout hidden
    /// instead of probing an op its op count cannot contain.
    /// </summary>
    public static SceneViewportCapabilities EngineHostRenderStats { get; } =
        EngineHostSSAO with { SupportsRenderStats = true };

    /// <summary>
    /// v1.44 profile: the render-stats surface plus op 95/96 environment state
    /// and the IBL toggle. Kept separate so a v1.43 host keeps the lighting
    /// controls hidden instead of probing ops its op count cannot contain.
    /// </summary>
    public static SceneViewportCapabilities EngineHostEnvironment { get; } =
        EngineHostRenderStats with { SupportsIBL = true };

    /// <summary>
    /// v1.45 profile: the environment surface plus op-77 mask bit 11 for the
    /// real skeleton pose. Kept separate so a v1.44 host keeps the bone overlay
    /// hidden instead of sending a bit it silently ignores.
    /// </summary>
    public static SceneViewportCapabilities EngineHostSkeleton { get; } =
        EngineHostEnvironment with { SupportsSkeletonOverlays = true };

    /// <summary>
    /// v1.46 profile: the skeleton surface plus op-77 mask bit 12 for the real
    /// per-vertex bone weights. Kept separate so a v1.45 host keeps the weight
    /// overlay hidden instead of sending a bit it silently ignores.
    /// </summary>
    public static SceneViewportCapabilities EngineHostWeights { get; } =
        EngineHostSkeleton with { SupportsWeightOverlays = true };

    /// <summary>
    /// v1.47 profile: the weights surface plus op 97/98 for a per-bone filter.
    /// Kept separate so a v1.46 host keeps the bone picker hidden instead of
    /// dispatching ops its op count cannot contain.
    /// </summary>
    public static SceneViewportCapabilities EngineHostWeightBone { get; } =
        EngineHostWeights with { SupportsWeightBoneFilter = true };

    /// <summary>
    /// v1.48 profile: the weight-bone surface plus op 99 to rebake IBL from a
    /// chosen Radiance .hdr. Kept separate so a v1.47 host keeps the source
    /// picker hidden instead of dispatching an op its count cannot contain.
    /// </summary>
    public static SceneViewportCapabilities EngineHostEnvironmentSource { get; } =
        EngineHostWeightBone with { SupportsIBLSource = true };

    /// <summary>
    /// v1.49 profile: the environment-source surface plus op 100 material
    /// preview rendering. Kept separate so a v1.48 host keeps the text-only
    /// asset preview instead of probing an op its count cannot contain.
    /// </summary>
    public static SceneViewportCapabilities EngineHostMaterialPreview { get; } =
        EngineHostEnvironmentSource with { SupportsMaterialPreview = true };

    /// <summary>
    /// v1.50 profile: the material-preview surface plus op 101/102 light
    /// probe bake/state and overlay bit 13. Kept separate so a v1.49 host
    /// keeps the probe controls hidden instead of dispatching missing ops.
    /// </summary>
    public static SceneViewportCapabilities EngineHostLightProbes { get; } =
        EngineHostMaterialPreview with { SupportsLightProbes = true };

    /// <summary>
    /// v1.51 profile: the light-probe surface plus ops 103..106 for the flat
    /// navmesh. Kept separate so a v1.50 host keeps the nav controls hidden
    /// instead of dispatching ops its count cannot contain.
    /// </summary>
    public static SceneViewportCapabilities EngineHostNavMesh { get; } =
        EngineHostLightProbes with { SupportsNavMesh = true };

    /// <summary>
    /// v1.52 profile: the navmesh surface plus ops 107/108 for Lua editor
    /// scripts. Kept separate so a v1.51 host keeps the run action hidden
    /// instead of dispatching ops its count cannot contain.
    /// </summary>
    public static SceneViewportCapabilities EngineHostEditorScripts { get; } =
        EngineHostNavMesh with { SupportsEditorScripts = true };

    /// <summary>
    /// v1.53 profile: the editor-script surface plus ops 109/110 for the
    /// production shadow toggle. Kept separate so a v1.52 host keeps the
    /// shadow control hidden instead of dispatching ops it lacks.
    /// </summary>
    public static SceneViewportCapabilities EngineHostShadow { get; } =
        EngineHostEditorScripts with { SupportsShadow = true };

    /// <summary>
    /// v1.54 profile: the shadow surface plus ops 111/112 for ephemeral
    /// gizmo-drag transform overrides.
    /// </summary>
    public static SceneViewportCapabilities EngineHostTransformOverrides { get; } =
        EngineHostShadow with { SupportsTransformOverrides = true };

    /// <summary>
    /// v1.55 profile: the transform-override surface plus op 113, which
    /// reports the implemented-op bitmask for per-op probing. Static tiers
    /// remain the fallback for hosts that predate the mask.
    /// </summary>
    public static SceneViewportCapabilities EngineHostOpCapabilities { get; } =
        EngineHostTransformOverrides;

    /// <summary>
    /// v1.56 profile: the op-capabilities surface plus ops 114/115 for
    /// edit-mode animation scrubbing.
    /// </summary>
    public static SceneViewportCapabilities EngineHostAnimationScrub { get; } =
        EngineHostOpCapabilities with { SupportsAnimationScrub = true };

    /// <summary>
    /// v1.57 profile: the animation-scrub surface plus op 116 and the
    /// Rendered view mode (ACES/exposure) it controls.
    /// </summary>
    public static SceneViewportCapabilities EngineHostRenderedView { get; } =
        EngineHostAnimationScrub with { SupportsRenderedView = true };

    /// <summary>
    /// v1.58 profile: the Rendered-view surface plus ops 117/118 for
    /// the edit-mode animation transport.
    /// </summary>
    public static SceneViewportCapabilities EngineHostAnimationTransport { get; } =
        EngineHostRenderedView with { SupportsAnimationTransport = true };

    /// <summary>
    /// v1.59 profile: the transport surface plus ops 119/120 for
    /// per-entity animation clip selection.
    /// </summary>
    public static SceneViewportCapabilities EngineHostClipSelection { get; } =
        EngineHostAnimationTransport with { SupportsAnimationClipSelection = true };

    /// <summary>
    /// v1.60 profile: the clip-selection surface plus op 121 for
    /// session-scoped mesh vertex editing.
    /// </summary>
    public static SceneViewportCapabilities EngineHostMeshEdit { get; } =
        EngineHostClipSelection with { SupportsMeshEdit = true };

    /// <summary>
    /// v1.62 profile: the mesh-edit surface plus op 125, which writes
    /// session mesh edits back to the committed mesh asset.
    /// </summary>
    public static SceneViewportCapabilities EngineHostMeshSave { get; } =
        EngineHostMeshEdit with { SupportsMeshSave = true };

    /// <summary>
    /// v1.63 profile: the mesh-save surface plus op 126, which replaces
    /// whole mesh geometry to restore undo/redo snapshots.
    /// </summary>
    public static SceneViewportCapabilities EngineHostMeshUndo { get; } =
        EngineHostMeshSave with { SupportsMeshUndo = true };

    /// <summary>
    /// v1.65 profile: the mesh-undo surface plus op 128 for custom native
    /// gizmo shapes configured by extension tools.
    /// </summary>
    public static SceneViewportCapabilities EngineHostCustomGizmo { get; } =
        EngineHostMeshUndo with { SupportsCustomGizmo = true };

    /// <summary>
    /// Downgrades op-backed flags whose introducing ops are absent from a
    /// probed capability mask (v1.55 op 113). A host with this ABI version
    /// but a trimmed op set keeps only the surfaces it really implements;
    /// flags without a single introducing op keep the tier verdict.
    /// </summary>
    public SceneViewportCapabilities WithOpMask(ulong[] words)
    {
        bool Has(int op) => op >= 0 && op < words.Length * 64 &&
                            (words[op / 64] & (1ul << (op % 64))) != 0;
        return this with
        {
            SupportsSSAO = SupportsSSAO && Has(93),
            SupportsRenderStats = SupportsRenderStats && Has(94),
            SupportsIBL = SupportsIBL && Has(95) && Has(96),
            SupportsSkeletonOverlays = SupportsSkeletonOverlays && Has(97),
            SupportsWeightOverlays = SupportsWeightOverlays && Has(97),
            SupportsWeightBoneFilter = SupportsWeightBoneFilter && Has(98),
            SupportsIBLSource = SupportsIBLSource && Has(99),
            SupportsMaterialPreview = SupportsMaterialPreview && Has(100),
            SupportsLightProbes = SupportsLightProbes && Has(101) && Has(102),
            SupportsNavMesh = SupportsNavMesh && Has(103) && Has(104) &&
                             Has(105) && Has(106),
            SupportsEditorScripts = SupportsEditorScripts && Has(107) &&
                                    Has(108),
            SupportsShadow = SupportsShadow && Has(109) && Has(110),
            SupportsTransformOverrides = SupportsTransformOverrides &&
                                         Has(111) && Has(112),
            SupportsAnimationScrub = SupportsAnimationScrub && Has(114) &&
                                     Has(115),
            SupportsRenderedView = SupportsRenderedView && Has(116),
            SupportsAnimationTransport = SupportsAnimationTransport &&
                                         Has(117) && Has(118),
            SupportsAnimationClipSelection = SupportsAnimationClipSelection &&
                                             Has(119) && Has(120),
            SupportsMeshEdit = SupportsMeshEdit && Has(121) && Has(122) &&
                               Has(123) && Has(124) && Has(127),
            SupportsMeshSave = SupportsMeshSave && Has(125),
            SupportsMeshUndo = SupportsMeshUndo && Has(126),
            SupportsCustomGizmo = SupportsCustomGizmo && Has(128),
        };
    }

    /// <summary>
    /// Picks the frozen EngineHost profile for transports that report the
    /// current or a supported older op count; anything older falls back to the
    /// offline profile.
    /// </summary>
    public static SceneViewportCapabilities FromAbi(int abiVersion, int opCount)
        => abiVersion >= ((1 << 16) | 65) && opCount >= 129
               ? EngineHostCustomGizmo
           : abiVersion >= ((1 << 16) | 63) && opCount >= 127
               ? EngineHostMeshUndo
           : abiVersion >= ((1 << 16) | 62) && opCount >= 126
               ? EngineHostMeshSave
           : abiVersion >= ((1 << 16) | 61) && opCount >= 125
               ? EngineHostMeshEdit
           : abiVersion >= ((1 << 16) | 60) && opCount >= 122
               ? EngineHostMeshEdit
           : abiVersion >= ((1 << 16) | 59) && opCount >= 121
               ? EngineHostClipSelection
           : abiVersion >= ((1 << 16) | 58) && opCount >= 119
               ? EngineHostAnimationTransport
           : abiVersion >= ((1 << 16) | 57) && opCount >= 117
               ? EngineHostRenderedView
          : abiVersion >= ((1 << 16) | 56) && opCount >= 116
               ? EngineHostAnimationScrub
          : abiVersion >= ((1 << 16) | 55) && opCount >= 114
               ? EngineHostOpCapabilities
          : abiVersion >= ((1 << 16) | 54) && opCount >= 113
               ? EngineHostTransformOverrides
          : abiVersion >= ((1 << 16) | 53) && opCount >= 111
               ? EngineHostShadow
          : abiVersion >= ((1 << 16) | 52) && opCount >= 109
               ? EngineHostEditorScripts
          : abiVersion >= ((1 << 16) | 51) && opCount >= 107
               ? EngineHostNavMesh
          : abiVersion >= ((1 << 16) | 50) && opCount >= 103
               ? EngineHostLightProbes
          : abiVersion >= ((1 << 16) | 49) && opCount >= 101
               ? EngineHostMaterialPreview
          : abiVersion >= ((1 << 16) | 48) && opCount >= 100
               ? EngineHostEnvironmentSource
          : abiVersion >= ((1 << 16) | 47) && opCount >= 99
               ? EngineHostWeightBone
         : abiVersion >= ((1 << 16) | 46) && opCount >= 97
               ? EngineHostWeights
         : abiVersion >= ((1 << 16) | 45) && opCount >= 97
               ? EngineHostSkeleton
         : abiVersion >= ((1 << 16) | 44) && opCount >= 97
               ? EngineHostEnvironment
         : abiVersion >= ((1 << 16) | 43) && opCount >= 95
               ? EngineHostRenderStats
         : abiVersion >= ((1 << 16) | 42) && opCount >= 94
               ? EngineHostSSAO
         : abiVersion >= ((1 << 16) | 41) && opCount >= 93
               ? EngineHostSharedTexture
         : abiVersion >= ((1 << 16) | 40) && opCount >= 93
               ? EngineHostTwoPane
         : abiVersion >= ((1 << 16) | 39) && opCount >= 93
               ? EngineHostQuadLineWidth
         : abiVersion >= ((1 << 16) | 38) && opCount >= 93
               ? EngineHostQuadMeshOverlays
         : abiVersion >= ((1 << 16) | 37) && opCount >= 93 ? EngineHostQuadStyled
         : abiVersion >= ((1 << 16) | 35) && opCount >= 93 ? EngineHostQuad
         : abiVersion >= ((1 << 16) | 34) && opCount >= 93 ? EngineHostQuadLegacy
         : abiVersion >= ((1 << 16) | 31) && opCount >= 92 ? EngineHost
         : abiVersion >= ((1 << 16) | 30) && opCount >= 92 ? EngineHost
         : abiVersion >= ((1 << 16) | 29) && opCount >= 90 ? EngineHost
         : abiVersion >= ((1 << 16) | 28) && opCount >= 88 ? EngineHost
         : Offline;

}
