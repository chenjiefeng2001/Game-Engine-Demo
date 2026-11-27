using System;
using System.Collections.Generic;
using AvaloniaEditor.Hierarchy;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

[TestClass]
public sealed class HierarchySelectionTests
{
    [TestMethod]
    public void SingleToggleAndRangeUseSceneIds()
    {
        var selection = new HierarchySelectionService();
        var order = new List<ulong> { 1, 2, 3, 4 };
        selection.SelectSingle(2);
        Assert.AreEqual(2UL, selection.PrimaryEntityId);
        selection.Toggle(4);
        Assert.IsTrue(selection.IsSelected(2));
        Assert.IsTrue(selection.IsSelected(4));
        selection.SelectSingle(2);
        selection.SelectRange(order, 1);
        CollectionAssert.AreEqual(new ulong[] { 1, 2 }, selection.SelectedEntityIds.OrderBy(x => x).ToList());
        Assert.AreEqual(1UL, selection.PrimaryEntityId);
        Assert.AreEqual(2UL, selection.AnchorEntityId);
    }

    [TestMethod]
    public void SelectAllAndClearAndFilterReconcile()
    {
        var selection = new HierarchySelectionService();
        selection.SelectAll(new ulong[] { 1, 2, 3 });
        Assert.AreEqual(3, selection.SelectedEntityIds.Count);
        selection.ReconcileVisible(new HashSet<ulong> { 2, 3 });
        Assert.IsFalse(selection.IsSelected(1));
        Assert.AreEqual(2UL, selection.PrimaryEntityId);
        selection.Clear();
        Assert.AreEqual(0, selection.SelectedEntityIds.Count);
        Assert.AreEqual(0UL, selection.PrimaryEntityId);
    }

    [TestMethod]
    public void AddPreservesExistingSelectionAndMovesPrimary()
    {
        var selection = new HierarchySelectionService();
        selection.SelectSingle(1);
        selection.Add(3);
        Assert.AreEqual(2, selection.SelectedEntityIds.Count);
        Assert.AreEqual(3UL, selection.PrimaryEntityId);
        selection.Add(3);
        Assert.AreEqual(2, selection.SelectedEntityIds.Count);
        Assert.AreEqual(3UL, selection.PrimaryEntityId);
    }

    [TestMethod]
    public void RemoveKeepsPrimaryWhenAnotherEntityRemains()
    {
        var selection = new HierarchySelectionService();
        selection.SelectAll(new ulong[] { 2, 5, 9 });
        selection.SetPrimary(5);
        selection.SetAnchor(9);
        selection.Remove(5);
        Assert.IsFalse(selection.IsSelected(5));
        Assert.AreEqual(2UL, selection.PrimaryEntityId);
        Assert.AreEqual(9UL, selection.AnchorEntityId);
        selection.Remove(9);
        Assert.AreEqual(2UL, selection.PrimaryEntityId);
        Assert.AreEqual(2UL, selection.AnchorEntityId);
    }

    [TestMethod]
    public void ToggleRemovalRepairsAnchor()
    {
        var selection = new HierarchySelectionService();
        selection.SelectSingle(7);
        selection.Toggle(7);
        Assert.AreEqual(0, selection.SelectedEntityIds.Count);
        Assert.AreEqual(0UL, selection.PrimaryEntityId);
        Assert.AreEqual(0UL, selection.AnchorEntityId);
    }

    [TestMethod]
    public void ChangedFiresOncePerRealMutationOnly()
    {
        var selection = new HierarchySelectionService();
        int changes = 0;
        selection.Changed += () => changes++;
        selection.SelectSingle(1);
        Assert.AreEqual(1, changes);
        selection.Add(1);
        Assert.AreEqual(1, changes);
        selection.Add(2);
        Assert.AreEqual(2, changes);
        selection.SetPrimary(2);
        Assert.AreEqual(2, changes);
        selection.SetAnchor(1);
        Assert.AreEqual(3, changes);
        selection.Clear();
        Assert.AreEqual(4, changes);
        selection.Clear();
        Assert.AreEqual(4, changes);
    }

    [TestMethod]
    public void OrderedEntityIdsAndPrimaryFallbackAreDeterministic()
    {
        var selection = new HierarchySelectionService();
        selection.SelectAll(new ulong[] { 9, 2, 5 });
        CollectionAssert.AreEqual(new ulong[] { 2, 5, 9 }, selection.OrderedEntityIds.ToArray());
        selection.SetPrimary(42);
        Assert.AreEqual(2UL, selection.PrimaryEntityId);
        selection.SetAnchor(42);
        Assert.AreEqual(2UL, selection.AnchorEntityId);
        selection.ReconcileVisible(new HashSet<ulong> { 5, 9 });
        Assert.AreEqual(5UL, selection.PrimaryEntityId);
        Assert.AreEqual(5UL, selection.AnchorEntityId);
    }
}