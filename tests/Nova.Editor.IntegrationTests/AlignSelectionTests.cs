using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class AlignSelectionTests
{
    private static EditorWorkspace CreateWorkspace() => EditorWorkspace.CreateSample(
        Path.Combine(Path.GetTempPath(), $"nova-align-{Guid.NewGuid():N}.json"));

    private static SceneNode Find(EditorWorkspace workspace, string id)
        => workspace.Document.Find(new UiId(id))!;

    private static float WorldX(SceneNode node)
        => TransformGizmoMath.WorldTransform(node).Position.X;

    private static float WorldY(SceneNode node)
        => TransformGizmoMath.WorldTransform(node).Position.Y;

    [TestMethod]
    public void AlignMinMovesEveryRootToTheLowestWorldCoordinateAndUndoRestores()
    {
        var workspace = CreateWorkspace();
        var document = workspace.Document;
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        var enemy = Find(workspace, "entity.enemy");
        arena.SetProperty("position.x", -1d);
        player.SetProperty("position.x", 4d);
        enemy.SetProperty("position.x", 9d);
        workspace.Selection.SetSelection([arena.Id, player.Id, enemy.Id], player.Id);

        Assert.IsTrue(workspace.AlignSelection(
            SelectionAlignAxis.X, SelectionAlignMode.Min, "Min X").Success);

        Assert.AreEqual(-1f, WorldX(arena), 1e-4f);
        Assert.AreEqual(-1f, WorldX(player), 1e-4f);
        Assert.AreEqual(-1f, WorldX(enemy), 1e-4f);
        // Only X moved.
        Assert.AreEqual(0d, (double)arena.GetProperty("position.y")!);
        Assert.AreEqual(1d, (double)enemy.GetProperty("position.y")!);

        workspace.History.Undo();
        Assert.AreEqual(-1d, (double)arena.GetProperty("position.x")!);
        Assert.AreEqual(4d, (double)player.GetProperty("position.x")!);
        Assert.AreEqual(9d, (double)enemy.GetProperty("position.x")!);
    }

    [TestMethod]
    public void AlignMaxAndCenterUseTheSelectionBounds()
    {
        var workspace = CreateWorkspace();
        var document = workspace.Document;
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        player.SetProperty("position.y", 6d);
        workspace.Selection.SetSelection([arena.Id, player.Id], arena.Id);

        Assert.IsTrue(workspace.AlignSelection(
            SelectionAlignAxis.Y, SelectionAlignMode.Max, "Max Y").Success);
        Assert.AreEqual(6f, WorldY(arena), 1e-4f);
        Assert.AreEqual(6f, WorldY(player), 1e-4f);

        workspace.History.Undo();
        Assert.AreEqual(0f, WorldY(arena), 1e-4f);
        Assert.AreEqual(6f, WorldY(player), 1e-4f);

        Assert.IsTrue(workspace.AlignSelection(
            SelectionAlignAxis.Y, SelectionAlignMode.Min, "Min Y").Success);
        Assert.AreEqual(0f, WorldY(arena), 1e-4f);
        Assert.AreEqual(0f, WorldY(player), 1e-4f);

        workspace.History.Undo();
        Assert.IsTrue(workspace.AlignSelection(
            SelectionAlignAxis.Y, SelectionAlignMode.Center, "Center Y").Success);
        Assert.AreEqual(3f, WorldY(arena), 1e-4f);
        Assert.AreEqual(3f, WorldY(player), 1e-4f);
    }

    [TestMethod]
    public void AlignUsesWorldBoundsSoDifferentlySizedObjectsShareAnEdge()
    {
        var workspace = CreateWorkspace();
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        arena.SetProperty("position.x", 0d);
        player.SetProperty("position.x", 4d);
        Assert.IsTrue(workspace.TryAddComponent(
            arena.Id, SceneComponentTypes.Collider).Success);
        arena.SetProperty("collider.halfX", 2d);

        workspace.Selection.SetSelection([arena.Id, player.Id], arena.Id);
        Assert.IsTrue(workspace.AlignSelection(
            SelectionAlignAxis.X, SelectionAlignMode.Max, "Max X").Success);

        // The pivot-only implementation would have moved arena to x=4. With
        // bounds the right edges meet: arena 2.5 + 2 == player 4 + 0.5.
        Assert.AreEqual(2.5f, WorldX(arena), 1e-4f);
        Assert.AreEqual(4f, WorldX(player), 1e-4f);
        Assert.AreEqual(WorldX(arena) + 2f, WorldX(player) + 0.5f, 1e-4f);

        workspace.History.Undo();
        Assert.AreEqual(0d, (double)arena.GetProperty("position.x")!);
        Assert.AreEqual(4d, (double)player.GetProperty("position.x")!);
    }

    [TestMethod]
    public void NestedSelectionAlignsTheParentOnceAndLeavesChildLocalPose()
    {
        var workspace = CreateWorkspace();
        var document = workspace.Document;
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        var child = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), "Child", "Entity");
        document.AddNode(arena, child);
        arena.SetProperty("position.x", 0d);
        child.SetProperty("position.x", 2d);
        player.SetProperty("position.x", 5d);

        workspace.Selection.SetSelection([arena.Id, child.Id, player.Id], arena.Id);
        Assert.IsTrue(workspace.AlignSelection(
            SelectionAlignAxis.X, SelectionAlignMode.Max, "Max X").Success);

        // The parent lands on the selection maximum; the child keeps its local
        // offset and moves with the parent instead of being aligned separately.
        Assert.AreEqual(5f, WorldX(arena), 1e-4f);
        Assert.AreEqual(2d, (double)child.GetProperty("position.x")!);
        Assert.AreEqual(7f, WorldX(child), 1e-4f);
        Assert.AreEqual(5f, WorldX(player), 1e-4f);

        workspace.History.Undo();
        Assert.AreEqual(0d, (double)arena.GetProperty("position.x")!);
        Assert.AreEqual(5d, (double)player.GetProperty("position.x")!);
    }

    [TestMethod]
    public void SingleSelectionIsRejectedAndShellRegistersAlignCommands()
    {
        var workspace = CreateWorkspace();
        using var shell = new EditorShellViewModel(workspace);
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");

        workspace.Selection.Select(arena.Id);
        Assert.IsFalse(workspace.AlignSelection(
            SelectionAlignAxis.X, SelectionAlignMode.Center, "Center X").Success);
        Assert.IsFalse(workspace.Router.CanExecute(NovaCommandIds.ViewportAlignXCenter));

        workspace.Selection.SetSelection([arena.Id, player.Id], arena.Id);
        Assert.IsTrue(workspace.Router.CanExecute(NovaCommandIds.ViewportAlignZMin));
        Assert.IsTrue(workspace.Router.CanExecute(NovaCommandIds.ViewportAlignYMax));
        Assert.IsTrue(shell.Workspace.Execute(NovaCommandIds.ViewportAlignYMax).Success);

        var palette = shell.CommandPalette.Entries;
        Assert.IsTrue(palette.Any(entry => entry.Id == NovaCommandIds.ViewportAlignXMin));
        Assert.IsTrue(palette.Any(entry => entry.Id == NovaCommandIds.ViewportAlignZMax));
    }
}
