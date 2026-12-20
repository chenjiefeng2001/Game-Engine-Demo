using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

/// <summary>
/// The viewport UI may only offer what the frozen ABI can do. These gates pin
/// the inventory in docs/ui-spec/viewport-capabilities.md.
/// </summary>
[TestClass]
public sealed class SceneViewportCapabilityTests
{
    [TestMethod]
    public void EngineHost_profile_matches_the_v128_inventory()
    {
        var caps = SceneViewportCapabilities.EngineHost;

        Assert.IsTrue(caps.SupportsFrames);
        Assert.IsTrue(caps.SupportsResize);
        Assert.IsTrue(caps.SupportsCameraInput);
        Assert.IsTrue(caps.SupportsCameraState);
        Assert.IsTrue(caps.SupportsPick);
        Assert.IsTrue(caps.SupportsRegionPick);
        Assert.IsTrue(caps.SupportsGrid);
        Assert.IsTrue(caps.SupportsOverlays);

        // v1.26 adds view modes, draw calls and fly speed; the rest stays
        // honestly missing instead of being faked.
        Assert.IsFalse(caps.SupportsHudDirty);
        Assert.IsTrue(caps.SupportsGizmoState);
        Assert.IsTrue(caps.SupportsRenderModes);
        Assert.IsTrue(caps.SupportsPictureInPicture);
        Assert.IsTrue(caps.SupportsDrawCallStats);
        Assert.IsTrue(caps.SupportsFlySpeed);
        Assert.IsTrue(caps.SupportsSceneSelectionMapping);
        Assert.IsTrue(caps.SupportsSceneSave);
        Assert.IsTrue(caps.SupportsAsyncReadback);
        // The frozen v1.28 profile predates the v1.41 op-92 producer.
        Assert.IsFalse(caps.SupportsGpuSharedTexture);
        // It also predates op 93, so SSAO stays disabled.
        Assert.IsFalse(caps.SupportsSSAO);
    }

    [TestMethod]
    public void Offline_profile_supports_nothing()
    {
        var caps = SceneViewportCapabilities.Offline;

        Assert.IsFalse(caps.SupportsFrames);
        Assert.IsFalse(caps.SupportsResize);
        Assert.IsFalse(caps.SupportsCameraState);
        Assert.IsFalse(caps.SupportsPick);
        Assert.IsFalse(caps.SupportsDrawCallStats);
        Assert.IsFalse(caps.SupportsFlySpeed);
        Assert.IsFalse(caps.SupportsSceneSelectionMapping);
        Assert.IsFalse(caps.SupportsSceneSave);
        Assert.IsFalse(caps.SupportsAsyncReadback);
        Assert.IsFalse(caps.SupportsGpuSharedTexture);
        Assert.IsFalse(caps.SupportsSSAO);
        Assert.AreEqual("offline", caps.BackendName);
    }

    [TestMethod]
    public void Abi_negotiation_accepts_current_and_legacy_profiles()
    {
        Assert.AreSame(SceneViewportCapabilities.EngineHost,
            SceneViewportCapabilities.FromAbi((1 << 16) | 31, 92));
        Assert.AreSame(SceneViewportCapabilities.EngineHost,
            SceneViewportCapabilities.FromAbi((1 << 16) | 29, 90));
        Assert.AreSame(SceneViewportCapabilities.EngineHost,
            SceneViewportCapabilities.FromAbi((1 << 16) | 28, 88));
        Assert.AreSame(SceneViewportCapabilities.Offline,
            SceneViewportCapabilities.FromAbi((1 << 16) | 27, 86));
        Assert.AreSame(SceneViewportCapabilities.Offline,
            SceneViewportCapabilities.FromAbi((1 << 16) | 28, 87));
    }

