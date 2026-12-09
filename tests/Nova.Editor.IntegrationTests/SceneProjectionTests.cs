using System.Text.Json;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Selection;
using Nova.Editor.Services.Viewport;
using Nova.UI;
using Nova.UI.Core.Viewport;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class SceneProjectionTests
{
    [TestMethod]
    public void Identity_is_stable_and_native_ids_pass_through()
    {
        var id = new UiId("entity.player");
        var first = SceneProjectionIdentity.FromUiId(id);
        var second = SceneProjectionIdentity.FromUiId(id);

        Assert.AreEqual(first, second);
        Assert.AreNotEqual(0ul, first);
        Assert.AreEqual(0x0011223344556677ul,
            SceneProjectionIdentity.FromUiId(new UiId("native.0011223344556677")));
    }

    [TestMethod]
    public void Full_and_patch_serialization_use_stable_ids_and_real_deltas()
    {
        var document = SampleSceneFactory.Create();
        var identity = new SceneProjectionIdentity();
        var full = SceneProjectionSerializer.SerializeFull(document, identity, 7, 3);
        using var fullJson = JsonDocument.Parse(full);
        Assert.AreEqual("full", fullJson.RootElement.GetProperty("mode").GetString());
        Assert.AreEqual(7, fullJson.RootElement.GetProperty("targetRevision").GetInt64());
        Assert.AreEqual(5, fullJson.RootElement.GetProperty("entities").GetArrayLength());

        var player = document.Find(new UiId("entity.player"))!;
        var nativePlayer = identity.ToNative[player.Id];
        var nativeEnemy = identity.ToNative[new UiId("entity.enemy")];
        var previous = SceneProjectionSerializer.BuildEntityMap(document, identity);
        player.SetProperty("position.x", 42d);
        player.SetProperty("rotation.y", 90d);
        player.SetProperty("scale.z", 3d);
        document.MarkChanged();
        document.RemoveNode(document.Find(new UiId("entity.enemy"))!);
        document.MarkChanged();

        var patch = SceneProjectionSerializer.SerializePatch(
            document, identity, previous, 7, 9, 3);
        using var patchJson = JsonDocument.Parse(patch);
        var root = patchJson.RootElement;
        Assert.AreEqual("patch", root.GetProperty("mode").GetString());
        Assert.AreEqual(7, root.GetProperty("baseRevision").GetInt64());
        Assert.AreEqual(9, root.GetProperty("targetRevision").GetInt64());
        Assert.AreEqual(1, root.GetProperty("upserts").GetArrayLength());
        Assert.AreEqual(nativePlayer,
            root.GetProperty("upserts")[0].GetProperty("id").GetUInt64());
        Assert.AreEqual(42d,
            root.GetProperty("upserts")[0].GetProperty("position")[0].GetDouble());
        Assert.AreEqual(3d,
            root.GetProperty("upserts")[0].GetProperty("scale")[2].GetDouble());
        var rotation = root.GetProperty("upserts")[0].GetProperty("rotation");
        Assert.AreEqual(Math.Sqrt(0.5), rotation[1].GetDouble(), 1e-6);
        Assert.AreEqual(Math.Sqrt(0.5), rotation[3].GetDouble(), 1e-6);
        Assert.AreEqual(1, root.GetProperty("deletedIds").GetArrayLength());
        Assert.AreEqual(nativeEnemy,
            root.GetProperty("deletedIds")[0].GetUInt64());
    }

    [TestMethod]
    public void Projection_normalizes_browser_paths_to_project_asset_paths()
    {
        var document = SampleSceneFactory.Create();
        var player = document.Find(new UiId("entity.player"))!;
        player.SetProperty("sprite.asset", "gp01/tex/player.png");
        var json = SceneProjectionSerializer.SerializeFull(
            document, new SceneProjectionIdentity(), document.Revision, 1);
        using var parsed = JsonDocument.Parse(json);
        var entity = parsed.RootElement.GetProperty("entities")
            .EnumerateArray()
            .Single(item => item.GetProperty("name").GetString() == "Player");
        Assert.AreEqual("assets/gp01/tex/player.png",
            entity.GetProperty("spritePath").GetString());
    }

    [TestMethod]
    public void Projection_carries_mesh_material_and_physics_component_state()
    {
        var document = SampleSceneFactory.Create();
        var player = document.Find(new UiId("entity.player"))!;

        player.AttachComponent(SceneComponentTypes.Mesh);
        SceneNodeSchema.ApplyDefaults(player, SceneComponentTypes.Mesh);
        player.SetProperty("mesh.asset", "meshes/box.obj");
        player.SetProperty("mesh.visible", false);
        player.SetProperty("mesh.roughness", 0.25d);
        player.SetProperty("mesh.metallic", 0.75d);
        player.SetProperty("mesh.material", "materials/skin.mat");

        player.AttachComponent(SceneComponentTypes.Collider);
        SceneNodeSchema.ApplyDefaults(player, SceneComponentTypes.Collider);
        player.SetProperty("collider.shape", "Circle");
        player.SetProperty("collider.radius", 1.5d);
        player.SetProperty("collider.isSensor", true);

        player.AttachComponent(SceneComponentTypes.RigidBody);
        SceneNodeSchema.ApplyDefaults(player, SceneComponentTypes.RigidBody);
        player.SetProperty("rigidbody.motionType", "Kinematic");
        player.SetProperty("rigidbody.linearDamping", 2d);

        var json = SceneProjectionSerializer.SerializeFull(
            document, new SceneProjectionIdentity(), document.Revision, 1);
        using var parsed = JsonDocument.Parse(json);
        var entity = parsed.RootElement.GetProperty("entities")
            .EnumerateArray()
            .Single(item => item.GetProperty("name").GetString() == "Player");
        var components = entity.GetProperty("components").EnumerateArray().ToArray();

        var mesh = components.Single(component =>
            component.GetProperty("type").GetString() == SceneComponentTypes.Mesh);
        var meshData = mesh.GetProperty("data");
        Assert.AreEqual("assets/meshes/box.obj",
            meshData.GetProperty("meshPath").GetString());
        Assert.IsFalse(meshData.GetProperty("visible").GetBoolean());
        Assert.AreEqual(0.25d, meshData.GetProperty("roughness").GetDouble());
        Assert.AreEqual(0.75d, meshData.GetProperty("metallic").GetDouble());
        Assert.AreEqual("assets/materials/skin.mat",
            meshData.GetProperty("materialPath").GetString());

        var collider = components.Single(component =>
            component.GetProperty("type").GetString() == SceneComponentTypes.Collider);
        var colliderData = collider.GetProperty("data");
        Assert.AreEqual("Circle", colliderData.GetProperty("shape").GetString());
        Assert.AreEqual(1.5d, colliderData.GetProperty("radius").GetDouble());
        Assert.IsTrue(colliderData.GetProperty("isSensor").GetBoolean());

        var body = components.Single(component =>
            component.GetProperty("type").GetString() == SceneComponentTypes.RigidBody);
        var bodyData = body.GetProperty("data");
        Assert.AreEqual("Kinematic", bodyData.GetProperty("motionType").GetString());
        Assert.AreEqual(2d, bodyData.GetProperty("linearDamping").GetDouble());
        Assert.AreEqual(0.05d, bodyData.GetProperty("angularDamping").GetDouble());
    }

    [TestMethod]
    public void Local_view_hides_non_isolated_renderers_without_deactivating_nodes()
    {
        var document = SampleSceneFactory.Create();
        var identity = new SceneProjectionIdentity();
        var player = document.Find(new UiId("entity.player"))!;
        var json = SceneProjectionSerializer.SerializeFull(
            document, identity, document.Revision, 1,
            new HashSet<UiId> { player.Id });
        using var parsed = JsonDocument.Parse(json);
        var entities = parsed.RootElement.GetProperty("entities")
            .EnumerateArray()
            .ToArray();
        var playerEntity = entities.Single(entity =>
            entity.GetProperty("name").GetString() == "Player");
        var arenaEntity = entities.Single(entity =>
            entity.GetProperty("name").GetString() == "Arena");

        Assert.IsTrue(playerEntity.GetProperty("spriteVisible").GetBoolean());
        Assert.IsFalse(arenaEntity.GetProperty("spriteVisible").GetBoolean());
        Assert.IsTrue(arenaEntity.GetProperty("activeSelf").GetBoolean(),
            "isolation must hide renderers, not deactivate the hierarchy");
    }

    [TestMethod]
    public void Bridge_acknowledges_full_then_coalesces_patches_and_maps_selection()
    {
        var document = SampleSceneFactory.Create();
        var source = new FakeProjectionSource();
        using var bridge = new SceneProjectionBridge(
            document, source, new SelectionService(), new EditorLogService());

        Assert.AreEqual(1, source.ApplyCalls);
        Assert.AreEqual("full", source.LastMode);
        Assert.IsFalse(bridge.IsSynchronized);
        source.Pump();
        bridge.Poll();
        Assert.IsTrue(bridge.IsSynchronized);
        Assert.AreEqual(document.Revision, bridge.LastAppliedRevision);

        var selection = new SelectionService();
        // Replace the bridge's selection dependency with a dedicated one for a
        // deterministic mapping assertion.
        bridge.Dispose();
        using var mapped = new SceneProjectionBridge(
            document, source, selection, new EditorLogService());
        source.Pump();
        mapped.Poll();
        selection.Select(new UiId("entity.player"));
        Assert.AreEqual(SceneProjectionIdentity.FromUiId(new UiId("entity.player")),
            source.Selection.Single());

        selection.SetSelection(
            [new UiId("entity.player"), new UiId("entity.enemy")],
            new UiId("entity.player"));
        CollectionAssert.AreEquivalent(
            new[]
            {
                SceneProjectionIdentity.FromUiId(new UiId("entity.player")),
                SceneProjectionIdentity.FromUiId(new UiId("entity.enemy")),
            },
            source.Selection.ToArray());

        var player = document.Find(new UiId("entity.player"))!;
        player.SetProperty("position.x", 8d);
        document.MarkChanged();
        player.SetProperty("position.x", 9d);
        document.MarkChanged();

        Assert.AreEqual("patch", source.LastMode);
        Assert.AreEqual(document.Revision - 1, source.PendingRevision);
        source.Pump();
        mapped.Poll();
        Assert.AreEqual(document.Revision - 1, mapped.LastAppliedRevision);
        source.Pump();
        mapped.Poll();
        Assert.IsTrue(mapped.IsSynchronized);
        Assert.AreEqual(document.Revision, mapped.LastAppliedRevision);
    }

    [TestMethod]
    public void Local_view_isolation_forces_a_full_snapshot_and_restores()
    {
        var document = SampleSceneFactory.Create();
        var source = new FakeProjectionSource();
        using var bridge = new SceneProjectionBridge(
            document, source, new SelectionService(), new EditorLogService());
        source.Pump();
        bridge.Poll();

        var player = document.Find(new UiId("entity.player"))!;
        bridge.SetIsolation(new HashSet<UiId> { player.Id });
        Assert.AreEqual("full", source.LastMode);
        Assert.IsTrue(bridge.IsIsolating);
        Assert.IsFalse(document.Find(new UiId("entity.player"))!.HasProperty("local.hidden"),
            "isolation must not write a document property");

        using (var json = JsonDocument.Parse(source.LastJson))
        {
            var entities = json.RootElement.GetProperty("entities")
                .EnumerateArray()
                .ToArray();
            var arena = entities.Single(entity =>
                entity.GetProperty("name").GetString() == "Arena");
            var playerEntity = entities.Single(entity =>
                entity.GetProperty("name").GetString() == "Player");
            Assert.IsFalse(arena.GetProperty("spriteVisible").GetBoolean());
            Assert.IsTrue(playerEntity.GetProperty("spriteVisible").GetBoolean());
        }

        source.Pump();
        bridge.Poll();
        Assert.IsTrue(bridge.IsSynchronized);

        bridge.SetIsolation(null);
        Assert.AreEqual("full", source.LastMode);
        Assert.IsFalse(bridge.IsIsolating);
        using (var json = JsonDocument.Parse(source.LastJson))
        {
            var arena = json.RootElement.GetProperty("entities")
                .EnumerateArray()
                .Single(entity =>
                    entity.GetProperty("name").GetString() == "Arena");
            Assert.IsTrue(arena.GetProperty("spriteVisible").GetBoolean(),
                "exiting Local View must restore the hidden renderers");
        }
    }

    [TestMethod]
    public void Failed_patch_acknowledgment_falls_back_to_full_snapshot()
    {
        var document = SampleSceneFactory.Create();
        var source = new FakeProjectionSource();
        using var bridge = new SceneProjectionBridge(
            document, source, new SelectionService(), new EditorLogService());
        source.Pump();
        bridge.Poll();

        source.FailNextExecution = true;
        document.Find(new UiId("entity.player"))!.SetProperty("position.x", 5d);
        document.MarkChanged();
        source.Pump();
        bridge.Poll();

        Assert.AreEqual("full", source.LastMode);
        Assert.IsFalse(bridge.IsSynchronized);
        source.Pump();
        bridge.Poll();
        Assert.IsTrue(bridge.IsSynchronized);
        Assert.AreEqual(document.Revision, bridge.LastAppliedRevision);
    }

    [TestMethod]
    public void Native_projection_failure_is_reported_through_the_shared_error_channel()
    {
        var document = SampleSceneFactory.Create();
        var source = new FakeProjectionSource();
        string? code = null;
        string? message = null;
        using var bridge = new SceneProjectionBridge(
            document, source, new SelectionService(), new EditorLogService(),
            (reportedCode, reportedMessage) =>
            {
                code = reportedCode;
                message = reportedMessage;
            });
        source.Pump();
        bridge.Poll();

        source.FailNextExecution = true;
        document.Find(new UiId("entity.player"))!.SetProperty("position.x", 5d);
        document.MarkChanged();
        source.Pump();
        bridge.Poll();

        Assert.AreEqual("scene.projection", code);
        StringAssert.Contains(message!, "injected projection failure");
    }

    [TestMethod]
    public void Serializer_rejects_identity_collisions_instead_of_aliasing_entities()
    {
        var root = SceneNodeSchema.CreateNode(new UiId("scene.root"), "Scene", "Scene");
        root.AddChild(new SceneNode(new UiId("native.1234"), "A", "Entity"));
        root.AddChild(new SceneNode(new UiId("native.0000000000001234"), "B", "Entity"));
        var document = new SceneDocument(root);

        Assert.ThrowsException<InvalidOperationException>(() =>
            SceneProjectionSerializer.SerializeFull(document, new SceneProjectionIdentity(), 1, 1));
    }

    private sealed class FakeProjectionSource : IViewportFrameSource
    {
        public bool IsAvailable => true;
        public ISceneViewportCapabilities Capabilities => SceneViewportCapabilities.EngineHost;
        public string BackendName => "fake-projection";
        public ulong LastFrameId => 0;
        public double LastFrameSeconds => 1d / 60d;
        public int ApplyCalls { get; private set; }
        public string LastMode { get; private set; } = "";
        public string LastJson { get; private set; } = "";
        public long PendingRevision { get; private set; }
        public bool FailNextExecution { get; set; }
        public IReadOnlyList<ulong> Selection { get; private set; } = [];
        private SceneProjectionState _state;
        private ulong _pendingGeneration;
        private uint _pendingEntityCount;
        private bool _pending;

        public bool ApplySceneProjection(string projectionJson)
        {
            ApplyCalls++;
            LastJson = projectionJson;
            using var json = JsonDocument.Parse(projectionJson);
            var root = json.RootElement;
            LastMode = root.GetProperty("mode").GetString()!;
            PendingRevision = root.GetProperty("targetRevision").GetInt64();
            _pendingGeneration = root.GetProperty("projectionGeneration").GetUInt64();
            _pendingEntityCount = LastMode == "full"
                ? (uint)root.GetProperty("entities").GetArrayLength()
                : _state.EntityCount;
            _state = _state with { Error = null };
            _pending = true;
            return true;
        }

        public bool TryGetSceneProjectionState(out SceneProjectionState state)
        {
            state = _pending ? default : _state;
            return !_pending;
        }

        public void Pump()
        {
            if (!_pending) return;
            _pending = false;
            if (FailNextExecution)
            {
                FailNextExecution = false;
                _state = _state with { Error = "injected projection failure" };
                return;
            }
            _state = new SceneProjectionState(
                PendingRevision, _pendingGeneration, 1, _pendingEntityCount);
        }

        public bool TryPump(double deltaSeconds) { Pump(); return true; }
        public bool TryFetchFrame(out ViewportFrame? frame) { frame = null; return false; }
        public bool TryResize(int width, int height) => true;
        public bool SetGrid(bool visible, float cellSize, float opacity) => true;
        public bool SetOverlays(int mask) => true;
        public bool TryGetCamera(out ViewportCameraState camera) { camera = default; return false; }
        public bool TrySetCamera(ViewportCameraState camera) => true;
        public void SetSelection(IReadOnlyList<ulong> sceneEntityIds) => Selection = sceneEntityIds;
        public void CameraPointerDelta(float dx, float dy) { }
        public void CameraWheel(float delta) { }
        public void CameraHover(float x, float y, bool inside) { }
        public void CameraKey(char key, bool down) { }
        public void CameraArrow(int direction, bool down) { }
        public void ReleaseCameraInput() { }
        public void Dispose() { }
    }
}
