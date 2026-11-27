using Nova.UI.Core.Docking;

namespace Nova.UI.Core.Tests;

/// <summary>
/// The diff decides whether a dock commit can be absorbed by the mounted
/// projection (split weights / tab activation only) or needs a rebuild. These
/// tests pin the conservative classification: anything the projector cannot
/// prove safe from the two trees alone must read as structural.
/// </summary>
[TestClass]
public sealed class DockTreeDiffTests
{
    private static readonly DockNodeId MainSplit = new("dock.main");
    private static readonly DockNodeId CenterSplit = new("dock.split.center");
    private static readonly DockNodeId BottomGroup = new("dock.tabs.bottom");

    [TestMethod]
    public void Identical_trees_produce_no_changes()
    {
        var tree = DockTree.CreateDefault();

        var diff = DockTreeDiff.Compute(tree.Root, tree.Root);

        Assert.IsFalse(diff.HasChanges);
        Assert.IsFalse(diff.IsStructural);
        Assert.IsFalse(diff.IsSplitWeightOnly);
        Assert.IsFalse(diff.IsInPlaceApplicable);
    }

    [TestMethod]
    public void Split_weight_change_is_split_weight_only()
    {
        var tree = DockTree.CreateDefault();
        var resized = tree.ResizeSplit(MainSplit, 0.38d, 0.62d);

        Assert.IsTrue(resized.Success, resized.Diagnostic);
        var diff = DockTreeDiff.Compute(tree.Root, resized.Tree!.Root);

        Assert.IsFalse(diff.IsStructural);
        Assert.IsTrue(diff.IsSplitWeightOnly);
        Assert.IsTrue(diff.IsInPlaceApplicable);
        Assert.AreEqual(1, diff.SplitWeightChanges.Count);
        Assert.AreEqual(MainSplit, diff.SplitWeightChanges[0].SplitId);
        Assert.AreEqual(0.38d, diff.SplitWeightChanges[0].FirstWeight, 1e-9);
        Assert.AreEqual(0.62d, diff.SplitWeightChanges[0].SecondWeight, 1e-9);
        Assert.AreEqual(0, diff.TabActivationChanges.Count);
    }

    [TestMethod]
    public void Nested_split_weight_change_is_split_weight_only()
    {
        var tree = DockTree.CreateDefault();
        var resized = tree.ResizeSplit(CenterSplit, 0.875d, 0.125d);

        var diff = DockTreeDiff.Compute(tree.Root, resized.Tree!.Root);

        Assert.IsTrue(diff.IsSplitWeightOnly);
        Assert.AreEqual(1, diff.SplitWeightChanges.Count);
        Assert.AreEqual(CenterSplit, diff.SplitWeightChanges[0].SplitId);
        Assert.AreEqual(DockOrientation.Vertical, diff.SplitWeightChanges[0].Orientation);
    }

    [TestMethod]
    public void Tab_activation_change_is_in_place_applicable_but_not_split_weight_only()
    {
        var tree = DockTree.CreateDefault();
        var activated = tree.ActivateTab(BottomGroup, DockPanelIds.Assets);

        var diff = DockTreeDiff.Compute(tree.Root, activated.Tree!.Root);

        Assert.IsFalse(diff.IsStructural);
        Assert.IsFalse(diff.IsSplitWeightOnly);
        Assert.IsTrue(diff.IsInPlaceApplicable);
        Assert.AreEqual(1, diff.TabActivationChanges.Count);
        Assert.AreEqual(BottomGroup, diff.TabActivationChanges[0].GroupId);
        Assert.AreEqual(DockPanelIds.Assets, diff.TabActivationChanges[0].ActivePanel);
        Assert.AreEqual(0, diff.SplitWeightChanges.Count);
    }

    [TestMethod]
    public void Hidden_panel_change_is_structural()
    {
        var tree = DockTree.CreateDefault();
        var hidden = tree.HidePanel(DockPanelIds.Console);

        Assert.IsTrue(hidden.Success, hidden.Diagnostic);
        var diff = DockTreeDiff.Compute(tree.Root, hidden.Tree!.Root);

        Assert.IsTrue(diff.IsStructural);
        Assert.IsFalse(diff.IsInPlaceApplicable);
        StringAssert.StartsWith(diff.StructuralChanges[0].Reason, "group-hidden-panels");
    }

    [TestMethod]
    public void Shown_panel_change_is_structural()
    {
        var tree = DockTree.CreateDefault();
        var hidden = tree.HidePanel(DockPanelIds.Console).Tree!;
        var shown = hidden.ShowPanel(DockPanelIds.Console).Tree!;

        var diff = DockTreeDiff.Compute(hidden.Root, shown.Root);

        Assert.IsTrue(diff.IsStructural);
        Assert.IsFalse(diff.IsInPlaceApplicable);
    }

    [TestMethod]
    public void Panel_reorder_inside_a_group_is_structural()
    {
        var tree = DockTree.CreateDefault();
        var moved = tree.MovePanel(
            DockPanelIds.Assets,
            new DockTarget.Center(BottomGroup, 0));

        Assert.IsTrue(moved.Success, moved.Diagnostic);
        var diff = DockTreeDiff.Compute(tree.Root, moved.Tree!.Root);

        Assert.IsTrue(diff.IsStructural);
        Assert.IsFalse(diff.IsInPlaceApplicable);
    }

    [TestMethod]
    public void Split_weight_change_across_two_commits_accumulates_one_entry_each()
    {
        var first = DockTree.CreateDefault();
        var second = first.ResizeSplit(MainSplit, 0.5d, 0.5d).Tree!;
        var third = second.ResizeSplit(CenterSplit, 0.5d, 0.5d).Tree!;

        var diff = DockTreeDiff.Compute(first.Root, third.Root);

        Assert.IsTrue(diff.IsSplitWeightOnly);
        Assert.AreEqual(2, diff.SplitWeightChanges.Count);
    }

    [TestMethod]
    public void Missing_trees_are_structural()
    {
        var tree = DockTree.CreateDefault();

        Assert.IsTrue(DockTreeDiff.Compute(null, tree.Root).IsStructural);
        Assert.IsTrue(DockTreeDiff.Compute(tree.Root, null).IsStructural);
        Assert.IsTrue(DockTreeDiff.Compute(null, null).IsStructural);
    }
}
