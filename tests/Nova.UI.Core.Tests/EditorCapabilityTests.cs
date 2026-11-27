using Nova.UI.Core.Capabilities;
using Nova.UI.Core.Viewport;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class EditorCapabilityTests
{
    [TestMethod]
    public void Feature_ids_are_unique_and_every_feature_resolves_to_one_state()
    {
        var registry = new EditorCapabilityRegistry(
            () => SceneViewportCapabilities.Offline,
            new CapabilityBackend(ComponentEditing: true));

        var all = registry.All;
        Assert.AreEqual(all.Count, all.Select(capability => capability.FeatureId).Distinct().Count());
        Assert.IsTrue(all.All(capability => !string.IsNullOrWhiteSpace(capability.FeatureId)));
        Assert.IsTrue(all.All(capability => !string.IsNullOrWhiteSpace(capability.DisplayName)));
        Assert.IsTrue(all.All(capability => capability.IsSupported
            ? capability.UnavailableReason is null
            : !string.IsNullOrWhiteSpace(capability.UnavailableReason)));
    }

    [TestMethod]
    public void Component_editing_follows_the_authoring_backend_not_the_viewport()
    {
        var supported = new EditorCapabilityRegistry(
            () => SceneViewportCapabilities.Offline,
            new CapabilityBackend(ComponentEditing: true));
        var unsupported = new EditorCapabilityRegistry(
            () => SceneViewportCapabilities.EngineHost,
            new CapabilityBackend(ComponentEditing: false));

        Assert.IsTrue(supported.Supports(EditorFeatureIds.AddComponent));
        Assert.IsTrue(supported.Supports(EditorFeatureIds.RemoveComponent));
        Assert.IsFalse(unsupported.Supports(EditorFeatureIds.AddComponent));
        StringAssert.Contains(
            unsupported.Get(EditorFeatureIds.AddComponent).UnavailableReason!,
            "component create transaction");
    }

    [TestMethod]
    public void Viewport_capabilities_are_read_live_after_the_frame_source_attaches()
    {
        ISceneViewportCapabilities? current = null;
        var registry = new EditorCapabilityRegistry(() => current);

        Assert.AreEqual(CapabilityState.AbiUnavailable,
            registry.Get(EditorFeatureIds.GizmoMove).State);
        Assert.AreEqual("1.28", registry.Get(EditorFeatureIds.GizmoMove).RequiredAbi);

        current = SceneViewportCapabilities.EngineHost;
        Assert.AreEqual(SceneViewportCapabilities.EngineHost.SupportsGizmoState,
            registry.Supports(EditorFeatureIds.GizmoMove));
        Assert.IsTrue(registry.Supports(EditorFeatureIds.RenderModes));
        Assert.IsTrue(registry.Supports(EditorFeatureIds.SceneSelectionMapping));
        Assert.IsTrue(registry.Supports(EditorFeatureIds.SceneSave));
    }

    [TestMethod]
    public void Unattached_engine_modules_are_explicitly_unavailable()
    {
        var registry = new EditorCapabilityRegistry(
            () => SceneViewportCapabilities.EngineHost,
            new CapabilityBackend(ComponentEditing: true));

        Assert.IsTrue(registry.Supports(EditorFeatureIds.TransportPlay));
        Assert.IsTrue(registry.Supports(EditorFeatureIds.TransportPause));
        Assert.IsTrue(registry.Supports(EditorFeatureIds.TransportStep));

        foreach (var feature in new[]
                 {
                     EditorFeatureIds.GameView,
                     EditorFeatureIds.AssetImport,
                     EditorFeatureIds.Prefab,
                     EditorFeatureIds.Build,
                     EditorFeatureIds.Animation,
                     EditorFeatureIds.Audio,
                     EditorFeatureIds.Particles,
                     EditorFeatureIds.UiCanvas,
                     EditorFeatureIds.TileMap,
                     EditorFeatureIds.Terrain,
                     EditorFeatureIds.Navigation,
                     EditorFeatureIds.Profiler,
                     EditorFeatureIds.VersionControl,
                     EditorFeatureIds.Plugins,
                 })
        {
            var capability = registry.Get(feature);
            Assert.AreEqual(CapabilityState.BackendUnavailable, capability.State, feature);
            Assert.IsFalse(string.IsNullOrWhiteSpace(capability.UnavailableReason), feature);
        }
    }
}
