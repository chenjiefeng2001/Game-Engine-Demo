using System;
using System.Collections.Generic;
using System.Linq;
using AvaloniaEditor.Hierarchy;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

[TestClass]
public sealed class HierarchyProjectionTests
{
    private sealed class TestSource : IHierarchySceneSource
    {
        public Dictionary<ulong, (ulong Parent, string Name, List<ulong> Children)> Items { get; } = new();
        public IReadOnlyList<ulong> RootEntityIds => Items.Where(i => i.Value.Parent == 0)
            .OrderBy(i => i.Key).Select(i => i.Key).ToList();
        public IReadOnlyList<ulong> ChildrenOf(ulong id) => Items.TryGetValue(id, out var item)
            ? item.Children : Array.Empty<ulong>();
        public string NameOf(ulong id) => Items.TryGetValue(id, out var item) ? item.Name : string.Empty;
        public HierarchyNodePresentation PresentationOf(ulong id) => new();
    }

    [TestMethod]
    public void ProjectionKeepsStableIdentityAndVisibility()
    {
        var source = new TestSource();
        source.Items[1] = (0, "Root", new List<ulong> { 2, 3 });
        source.Items[2] = (1, "ChildA", new List<ulong> { 4 });
        source.Items[3] = (1, "ChildB", new List<ulong>());
        source.Items[4] = (2, "Leaf", new List<ulong>());

        var expanded = HierarchyProjectionBuilder.Build(source,
            new HashSet<ulong>(), string.Empty);
        CollectionAssert.AreEqual(new ulong[] { 1, 2, 4, 3 },
            expanded.VisibleRows.Select(r => r.Identity.EntityId).ToArray());
        Assert.AreEqual(0, expanded.VisibleRows[0].Depth);
        Assert.AreEqual(2, expanded.VisibleRows[2].Depth);

        var collapsed = HierarchyProjectionBuilder.Build(source,
            new HashSet<ulong> { 1 }, string.Empty);
        CollectionAssert.AreEqual(new ulong[] { 1 },
            collapsed.VisibleRows.Select(r => r.Identity.EntityId).ToArray());
        Assert.AreEqual(false, collapsed.VisibleRows[0].IsExpanded);
    }

    [TestMethod]
    public void ProjectionFilterKeepsAncestorContext()
    {
        var source = new TestSource();
        source.Items[1] = (0, "Root", new List<ulong> { 2, 3 });
        source.Items[2] = (1, "ChildA", new List<ulong> { 4 });
        source.Items[3] = (1, "ChildB", new List<ulong>());
        source.Items[4] = (2, "Leaf", new List<ulong>());
        var projection = HierarchyProjectionBuilder.Build(source,
            new HashSet<ulong>(), "Leaf");
        CollectionAssert.AreEqual(new ulong[] { 1, 2, 4 },
            projection.VisibleRows.Select(r => r.Identity.EntityId).ToArray());
        Assert.IsTrue(projection.ContextEntityIds.Contains(1));
        Assert.IsTrue(projection.ContextEntityIds.Contains(2));
        Assert.IsFalse(projection.ContextEntityIds.Contains(3));
    }

    [TestMethod]
    public void ChangeSetUpdatesOnlyStableEntity()
    {
        var state = new HierarchyProjectionState();
        state.Apply(new[]
        {
            new HierarchyChange(HierarchyChangeKind.Added,
                new HierarchyNodeIdentity(1), "Root", 0),
            new HierarchyChange(HierarchyChangeKind.Added,
                new HierarchyNodeIdentity(2), "Child", 1)
        });
        state.SelectedIdentity = new HierarchyNodeIdentity(2);
        state.CollapsedEntityIds.Add(1);
        state.Apply(new[]
        {
            new HierarchyChange(HierarchyChangeKind.Renamed,
                new HierarchyNodeIdentity(2), "RenamedChild")
        });
        Assert.AreEqual(new HierarchyNodeIdentity(2), state.SelectedIdentity);
        Assert.IsTrue(state.CollapsedEntityIds.Contains(1));
        state.Apply(new[]
        {
            new HierarchyChange(HierarchyChangeKind.Removed,
                new HierarchyNodeIdentity(2))
        });
        Assert.IsFalse(state.CollapsedEntityIds.Contains(2));
    }
}