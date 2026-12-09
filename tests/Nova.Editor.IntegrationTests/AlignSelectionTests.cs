using System.Numerics;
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
    public void AlignUsesRotatedWorldBoundsAndNotUnderEstimatedMetadata()
    {
        var workspace = CreateWorkspace();
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        Assert.IsTrue(workspace.TryAddComponent(
            arena.Id, SceneComponentTypes.Collider).Success);
        arena.SetProperty("collider.halfX", 2d);
        arena.SetProperty("collider.halfY", 1d);
        arena.SetProperty("rotation.z", 45d);
        arena.SetProperty("position.x", 0d);
        player.SetProperty("position.x", 10d);

        workspace.Selection.SetSelection([arena.Id, player.Id], arena.Id);
        Assert.IsTrue(workspace.AlignSelection(
            SelectionAlignAxis.X, SelectionAlignMode.Max, "Max X").Success);

        // A box rotated 45 degrees spans |cos45|*2 + |sin45|*1 on X (~2.121),
        // so its right edge must still meet the (0.5) unit footprint of the
        // other root at x=10.5. Rotating the extent vector as a whole would
        // under-estimate this to 0.707 and move arena too far right.
        var extent = 2f * MathF.Cos(MathF.PI / 4f)
                     + 1f * MathF.Sin(MathF.PI / 4f);
        Assert.AreEqual(10.5f - extent, WorldX(arena), 1e-3f);
        Assert.AreEqual(10.5f, WorldX(arena) + extent, 1e-3f);
        Assert.AreEqual(10f, WorldX(player), 1e-3f);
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
    public void AlignToActiveKeepsActiveFixedAndMatchesItsWorldBounds()
    {
        var workspace = CreateWorkspace();
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        var enemy = Find(workspace, "entity.enemy");
        Assert.IsTrue(workspace.TryAddComponent(
            arena.Id, SceneComponentTypes.Collider).Success);
        arena.SetProperty("collider.halfX", 2d);
        arena.SetProperty("position.x", 0d);
        player.SetProperty("position.x", 4d);
        enemy.SetProperty("position.x", 9d);
        workspace.Selection.SetSelection(
            [arena.Id, player.Id, enemy.Id], arena.Id);

        Assert.IsTrue(workspace.AlignSelectionToActive(
            SelectionAlignAxis.X, SelectionAlignMode.Max,
            "Max X (active)").Success);

        // Active arena keeps its pose; its right edge (0 + 2) is the target, so
        // the other two right edges (their half width is 0.5) land there.
        Assert.AreEqual(0f, WorldX(arena), 1e-4f);
        Assert.AreEqual(1.5f, WorldX(player), 1e-4f);
        Assert.AreEqual(1.5f, WorldX(enemy), 1e-4f);
        Assert.AreEqual(WorldX(arena) + 2f, WorldX(player) + 0.5f, 1e-4f);
        Assert.AreEqual(WorldX(arena) + 2f, WorldX(enemy) + 0.5f, 1e-4f);

        workspace.History.Undo();
        Assert.AreEqual(0d, (double)arena.GetProperty("position.x")!);
        Assert.AreEqual(4d, (double)player.GetProperty("position.x")!);
        Assert.AreEqual(9d, (double)enemy.GetProperty("position.x")!);
    }

    [TestMethod]
    public void AlignToActiveUsesTheRootOwningTheActiveChildAndLeavesLocalPose()
    {
        var workspace = CreateWorkspace();
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        var child = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), "Child", "Entity");
        workspace.Document.AddNode(arena, child);
        arena.SetProperty("position.x", 0d);
        child.SetProperty("position.x", 2d);
        player.SetProperty("position.x", 5d);

        workspace.Selection.SetSelection(
            [arena.Id, child.Id, player.Id], child.Id);
        Assert.IsTrue(workspace.AlignSelectionToActive(
            SelectionAlignAxis.X, SelectionAlignMode.Max,
            "Max X (active)").Success);

        // The active child resolves to its selected root (arena); moving the
        // parent is what would move the child, so the parent stays fixed and
        // the sibling's right edge meets the parent's right edge.
        Assert.AreEqual(0f, WorldX(arena), 1e-4f);
        Assert.AreEqual(2d, (double)child.GetProperty("position.x")!);
        Assert.AreEqual(2f, WorldX(child), 1e-4f);
        Assert.AreEqual(0f, WorldX(player), 1e-4f);
        Assert.AreEqual(WorldX(arena) + 0.5f, WorldX(player) + 0.5f, 1e-4f);
    }

    [TestMethod]
    public void AlignToActiveIsRegisteredWithTheSameSelectionGate()
    {
        var workspace = CreateWorkspace();
        using var shell = new EditorShellViewModel(workspace);
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");

        workspace.Selection.Select(arena.Id);
        Assert.IsFalse(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignActiveXCenter));

        workspace.Selection.SetSelection([arena.Id, player.Id], player.Id);
        Assert.IsTrue(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignActiveXMin));
        Assert.IsTrue(shell.Workspace.Execute(
            NovaCommandIds.ViewportAlignActiveXMin).Success);

        var palette = shell.CommandPalette.Entries;
        Assert.IsTrue(palette.Any(entry =>
            entry.Id == NovaCommandIds.ViewportAlignActiveYMax));
        Assert.IsTrue(palette.Any(entry =>
            entry.Id == NovaCommandIds.ViewportAlignActiveZCenter));
    }

    [TestMethod]
    public void AlignRotationToActiveCopiesTheActiveWorldRotationAndUndoRestores()
    {
        var workspace = CreateWorkspace();
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        var enemy = Find(workspace, "entity.enemy");
        arena.SetProperty("rotation.z", 45d);
        player.SetProperty("rotation.z", 90d);
        enemy.SetProperty("rotation.z", 180d);
        var playerX = (double)player.GetProperty("position.x")!;
        workspace.Selection.SetSelection(
            [arena.Id, player.Id, enemy.Id], arena.Id);

        Assert.IsTrue(workspace.AlignSelectionRotationToActive(
            "Align Rotation to Active").Success);

        // Active keeps its rotation; the other roots adopt its world rotation
        // while their positions stay put.
        Assert.AreEqual(45d, (double)arena.GetProperty("rotation.z")!, 1e-4);
        Assert.AreEqual(45d, (double)player.GetProperty("rotation.z")!, 1e-4);
        Assert.AreEqual(45d, (double)enemy.GetProperty("rotation.z")!, 1e-4);
        Assert.AreEqual(playerX, (double)player.GetProperty("position.x")!, 1e-9);

        workspace.History.Undo();
        Assert.AreEqual(45d, (double)arena.GetProperty("rotation.z")!, 1e-4);
        Assert.AreEqual(90d, (double)player.GetProperty("rotation.z")!, 1e-4);
        Assert.AreEqual(180d, (double)enemy.GetProperty("rotation.z")!, 1e-4);
    }

    [TestMethod]
    public void AlignRotationToActiveIsRegisteredAndGated()
    {
        var workspace = CreateWorkspace();
        using var shell = new EditorShellViewModel(workspace);
        var arena = Find(workspace, "entity.arena");
        var player = Find(workspace, "entity.player");
        arena.SetProperty("rotation.z", 30d);
        player.SetProperty("rotation.z", 60d);

        workspace.Selection.Select(arena.Id);
        Assert.IsFalse(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignActiveRotation));

        workspace.Selection.SetSelection([arena.Id, player.Id], arena.Id);
        Assert.IsTrue(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignActiveRotation));
        Assert.IsTrue(shell.Workspace.Execute(
            NovaCommandIds.ViewportAlignActiveRotation).Success);
        // The routed command really applied the transform, not just returned Ok.
        Assert.AreEqual(30d, (double)player.GetProperty("rotation.z")!, 1e-4);

        var palette = shell.CommandPalette.Entries;
        Assert.IsTrue(palette.Any(entry =>
            entry.Id == NovaCommandIds.ViewportAlignActiveRotation));
    }

    [TestMethod]
    public void AlignToCursorMovesTheGroupCentreAndPreservesRelativeLayout()
    {
        var workspace = CreateWorkspace();
        var document = workspace.Document;
        var first = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), "First", "Entity");
        var second = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), "Second", "Entity");
        document.AddNode(document.Root, first);
        document.AddNode(document.Root, second);
        first.SetProperty("position.x", 0d);
        second.SetProperty("position.x", 6d);
        first.SetProperty("position.y", 1d);
        second.SetProperty("position.y", 3d);
        workspace.Selection.SetSelection([first.Id, second.Id], first.Id);

        var beforeOffset = TransformGizmoMath.WorldTransform(second).Position
            - TransformGizmoMath.WorldTransform(first).Position;

        var cursor = new Vector3(10f, -2f, 4f);
        Assert.IsTrue(workspace.AlignSelectionToCursor(
            cursor, "Selection to 3D Cursor").Success);

        Assert.IsTrue(SelectionBounds.TryCompute(
            [first, second], out var afterMin, out var afterMax));
        var afterCentre = new Vector3(
            (afterMin.X + afterMax.X) * 0.5f,
            (afterMin.Y + afterMax.Y) * 0.5f,
            (afterMin.Z + afterMax.Z) * 0.5f);
        Assert.AreEqual(cursor.X, afterCentre.X, 1e-4f);
        Assert.AreEqual(cursor.Y, afterCentre.Y, 1e-4f);
        Assert.AreEqual(cursor.Z, afterCentre.Z, 1e-4f);
        // Both roots moved by the same delta, so relative layout is intact.
        var afterOffset = TransformGizmoMath.WorldTransform(second).Position
            - TransformGizmoMath.WorldTransform(first).Position;
        Assert.AreEqual(beforeOffset.X, afterOffset.X, 1e-4f);
        Assert.AreEqual(beforeOffset.Y, afterOffset.Y, 1e-4f);
        Assert.AreEqual(beforeOffset.Z, afterOffset.Z, 1e-4f);

        workspace.History.Undo();
        Assert.AreEqual(0d, (double)first.GetProperty("position.x")!);
        Assert.AreEqual(6d, (double)second.GetProperty("position.x")!);
        Assert.AreEqual(1d, (double)first.GetProperty("position.y")!);
        Assert.AreEqual(3d, (double)second.GetProperty("position.y")!);
    }

    [TestMethod]
    public void AlignToCursorIsRegisteredAndRejectsAnEmptySelection()
    {
        var workspace = CreateWorkspace();
        using var shell = new EditorShellViewModel(workspace);
        var arena = Find(workspace, "entity.arena");
        arena.SetProperty("position.x", 0d);
        arena.SetProperty("position.y", 0d);
        arena.SetProperty("position.z", 0d);

        workspace.Selection.Clear();
        Assert.IsFalse(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignToCursor));
        Assert.IsFalse(workspace.AlignSelectionToCursor(
            Vector3.Zero, "Selection to 3D Cursor").Success);

        shell.Scene.CursorX = 5d;
        shell.Scene.CursorY = 2d;
        shell.Scene.CursorZ = -1d;
        workspace.Selection.Select(arena.Id);
        Assert.IsTrue(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignToCursor));
        Assert.IsTrue(shell.Workspace.Execute(
            NovaCommandIds.ViewportAlignToCursor).Success);

        // The routed command used the live viewport cursor, not a stale value.
        Assert.IsTrue(SelectionBounds.TryCompute(
            [arena], out var min, out var max));
        var centre = (min + max) * 0.5f;
        Assert.AreEqual(5f, centre.X, 1e-4f);
        Assert.AreEqual(2f, centre.Y, 1e-4f);
        Assert.AreEqual(-1f, centre.Z, 1e-4f);

        var palette = shell.CommandPalette.Entries;
        Assert.IsTrue(palette.Any(entry =>
            entry.Id == NovaCommandIds.ViewportAlignToCursor));
    }

    [TestMethod]
    public void AlignGatesUseSubtreeRootCountInsteadOfRawSelectionCount()
    {
        var workspace = CreateWorkspace();
        using var shell = new EditorShellViewModel(workspace);
        var arena = Find(workspace, "entity.arena");
        var child = SceneNodeSchema.CreateNode(
            new UiId("entity." + Guid.NewGuid().ToString("N")), "Child", "Entity");
        workspace.Document.AddNode(arena, child);

        // Parent + child are two selected ids but only one movable root.
        workspace.Selection.SetSelection([arena.Id, child.Id], arena.Id);
        Assert.AreEqual(1, workspace.SelectedSubtreeRootCount);
        Assert.IsFalse(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignXMin));
        Assert.IsFalse(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignActiveRotation));
        Assert.IsFalse(workspace.Router.CanExecute(
            NovaCommandIds.ViewportDistributeXCenters));
        Assert.IsTrue(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignToCursor));

        // Adding an independent root makes the two-root operations available.
        var player = Find(workspace, "entity.player");
        workspace.Selection.SetSelection(
            [arena.Id, child.Id, player.Id], arena.Id);
        Assert.AreEqual(2, workspace.SelectedSubtreeRootCount);
        Assert.IsTrue(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignXMin));
        Assert.IsTrue(workspace.Router.CanExecute(
            NovaCommandIds.ViewportAlignActiveRotation));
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
