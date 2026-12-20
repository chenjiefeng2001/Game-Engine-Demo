using System.Globalization;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.RegularExpressions;
using Nova.Editor.Native;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// v1.29 ABI contract mirror: the managed side must read the same op ids,
/// struct sizes and version constants as the native side. Reconciliation
/// semantics are exercised through the record shapes; live native authority
/// is gated by test_bridge and the real-process suite.
/// </summary>
[TestClass]
public sealed class NativeTransportReconciliationTests
{
    [TestMethod]
    public void V131_ops_are_append_only_at_the_tail()
    {
        Assert.AreEqual((1 << 16) | 65, EditorBridgeApi.ExpectedAbiVersion);
        Assert.AreEqual(129, EditorBridgeApi.OpCount);
        Assert.AreEqual(87, EditorBridgeApi.OpGetGameViewFrame);
        Assert.AreEqual(88, EditorBridgeApi.OpGetRuntimeGameCamera);
        Assert.AreEqual(89, EditorBridgeApi.OpGetTransportState);
        Assert.AreEqual(90, EditorBridgeApi.OpSetPresentationSurface);
        Assert.AreEqual(91, EditorBridgeApi.OpGetPresentationSurfaceState);
        Assert.AreEqual(92, EditorBridgeApi.OpGetPresentationSharedTexture);
        Assert.AreEqual(93, EditorBridgeApi.OpSetViewportSsao);
        Assert.AreEqual(94, EditorBridgeApi.OpGetRenderStats);
        Assert.AreEqual(95, EditorBridgeApi.OpGetEnvironmentState);
        Assert.AreEqual(96, EditorBridgeApi.OpSetEnvironmentEnabled);
        Assert.AreEqual(97, EditorBridgeApi.OpGetSkinningBones);
        Assert.AreEqual(98, EditorBridgeApi.OpSetWeightBone);
        Assert.AreEqual(99, EditorBridgeApi.OpSetEnvironmentSource);
        Assert.AreEqual(100, EditorBridgeApi.OpGetMaterialPreview);
        Assert.AreEqual(101, EditorBridgeApi.OpBakeLightProbe);
        Assert.AreEqual(102, EditorBridgeApi.OpGetLightProbeState);
        Assert.AreEqual(103, EditorBridgeApi.OpBakeNavMesh);
        Assert.AreEqual(104, EditorBridgeApi.OpFindNavMeshPath);
        Assert.AreEqual(105, EditorBridgeApi.OpGetNavMeshPath);
        Assert.AreEqual(106, EditorBridgeApi.OpGetNavMeshState);
        Assert.AreEqual(107, EditorBridgeApi.OpExecuteEditorScript);
        Assert.AreEqual(108, EditorBridgeApi.OpGetEditorScriptResult);
        Assert.AreEqual(109, EditorBridgeApi.OpSetShadowEnabled);
        Assert.AreEqual(110, EditorBridgeApi.OpGetShadowState);
        Assert.AreEqual(111, EditorBridgeApi.OpSetTransformOverride);
        Assert.AreEqual(112, EditorBridgeApi.OpClearTransformOverrides);
        Assert.AreEqual(113, EditorBridgeApi.OpGetOpCapabilities);
        Assert.AreEqual(114, EditorBridgeApi.OpSetAnimationScrub);
        Assert.AreEqual(115, EditorBridgeApi.OpGetAnimationScrubState);
        Assert.AreEqual(116, EditorBridgeApi.OpSetRenderExposure);
        Assert.AreEqual(117, EditorBridgeApi.OpSetAnimationTransport);
        Assert.AreEqual(118, EditorBridgeApi.OpGetAnimationTransportState);
        Assert.AreEqual(32, Marshal.SizeOf<EditorBridgeApi.AnimationTransportStateV1Header>());
        Assert.AreEqual(119, EditorBridgeApi.OpGetAnimationClips);
        Assert.AreEqual(120, EditorBridgeApi.OpSetAnimationClip);
        Assert.AreEqual(16, Marshal.SizeOf<EditorBridgeApi.AnimationClipsHeaderV1Header>());
        Assert.AreEqual(56, Marshal.SizeOf<EditorBridgeApi.AnimationClipEntryV1Header>());
        Assert.AreEqual(121, EditorBridgeApi.OpSetMeshVertexPositions);
        Assert.AreEqual(122, EditorBridgeApi.OpDeleteMeshFaces);
        Assert.AreEqual(123, EditorBridgeApi.OpDeleteMeshVertices);
        Assert.AreEqual(124, EditorBridgeApi.OpExtrudeMeshFaces);
        Assert.AreEqual(125, EditorBridgeApi.OpSaveMeshAsset);
        Assert.AreEqual(126, EditorBridgeApi.OpReplaceMeshGeometry);
        Assert.AreEqual(127, EditorBridgeApi.OpSplitMeshEdges);
        Assert.AreEqual(128, EditorBridgeApi.OpSetCustomGizmo);
    }

