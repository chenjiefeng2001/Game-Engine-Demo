using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Views.ViewModels;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class ViewportSelectionOperationsTests
{
    private static EditorWorkspace CreateWorkspace() => EditorWorkspace.CreateSample(
        Path.Combine(Path.GetTempPath(), $"nova-select-ops-{Guid.NewGuid():N}.json"));

    private static SceneNode Find(EditorWorkspace workspace, string id)
        => workspace.Document.Find(new UiId(id))!;

    private static SceneNode AddEntity(EditorWorkspace workspace, string name)
    {
        var node = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), name, "Entity");
        workspace.Document.AddNode(workspace.Document.Root, node);
        return node;
    }

    [TestMethod]
    public void SelectSimilarMatchesTypeComponentSetAndPrimaryAsset()
    {
        var workspace = CreateWorkspace();
        var document = workspace.Document;
        var player = Find(workspace, "entity.player");
        var playerAsset = player.GetProperty("sprite.asset");

        var clone = SceneNodeCloner.CloneWithNewIds(player);
        document.AddNode(document.Root, clone);

        var sameAsset = AddEntity(workspace, "Same Asset");
        sameAsset.SetProperty("sprite.asset", playerAsset);

        var otherAsset = AddEntity(workspace, "Other Asset");
        otherAsset.SetProperty("sprite.asset", "sprites/other.png");

        var extraComponent = AddEntity(workspace, "Extra Component");
        extraComponent.AttachComponent(SceneComponentTypes.Mesh);
        extraComponent.SetProperty("sprite.asset", playerAsset);

        workspace.Selection.Select(player.Id);
        using var shell = new EditorShellViewModel(workspace);
        Assert.IsTrue(shell.Workspace.Execute(
            NovaCommandIds.ViewportSelectSimilar).Success);

        var selected = workspace.Selection.SelectedIds.ToArray();
        CollectionAssert.AreEquivalent(
            new[] { player.Id, clone.Id, sameAsset.Id }, selected);
        Assert.IsFalse(selected.Contains(otherAsset.Id));
        Assert.IsFalse(selected.Contains(extraComponent.Id));
    }

    [TestMethod]
    public void SelectSimilarRequiresAnEntitySelection()
    {
        var workspace = CreateWorkspace();
        workspace.Selection.Clear();
        var result = workspace.SelectSimilar();
        Assert.IsFalse(result.Success);
        Assert.IsNotNull(result.Message);

        var root = workspace.Document.Root;

        workspace.Selection.Select(root.Id);
        Assert.IsFalse(workspace.SelectSimilar().Success);
    }

    [TestMethod]
    public void IsolateCommandIsRegisteredAndNeedsASelection()
    {
        var workspace = CreateWorkspace();
        using var shell = new EditorShellViewModel(workspace);
        var router = shell.Workspace.Router;
        var player = Find(workspace, "entity.player");
        workspace.Selection.Clear();

        Assert.IsFalse(router.CanExecute(NovaCommandIds.ViewportIsolateSelection));
        workspace.Selection.Select(player.Id);
        Assert.IsTrue(router.CanExecute(NovaCommandIds.ViewportIsolateSelection));

        // Select Similar shares the same selection prerequisite.
        Assert.IsTrue(router.CanExecute(NovaCommandIds.ViewportSelectSimilar));
        workspace.Selection.Clear();
        Assert.IsFalse(router.CanExecute(NovaCommandIds.ViewportSelectSimilar));
    }
}