    [TestMethod]
    public void Quad_layout_and_split_are_gated_by_abi_version()
    {
        var current = SceneViewportCapabilities.FromAbi((1 << 16) | 42, 94);
        Assert.AreSame(SceneViewportCapabilities.EngineHostSSAO,
            current);
        Assert.IsTrue(current.SupportsViewportLayout);
        Assert.IsTrue(current.SupportsViewportSplit);
        Assert.IsTrue(current.SupportsOverlayStyle);
        Assert.IsTrue(current.SupportsMeshAttributeOverlays);
        Assert.IsTrue(current.SupportsOverlayLineWidth);
        Assert.IsTrue(current.SupportsTwoPaneLayout);
        Assert.IsTrue(current.SupportsGpuSharedTexture);
        Assert.IsTrue(current.SupportsSSAO);
        Assert.IsFalse(current.SupportsRenderStats);

        // v1.43 adds op-94 render stats on top of the SSAO surface.
        var renderStats = SceneViewportCapabilities.FromAbi((1 << 16) | 43, 95);
        Assert.AreSame(SceneViewportCapabilities.EngineHostRenderStats, renderStats);
        Assert.IsTrue(renderStats.SupportsRenderStats);
        Assert.IsTrue(renderStats.SupportsSSAO);
        Assert.IsFalse(renderStats.SupportsIBL);

        // v1.44 adds op 95/96 for the real baked-IBL state and toggle.
        var environment = SceneViewportCapabilities.FromAbi((1 << 16) | 44, 97);
        Assert.AreSame(SceneViewportCapabilities.EngineHostEnvironment, environment);
        Assert.IsTrue(environment.SupportsIBL);
        Assert.IsTrue(environment.SupportsRenderStats);
        Assert.IsFalse(environment.SupportsSkeletonOverlays);

        // v1.45 adds overlay bit 11 for the real skeleton pose.
        var skeleton = SceneViewportCapabilities.FromAbi((1 << 16) | 45, 97);
        Assert.AreSame(SceneViewportCapabilities.EngineHostSkeleton, skeleton);
        Assert.IsTrue(skeleton.SupportsSkeletonOverlays);
        Assert.IsTrue(skeleton.SupportsIBL);
        Assert.IsFalse(skeleton.SupportsWeightOverlays);

        // v1.46 adds overlay bit 12 for the real per-vertex bone weights.
        var weights = SceneViewportCapabilities.FromAbi((1 << 16) | 46, 97);
        Assert.AreSame(SceneViewportCapabilities.EngineHostWeights, weights);
        Assert.IsTrue(weights.SupportsWeightOverlays);
        Assert.IsTrue(weights.SupportsSkeletonOverlays);
        Assert.IsFalse(weights.SupportsWeightBoneFilter);

        // v1.47 adds op 97/98 for the per-bone weight filter.
        var weightBone =
            SceneViewportCapabilities.FromAbi((1 << 16) | 47, 99);
        Assert.AreSame(SceneViewportCapabilities.EngineHostWeightBone,
            weightBone);
        Assert.IsTrue(weightBone.SupportsWeightBoneFilter);
        Assert.IsTrue(weightBone.SupportsWeightOverlays);
        // An op-count gap falls back to the v1.46 surface rather than
        // advertising ops the host does not contain.
        Assert.AreSame(SceneViewportCapabilities.EngineHostWeights,
            SceneViewportCapabilities.FromAbi((1 << 16) | 47, 98));
        Assert.IsFalse(weightBone.SupportsIBLSource);

        // v1.48 adds op 99 to rebake IBL from a chosen Radiance .hdr.
        var environmentSource =
            SceneViewportCapabilities.FromAbi((1 << 16) | 48, 100);
        Assert.AreSame(SceneViewportCapabilities.EngineHostEnvironmentSource,
            environmentSource);
        Assert.IsTrue(environmentSource.SupportsIBLSource);
        Assert.IsTrue(environmentSource.SupportsIBL);
        Assert.IsTrue(environmentSource.SupportsWeightBoneFilter);
        Assert.AreSame(SceneViewportCapabilities.EngineHostWeightBone,
            SceneViewportCapabilities.FromAbi((1 << 16) | 48, 99));
        Assert.IsFalse(environmentSource.SupportsMaterialPreview);

        // v1.49 adds op 100 for the material preview sphere.
        var materialPreview =
            SceneViewportCapabilities.FromAbi((1 << 16) | 49, 101);
        Assert.AreSame(SceneViewportCapabilities.EngineHostMaterialPreview,
            materialPreview);
        Assert.IsTrue(materialPreview.SupportsMaterialPreview);
        Assert.IsTrue(materialPreview.SupportsIBLSource);
        Assert.AreSame(SceneViewportCapabilities.EngineHostEnvironmentSource,
            SceneViewportCapabilities.FromAbi((1 << 16) | 49, 100));
        Assert.IsFalse(materialPreview.SupportsLightProbes);

        // v1.50 adds op 101/102 for light probes plus overlay bit 13.
        var lightProbes =
            SceneViewportCapabilities.FromAbi((1 << 16) | 50, 103);
        Assert.AreSame(SceneViewportCapabilities.EngineHostLightProbes,
            lightProbes);
        Assert.IsTrue(lightProbes.SupportsLightProbes);
        Assert.IsTrue(lightProbes.SupportsMaterialPreview);
        Assert.AreSame(SceneViewportCapabilities.EngineHostMaterialPreview,
            SceneViewportCapabilities.FromAbi((1 << 16) | 50, 102));
        Assert.IsFalse(lightProbes.SupportsNavMesh);

        // v1.51 adds ops 103..106 for the flat navmesh runtime.
        var navMesh =
            SceneViewportCapabilities.FromAbi((1 << 16) | 51, 107);
        Assert.AreSame(SceneViewportCapabilities.EngineHostNavMesh, navMesh);
        Assert.IsTrue(navMesh.SupportsNavMesh);
        Assert.IsTrue(navMesh.SupportsLightProbes);
        Assert.AreSame(SceneViewportCapabilities.EngineHostLightProbes,
            SceneViewportCapabilities.FromAbi((1 << 16) | 51, 106));
        Assert.IsFalse(navMesh.SupportsEditorScripts);

        // v1.52 adds ops 107/108 for Lua editor scripts.
        var editorScripts =
            SceneViewportCapabilities.FromAbi((1 << 16) | 52, 109);
        Assert.AreSame(SceneViewportCapabilities.EngineHostEditorScripts,
            editorScripts);
        Assert.IsTrue(editorScripts.SupportsEditorScripts);
        Assert.IsTrue(editorScripts.SupportsNavMesh);
        Assert.AreSame(SceneViewportCapabilities.EngineHostNavMesh,
            SceneViewportCapabilities.FromAbi((1 << 16) | 52, 108));
        Assert.IsFalse(editorScripts.SupportsTransformOverrides);

        // v1.54 adds ops 111/112 for ephemeral gizmo-drag overrides.
        var overrides =
            SceneViewportCapabilities.FromAbi((1 << 16) | 54, 113);
        Assert.AreSame(
            SceneViewportCapabilities.EngineHostTransformOverrides,
            overrides);
        Assert.IsTrue(overrides.SupportsTransformOverrides);
        Assert.IsTrue(overrides.SupportsShadow);
        Assert.AreSame(SceneViewportCapabilities.EngineHostShadow,
            SceneViewportCapabilities.FromAbi((1 << 16) | 54, 111));

        // v1.55 adds op 113 reporting the implemented-op mask.
        var probed = SceneViewportCapabilities.FromAbi((1 << 16) | 55, 114);
        Assert.AreSame(SceneViewportCapabilities.EngineHostOpCapabilities,
            probed);
        Assert.IsTrue(probed.SupportsTransformOverrides);

        // A mask missing op 110 downgrades only the shadow surface.
        var fullMask = new ulong[4];
        for (var op = 0; op < 114; op++)
            fullMask[op / 64] |= 1ul << (op % 64);
        var trimmed = probed.WithOpMask(fullMask);
        Assert.AreEqual(probed, trimmed);
        var noShadow = (ulong[])fullMask.Clone();
        noShadow[110 / 64] &= ~(1ul << (110 % 64));
        var shadowless = probed.WithOpMask(noShadow);
        Assert.IsFalse(shadowless.SupportsShadow);
        Assert.IsTrue(shadowless.SupportsNavMesh);
        Assert.IsTrue(shadowless.SupportsTransformOverrides);

        // v1.56 adds ops 114/115 for edit-mode animation scrubbing; the
        // 114-op mask built above now lacks both, so scrub downgrades.
        Assert.IsFalse(trimmed.SupportsAnimationScrub);
        var scrubbed = SceneViewportCapabilities.FromAbi((1 << 16) | 56, 116);
        Assert.AreSame(SceneViewportCapabilities.EngineHostAnimationScrub,
            scrubbed);
        Assert.IsTrue(scrubbed.SupportsAnimationScrub);
        Assert.IsTrue(scrubbed.SupportsTransformOverrides);
        var fullMask116 = new ulong[4];
        for (var op = 0; op < 116; op++)
            fullMask116[op / 64] |= 1ul << (op % 64);
        Assert.AreEqual(scrubbed, scrubbed.WithOpMask(fullMask116));
        var noScrub = (ulong[])fullMask116.Clone();
        noScrub[115 / 64] &= ~(1ul << (115 % 64));
        Assert.IsFalse(scrubbed.WithOpMask(noScrub).SupportsAnimationScrub);

        // v1.57 adds op 116 + the Rendered view mode (ACES/exposure).
        var rendered = SceneViewportCapabilities.FromAbi((1 << 16) | 57, 117);
        Assert.AreSame(SceneViewportCapabilities.EngineHostRenderedView,
            rendered);
        Assert.IsTrue(rendered.SupportsRenderedView);
        Assert.IsTrue(rendered.SupportsAnimationScrub);
        Assert.AreSame(SceneViewportCapabilities.EngineHostAnimationScrub,
            SceneViewportCapabilities.FromAbi((1 << 16) | 57, 116));
        var fullMask117 = new ulong[4];
        for (var op = 0; op < 117; op++)
            fullMask117[op / 64] |= 1ul << (op % 64);
        Assert.AreEqual(rendered, rendered.WithOpMask(fullMask117));
        var noExposure = (ulong[])fullMask117.Clone();
        noExposure[116 / 64] &= ~(1ul << (116 % 64));
        Assert.IsFalse(rendered.WithOpMask(noExposure).SupportsRenderedView);

        // v1.58 adds ops 117/118 (edit-mode animation transport).
        var transport = SceneViewportCapabilities.FromAbi((1 << 16) | 58, 119);
        Assert.AreSame(SceneViewportCapabilities.EngineHostAnimationTransport,
            transport);
        Assert.IsTrue(transport.SupportsAnimationTransport);
        Assert.IsTrue(transport.SupportsRenderedView);
        Assert.IsFalse(rendered.SupportsAnimationTransport);
        var fullMask119 = new ulong[4];
        for (var op = 0; op < 119; op++)
            fullMask119[op / 64] |= 1ul << (op % 64);
        Assert.AreEqual(transport, transport.WithOpMask(fullMask119));
        var noTransport = (ulong[])fullMask119.Clone();
        noTransport[118 / 64] &= ~(1ul << (118 % 64));
        Assert.IsFalse(transport.WithOpMask(noTransport).SupportsAnimationTransport);

        // v1.59 adds ops 119/120 (per-entity clip selection).
        var clipSel = SceneViewportCapabilities.FromAbi((1 << 16) | 59, 121);
        Assert.AreSame(SceneViewportCapabilities.EngineHostClipSelection,
            clipSel);
        Assert.IsTrue(clipSel.SupportsAnimationClipSelection);
        Assert.IsTrue(clipSel.SupportsAnimationTransport);
        Assert.IsFalse(transport.SupportsAnimationClipSelection);
        var fullMask121 = new ulong[4];
        for (var op = 0; op < 121; op++)
            fullMask121[op / 64] |= 1ul << (op % 64);
        Assert.AreEqual(clipSel, clipSel.WithOpMask(fullMask121));
        var noClips = (ulong[])fullMask121.Clone();
        noClips[119 / 64] &= ~(1ul << (119 % 64));
        Assert.IsFalse(clipSel.WithOpMask(noClips).SupportsAnimationClipSelection);

        // v1.61 keeps the mesh-edit profile (ops 122-124 topology).
        var meshEdit61 = SceneViewportCapabilities.FromAbi((1 << 16) | 61, 125);
        Assert.AreSame(SceneViewportCapabilities.EngineHostMeshEdit, meshEdit61);
        Assert.IsTrue(meshEdit61.SupportsMeshEdit);
        Assert.IsFalse(meshEdit61.SupportsMeshSave);
        var fullMask125 = new ulong[4];
        for (var op = 0; op < 125; op++)
            fullMask125[op / 64] |= 1ul << (op % 64);
        // v1.64: mesh edit now also requires op 127 (edge split), so a
        // trimmed v1.61-era mask without it loses the editing surface.
        Assert.IsFalse(meshEdit61.WithOpMask(fullMask125).SupportsMeshEdit);

        // v1.62 adds op 125 (mesh save); a mask without it keeps editing.
        var meshSave = SceneViewportCapabilities.FromAbi((1 << 16) | 62, 126);
        Assert.AreSame(SceneViewportCapabilities.EngineHostMeshSave, meshSave);
        Assert.IsTrue(meshSave.SupportsMeshEdit);
        Assert.IsTrue(meshSave.SupportsMeshSave);
        var fullMask126 = new ulong[4];
        for (var op = 0; op < 126; op++)
            fullMask126[op / 64] |= 1ul << (op % 64);
        var noSave = meshSave.WithOpMask(fullMask125);
        Assert.IsFalse(noSave.SupportsMeshEdit);
        Assert.IsFalse(noSave.SupportsMeshSave);

        // v1.63 adds op 126 (mesh undo); a mask without it keeps save.
        var meshUndo = SceneViewportCapabilities.FromAbi((1 << 16) | 63, 127);
        Assert.AreSame(SceneViewportCapabilities.EngineHostMeshUndo, meshUndo);
        Assert.IsTrue(meshUndo.SupportsMeshSave);
        Assert.IsTrue(meshUndo.SupportsMeshUndo);
        var fullMask127 = new ulong[4];
        for (var op = 0; op < 127; op++)
            fullMask127[op / 64] |= 1ul << (op % 64);
        var noUndo = meshUndo.WithOpMask(fullMask127);
        Assert.IsTrue(noUndo.SupportsMeshSave);
        Assert.IsTrue(noUndo.SupportsMeshUndo);
        Assert.IsFalse(noUndo.SupportsMeshEdit);
        // v1.64 keeps the mesh-undo profile; op 127 completes mesh edit.
        var meshUndo64 = SceneViewportCapabilities.FromAbi((1 << 16) | 64, 128);
        Assert.AreSame(SceneViewportCapabilities.EngineHostMeshUndo, meshUndo64);
        var fullMask128 = new ulong[4];
        for (var op = 0; op < 128; op++)
            fullMask128[op / 64] |= 1ul << (op % 64);
        Assert.AreEqual(meshUndo64, meshUndo64.WithOpMask(fullMask128));
        Assert.IsTrue(meshUndo.WithOpMask(fullMask128).SupportsMeshEdit);

        // v1.65 adds op 128 for custom native extension gizmo shapes.
        var customGizmo =
            SceneViewportCapabilities.FromAbi((1 << 16) | 65, 129);
        Assert.AreSame(SceneViewportCapabilities.EngineHostCustomGizmo,
            customGizmo);
        Assert.IsTrue(customGizmo.SupportsCustomGizmo);
        Assert.IsTrue(customGizmo.SupportsMeshEdit);
        Assert.IsFalse(meshUndo64.SupportsCustomGizmo);
        var fullMask129 = new ulong[4];
        for (var op = 0; op < 129; op++)
            fullMask129[op / 64] |= 1ul << (op % 64);
        Assert.AreEqual(customGizmo, customGizmo.WithOpMask(fullMask129));
        var noCustom = (ulong[])fullMask129.Clone();
        noCustom[128 / 64] &= ~(1ul << (128 % 64));
        Assert.IsFalse(customGizmo.WithOpMask(noCustom).SupportsCustomGizmo);
        Assert.IsTrue(customGizmo.WithOpMask(noCustom).SupportsMeshEdit);

        // RenderMode name/value mapping round-trips the filmic mode.
        Assert.AreEqual(23,
            SceneViewportRenderMode.ToViewMode("Rendered"));
        Assert.AreEqual("Rendered",
            SceneViewportRenderMode.ToName(
                SceneViewportRenderMode.Rendered));

        // An empty mask strips every op-backed flag but keeps tier basics.
        var empty = probed.WithOpMask(new ulong[4]);
        Assert.IsFalse(empty.SupportsSSAO);
        Assert.IsFalse(empty.SupportsIBL);
        Assert.IsFalse(empty.SupportsNavMesh);
        Assert.IsFalse(empty.SupportsEditorScripts);
        Assert.IsFalse(empty.SupportsTransformOverrides);
        Assert.IsTrue(empty.SupportsFrames);

        // v1.41 has the shared texture but no op-93 SSAO.
        var shared = SceneViewportCapabilities.FromAbi((1 << 16) | 41, 93);
        Assert.AreSame(SceneViewportCapabilities.EngineHostSharedTexture,
            shared);
        Assert.IsFalse(shared.SupportsSSAO);

        // v1.40 has the two-pane layout ids but no op-92 GPU producer.
        var twoPane = SceneViewportCapabilities.FromAbi((1 << 16) | 40, 93);
        Assert.AreSame(SceneViewportCapabilities.EngineHostTwoPane,
            twoPane);
        Assert.IsTrue(twoPane.SupportsTwoPaneLayout);
        Assert.IsFalse(twoPane.SupportsGpuSharedTexture);

        // v1.39 has the line width but not the two-pane layout ids.
        var lineWidth = SceneViewportCapabilities.FromAbi((1 << 16) | 39, 93);
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuadLineWidth,
            lineWidth);
        Assert.IsFalse(lineWidth.SupportsTwoPaneLayout);
        Assert.IsFalse(lineWidth.SupportsGpuSharedTexture);

