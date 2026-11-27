namespace Nova.UI.Core.Docking;

/// <summary>
/// One split whose committed weights differ from the applied weights. The
/// children and orientation are identical; only the ratio moved.
/// </summary>
public readonly record struct DockSplitWeightChange(
    DockNodeId SplitId,
    DockOrientation Orientation,
    double FirstWeight,
    double SecondWeight);

/// <summary>
/// One tab group whose committed active panel differs from the applied one.
/// </summary>
public readonly record struct DockTabActivationChange(
    DockNodeId GroupId,
    PanelInstanceId? ActivePanel);

/// <summary>
/// Structural difference between two committed trees: a node was added,
/// removed, replaced, re-parented, re-ordered or hidden. Such a change always
/// needs a fresh visual build.
/// </summary>
public readonly record struct DockStructuralChange(
    DockNodeId NodeId,
    string Reason);

/// <summary>
/// Difference between the applied <see cref="DockTree"/> and a newly committed
/// one. This is the decision input for
/// <c>DockWorkspaceProjector</c>: when the only differences are split weights,
/// the existing visual tree can absorb the commit in place instead of being
/// torn down and rebuilt.
///
/// The classification is deliberately conservative: anything the projector
/// cannot prove safe from the two trees alone is reported as structural.
/// </summary>
public sealed class DockTreeDiff
{
    public static DockTreeDiff Empty { get; } = new(
        Array.Empty<DockSplitWeightChange>(),
        Array.Empty<DockTabActivationChange>(),
        Array.Empty<DockStructuralChange>());

    private DockTreeDiff(
        IReadOnlyList<DockSplitWeightChange> splitWeightChanges,
        IReadOnlyList<DockTabActivationChange> tabActivationChanges,
        IReadOnlyList<DockStructuralChange> structuralChanges)
    {
        SplitWeightChanges = splitWeightChanges;
        TabActivationChanges = tabActivationChanges;
        StructuralChanges = structuralChanges;
    }

    public IReadOnlyList<DockSplitWeightChange> SplitWeightChanges { get; }

    public IReadOnlyList<DockTabActivationChange> TabActivationChanges { get; }

    public IReadOnlyList<DockStructuralChange> StructuralChanges { get; }

    public bool IsStructural => StructuralChanges.Count > 0;

    public bool HasChanges
        => SplitWeightChanges.Count > 0
           || TabActivationChanges.Count > 0
           || StructuralChanges.Count > 0;

    /// <summary>
    /// True when the visual tree only needs new split measurements: same node
    /// identities, same children, same tabs, same hidden sets and same active
    /// panels, with at least one weight actually moving.
    /// </summary>
    public bool IsSplitWeightOnly
        => !IsStructural
           && SplitWeightChanges.Count > 0
           && TabActivationChanges.Count == 0;

    /// <summary>
    /// True when the mounted projection can absorb the commit in place instead
    /// of being rebuilt: only split weights and active tabs moved.
    /// </summary>
    public bool IsInPlaceApplicable
        => !IsStructural
           && (SplitWeightChanges.Count > 0 || TabActivationChanges.Count > 0);

    /// <summary>
    /// Compares the applied tree with the committed tree. A null applied
    /// tree means nothing was ever projected, so the result is structural.
    /// </summary>
    public static DockTreeDiff Compute(DockNode? applied, DockNode? committed)
    {
        if (applied is null || committed is null)
        {
            var nodeId = (committed ?? applied)?.Id ?? default;
            return new DockTreeDiff(
                Array.Empty<DockSplitWeightChange>(),
                Array.Empty<DockTabActivationChange>(),
                new[] { new DockStructuralChange(nodeId, "tree-missing") });
        }

        var splits = new List<DockSplitWeightChange>();
        var tabs = new List<DockTabActivationChange>();
        var structural = new List<DockStructuralChange>();
        Compare(applied, committed, splits, tabs, structural);

        if (splits.Count == 0 && tabs.Count == 0 && structural.Count == 0)
            return Empty;

        return new DockTreeDiff(
            splits.AsReadOnly(),
            tabs.AsReadOnly(),
            structural.AsReadOnly());
    }

    private static void Compare(
        DockNode applied,
        DockNode committed,
        List<DockSplitWeightChange> splits,
        List<DockTabActivationChange> tabs,
        List<DockStructuralChange> structural)
    {
        if (!string.Equals(applied.Id.ToString(), committed.Id.ToString(), StringComparison.Ordinal))
        {
            structural.Add(new DockStructuralChange(committed.Id, "node-id"));
            return;
        }

        if (applied is DockSplitNode appliedSplit && committed is DockSplitNode committedSplit)
        {
            if (appliedSplit.Orientation != committedSplit.Orientation)
            {
                structural.Add(new DockStructuralChange(committedSplit.Id, "split-orientation"));
                return;
            }

            if (!WeightsEqual(appliedSplit.FirstWeight, committedSplit.FirstWeight)
                || !WeightsEqual(appliedSplit.SecondWeight, committedSplit.SecondWeight))
            {
                splits.Add(new DockSplitWeightChange(
                    committedSplit.Id,
                    committedSplit.Orientation,
                    committedSplit.FirstWeight,
                    committedSplit.SecondWeight));
            }

            if (appliedSplit.First is { } appliedFirst && committedSplit.First is { } committedFirst)
                Compare(appliedFirst, committedFirst, splits, tabs, structural);
            else if (appliedSplit.First is not null || committedSplit.First is not null)
                structural.Add(new DockStructuralChange(committedSplit.Id, "split-first-child"));

            if (appliedSplit.Second is { } appliedSecond && committedSplit.Second is { } committedSecond)
                Compare(appliedSecond, committedSecond, splits, tabs, structural);
            else if (appliedSplit.Second is not null || committedSplit.Second is not null)
                structural.Add(new DockStructuralChange(committedSplit.Id, "split-second-child"));

            return;
        }

        if (applied is DockTabGroupNode appliedGroup && committed is DockTabGroupNode committedGroup)
        {
            if (!SamePanels(appliedGroup.Panels, committedGroup.Panels))
            {
                structural.Add(new DockStructuralChange(committedGroup.Id, "group-panels"));
                return;
            }

            if (!SamePanels(appliedGroup.HiddenPanels, committedGroup.HiddenPanels))
            {
                structural.Add(new DockStructuralChange(committedGroup.Id, "group-hidden-panels"));
                return;
            }

            if (appliedGroup.ActivePanel != committedGroup.ActivePanel)
                tabs.Add(new DockTabActivationChange(committedGroup.Id, committedGroup.ActivePanel));

            return;
        }

        structural.Add(new DockStructuralChange(committed.Id, "node-kind-or-identity"));
    }

    private static bool WeightsEqual(double a, double b) => a == b;

    private static bool SamePanels(
        IReadOnlyList<PanelInstanceId> applied,
        IReadOnlyList<PanelInstanceId> committed)
    {
        if (applied.Count != committed.Count)
            return false;

        for (var i = 0; i < applied.Count; i++)
        {
            if (!string.Equals(
                    applied[i].ToString(),
                    committed[i].ToString(),
                    StringComparison.Ordinal))
                return false;
        }

        return true;
    }
}