    [TestMethod]
    public void V144_environment_state_mirror_matches_the_native_struct()
    {
        Assert.AreEqual(24, Marshal.SizeOf<EditorBridgeApi.EnvironmentStateV1Header>());
        Assert.AreEqual(8, Marshal.OffsetOf<EditorBridgeApi.EnvironmentStateV1Header>(
            nameof(EditorBridgeApi.EnvironmentStateV1Header.Active)).ToInt32());
        Assert.AreEqual(12, Marshal.OffsetOf<EditorBridgeApi.EnvironmentStateV1Header>(
            nameof(EditorBridgeApi.EnvironmentStateV1Header.Enabled)).ToInt32());
        Assert.AreEqual(16, Marshal.OffsetOf<EditorBridgeApi.EnvironmentStateV1Header>(
            nameof(EditorBridgeApi.EnvironmentStateV1Header.Baked)).ToInt32());

        Assert.IsFalse(SceneViewportCapabilities.EngineHostRenderStats.SupportsIBL);
        Assert.IsTrue(SceneViewportCapabilities.EngineHostEnvironment.SupportsIBL);
        Assert.IsFalse(
            SceneViewportCapabilities.EngineHostEnvironment.SupportsSkeletonOverlays);
        Assert.AreSame(SceneViewportCapabilities.EngineHostEnvironment,
            SceneViewportCapabilities.FromAbi((1 << 16) | 44, 97));
        // v1.45 adds the skeleton-overlay bit on the same op-77 mask.
        var skeleton = SceneViewportCapabilities.FromAbi((1 << 16) | 45, 97);
        Assert.AreSame(SceneViewportCapabilities.EngineHostSkeleton, skeleton);
        Assert.IsTrue(skeleton.SupportsSkeletonOverlays);
        Assert.IsTrue(skeleton.SupportsIBL);
        Assert.IsFalse(skeleton.SupportsWeightOverlays);
        // v1.46 adds the weight-overlay bit on the same op-77 mask.
        var weights = SceneViewportCapabilities.FromAbi((1 << 16) | 46, 97);
        Assert.AreSame(SceneViewportCapabilities.EngineHostWeights, weights);
        Assert.IsTrue(weights.SupportsWeightOverlays);
        Assert.IsTrue(weights.SupportsSkeletonOverlays);
        Assert.IsTrue(weights.SupportsIBL);
        Assert.IsFalse(weights.SupportsWeightBoneFilter);
        // v1.47 adds op 97/98 for the per-bone weight filter.
        var weightBone =
            SceneViewportCapabilities.FromAbi((1 << 16) | 47, 99);
        Assert.AreSame(SceneViewportCapabilities.EngineHostWeightBone,
            weightBone);
        Assert.IsTrue(weightBone.SupportsWeightBoneFilter);
        Assert.IsTrue(weightBone.SupportsWeightOverlays);
        Assert.AreSame(SceneViewportCapabilities.EngineHostWeights,
            SceneViewportCapabilities.FromAbi((1 << 16) | 47, 98));
        // v1.48 adds op 99 to rebake IBL from a chosen Radiance .hdr.
        var environmentSource =
            SceneViewportCapabilities.FromAbi((1 << 16) | 48, 100);
        Assert.AreSame(SceneViewportCapabilities.EngineHostEnvironmentSource,
            environmentSource);
        Assert.IsTrue(environmentSource.SupportsIBLSource);
        Assert.IsTrue(environmentSource.SupportsIBL);
        Assert.IsTrue(environmentSource.SupportsWeightBoneFilter);
        Assert.IsFalse(weightBone.SupportsIBLSource);
        Assert.AreSame(SceneViewportCapabilities.EngineHostWeightBone,
            SceneViewportCapabilities.FromAbi((1 << 16) | 48, 99));
        // v1.49 adds op 100 for the material preview sphere.
        var materialPreview =
            SceneViewportCapabilities.FromAbi((1 << 16) | 49, 101);
        Assert.AreSame(SceneViewportCapabilities.EngineHostMaterialPreview,
            materialPreview);
        Assert.IsTrue(materialPreview.SupportsMaterialPreview);
        Assert.IsTrue(materialPreview.SupportsIBLSource);
        Assert.IsFalse(environmentSource.SupportsMaterialPreview);
        Assert.AreSame(SceneViewportCapabilities.EngineHostEnvironmentSource,
            SceneViewportCapabilities.FromAbi((1 << 16) | 49, 100));
        // v1.50 adds op 101/102 for light probes plus overlay bit 13.
        var lightProbes =
            SceneViewportCapabilities.FromAbi((1 << 16) | 50, 103);
        Assert.AreSame(SceneViewportCapabilities.EngineHostLightProbes,
            lightProbes);
        Assert.IsTrue(lightProbes.SupportsLightProbes);
        Assert.IsTrue(lightProbes.SupportsMaterialPreview);
        Assert.IsFalse(materialPreview.SupportsLightProbes);
        Assert.AreSame(SceneViewportCapabilities.EngineHostMaterialPreview,
            SceneViewportCapabilities.FromAbi((1 << 16) | 50, 102));
        // v1.51 adds ops 103..106 for the flat navmesh runtime.
        var navMesh =
            SceneViewportCapabilities.FromAbi((1 << 16) | 51, 107);
        Assert.AreSame(SceneViewportCapabilities.EngineHostNavMesh, navMesh);
        Assert.IsTrue(navMesh.SupportsNavMesh);
        Assert.IsTrue(navMesh.SupportsLightProbes);
        Assert.IsFalse(lightProbes.SupportsNavMesh);
        Assert.AreSame(SceneViewportCapabilities.EngineHostLightProbes,
            SceneViewportCapabilities.FromAbi((1 << 16) | 51, 106));
        // v1.52 adds ops 107/108 for Lua editor scripts.
        var editorScripts =
            SceneViewportCapabilities.FromAbi((1 << 16) | 52, 109);
        Assert.AreSame(SceneViewportCapabilities.EngineHostEditorScripts,
            editorScripts);
        Assert.IsTrue(editorScripts.SupportsEditorScripts);
        Assert.IsTrue(editorScripts.SupportsNavMesh);
        Assert.IsFalse(navMesh.SupportsEditorScripts);
        Assert.AreSame(SceneViewportCapabilities.EngineHostNavMesh,
            SceneViewportCapabilities.FromAbi((1 << 16) | 52, 108));
        Assert.AreSame(SceneViewportCapabilities.EngineHostRenderStats,
            SceneViewportCapabilities.FromAbi((1 << 16) | 43, 95));
    }