        // v1.38 has the mesh-overlay bits but not the extended line-width float.
        var mesh = SceneViewportCapabilities.FromAbi((1 << 16) | 38, 93);
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuadMeshOverlays,
            mesh);
        Assert.IsTrue(mesh.SupportsMeshAttributeOverlays);
        Assert.IsFalse(mesh.SupportsOverlayLineWidth);
        Assert.IsFalse(mesh.SupportsTwoPaneLayout);

        // v1.37 has the style payload but not the tangent/UV-seam mask bits.
        var styled = SceneViewportCapabilities.FromAbi((1 << 16) | 37, 93);
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuadStyled, styled);
        Assert.IsTrue(styled.SupportsOverlayStyle);
        Assert.IsFalse(styled.SupportsMeshAttributeOverlays);

        // v1.36 already ordered async rows top-left but has no op-77 style
        // payload, so the styled profile must not leak backwards.
        var frameRows = SceneViewportCapabilities.FromAbi((1 << 16) | 36, 93);
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuad, frameRows);
        Assert.IsFalse(frameRows.SupportsOverlayStyle);
        Assert.IsFalse(frameRows.SupportsMeshAttributeOverlays);

        // v1.35 already had the split exports; v1.36 only changes how async
        // frames are ordered, so the capability profile must stay identical.
        var split = SceneViewportCapabilities.FromAbi((1 << 16) | 35, 93);
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuad, split);
        Assert.IsTrue(split.SupportsViewportSplit);

        // A v1.34 host has quad layout but not the split exports, so it keeps
        // the pane grid and must not advertise the draggable splitter.
        var previous = SceneViewportCapabilities.FromAbi((1 << 16) | 34, 93);
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuadLegacy, previous);
        Assert.IsTrue(previous.SupportsViewportLayout);
        Assert.IsFalse(previous.SupportsViewportSplit);

        // A v1.33 host has neither export set.
        var older = SceneViewportCapabilities.FromAbi((1 << 16) | 33, 92);
        Assert.IsFalse(older.SupportsViewportLayout);
        Assert.IsFalse(older.SupportsViewportSplit);
        Assert.IsFalse(
            SceneViewportCapabilities.FromAbi((1 << 16) | 28, 88)
                .SupportsViewportLayout);
    }

    [TestMethod]
    public void Overlay_layout_never_overlaps_and_folds_secondary_actions()
    {
        var wide = SceneViewportOverlayLayout.Compute(900d, SceneViewportCapabilities.EngineHost);
        Assert.IsFalse(wide.Compact);
        Assert.IsFalse(wide.IsOverflowed(SceneViewportOverlayAction.AxisIndicator));
        Assert.IsFalse(wide.IsOverflowed(SceneViewportOverlayAction.Camera));
        Assert.IsFalse(wide.IsOverflowed(SceneViewportOverlayAction.Snap));
        Assert.IsTrue(wide.ShowSnapPreset);
        Assert.IsTrue(wide.ShowSceneCounts);

        var narrow = SceneViewportOverlayLayout.Compute(520d, SceneViewportCapabilities.EngineHost);
        Assert.IsTrue(narrow.Compact);
        Assert.IsTrue(narrow.IsOverflowed(SceneViewportOverlayAction.AxisIndicator));
        Assert.IsTrue(narrow.IsOverflowed(SceneViewportOverlayAction.Camera));
        Assert.IsFalse(narrow.ShowToolLabels);

        var tight = SceneViewportOverlayLayout.Compute(360d, SceneViewportCapabilities.EngineHost);
        Assert.IsTrue(tight.IsOverflowed(SceneViewportOverlayAction.Snap));
        Assert.IsFalse(tight.ShowSnapPreset);
        Assert.IsFalse(tight.ShowDrawCalls, "a tight capsule still hides the stats row");
        Assert.IsFalse(tight.ShowSceneCounts, "a tight capsule hides the scene counts too");
    }

    [TestMethod]
    public void Overlay_layout_hides_capability_gated_actions()
    {
        var offline = SceneViewportOverlayLayout.Compute(900d, SceneViewportCapabilities.Offline);

        Assert.IsTrue(offline.IsOverflowed(SceneViewportOverlayAction.Grid));
        Assert.IsTrue(offline.IsOverflowed(SceneViewportOverlayAction.Overlays));
        Assert.IsTrue(offline.IsOverflowed(SceneViewportOverlayAction.ViewMode));
        Assert.IsTrue(offline.IsOverflowed(SceneViewportOverlayAction.Space));
        Assert.IsFalse(offline.ShowDrawCalls);
    }

    [TestMethod]
    public void Draw_calls_only_appear_when_the_abi_exports_them()
    {
        var withStats = SceneViewportCapabilities.EngineHost with { SupportsDrawCallStats = true };
        var layout = SceneViewportOverlayLayout.Compute(900d, withStats);

        Assert.IsTrue(layout.ShowDrawCalls);
    }

    [TestMethod]
    public void Non_finite_width_is_treated_as_collapsed()
    {
        var layout = SceneViewportOverlayLayout.Compute(double.NaN, SceneViewportCapabilities.EngineHost);

        Assert.IsTrue(layout.Compact);
        Assert.IsTrue(layout.IsOverflowed(SceneViewportOverlayAction.Camera));
    }
}
