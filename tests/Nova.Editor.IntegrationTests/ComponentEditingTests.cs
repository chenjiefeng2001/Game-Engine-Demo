using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.UI;
using Nova.UI.Core.Capabilities;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// EC-01 component authoring contract: registry-gated add/remove, schema-backed
/// defaults, undo/redo fidelity and Inspector projection.
/// </summary>
[TestClass]
public sealed class ComponentEditingTests
{
    private static EditorWorkspace CreateWorkspace()
        => EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-ec01-{Guid.NewGuid():N}.json"));

    [TestMethod]
    public void Add_component_applies_schema_defaults_and_undo_redo_restore_the_contract()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsFalse(player.HasComponent(SceneComponentTypes.Collider));

        var result = workspace.TryAddComponent(player.Id, SceneComponentTypes.Collider);

        Assert.IsTrue(result.Success, result.Message);
        Assert.IsTrue(player.HasComponent(SceneComponentTypes.Collider));
        Assert.AreEqual(0.5d, player.GetProperty("collider.radius"));
        Assert.AreEqual("Box", player.GetProperty("collider.shape"));
        Assert.AreEqual(1, workspace.History.UndoCount);

        workspace.History.Undo();
        Assert.IsFalse(player.HasComponent(SceneComponentTypes.Collider));
        Assert.IsFalse(player.HasProperty("collider.radius"));
        Assert.AreEqual(0, workspace.History.UndoCount);

