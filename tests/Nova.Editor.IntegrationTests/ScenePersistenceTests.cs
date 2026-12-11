using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using Nova.Editor.Native;
using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Prefabs;
using Nova.Editor.Services.Viewport;
using Nova.UI;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class ScenePersistenceTests
{
    [TestMethod]
    public async Task Save_scene_waits_for_projection_then_roundtrips_managed_state_and_camera()
    {
        using var fixture = new Fixture();
        var workspace = fixture.Workspace;
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        player.SetProperty("custom.authoring-only", "kept");
        player.PrefabSourceId = Guid.NewGuid();
        player.PrefabLocalId = "root";
        player.PrefabSourceRevision = 7;
        player.IsPrefabRoot = true;
        player.SetPrefabOverride("position.x", 12d);
        workspace.Document.MarkChanged();
        var revision = workspace.Document.Revision;
        fixture.Source.Camera = new ViewportCameraSnapshot(
            0, 1f, 2f, 3f, 25f, 15f, 8f, 70f, 12f, 0.2f, 500f);
        fixture.Source.FlySpeed = 3.5f;

        var result = await workspace.SaveSceneAsync();

        Assert.IsTrue(result.Success, result.Error);
        Assert.IsTrue(result.ManagedCommitted);
        Assert.IsTrue(result.NativeCommitted);
        Assert.AreEqual(revision, result.DocumentRevision);
        Assert.AreEqual(1L, result.NativeRevision);
        Assert.AreEqual(1, fixture.Source.SaveCalls);
        Assert.AreEqual(revision, fixture.Source.SavedRevision);
        Assert.IsTrue(fixture.Source.SaveWasSynchronized);
        Assert.IsFalse(workspace.HasUnsavedScene);

        var loaded = fixture.Store.Load();
        Assert.IsNotNull(loaded);
        Assert.IsFalse(loaded.NeedsNativeResync);
        Assert.AreNotEqual(workspace.Document.ContextId, loaded.Document.ContextId);
        var restored = loaded.Document.Find(player.Id)!;
        Assert.AreEqual("Player", restored.Name);
        Assert.AreEqual("kept", restored.GetProperty("custom.authoring-only"));
        Assert.AreEqual(player.PrefabSourceId, restored.PrefabSourceId);
        Assert.AreEqual("root", restored.PrefabLocalId);
        Assert.AreEqual(7L, restored.PrefabSourceRevision);
        Assert.IsTrue(restored.IsPrefabRoot);
        Assert.AreEqual(12d, restored.PrefabOverrides["position.x"]);
        Assert.AreEqual(fixture.Source.Camera, loaded.Camera);
        Assert.AreEqual(3.5f, loaded.FlySpeed);
    }

    [TestMethod]
    public async Task Failed_native_save_keeps_pending_managed_sidecar_and_dirty_state()
    {
        using var fixture = new Fixture();
        fixture.Source.SaveSucceeds = false;
        fixture.Workspace.Document.MarkChanged();

        var result = await fixture.Workspace.SaveSceneAsync();

        Assert.IsFalse(result.Success);
        Assert.IsTrue(result.ManagedCommitted);
        Assert.IsFalse(result.NativeCommitted);
        Assert.IsTrue(fixture.Workspace.HasUnsavedScene);
        var pending = fixture.Store.Load();
        Assert.IsNotNull(pending);
        Assert.IsTrue(pending.NativeSyncPending);
        Assert.IsTrue(pending.NeedsNativeResync);
    }

    [TestMethod]
    public async Task Native_save_without_advancing_the_revision_keeps_managed_state_pending()
    {
        using var fixture = new Fixture();
        fixture.Source.AdvanceNativeRevision = false;
        fixture.Workspace.Document.MarkChanged();

        var result = await fixture.Workspace.SaveSceneAsync();

        Assert.IsFalse(result.Success, "a save that did not publish content must fail");
        Assert.IsTrue(result.ManagedCommitted);
        Assert.IsTrue(result.NativeCommitted);
        Assert.IsTrue(fixture.Workspace.HasUnsavedScene);
        var pending = fixture.Store.Load();
        Assert.IsNotNull(pending);
        Assert.IsTrue(pending.NativeSyncPending);
        Assert.IsTrue(pending.NeedsNativeResync);
    }

    [TestMethod]
    public async Task Runtime_active_rejects_save_and_lifecycle_bypasses()
    {
        using var fixture = new Fixture();
        Assert.IsTrue(fixture.Source.Play());

        var result = await fixture.Workspace.SaveSceneAsync();
        Assert.IsFalse(result.Success);
        Assert.AreEqual(0, fixture.Source.SaveCalls);
        Assert.IsFalse(fixture.Workspace.OpenScene(new UiId("scene.arena")).Success);
        Assert.IsFalse(fixture.Workspace.CloseProject().Success);
        Assert.ThrowsException<InvalidOperationException>(() =>
            fixture.Workspace.ViewportFrameSource = new SaveFake(fixture.Root));

        Assert.IsTrue(fixture.Source.StopTransport());
        Assert.IsTrue(fixture.Workspace.OpenScene(new UiId("scene.arena")).Success);
    }

    [TestMethod]
    public void Native_current_advance_is_not_silently_overwritten_by_older_sidecar()
    {
        using var fixture = new Fixture();
        WriteNativeRevision(fixture.Root, 1);
        var native = fixture.Store.ReadNativeRevision()!;
        fixture.Store.FinalizeAsync(fixture.Workspace.Document,
            fixture.Workspace.Document.Revision, null, null, native).GetAwaiter().GetResult();
        WriteNativeRevision(fixture.Root, 2);

        Assert.ThrowsException<InvalidDataException>(() => fixture.Store.Load());
    }

    [TestMethod]
    public async Task Document_change_during_native_save_keeps_managed_state_pending()
    {
        using var fixture = new Fixture();
        fixture.Workspace.Document.MarkChanged();
        fixture.Source.OnSave = () => fixture.Workspace.Document.MarkChanged();

        var result = await fixture.Workspace.SaveSceneAsync();

        Assert.IsFalse(result.Success);
        Assert.IsTrue(result.ManagedCommitted);
        Assert.IsTrue(result.NativeCommitted);
        Assert.IsTrue(fixture.Workspace.HasUnsavedScene);
        var pending = fixture.Store.Load();
        Assert.IsNotNull(pending);
        Assert.IsTrue(pending.NativeSyncPending);
        Assert.AreEqual(fixture.Workspace.Document.Revision, pending.DocumentRevision);
    }

    [TestMethod]
    public void Native_v2_prefab_instance_metadata_roundtrips_through_managed_format()
    {
        var root = Path.Combine(Path.GetTempPath(), "nova-native-prefab-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path.Combine(root, "assets", "gp01"));
        var scene = Path.Combine(root, "assets", "gp01", "Main.scene");
        var manifest = Path.Combine(root, "assets", "gp01", "manifest.json");
        const string prefabGuid = "d2000000000000000000000000000001";
        File.WriteAllText(manifest, "{\"version\":1,\"assets\":[]}");
        File.WriteAllText(scene,
            "{\"format\":\"engine.scene\",\"version\":2,\"entities\":[" +
            "{\"id\":11,\"name\":\"Hero\",\"position\":[1,2,3],\"components\":[]," +
            "\"prefabInstance\":{\"guid\":\"" + prefabGuid + "\",\"sourceRevision\":4," +
            "\"sourceDigest\":\"0123456789abcdef\",\"sourcePath\":\"prefabs/hero.prefab\"," +
            "\"localToScene\":{\"1\":11,\"2\":12},\"syncState\":\"overrides\"," +
            "\"overrides\":[" +
            "{\"localId\":1,\"component\":\"Transform\",\"field\":\"position.x\",\"value\":4.5}," +
            "{\"localId\":2,\"component\":\"Collider\",\"field\":\"isSensor\",\"value\":true}]}}," +
            "{\"id\":12,\"name\":\"Child\",\"parent\":11,\"components\":[" +
            "{\"type\":\"Collider\",\"data\":{\"enabled\":true,\"shape\":\"Box\"," +
            "\"radius\":0.5,\"halfX\":0.5,\"halfY\":0.5,\"isSensor\":false," +
            "\"category\":1,\"mask\":65535}}]}]}");
        var expectedPrefabId = Guid.Parse(prefabGuid);

        var document = NativeSceneDocumentLoader.Load(scene, manifest);
        var instanceRoot = document.Find(new UiId("native.000000000000000b"))!;
        var child = document.Find(new UiId("native.000000000000000c"))!;

        Assert.AreEqual(expectedPrefabId, instanceRoot.PrefabSourceId);
        Assert.IsTrue(instanceRoot.IsPrefabRoot);
        Assert.AreEqual("1", instanceRoot.PrefabLocalId);
        Assert.AreEqual(4L, instanceRoot.PrefabSourceRevision);
        Assert.AreEqual("0123456789abcdef", instanceRoot.PrefabSourceDigest);
        Assert.AreEqual("prefabs/hero.prefab", instanceRoot.PrefabSourcePath);
        Assert.IsFalse(instanceRoot.PrefabLegacySourceIdentity);
        Assert.AreEqual("overrides", instanceRoot.PrefabNativeSyncState);
        Assert.AreEqual(4.5d, instanceRoot.PrefabOverrides["property:position.x"]);

        Assert.IsFalse(child.IsPrefabRoot);
        Assert.AreEqual("2", child.PrefabLocalId);
        Assert.AreEqual(expectedPrefabId, child.PrefabSourceId);
        Assert.IsTrue(child.PrefabOverrides["property:collider.isSensor"] is true);
        Assert.IsFalse((bool)child.GetProperty("collider.isSensor")!);

        // The managed authoring format must not lose the native envelope.
        var managed = EditorSceneSerializer.Deserialize(EditorSceneSerializer.Serialize(document));
        var restoredRoot = managed.Find(instanceRoot.Id)!;
        var restoredChild = managed.Find(child.Id)!;
        Assert.AreEqual("0123456789abcdef", restoredRoot.PrefabSourceDigest);
        Assert.AreEqual("prefabs/hero.prefab", restoredRoot.PrefabSourcePath);
        Assert.AreEqual("overrides", restoredRoot.PrefabNativeSyncState);
        var envelope = restoredRoot.NativePrefab;
        Assert.IsNotNull(envelope);
        Assert.AreEqual(2, envelope!.Overrides.Count);
        Assert.AreEqual((ulong)12, envelope.LocalToScene[(ulong)2]);
        Assert.AreEqual(4.5d, restoredRoot.PrefabOverrides["property:position.x"]);
        Assert.IsTrue(restoredChild.PrefabOverrides["property:collider.isSensor"] is true);

        // ... and the native projection must rebuild the same prefab envelope.
        var json = SceneProjectionSerializer.SerializeFull(
            managed, new SceneProjectionIdentity(), managed.Revision, 1);
        using var parsed = JsonDocument.Parse(json);
        var projected = parsed.RootElement.GetProperty("entities")
            .EnumerateArray()
            .Single(item => item.GetProperty("id").GetUInt64() == 11);
        var metadata = projected.GetProperty("prefabInstance");
        Assert.AreEqual(prefabGuid, metadata.GetProperty("guid").GetString());
        Assert.AreEqual(4L, metadata.GetProperty("sourceRevision").GetInt64());
        Assert.AreEqual("0123456789abcdef",
            metadata.GetProperty("sourceDigest").GetString());
        Assert.AreEqual("prefabs/hero.prefab",
            metadata.GetProperty("sourcePath").GetString());
        Assert.AreEqual("overrides", metadata.GetProperty("syncState").GetString());
        Assert.AreEqual(11UL,
            metadata.GetProperty("localToScene").GetProperty("1").GetUInt64());
        Assert.AreEqual(12UL,
            metadata.GetProperty("localToScene").GetProperty("2").GetUInt64());
        var overrides = metadata.GetProperty("overrides");
        Assert.AreEqual(2, overrides.GetArrayLength());
        Assert.AreEqual(4.5d, overrides.EnumerateArray()
            .Single(item => item.GetProperty("component").GetString() == "Transform")
            .GetProperty("value").GetDouble());
        Assert.IsTrue(overrides.EnumerateArray()
            .Single(item => item.GetProperty("component").GetString() == "Collider")
            .GetProperty("value").GetBoolean());
        Assert.IsFalse(parsed.RootElement.GetProperty("entities")
            .EnumerateArray()
            .Single(item => item.GetProperty("id").GetUInt64() == 12)
            .TryGetProperty("prefabInstance", out _));
    }

    [TestMethod]
    public void Collider_enabled_override_roundtrips_through_import_and_projection()
    {
        var root = Path.Combine(Path.GetTempPath(), "nova-collider-enabled-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path.Combine(root, "assets", "gp01"));
        var scene = Path.Combine(root, "assets", "gp01", "Main.scene");
        var manifest = Path.Combine(root, "assets", "gp01", "manifest.json");
        const string prefabGuid = "d2000000000000000000000000000002";
        File.WriteAllText(manifest, "{\"version\":1,\"assets\":[]}");
        File.WriteAllText(scene,
            "{\"format\":\"engine.scene\",\"version\":2,\"entities\":[" +
            "{\"id\":11,\"name\":\"Hero\",\"position\":[0,0,0],\"components\":[" +
            "{\"type\":\"Collider\",\"data\":{\"enabled\":true,\"shape\":\"Box\"," +
            "\"radius\":0.5,\"halfX\":0.5,\"halfY\":0.5,\"isSensor\":false," +
            "\"category\":1,\"mask\":65535}}]," +
            "\"prefabInstance\":{\"guid\":\"" + prefabGuid + "\",\"sourceRevision\":1," +
            "\"sourceDigest\":\"0123456789abcdef\",\"sourcePath\":\"prefabs/hero.prefab\"," +
            "\"localToScene\":{\"1\":11},\"syncState\":\"overrides\"," +
            "\"overrides\":[{\"localId\":1,\"component\":\"Collider\"," +
            "\"field\":\"enabled\",\"value\":false}]}}]}");

        var document = NativeSceneDocumentLoader.Load(scene, manifest);
        var hero = document.Find(new UiId("native.000000000000000b"))!;

        // The source value stays the base value; the override is tracked separately.
        Assert.AreEqual(true, hero.GetProperty("collider.enabled"));
        Assert.AreEqual(false, hero.PrefabOverrides["property:collider.enabled"]);

        var managed = EditorSceneSerializer.Deserialize(
            EditorSceneSerializer.Serialize(document));
        Assert.AreEqual(false,
            managed.Find(hero.Id)!.PrefabOverrides["property:collider.enabled"]);

        var json = SceneProjectionSerializer.SerializeFull(
            managed, new SceneProjectionIdentity(), managed.Revision, 1);
        using var parsed = JsonDocument.Parse(json);
        var metadata = parsed.RootElement.GetProperty("entities")
            .EnumerateArray()
            .Single(item => item.GetProperty("id").GetUInt64() == 11)
            .GetProperty("prefabInstance");
        var record = metadata.GetProperty("overrides").EnumerateArray().Single();
        Assert.AreEqual("Collider", record.GetProperty("component").GetString());
        Assert.AreEqual("enabled", record.GetProperty("field").GetString());
        Assert.IsFalse(record.GetProperty("value").GetBoolean());
    }

    [TestMethod]
    public void Managed_override_keys_map_only_to_native_allowlisted_fields()
    {
        Assert.IsTrue(PrefabOverrideMapping.TryMapManagedOverride(
            "property:position.x", 3d, out var transform, out var value));
        Assert.AreEqual("Transform", transform.Component);
        Assert.AreEqual("position.x", transform.Field);
        Assert.AreEqual(3d, value);

        // PBR factor rows are native Mesh allowlist fields, so they round-trip.
        Assert.IsTrue(PrefabOverrideMapping.TryMapManagedOverride(
            "property:mesh.roughness", 0.25d, out var roughness, out var roughnessValue));
        Assert.AreEqual("Mesh", roughness.Component);
        Assert.AreEqual("roughness", roughness.Field);
        Assert.AreEqual(0.25d, roughnessValue);
        Assert.IsTrue(PrefabOverrideMapping.TryMapNativeField(
            "Mesh", "metallic", out var metallicKey, out _));
        Assert.AreEqual("mesh.metallic", metallicKey);

        Assert.IsTrue(PrefabOverrideMapping.TryMapManagedOverride(
            "property:camera.fov", 55d, out var cameraFov, out var cameraFovValue));
        Assert.AreEqual("Camera", cameraFov.Component);
        Assert.AreEqual("fov", cameraFov.Field);
        Assert.AreEqual(55d, cameraFovValue);

        // Collider.enabled is a real schema row and a native allowlist field.
        Assert.IsTrue(PrefabOverrideMapping.TryMapManagedOverride(
            "property:collider.enabled", false,
            out var colliderEnabled, out var colliderEnabledValue));
        Assert.AreEqual("Collider", colliderEnabled.Component);
        Assert.AreEqual("enabled", colliderEnabled.Field);
        Assert.AreEqual(false, colliderEnabledValue);
        Assert.IsTrue(PrefabOverrideMapping.TryMapNativeField(
            "Collider", "enabled", out var nativeColliderEnabled,
            out var nativeColliderEnabledKind));
        Assert.AreEqual("collider.enabled", nativeColliderEnabled);
        Assert.AreEqual(PrefabOverrideMapping.ValueKind.Bool,
            nativeColliderEnabledKind);

        // Component add/remove overrides have no native record equivalent.
        Assert.IsFalse(PrefabOverrideMapping.TryMapManagedOverride(
            "component:Mesh", true, out _, out _));

        // Managed rows without a native allowlist entry must not be invented.
        Assert.IsFalse(PrefabOverrideMapping.TryMapManagedOverride(
            "property:sprite.visible", true, out _, out _));
        Assert.IsFalse(PrefabOverrideMapping.TryMapManagedOverride(
            "property:rigidbody.mass", 2d, out _, out _));

        // GUID-valued native fields need the asset registry to become managed
        // paths, so both mesh identity and the per-entity material override
        // stay verbatim in the envelope instead of being guessed.
        Assert.IsFalse(PrefabOverrideMapping.TryMapNativeField(
            "Mesh", "meshGuid", out _, out _));
        Assert.IsFalse(PrefabOverrideMapping.TryMapNativeField(
            "Mesh", "materialGuid", out _, out _));

        // Rotation.w has no managed inspector row.
        Assert.IsFalse(PrefabOverrideMapping.TryMapNativeField(
            "Transform", "rotation.w", out _, out _));

        // Non-finite / out-of-range values must be rejected, not clamped.
        Assert.IsFalse(PrefabOverrideMapping.TryMapManagedOverride(
            "property:collider.category", 70000d, out _, out _));
        Assert.IsFalse(PrefabOverrideMapping.TryMapManagedOverride(
            "property:collider.radius", double.NaN, out _, out _));
    }

    [TestMethod]
    public void Native_allowlisted_component_fields_all_have_managed_rows()
    {
        // Mirrors Engine::Content::AllowedFields for the component types that
        // carry authoring rows. GUID-valued fields (Mesh.meshGuid,
        // Mesh.materialGuid) need the asset registry and stay excluded;
        // Mesh.visible is not native-allowlisted.
        var fields = new (string Component, string Field)[]
        {
            ("Mesh", "roughness"),
            ("Mesh", "metallic"),
            ("Camera", "enabled"),
            ("Camera", "zoom"),
            ("Camera", "viewport"),
            ("Camera", "bounds"),
            ("Camera", "fov"),
            ("Camera", "near"),
            ("Camera", "far"),
            ("Collider", "enabled"),
            ("Collider", "shape"),
            ("Collider", "radius"),
            ("Collider", "halfX"),
            ("Collider", "halfY"),
            ("Collider", "isSensor"),
            ("Collider", "category"),
            ("Collider", "mask"),
            ("RigidBody", "motionType"),
            ("RigidBody", "linearDamping"),
            ("RigidBody", "angularDamping"),
        };

        foreach (var (component, field) in fields)
        {
            Assert.IsTrue(PrefabOverrideMapping.TryMapNativeField(
                component, field, out var sceneKey, out var kind), $"{component}.{field}");
            Assert.AreEqual(component.ToLowerInvariant() + "." + field, sceneKey);
            Assert.IsTrue(SceneNodeSchema.DefinitionsFor(component)
                .Any(property => property.Key == sceneKey), sceneKey);

            object value = kind switch
            {
                PrefabOverrideMapping.ValueKind.Bool => true,
                PrefabOverrideMapping.ValueKind.Integer => 1,
                PrefabOverrideMapping.ValueKind.String => "probe",
                _ => 1d,
            };
            Assert.IsTrue(PrefabOverrideMapping.TryMapManagedOverride(
                "property:" + sceneKey, value, out var mapped, out _), sceneKey);
            Assert.AreEqual(component, mapped.Component);
            Assert.AreEqual(field, mapped.Field);
        }
    }

    [TestMethod]
    public void Native_v2_import_preserves_full_euler_and_scale()
    {
        var root = Path.Combine(Path.GetTempPath(), "nova-native-import-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path.Combine(root, "assets", "gp01"));
        var scene = Path.Combine(root, "assets", "gp01", "Main.scene");
        var manifest = Path.Combine(root, "assets", "gp01", "manifest.json");
        File.WriteAllText(manifest, "{\"version\":1,\"assets\":[]}");
        File.WriteAllText(scene,
            "{\"format\":\"engine.scene\",\"version\":2,\"entities\":[{" +
            "\"id\":77,\"name\":\"Rotated\",\"position\":[1,2,3]," +
            "\"rotation\":[0,0.70710678,0,0.70710678]," +
            "\"scale\":[2,3,4],\"components\":[]}]}");

        var document = NativeSceneDocumentLoader.Load(scene, manifest);
        var node = document.Find(new UiId("native.000000000000004d"))!;
        Assert.AreEqual(1d, node.GetProperty("position.x"));
        Assert.AreEqual(2d, node.GetProperty("position.y"));
        Assert.AreEqual(3d, node.GetProperty("position.z"));
        Assert.AreEqual(90d, (double)node.GetProperty("rotation.y")!, 1e-4);
        Assert.AreEqual(2d, node.GetProperty("scale.x"));
        Assert.AreEqual(3d, node.GetProperty("scale.y"));
        Assert.AreEqual(4d, node.GetProperty("scale.z"));
        Assert.IsTrue(node.HasComponent(SceneComponentTypes.Transform));
    }

    [TestMethod]
    public void Managed_abi_mirror_pins_v127_layouts()
    {
        Assert.AreEqual((1 << 16) | 54, EditorBridgeApi.ExpectedAbiVersion);
        Assert.AreEqual(113, EditorBridgeApi.OpCount);
        Assert.AreEqual(83, EditorBridgeApi.OpApplySceneProjection);
        Assert.AreEqual(84, EditorBridgeApi.OpGetRenderFrameMetadata);
        Assert.AreEqual(85, EditorBridgeApi.OpGetSceneProjectionState);
        Assert.AreEqual(86, EditorBridgeApi.OpSetGameView);
        Assert.AreEqual(87, EditorBridgeApi.OpGetGameViewFrame);
        Assert.AreEqual(64, Marshal.SizeOf<EditorBridgeApi.RenderFrameMetadataV1>());
        Assert.AreEqual(40, Marshal.SizeOf<EditorBridgeApi.SceneProjectionStateV1>());
        Assert.AreEqual(8, Marshal.OffsetOf<EditorBridgeApi.RenderFrameMetadataV1>(
            nameof(EditorBridgeApi.RenderFrameMetadataV1.FrameId)).ToInt32());
        Assert.AreEqual(52, Marshal.OffsetOf<EditorBridgeApi.RenderFrameMetadataV1>(
            nameof(EditorBridgeApi.RenderFrameMetadataV1.DrawCalls)).ToInt32());
        Assert.AreEqual(8, Marshal.OffsetOf<EditorBridgeApi.SceneProjectionStateV1>(
            nameof(EditorBridgeApi.SceneProjectionStateV1.AppliedRevision)).ToInt32());
        Assert.AreEqual(32, Marshal.OffsetOf<EditorBridgeApi.SceneProjectionStateV1>(
            nameof(EditorBridgeApi.SceneProjectionStateV1.EntityCount)).ToInt32());
    }

    private sealed class Fixture : IDisposable
    {
        public Fixture()
        {
            Root = Path.Combine(Path.GetTempPath(), "nova-scene-save-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(Root);
            Store = new ManagedSceneStore(Root, "assets/gp01/Main.scene");
            Workspace = EditorWorkspace.CreateSample(Path.Combine(Root, "layout.json"));
            Workspace.AttachSceneStore(Store);
            Workspace.RestoreSceneState(null);
            Source = new SaveFake(Root);
            Workspace.ViewportFrameSource = Source;
        }

        public string Root { get; }
        public ManagedSceneStore Store { get; }
        public EditorWorkspace Workspace { get; }
        public SaveFake Source { get; }

        public void Dispose() => Workspace.ViewportFrameSource = null;
    }

    private sealed class SaveFake(string root) : IViewportFrameSource
    {
        private SceneProjectionState _state;
        private long _pendingRevision;
        private ulong _pendingGeneration;
        private uint _pendingEntityCount;
        private bool _pending;
        private int _revision;

        public bool IsAvailable => true;
        public ISceneViewportCapabilities Capabilities => SceneViewportCapabilities.EngineHost;
        public string BackendName => "fake-save";
        public ulong LastFrameId => 0;
        public double LastFrameSeconds => 1d / 60d;
        public TransportState TransportState { get; private set; } = TransportState.Stopped;
        public string? TransportError => null;
        public bool SaveSucceeds { get; set; } = true;

        /// <summary>
        /// Real SaveProject always publishes a fresh content revision. This knob
        /// models a backend that reports success without advancing `current`,
        /// which must still leave the managed sidecar pending.
        /// </summary>
        public bool AdvanceNativeRevision { get; set; } = true;
        public int SaveCalls { get; private set; }
        public long SavedRevision { get; private set; }
        public bool SaveWasSynchronized { get; private set; }
        public Action? OnSave { get; set; }
        public ViewportCameraSnapshot Camera { get; set; }
        public float FlySpeed { get; set; } = 5f;

        public bool ApplySceneProjection(string projectionJson)
        {
            using var json = JsonDocument.Parse(projectionJson);
            var projection = json.RootElement;
            _pendingRevision = projection.GetProperty("targetRevision").GetInt64();
            _pendingGeneration = projection.GetProperty("projectionGeneration").GetUInt64();
            if (projection.GetProperty("mode").GetString() == "full")
            {
                _pendingEntityCount = (uint)projection.GetProperty("entities").GetArrayLength();
            }
            else
            {
                foreach (var deleted in projection.GetProperty("deletedIds").EnumerateArray())
                    _pendingEntityCount = Math.Max(0, _pendingEntityCount - 1);
                _pendingEntityCount += (uint)projection.GetProperty("upserts").GetArrayLength();
            }
            _pending = true;
            return true;
        }

        public bool TryGetSceneProjectionState(out SceneProjectionState state)
        {
            state = _pending ? default : _state;
            return !_pending;
        }

        public bool TryPump(double deltaSeconds)
        {
            if (!_pending) return true;
            _pending = false;
            _state = new SceneProjectionState(
                _pendingRevision, _pendingGeneration, 1, _pendingEntityCount);
            return true;
        }

        public bool TrySaveProject(out string? error)
        {
            SaveCalls++;
            SavedRevision = _state.AppliedRevision;
            SaveWasSynchronized = !_pending && _state.AppliedRevision == _pendingRevision;
            if (!SaveSucceeds)
            {
                error = "injected native save failure";
                return false;
            }
            if (AdvanceNativeRevision)
                WriteNativeRevision(root, ++_revision);
            OnSave?.Invoke();
            error = null;
            return true;
        }

        public bool TryGetCameraSnapshot(out ViewportCameraSnapshot camera)
        {
            camera = Camera;
            return true;
        }

        public bool TrySetCameraSnapshot(ViewportCameraSnapshot camera)
        {
            Camera = camera;
            return true;
        }

        public bool TryGetFlySpeed(out float unitsPerSecond)
        {
            unitsPerSecond = FlySpeed;
            return true;
        }

        public bool SetFlySpeed(float unitsPerSecond)
        {
            FlySpeed = unitsPerSecond;
            return true;
        }

        public bool Play() { TransportState = TransportState.Playing; return true; }
        public bool Pause() => TransportState != TransportState.Playing;
        public bool Resume() { TransportState = TransportState.Playing; return true; }
        public bool Step(float deltaSeconds) => TransportState == TransportState.Paused;
        public bool StopTransport() { TransportState = TransportState.Stopped; return true; }
        public bool TryFetchFrame(out ViewportFrame? frame) { frame = null; return false; }
        public bool TryResize(int width, int height) => true;
        public bool SetGrid(bool visible, float cellSize, float opacity) => true;
        public bool SetOverlays(int mask) => true;
        public bool TryGetCamera(out ViewportCameraState camera) { camera = default; return false; }
        public bool TrySetCamera(ViewportCameraState camera) => true;
        public void CameraPointerDelta(float dx, float dy) { }
        public void CameraWheel(float delta) { }
        public void CameraHover(float x, float y, bool inside) { }
        public void CameraKey(char key, bool down) { }
        public void CameraArrow(int direction, bool down) { }
        public void ReleaseCameraInput() { }
        public void Dispose() { }
    }

    private static void WriteNativeRevision(string root, long revision)
    {
        var manifest = Encoding.UTF8.GetBytes("{\"version\":1,\"assets\":[]}");
        var scene = Encoding.UTF8.GetBytes("{\"format\":\"engine.scene\",\"version\":2,\"entities\":[]}");
        var directory = Path.Combine(root, ".engine-content", "revisions", revision.ToString());
        Directory.CreateDirectory(directory);
        File.WriteAllBytes(Path.Combine(directory, "manifest.json"), manifest);
        File.WriteAllBytes(Path.Combine(directory, "scene.scene"), scene);
        var current = JsonSerializer.Serialize(new
        {
            format = 1,
            revision,
            manifest = $"revisions/{revision}/manifest.json",
            scene = $"revisions/{revision}/scene.scene",
            manifestHash = Hash(manifest),
            sceneHash = Hash(scene),
        });
        File.WriteAllText(Path.Combine(root, ".engine-content", "current"), current);
    }

    private static string Hash(byte[] bytes)
    {
        ulong hash = 1469598103934665603ul;
        foreach (var value in bytes)
        {
            hash ^= value;
            hash *= 1099511628211ul;
        }
        return hash.ToString("x16", CultureInfo.InvariantCulture);
    }
}
