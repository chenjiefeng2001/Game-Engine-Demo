using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class EntityClipboardTests
{
    private static EditorWorkspace CreateWorkspace() => EditorWorkspace.CreateSample(
        Path.Combine(Path.GetTempPath(), $"nova-entity-clipboard-{Guid.NewGuid():N}.json"));

    private static SceneNode AddChild(EditorWorkspace workspace, SceneNode parent, string name)
    {
        var child = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), name, "Entity");
        workspace.Document.AddNode(parent, child);
        return child;
    }

    [TestMethod]
    public void CopyAndPasteClonesSubtreeAsSiblingInOneUndoStep()
    {
        var workspace = CreateWorkspace();
        var document = workspace.Document;
        var arena = document.Find(new UiId("entity.arena"))!;
        var player = document.Find(new UiId("entity.player"))!;
        arena.SetProperty("position.x", 7d);
        var child = AddChild(workspace, arena, "Arena Child");

        workspace.Selection.Select(arena.Id);
        Assert.IsTrue(workspace.Router.Execute(NovaCommandIds.CopyNode).Success);

        workspace.Selection.Select(player.Id);
        var rootCount = document.Root.Children.Count;
        Assert.IsTrue(workspace.Router.CanExecute(NovaCommandIds.PasteNode));
        Assert.IsTrue(workspace.Router.Execute(NovaCommandIds.PasteNode).Success);

        Assert.AreEqual(rootCount + 1, document.Root.Children.Count);
        var pasted = document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.AreNotEqual(arena.Id, pasted.Id);
        Assert.AreEqual(arena.Name, pasted.Name);
        Assert.AreEqual(7d, pasted.GetProperty("position.x"));
        Assert.AreEqual(1, pasted.Children.Count);
        Assert.AreNotEqual(child.Id, pasted.Children[0].Id);
        Assert.AreEqual(child.Name, pasted.Children[0].Name);
        Assert.AreEqual(document.Root, pasted.Parent);
        Assert.AreEqual(pasted, document.Root.Children[document.Root.IndexOf(player) + 1]);

        // One composite entry: undo removes the whole pasted subtree.
        Assert.IsTrue(workspace.History.CanUndo);
        var beforeUndo = document.Root.Children.Count;
        workspace.History.Undo();
        Assert.AreEqual(beforeUndo - 1, document.Root.Children.Count);
        Assert.IsNull(document.Find(pasted.Id));
        Assert.IsNotNull(document.Find(arena.Id));

        workspace.History.Redo();
        Assert.AreEqual(beforeUndo, document.Root.Children.Count);
        Assert.IsNotNull(document.Find(pasted.Id));
    }

    [TestMethod]
    public void CopySkipsSelectedChildrenAndPastesMultipleRootsAsOneEntry()
    {
        var workspace = CreateWorkspace();
        var document = workspace.Document;
        var player = document.Find(new UiId("entity.player"))!;
        var enemy = document.Find(new UiId("entity.enemy"))!;
        var child = AddChild(workspace, player, "Player Child");

        // Selecting both the parent and its child must copy the parent once,
        // not as two overlapping subtrees.
        workspace.Selection.SetSelection([player.Id, child.Id], player.Id);
        Assert.IsTrue(workspace.Router.Execute(NovaCommandIds.CopyNode).Success);

        workspace.Selection.Select(enemy.Id);
        var rootCount = document.Root.Children.Count;
        Assert.IsTrue(workspace.Router.Execute(NovaCommandIds.PasteNode).Success);
        Assert.AreEqual(rootCount + 1, document.Root.Children.Count);

        var pasted = document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(1, pasted.Children.Count);
        Assert.AreEqual("Player Child", pasted.Children[0].Name);

        // A multi-root copy also pastes as a single undo entry.
        workspace.Selection.Select(player.Id);
        workspace.Selection.Toggle(enemy.Id, additive: true);
        Assert.IsTrue(workspace.Router.Execute(NovaCommandIds.CopyNode).Success);
        workspace.Selection.Select(enemy.Id);
        var beforePaste = document.Root.Children.Count;
        Assert.IsTrue(workspace.Router.Execute(NovaCommandIds.PasteNode).Success);
        Assert.AreEqual(beforePaste + 2, document.Root.Children.Count);
        Assert.AreEqual(2, workspace.Selection.SelectedIds.Count);

        workspace.History.Undo();
        Assert.AreEqual(beforePaste, document.Root.Children.Count);
    }

    [TestMethod]
    public void EmptyClipboardRejectsPasteAndPasteUsesRootWithoutSelection()
    {
        var workspace = CreateWorkspace();
        Assert.IsFalse(workspace.Router.CanExecute(NovaCommandIds.PasteNode));
        Assert.IsFalse(workspace.Router.Execute(NovaCommandIds.PasteNode).Success);

        var document = workspace.Document;
        var camera = document.Find(new UiId("entity.main-camera"))!;
        workspace.Selection.Select(camera.Id);
        Assert.IsTrue(workspace.Router.Execute(NovaCommandIds.CopyNode).Success);
        Assert.IsTrue(workspace.Router.CanExecute(NovaCommandIds.PasteNode));

        workspace.Selection.Clear();
        var rootCount = document.Root.Children.Count;
        Assert.IsTrue(workspace.Router.Execute(NovaCommandIds.PasteNode).Success);
        Assert.AreEqual(rootCount + 1, document.Root.Children.Count);
        var pasted = document.Find(workspace.Selection.SelectedId!.Value)!;
        Assert.AreEqual(document.Root, pasted.Parent);
    }
}
