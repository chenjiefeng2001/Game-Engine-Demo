using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Core.State;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class InspectorAuditFixTests
{
    private string _root = null!;

    [TestInitialize]
    public void Setup()
    {
        _root = Path.Combine(Path.GetTempPath(), "nova-inspector-audit", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_root);
    }

    [TestCleanup]
    public void Cleanup()
    {
        try { Directory.Delete(_root, recursive: true); } catch { /* best effort */ }
    }

    [TestMethod]
    public void Imported_custom_layer_can_be_authored_through_the_schema()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new UiId("entity.player"))!;

        var result = workspace.TryEditProperty(player.Id, "sprite.layer", "Custom (8)");

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual("Custom (8)", player.GetProperty("sprite.layer"));
    }

    [TestMethod]
    public void Inspector_uses_the_workspace_asset_root()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var assetRoot = Path.Combine(_root, "assets");
        Directory.CreateDirectory(assetRoot);
        workspace.AssetRootPath = assetRoot;

        using var vm = new EditorShellViewModel(workspace);

        Assert.AreEqual(assetRoot, vm.Assets.RootPath);
        Assert.AreEqual(assetRoot, workspace.AssetCatalog!.RootPath);
    }

    [TestMethod]
    public void Layer_row_is_the_only_customizable_choice_row()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        using var vm = new EditorShellViewModel(workspace);
        workspace.Selection.Select(new UiId("entity.player"));
        vm.RefreshInspectorValues();

        var layer = vm.Properties.Single(row => row.Key == "sprite.layer");
        Assert.IsTrue(layer.IsChoice);
        Assert.IsTrue(layer.IsCustomLayerRow);
        Assert.IsTrue(layer.IsChoiceAndNotCustom,
            "Layer is a real ComboBox; imported custom values are added to its options");

        var motion = new PropertyRowViewModel(
            workspace,
            workspace.Document.Find(new UiId("entity.player"))!,
            SceneNodeSchema.DefinitionsFor(SceneComponentTypes.RigidBody)
                .First(property => property.Key == "rigidbody.motionType"));
        Assert.IsTrue(motion.IsChoice);
        Assert.IsFalse(motion.IsCustomLayerRow);
        Assert.IsTrue(motion.IsChoiceAndNotCustom);
    }

    [TestMethod]
    public void Scrub_preview_does_not_replace_the_committed_baseline()
    {
        var state = new NumberEditState("0.###");
        state.SetValue(5d);

        state.SetPreview(9d);

        Assert.AreEqual(5d, state.Value, "the preview must not become the commit baseline");
        Assert.AreEqual("9", state.Text);
        state.Revert();
        Assert.AreEqual("5", state.Text);
    }

    [TestMethod]
    public void Drop_targets_cover_script_but_not_the_removed_material_field()
    {
        var referenceKeys = AssetReferenceRewriterKeys();
        CollectionAssert.Contains(referenceKeys, "script.asset");
        CollectionAssert.Contains(referenceKeys, "sprite.asset");
        CollectionAssert.Contains(referenceKeys, "mesh.asset");
        CollectionAssert.Contains(referenceKeys, "meshRenderer.mesh");

        // The removed legacy field must not be authorable any more.
        Assert.IsFalse(
            SceneNodeSchema.DefinitionsFor(SceneComponentTypes.MeshRenderer)
                .Any(property => property.Key == "meshRenderer.material"));
    }

    [TestMethod]
    public void An_imported_sprite_with_unresolved_guid_can_be_explicitly_cleared()
    {
        var workspace = EditorWorkspace.CreateSample(Path.Combine(_root, "layout.json"));
        var player = workspace.Document.Find(new UiId("entity.player"))!;
        player.SetProperty("sprite.asset", string.Empty);
        player.SetProperty("native.spriteAssetManaged", true);

        var result = workspace.TryEditProperty(player.Id, "sprite.asset", string.Empty);

        Assert.IsTrue(result.Success, result.Message);
        Assert.AreEqual(string.Empty, player.GetProperty("sprite.asset"));
    }

    private static string[] AssetReferenceRewriterKeys()
        => Nova.Editor.Services.Assets.AssetReferenceRewriter.ReferenceKeys.ToArray();
}