        workspace.History.Redo();
        Assert.IsTrue(player.HasComponent(SceneComponentTypes.Collider));
        Assert.AreEqual(0.5d, player.GetProperty("collider.radius"));
    }

    private static (SceneNode First, SceneNode Second) TwoSampleNodes(
        EditorWorkspace workspace)
    {
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        var other = workspace.Document.AllNodes()
            .First(node => node.Id != player.Id &&
                           !ReferenceEquals(node, workspace.Document.Root));
        return (player, other);
    }

    [TestMethod]
    public void Batch_edit_applies_to_all_nodes_as_one_undo_entry()
    {
        var workspace = CreateWorkspace();
        var (first, second) = TwoSampleNodes(workspace);
        var undoBefore = workspace.History.UndoCount;

        var result = workspace.TryEditProperties(
            new[] { first, second }, "position.x", 7.5d, workspace.Document);

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual(7.5d, first.GetProperty("position.x"));
        Assert.AreEqual(7.5d, second.GetProperty("position.x"));
        Assert.AreEqual(undoBefore + 1, workspace.History.UndoCount,
            "the whole batch must be a single composite undo entry");

        workspace.History.Undo();
        Assert.AreNotEqual(7.5d, first.GetProperty("position.x"));
        Assert.AreNotEqual(7.5d, second.GetProperty("position.x"));
    }

    [TestMethod]
    public void Batch_edit_is_all_or_nothing_on_validation_failure()
    {
        var workspace = CreateWorkspace();
        var (first, second) = TwoSampleNodes(workspace);
        var firstBefore = first.GetProperty("position.x");
        var secondBefore = second.GetProperty("position.x");
        var undoBefore = workspace.History.UndoCount;

        // "position.x" is numeric; a non-numeric payload fails coercion for
        // every target, so nothing may be applied.
        var result = workspace.TryEditProperties(
            new[] { first, second }, "position.x", "not-a-number",
            workspace.Document);

        Assert.IsFalse(result.Success);
        Assert.AreEqual(firstBefore, first.GetProperty("position.x"));
        Assert.AreEqual(secondBefore, second.GetProperty("position.x"));
        Assert.AreEqual(undoBefore, workspace.History.UndoCount);
    }

    [TestMethod]
    public void Remove_component_restores_values_and_card_order_on_undo()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        Assert.IsTrue(workspace.TryEditProperty(player.Id, "sprite.asset", "sprites/edited.png").Success);
        var spriteIndex = player.Components.ToList().IndexOf(SceneComponentTypes.Sprite);
        Assert.IsTrue(spriteIndex >= 0);

        var result = workspace.TryRemoveComponent(player.Id, SceneComponentTypes.Sprite);

        Assert.IsTrue(result.Success, result.Message);
        Assert.IsFalse(player.HasComponent(SceneComponentTypes.Sprite));
        Assert.IsFalse(player.HasProperty("sprite.asset"));
        Assert.IsFalse(workspace.TryEditProperty(player.Id, "sprite.asset", "nope").Success);

        workspace.History.Undo();
        Assert.IsTrue(player.HasComponent(SceneComponentTypes.Sprite));
        Assert.AreEqual(spriteIndex, player.Components.ToList().IndexOf(SceneComponentTypes.Sprite));
        Assert.AreEqual("sprites/edited.png", player.GetProperty("sprite.asset"));
    }

    [TestMethod]
    public void Registry_rejects_transform_mutation_duplicates_unknown_types_and_system_components()
    {
        var workspace = CreateWorkspace();
        var player = workspace.Document.Find(new UiId("entity.player"))!;

        Assert.IsFalse(workspace.TryAddComponent(player.Id, SceneComponentTypes.Transform).Success);
        Assert.IsFalse(workspace.TryRemoveComponent(player.Id, SceneComponentTypes.Transform).Success);
        Assert.IsFalse(workspace.TryAddComponent(player.Id, "NotAComponent").Success);
        Assert.IsFalse(workspace.TryAddComponent(player.Id, SceneComponentTypes.Physics3D).Success);

        Assert.IsTrue(workspace.TryAddComponent(player.Id, SceneComponentTypes.Camera).Success);
        Assert.IsFalse(workspace.TryAddComponent(player.Id, SceneComponentTypes.Camera).Success);
        Assert.AreEqual(0, workspace.History.RedoCount);

        var root = workspace.Document.Root;
        Assert.IsFalse(workspace.TryAddComponent(root.Id, SceneComponentTypes.Collider).Success);
    }

    [TestMethod]
    public void Inspector_projects_added_components_and_filters_out_non_addable_ones()
    {
        var workspace = CreateWorkspace();
        var vm = new Nova.Editor.Views.ViewModels.EditorShellViewModel(workspace);
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);

        var addableBefore = vm.AddableComponents.Select(entry => entry.TypeId).ToArray();
        CollectionAssert.Contains(addableBefore, SceneComponentTypes.Collider);
        CollectionAssert.DoesNotContain(addableBefore, SceneComponentTypes.Transform);
        CollectionAssert.DoesNotContain(addableBefore, SceneComponentTypes.Physics3D);
        CollectionAssert.DoesNotContain(addableBefore, SceneComponentTypes.Sprite);

        vm.AddComponent(SceneComponentTypes.RigidBody);

        Assert.IsTrue(player.HasComponent(SceneComponentTypes.RigidBody));
        CollectionAssert.Contains(
            vm.Components.Select(component => component.ComponentType).ToArray(),
            SceneComponentTypes.RigidBody);
        CollectionAssert.DoesNotContain(
            vm.AddableComponents.Select(entry => entry.TypeId).ToArray(),
            SceneComponentTypes.RigidBody);
        Assert.IsTrue(vm.Components.Single(component =>
            component.ComponentType == SceneComponentTypes.RigidBody).CanRemove);

        vm.RemoveComponent(SceneComponentTypes.RigidBody);
        Assert.IsFalse(player.HasComponent(SceneComponentTypes.RigidBody));
        CollectionAssert.Contains(
            vm.AddableComponents.Select(entry => entry.TypeId).ToArray(),
            SceneComponentTypes.RigidBody);
    }

    [TestMethod]
    public void Added_component_properties_are_editable_through_the_dynamic_schema()
    {
        var workspace = CreateWorkspace();
        var vm = new Nova.Editor.Views.ViewModels.EditorShellViewModel(workspace);
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        workspace.Selection.Select(player.Id);
        vm.AddComponent(SceneComponentTypes.Collider);

        var row = vm.Properties.Single(property => property.Key == "collider.radius");
        row.NumberValue = 2.25d;

        Assert.AreEqual(2.25d, player.GetProperty("collider.radius"));
        workspace.History.Undo();
        Assert.AreEqual(0.5d, player.GetProperty("collider.radius"));
    }

    [TestMethod]
    public void Component_capabilities_are_registry_driven()
    {
        var workspace = CreateWorkspace();

        Assert.IsTrue(workspace.Capabilities.Supports(EditorFeatureIds.AddComponent));
        Assert.IsTrue(workspace.Capabilities.Supports(EditorFeatureIds.RemoveComponent));
        Assert.IsFalse(workspace.Capabilities.Supports(EditorFeatureIds.TransportPlay));
        Assert.AreEqual(
            CapabilityState.AbiUnavailable,
            workspace.Capabilities.Get(EditorFeatureIds.TransportPlay).State);
    }

    [TestMethod]
    public void Component_registry_entries_have_unique_ids_and_real_schema_fields()
    {
        var ids = ComponentRegistry.BuiltIn.Select(component => component.TypeId).ToArray();
        CollectionAssert.AllItemsAreUnique(ids);

        foreach (var component in ComponentRegistry.BuiltIn)
        {
            Assert.IsFalse(string.IsNullOrWhiteSpace(component.DisplayName), component.TypeId);
            if (!component.CanAdd)
                continue;

            Assert.IsTrue(component.IsAvailable, component.TypeId);
            var fields = SceneNodeSchema.DefinitionsFor(component.TypeId);
            Assert.IsTrue(fields.Count > 0, component.TypeId);
            Assert.AreEqual(fields.Count, component.Fields.Count, component.TypeId);
        }

        Assert.IsFalse(ComponentRegistry.Find(SceneComponentTypes.Physics3D)!.CanAdd);
        Assert.IsFalse(ComponentRegistry.Find(SceneComponentTypes.Transform)!.CanRemove);
    }

    [TestMethod]
    public void Component_registry_field_keys_are_the_schema_property_keys()
    {
        foreach (var component in ComponentRegistry.BuiltIn)
        {
            var schemaKeys = SceneNodeSchema.DefinitionsFor(component.TypeId)
                .Select(property => property.Key)
                .ToArray();
            var registryKeys = component.Fields
                .Select(field => field.Key)
                .ToArray();
            CollectionAssert.AreEquivalent(registryKeys, schemaKeys, component.TypeId);
        }
    }

    [TestMethod]
    public void Component_changes_roundtrip_through_the_managed_scene_serializer()
    {
        var document = SampleSceneFactory.Create();
        var player = document.Find(new UiId("entity.player"))!;
        player.SetProperty("sprite.asset", "sprites/roundtrip.png");
        player.AttachComponent(SceneComponentTypes.Collider);
        SceneNodeSchema.ApplyDefaults(player, SceneComponentTypes.Collider);

        var json = EditorSceneSerializer.Serialize(document);
        var restored = EditorSceneSerializer.Deserialize(json);
        var restoredPlayer = restored.Find(new UiId("entity.player"))!;

        CollectionAssert.AreEqual(
            player.Components.ToArray(),
            restoredPlayer.Components.ToArray());
        Assert.AreEqual("sprites/roundtrip.png", restoredPlayer.GetProperty("sprite.asset"));
        Assert.AreEqual(0.5d, restoredPlayer.GetProperty("collider.radius"));
        Assert.AreEqual("Box", restoredPlayer.GetProperty("collider.shape"));
        Assert.AreEqual(
            document.AllNodes().Count(),
            restored.AllNodes().Count());
    }

    [TestMethod]
    public void Scene_serializer_rejects_unknown_formats_and_bad_property_kinds()
    {
        Assert.ThrowsException<InvalidDataException>(
            () => EditorSceneSerializer.Deserialize("{\"format\":999,\"root\":{}}"));
        Assert.ThrowsException<InvalidDataException>(
            () => EditorSceneSerializer.Deserialize(
                "{\"format\":1,\"root\":{\"id\":\"scene.root\",\"name\":\"Root\",\"type\":\"Scene\","
                + "\"properties\":{\"x\":[]}}}"));
    }
}
