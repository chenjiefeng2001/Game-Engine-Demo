using Nova.Editor.Services;
using Nova.Editor.Views.ViewModels;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// F4 finalization on the post-refactor Nova editor. The legacy bridge boundary
/// does not exist here (the scene model is managed), so the same contracts are
/// enforced at the managed coercion and selection projections instead.
/// </summary>
[TestClass]
public sealed class F4FinalizationTests
{
    private string _layoutPath = null!;

    [TestInitialize]
    public void Setup()
        => _layoutPath = Path.Combine(
            Path.GetTempPath(), "nova-f4-" + Guid.NewGuid().ToString("N") + ".json");

    [TestMethod]
    public void F4_1_text_property_boundary_keeps_null_empty_and_whitespace_apart()
    {
        var workspace = EditorWorkspace.CreateSample(_layoutPath);
        var viewModel = new EditorShellViewModel(workspace);
        var selected = viewModel.SelectedNode;
        Assert.IsNotNull(selected, "the sample workspace selects its first entity");

        var node = selected!.Node;
        var id = selected.Id;
        var nodeType = selected.Type;
        Assert.AreEqual("Entity", nodeType);
        Assert.AreEqual("sprites/arena.png", node.GetProperty("sprite.asset"));

        // null is "not provided": reject it and leave the model untouched.
        var canUndoBefore = workspace.History.CanUndo;
        var nullResult = workspace.TryEditProperty(id, "sprite.asset", null);
        Assert.IsFalse(nullResult.Success, "null must not be coerced to an empty value");
        StringAssert.Contains(nullResult.Message ?? string.Empty, "requires a value");
        Assert.AreEqual("sprites/arena.png", node.GetProperty("sprite.asset"));
        Assert.AreEqual(canUndoBefore, workspace.History.CanUndo,
            "a rejected null write must not open a history entry");

        // Empty is not a valid asset reference; the shared validator rejects it.
        var empty = workspace.TryEditProperty(id, "sprite.asset", string.Empty);
        Assert.IsFalse(empty.Success);
        StringAssert.Contains(empty.Message ?? string.Empty, "asset path");
        Assert.AreEqual("sprites/arena.png", node.GetProperty("sprite.asset"));

        // Whitespace normalizes to empty and is rejected the same way.
        var whitespace = workspace.TryEditProperty(id, "sprite.asset", "  ");
        Assert.IsFalse(whitespace.Success);
        Assert.AreEqual("sprites/arena.png", node.GetProperty("sprite.asset"));

        // A valid value round-trips and a repeated commit is a no-op.
        var valid = workspace.TryEditProperty(id, "sprite.asset", "sprites/f4.png");
        Assert.IsTrue(valid.Success, valid.Message);
        Assert.AreEqual("sprites/f4.png", node.GetProperty("sprite.asset"));

        var repeated = workspace.TryEditProperty(id, "sprite.asset", "sprites/f4.png");
        Assert.IsTrue(repeated.Success);
        Assert.AreEqual("unchanged", repeated.Message,
            "a repeated commit must not create another history entry");

        // Invalid input is rejected without a silent conversion.
        var tooLong = workspace.TryEditProperty(id, "sprite.asset", new string('x', 513));
        Assert.IsFalse(tooLong.Success);
        Assert.AreEqual("sprites/f4.png", node.GetProperty("sprite.asset"));

        // Undo restores the previous real value; the rejected writes never entered.
        Assert.IsTrue(workspace.History.CanUndo);
        workspace.History.Undo();
        Assert.AreEqual("sprites/arena.png", node.GetProperty("sprite.asset"));
    }

    [TestMethod]
    public void F4_2_selection_count_tracks_live_nodes_across_the_edit_lifecycle()
    {
        var workspace = EditorWorkspace.CreateSample(_layoutPath);
        var viewModel = new EditorShellViewModel(
            workspace, static () => Task.FromResult(UnsavedSceneDecision.Discard));
        var hierarchy = viewModel.Hierarchy;

        Assert.AreEqual(1, hierarchy.SelectedCount);
        Assert.AreEqual(1, hierarchy.SelectedIds.Count);
        Assert.IsTrue(hierarchy.SelectedIds.All(IsLive));

        // Create selects exactly the new entity and the footer/count follows.
        viewModel.AddNodeCommand.Execute(null);
        Assert.IsNotNull(viewModel.SelectedNode);
        Assert.AreEqual(viewModel.SelectedNode!.Id.Value, hierarchy.PrimarySelection);
        Assert.AreEqual(1, hierarchy.SelectedCount);
        Assert.IsTrue(hierarchy.SelectedIds.All(IsLive));

        // Multi-selection stays an exact projection of the local set.
        hierarchy.SelectAll();
        var visible = hierarchy.VisibleCount;
        Assert.AreEqual(visible, hierarchy.SelectedCount);
        Assert.IsTrue(hierarchy.SelectedCount > 1);

        hierarchy.ToggleAt(0);
        Assert.AreEqual(visible - 1, hierarchy.SelectedCount);
        Assert.AreEqual(hierarchy.SelectedIds.Count, hierarchy.SelectedCount);
        Assert.IsTrue(hierarchy.SelectedIds.All(IsLive));

        // Delete the primary entity: no deleted id may survive in the count.
        var primary = hierarchy.PrimarySelection;
        Assert.IsNotNull(primary);
        viewModel.DeleteNodeCommand.Execute(null);
        Assert.IsTrue(hierarchy.SelectedIds.All(IsLive),
            "a deleted node must be pruned before the footer publishes");
        Assert.AreEqual(hierarchy.SelectedIds.Count, hierarchy.SelectedCount);

        // Undo/redo and a scene reload keep the same invariant.
        viewModel.UndoCommand.Execute(null);
        Assert.IsTrue(hierarchy.SelectedIds.All(IsLive));
        Assert.AreEqual(hierarchy.SelectedIds.Count, hierarchy.SelectedCount);

        viewModel.RedoCommand.Execute(null);
        Assert.IsTrue(hierarchy.SelectedIds.All(IsLive));
        Assert.AreEqual(hierarchy.SelectedIds.Count, hierarchy.SelectedCount);

        viewModel.OpenMainSceneCommand.Execute(null);
        Assert.IsTrue(hierarchy.SelectedIds.All(IsLive));
        Assert.AreEqual(hierarchy.SelectedIds.Count, hierarchy.SelectedCount);

        // Selecting an existing row again publishes one, not a stale sum.
        if (hierarchy.Rows.Count > 0)
        {
            hierarchy.SelectOnly(hierarchy.Rows[0].Id);
            Assert.AreEqual(1, hierarchy.SelectedCount);
            Assert.AreEqual(hierarchy.Rows[0].Id, hierarchy.PrimarySelection);
        }

        bool IsLive(string id) => hierarchy.Rows.Any(row => row.Id == id)
                                  && workspace.Document.Find(new Nova.UI.UiId(id)) is not null;
    }
}