    [TestMethod]
    public void V143_render_stats_mirror_matches_the_native_struct()
    {
        Assert.AreEqual(32, Marshal.SizeOf<EditorBridgeApi.RenderStatsV1>());
        Assert.AreEqual(8, Marshal.OffsetOf<EditorBridgeApi.RenderStatsV1>(
            nameof(EditorBridgeApi.RenderStatsV1.DrawCalls)).ToInt32());
        Assert.AreEqual(12, Marshal.OffsetOf<EditorBridgeApi.RenderStatsV1>(
            nameof(EditorBridgeApi.RenderStatsV1.Triangles)).ToInt32());
        Assert.AreEqual(16, Marshal.OffsetOf<EditorBridgeApi.RenderStatsV1>(
            nameof(EditorBridgeApi.RenderStatsV1.Vertices)).ToInt32());
        Assert.AreEqual(20, Marshal.OffsetOf<EditorBridgeApi.RenderStatsV1>(
            nameof(EditorBridgeApi.RenderStatsV1.EntityCount)).ToInt32());
    }

    [TestMethod]
    public void V134_quad_view_layout_mirror_is_frozen()
    {
        Assert.AreEqual((1 << 16) | 65, EditorBridgeApi.ExpectedAbiVersion);
        Assert.AreEqual(129, EditorBridgeApi.OpCount);
        Assert.AreEqual(0, EditorBridgeApi.ViewportLayoutSingle);
        Assert.AreEqual(1, EditorBridgeApi.ViewportLayoutQuad);
        Assert.AreEqual(2, EditorBridgeApi.ViewportLayoutColumns);
        Assert.AreEqual(3, EditorBridgeApi.ViewportLayoutRows);
        Assert.AreEqual(4, EditorBridgeApi.ViewportSlotCount);

        Assert.IsFalse(SceneViewportCapabilities.EngineHost.SupportsViewportLayout);
        Assert.IsFalse(SceneViewportCapabilities.EngineHost.SupportsViewportSplit);
        Assert.IsTrue(SceneViewportCapabilities.EngineHostQuad.SupportsViewportLayout);
        Assert.IsTrue(SceneViewportCapabilities.EngineHostQuad.SupportsViewportSplit);
        Assert.IsTrue(
            SceneViewportCapabilities.EngineHostQuadLegacy.SupportsViewportLayout);
        Assert.IsFalse(
            SceneViewportCapabilities.EngineHostQuadLegacy.SupportsViewportSplit);

        Assert.IsFalse(SceneViewportCapabilities.EngineHostQuad.SupportsOverlayStyle);
        Assert.IsTrue(
            SceneViewportCapabilities.EngineHostQuadStyled.SupportsOverlayStyle);
        Assert.IsFalse(
            SceneViewportCapabilities.EngineHostQuadStyled
                .SupportsMeshAttributeOverlays);
        Assert.IsTrue(
            SceneViewportCapabilities.EngineHostQuadMeshOverlays
                .SupportsMeshAttributeOverlays);
        Assert.IsFalse(
            SceneViewportCapabilities.EngineHostQuadMeshOverlays
                .SupportsOverlayLineWidth);
        Assert.IsTrue(
            SceneViewportCapabilities.EngineHostQuadLineWidth
                .SupportsOverlayLineWidth);
        Assert.IsFalse(
            SceneViewportCapabilities.EngineHostQuadLineWidth
                .SupportsTwoPaneLayout);
        Assert.IsTrue(
            SceneViewportCapabilities.EngineHostTwoPane
                .SupportsTwoPaneLayout);
        Assert.IsFalse(
            SceneViewportCapabilities.EngineHostTwoPane
                .SupportsGpuSharedTexture);
        Assert.IsTrue(
            SceneViewportCapabilities.EngineHostSharedTexture
                .SupportsGpuSharedTexture);
        Assert.IsFalse(
            SceneViewportCapabilities.EngineHostSharedTexture
                .SupportsSSAO);
        Assert.IsTrue(
            SceneViewportCapabilities.EngineHostSSAO.SupportsSSAO);
        Assert.IsFalse(
            SceneViewportCapabilities.EngineHostSSAO.SupportsRenderStats);
        Assert.IsTrue(
            SceneViewportCapabilities.EngineHostRenderStats.SupportsRenderStats);

        Assert.AreSame(SceneViewportCapabilities.EngineHostRenderStats,
            SceneViewportCapabilities.FromAbi((1 << 16) | 43, 95));
        Assert.AreSame(SceneViewportCapabilities.EngineHostSSAO,
            SceneViewportCapabilities.FromAbi((1 << 16) | 42, 94));
        Assert.AreSame(SceneViewportCapabilities.EngineHostSharedTexture,
            SceneViewportCapabilities.FromAbi((1 << 16) | 41, 93));
        Assert.AreSame(SceneViewportCapabilities.EngineHostTwoPane,
            SceneViewportCapabilities.FromAbi((1 << 16) | 40, 93));
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuadLineWidth,
            SceneViewportCapabilities.FromAbi((1 << 16) | 39, 93));
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuadMeshOverlays,
            SceneViewportCapabilities.FromAbi((1 << 16) | 38, 93));
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuadStyled,
            SceneViewportCapabilities.FromAbi((1 << 16) | 37, 93));
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuad,
            SceneViewportCapabilities.FromAbi((1 << 16) | 36, 93));
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuad,
            SceneViewportCapabilities.FromAbi((1 << 16) | 35, 93));
        Assert.AreSame(SceneViewportCapabilities.EngineHostQuadLegacy,
            SceneViewportCapabilities.FromAbi((1 << 16) | 34, 93));
        Assert.AreSame(SceneViewportCapabilities.EngineHost,
            SceneViewportCapabilities.FromAbi((1 << 16) | 33, 93));
    }

    [TestMethod]
    public void V133_shared_texture_and_pick_mask_mirror_is_frozen()
    {
        Assert.AreEqual(92, EditorBridgeApi.OpGetPresentationSharedTexture);
        Assert.AreEqual(2, EditorBridgeApi.PickArgCircle);
        Assert.AreEqual(3, EditorBridgeApi.PickArgPolygon);
        Assert.AreEqual(256, EditorBridgeApi.PickMaxPolygonPoints);
        Assert.AreEqual(4, EditorBridgeApi.ViewportSlotCount);

        Assert.AreEqual(64, System.Runtime.InteropServices.Marshal.SizeOf<EditorBridgeApi.PresentationSharedTextureV1>());
        Assert.AreEqual(16, System.Runtime.InteropServices.Marshal.OffsetOf<EditorBridgeApi.PresentationSharedTextureV1>(
            nameof(EditorBridgeApi.PresentationSharedTextureV1.Handle)).ToInt32());
        Assert.AreEqual(40, System.Runtime.InteropServices.Marshal.OffsetOf<EditorBridgeApi.PresentationSharedTextureV1>(
            nameof(EditorBridgeApi.PresentationSharedTextureV1.FrameId)).ToInt32());
        Assert.AreEqual(48, System.Runtime.InteropServices.Marshal.OffsetOf<EditorBridgeApi.PresentationSharedTextureV1>(
            nameof(EditorBridgeApi.PresentationSharedTextureV1.Status)).ToInt32());
    }

    [TestMethod]
    public void Frozen_struct_sizes_match_the_native_static_asserts()
    {
        Assert.AreEqual(48, System.Runtime.InteropServices.Marshal.SizeOf<EditorBridgeApi.RuntimeGameCameraStateV1>());
        Assert.AreEqual(32, System.Runtime.InteropServices.Marshal.SizeOf<EditorBridgeApi.TransportStateV1>());
    }

    [TestMethod]
    public void Native_observation_is_read_only_and_state_bounded()
    {
        var stopped = new NativeTransportSnapshot(TransportState.Stopped, 1, 1, 0, 0, 2);
        Assert.AreEqual(TransportState.Stopped, stopped.State);
        Assert.AreEqual(1u, stopped.PlayCount);
        Assert.AreEqual(2u, stopped.Generation);

        var fallback = new RuntimeGameCameraSnapshot(false, true, 0, 7);
        Assert.IsFalse(fallback.HasRuntimeCamera);
        Assert.IsTrue(fallback.IsFallback);
        Assert.AreEqual(0UL, fallback.ActiveCameraId);
        Assert.AreEqual(7UL, fallback.SceneGeneration);
    }

    [TestMethod]
    public void Native_transport_codes_map_explicitly_to_the_managed_enum()
    {
        Assert.AreEqual(TransportState.Stopped, NativeViewportSession.MapNativeTransportState(0));
        Assert.AreEqual(TransportState.Playing, NativeViewportSession.MapNativeTransportState(1));
        Assert.AreEqual(TransportState.Paused, NativeViewportSession.MapNativeTransportState(2));
        // Direct casts would have produced Starting for 1 and Playing for 2.
        Assert.AreNotEqual(TransportState.Starting, NativeViewportSession.MapNativeTransportState(1));
        Assert.AreNotEqual(TransportState.Playing, NativeViewportSession.MapNativeTransportState(2));
    }

    [TestMethod]
    public void Native_playing_never_overrides_a_locally_paused_session()
    {
        // The editor pause gate keeps the native runtime reporting Playing.
        Assert.AreEqual(TransportState.Paused,
            NativeViewportSession.ResolveReconciledState(TransportState.Paused, TransportState.Playing));
        // Pause -> Step -> Pump still reconciles back to Paused, not Playing.
        Assert.AreEqual(TransportState.Paused,
            NativeViewportSession.ResolveReconciledState(TransportState.Playing, TransportState.Paused));
        Assert.AreEqual(TransportState.Paused,
            NativeViewportSession.ResolveReconciledState(TransportState.Starting, TransportState.Paused));
    }

    [TestMethod]
    public void Native_stopped_is_authoritative_and_playing_promotes_a_stopped_session()
    {
        Assert.AreEqual(TransportState.Stopped,
            NativeViewportSession.ResolveReconciledState(TransportState.Playing, TransportState.Stopped));
        Assert.AreEqual(TransportState.Stopped,
            NativeViewportSession.ResolveReconciledState(TransportState.Paused, TransportState.Stopped));
        Assert.AreEqual(TransportState.Playing,
            NativeViewportSession.ResolveReconciledState(TransportState.Stopped, TransportState.Playing));
        Assert.AreEqual(TransportState.Playing,
            NativeViewportSession.ResolveReconciledState(TransportState.Stopping, TransportState.Playing));
    }

    [TestMethod]
    public void Managed_abi_matches_the_native_header()
    {
        var root = FindRepositoryRoot();
        var header = File.ReadAllText(
            Path.Combine(root, "bridge", "include", "editor_bridge", "capi.h"));
        var match = Regex.Match(
            header,
            @"#define\s+ENGINE_HOST_ABI_VERSION\s+\(\(1\s*<<\s*16\)\s*\|\s*(\d+)\)");
        Assert.IsTrue(match.Success,
            "ENGINE_HOST_ABI_VERSION not found in bridge/include/editor_bridge/capi.h");

        var expected = (1 << 16) |
            int.Parse(match.Groups[1].Value, CultureInfo.InvariantCulture);
        Assert.AreEqual(EditorBridgeApi.ExpectedAbiVersion, expected,
            "managed and native ABI constants drifted");
    }

    [TestMethod]
    public void App_output_contains_a_staged_bridge_matching_the_managed_abi()
    {
        var root = FindRepositoryRoot();
#if DEBUG
        const string configuration = "Debug";
#else
        const string configuration = "Release";
#endif
        var sourceBridge = Path.Combine(
            root, "build", configuration, "bridge", configuration, "EditorBridge.dll");
        if (!File.Exists(sourceBridge))
        {
            Assert.Inconclusive(
                $"native {configuration} bridge is not built at {sourceBridge}");
        }

        var appDirectory = Path.Combine(
            root, "src", "Nova.Editor.App", "bin", configuration, "net9.0");
        var stagedBridge = Path.Combine(appDirectory, "EditorBridge.dll");
        var stagedOpenAl = Path.Combine(appDirectory, "OpenAL32.dll");
        Assert.IsTrue(File.Exists(stagedBridge),
            $"EditorBridge.dll was not staged into {appDirectory}");
        Assert.IsTrue(File.Exists(stagedOpenAl),
            $"OpenAL32.dll was not staged into {appDirectory}");

        // Hash equality proves the staged copy is the native build output.
        // Loading the bridge inside testhost is avoided: it initializes the
        // engine runtime and destabilises the managed test process.
        Assert.AreEqual(
            Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(sourceBridge))),
            Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(stagedBridge))),
            $"staged EditorBridge.dll does not match {sourceBridge}");
        var sourceOpenAl = Path.Combine(Path.GetDirectoryName(sourceBridge)!, "OpenAL32.dll");
        Assert.AreEqual(
            Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(sourceOpenAl))),
            Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(stagedOpenAl))),
            $"staged OpenAL32.dll does not match {sourceOpenAl}");
    }

    private static string FindRepositoryRoot()
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        while (directory is not null)
        {
            if (File.Exists(Path.Combine(directory.FullName, "Nova.sln")))
                return directory.FullName;
            directory = directory.Parent;
        }

        throw new InvalidOperationException("Nova.sln not found above the test output");
    }
}
