using System.Text.Json;
using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class LightSynchronizationTests
{
    [TestMethod]
    public void Add_and_edit_light_project_native_values_and_roundtrip_managed_state()
    {
        var workspace = EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-light-sync-{Guid.NewGuid():N}.json"));
        var player = workspace.Document.Find(new UiId("entity.player"))!;

        var added = workspace.TryAddComponent(player.Id, SceneComponentTypes.Light);
        Assert.IsTrue(added.Success, added.Message);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "light.intensity", 3.5d).Success);
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "light.color", "#FF336699").Success);

        var json = SceneProjectionSerializer.SerializeFull(
            workspace.Document, new SceneProjectionIdentity(), workspace.Document.Revision, 1);
        using var parsed = JsonDocument.Parse(json);
        var light = parsed.RootElement.GetProperty("entities").EnumerateArray()
            .Single(entity => entity.GetProperty("name").GetString() == "Player")
            .GetProperty("components").EnumerateArray()
            .Single(component => component.GetProperty("type").GetString() == "Light")
            .GetProperty("data");
        Assert.AreEqual("Directional", light.GetProperty("type").GetString());
        Assert.AreEqual(3.5d, light.GetProperty("intensity").GetDouble());
        Assert.AreEqual(1d, light.GetProperty("color")[0].GetDouble());
        Assert.AreEqual(0.2d, light.GetProperty("color")[1].GetDouble(), 1e-6);
        Assert.AreEqual(0.4d, light.GetProperty("color")[2].GetDouble(), 1e-6);

        var restored = EditorSceneSerializer.Deserialize(EditorSceneSerializer.Serialize(workspace.Document));
        var restoredPlayer = restored.Find(player.Id)!;
        Assert.IsTrue(restoredPlayer.HasComponent(SceneComponentTypes.Light));
        Assert.AreEqual(3.5d, restoredPlayer.GetProperty("light.intensity"));
        Assert.AreEqual("#FF336699", restoredPlayer.GetProperty("light.color"));
    }

    [TestMethod]
    public void Removing_light_clears_managed_and_prefab_property_overrides()
    {
        var root = Path.Combine(Path.GetTempPath(), $"nova-light-prefab-{Guid.NewGuid():N}");
        Directory.CreateDirectory(root);
        try
        {
            var workspace = EditorWorkspace.CreateSample(
                Path.Combine(root, "layout.json"), prefabRoot: Path.Combine(root, "prefabs"));
            var player = workspace.Document.Find(new UiId("entity.player"))!;
            Assert.IsTrue(workspace.CreatePrefab(player.Id, "Light Carrier").Success);
            Assert.IsTrue(workspace.TryAddComponent(player.Id, SceneComponentTypes.Light).Success);
            Assert.IsTrue(workspace.TryEditProperty(player.Id, "light.intensity", 4d).Success);
            Assert.IsTrue(player.PrefabOverrides.ContainsKey("property:light.intensity"));

            Assert.IsTrue(workspace.TryRemoveComponent(player.Id, SceneComponentTypes.Light).Success);

            Assert.IsFalse(player.HasComponent(SceneComponentTypes.Light));
            Assert.IsFalse(player.PrefabOverrides.ContainsKey("property:light.intensity"));
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }
}
