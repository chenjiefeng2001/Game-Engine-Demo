using Nova.Editor.Services;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.Editor.Views.ViewModels;
using Nova.UI;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class DistributeSelectionTests
{
    private static EditorWorkspace CreateWorkspace() => EditorWorkspace.CreateSample(
        Path.Combine(Path.GetTempPath(), $"nova-distribute-{Guid.NewGuid():N}.json"));

    private static SceneNode Find(EditorWorkspace workspace, string id)
        => workspace.Document.Find(new UiId(id))!;

    private static float WorldX(SceneNode node)
        => TransformGizmoMath.WorldTransform(node).Position.X;

    private static void SetHalfX(EditorWorkspace workspace, SceneNode node,
        float halfX)
    {
        if (!node.HasComponent(SceneComponentTypes.Collider))
        {
            Assert.IsTrue(workspace.TryAddComponent(
                node.Id, SceneComponentTypes.Collider).Success);
        }
        node.SetProperty("collider.halfX", (double)halfX);
    }

    [TestMethod]
    public void CentersKeepsTheExtremesAndSpacesTheMiddleEvenlyWithOneUndo()
    {
        var workspace = CreateWorkspace();
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        var enemy = Find(workspace, "entity.enemy");
        arena.SetProperty("position.x", 0d);
        player.SetProperty("position.x", 5d);
        enemy.SetProperty("position.x", 11d);

        workspace.Selection.SetSelection(
            [arena.Id, player.Id, enemy.Id], arena.Id);
        Assert.IsTrue(workspace.DistributeSelection(
            SelectionAlignAxis.X, SelectionDistributeMode.Centers,
            "Distribute X (centers)").Success);

        Assert.AreEqual(0f, WorldX(arena), 1e-4f);
        Assert.AreEqual(5.5f, WorldX(player), 1e-4f);
        Assert.AreEqual(11f, WorldX(enemy), 1e-4f);

        workspace.History.Undo();
        Assert.AreEqual(0d, (double)arena.GetProperty("position.x")!);
        Assert.AreEqual(5d, (double)player.GetProperty("position.x")!);
        Assert.AreEqual(11d, (double)enemy.GetProperty("position.x")!);
    }

    [TestMethod]
    public void GapsUseRealBoundsSoDifferentSizedObjectsGetEqualSpacing()
    {
        var workspace = CreateWorkspace();
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        var enemy = Find(workspace, "entity.enemy");
        SetHalfX(workspace, arena, 1.5f);
        SetHalfX(workspace, player, 1.0f);
        SetHalfX(workspace, enemy, 0.5f);
        arena.SetProperty("position.x", 0d);
        player.SetProperty("position.x", 5d);
        enemy.SetProperty("position.x", 11d);

        workspace.Selection.SetSelection(
            [arena.Id, player.Id, enemy.Id], arena.Id);
        Assert.IsTrue(workspace.DistributeSelection(
            SelectionAlignAxis.X, SelectionDistributeMode.Gaps,
            "Distribute X (gaps)").Success);

        // Bounds: arena [-1.5,1.5], player [4,6], enemy [10.5,11.5].
        // Free space 10.5 - 1.5 - 2 = 7 over two gaps -> 3.5 each, so the
        // middle box begins at 5 and its centre lands on 6 (pivot moves +1).
        Assert.AreEqual(0f, WorldX(arena), 1e-4f);
        Assert.AreEqual(6f, WorldX(player), 1e-4f);
        Assert.AreEqual(11f, WorldX(enemy), 1e-4f);
        Assert.AreEqual(WorldX(arena) + 1.5f + 3.5f,
            WorldX(player) - 1f, 1e-4f);
        Assert.AreEqual(WorldX(player) + 1f + 3.5f,
            WorldX(enemy) - 0.5f, 1e-4f);
    }

    [TestMethod]
    public void FewerThanThreeRootsIsRejectedAndShellRegistersDistributeCommands()
    {
        var workspace = CreateWorkspace();
        using var shell = new EditorShellViewModel(workspace);
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        var enemy = Find(workspace, "entity.enemy");

        workspace.Selection.SetSelection([arena.Id, player.Id], arena.Id);
        Assert.IsFalse(workspace.DistributeSelection(
            SelectionAlignAxis.X, SelectionDistributeMode.Centers,
            "Distribute X (centers)").Success);
        Assert.IsFalse(workspace.Router.CanExecute(
            NovaCommandIds.ViewportDistributeXCenters));
        Assert.IsFalse(workspace.Router.CanExecute(
            NovaCommandIds.ViewportDistributeZGaps));

        workspace.Selection.SetSelection(
            [arena.Id, player.Id, enemy.Id], arena.Id);
        Assert.IsTrue(workspace.Router.CanExecute(
            NovaCommandIds.ViewportDistributeYGaps));
        Assert.IsTrue(shell.Workspace.Execute(
            NovaCommandIds.ViewportDistributeXCenters).Success);

        var palette = shell.CommandPalette.Entries;
        Assert.IsTrue(palette.Any(entry =>
            entry.Id == NovaCommandIds.ViewportDistributeXCenters));
        Assert.IsTrue(palette.Any(entry =>
            entry.Id == NovaCommandIds.ViewportDistributeZGaps));
    }
}
