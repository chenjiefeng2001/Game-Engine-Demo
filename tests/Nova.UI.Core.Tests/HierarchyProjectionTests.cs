using Nova.UI.Core.Hierarchy;

namespace Nova.UI.Core.Tests;

/// <summary>
/// The outliner model is the contract behind the panel: stable-id incremental
/// updates, a flattened projection, context search with ghost ancestors, 3-zone
/// drops with cycle rejection and pure keyboard semantics.
/// </summary>
[TestClass]
public sealed class HierarchyProjectionTests
{
    [TestMethod]
    public void Flatten_walks_depth_first_in_order_and_respects_expansion()
    {
        var model = new HierarchyProjection();
        model.Upsert(Node("scene", "Scene", null, 0));
        model.Upsert(Node("entity.arena", "Arena", "scene", 0));
        model.Upsert(Node("entity.player", "Player", "entity.arena", 0));
        model.Upsert(Node("entity.enemy", "Enemy", "entity.arena", 1));
        model.Upsert(Node("entity.camera", "Camera", "scene", 1));

        // Roots start expanded, deeper nodes start collapsed.
        var rows = model.Flatten();
        CollectionAssert.AreEqual(
            new[] { "scene", "entity.arena", "entity.camera" },
            rows.Select(row => row.EntityId).ToArray());
        Assert.IsTrue(rows[0].IsExpanded);
        Assert.IsFalse(rows[1].IsExpanded);
        Assert.AreEqual(1, rows[1].Depth);

        model.SetExpanded("entity.arena", true);
        var expanded = model.Flatten();
        CollectionAssert.AreEqual(
            new[] { "scene", "entity.arena", "entity.player", "entity.enemy", "entity.camera" },
            expanded.Select(row => row.EntityId).ToArray());
        Assert.AreEqual(2, expanded[2].Depth);
        Assert.IsTrue(expanded[1].HasChildren);
    }

    [TestMethod]
    public void Upsert_renames_in_place_without_losing_expansion()
    {
        var model = new HierarchyProjection();
        model.Upsert(Node("scene", "Scene", null, 0));
        model.Upsert(Node("entity.arena", "Arena", "scene", 0));
        model.Upsert(Node("entity.player", "Player", "entity.arena", 0));
        model.SetExpanded("entity.arena", true);
        var revision = model.Revision;

        model.Upsert(Node("entity.player", "Hero", "entity.arena", 0));

        Assert.IsTrue(model.Revision > revision);
        Assert.AreEqual("Hero", model.Find("entity.player")!.Name);
        Assert.IsTrue(model.IsExpanded("entity.arena"));
        Assert.AreEqual(3, model.Count);
    }

    [TestMethod]
    public void Removing_a_node_removes_its_subtree()
    {
        var model = new HierarchyProjection();
        model.Upsert(Node("scene", "Scene", null, 0));
        model.Upsert(Node("entity.arena", "Arena", "scene", 0));
        model.Upsert(Node("entity.player", "Player", "entity.arena", 0));

        var removed = model.Remove("entity.arena");

        CollectionAssert.AreEquivalent(
            new[] { "entity.arena", "entity.player" },
            removed.ToArray());
        Assert.AreEqual(1, model.Count);
        CollectionAssert.AreEqual(
            new[] { "scene" },
            model.Flatten().Select(row => row.EntityId).ToArray());
    }

    [TestMethod]
    public void Reparenting_moves_the_node_between_orders()
    {
        var model = new HierarchyProjection();
        model.Upsert(Node("scene", "Scene", null, 0));
        model.Upsert(Node("entity.arena", "Arena", "scene", 0));
        model.Upsert(Node("entity.camera", "Camera", "scene", 1));
        model.Upsert(Node("entity.player", "Player", "entity.arena", 0));

        model.Upsert(Node("entity.player", "Player", "scene", 0));

        // Same order 0 as Arena; the projection breaks ties by id, so the
        // result is stable regardless of upsert sequence.
        CollectionAssert.AreEqual(
            new[] { "scene", "entity.arena", "entity.player", "entity.camera" },
            model.Flatten().Select(row => row.EntityId).ToArray());
        CollectionAssert.AreEqual(
            Array.Empty<string>(),
            model.ChildrenOf("entity.arena").ToArray());
    }

    [TestMethod]
    public void Search_keeps_matches_and_marks_ancestors_as_ghosts()
    {
        var model = BuildSample();

        var rows = model.Flatten(HierarchySearchQuery.Parse("player t:ent"));

        CollectionAssert.AreEqual(
            new[] { "scene", "entity.arena", "entity.player" },
            rows.Select(row => row.EntityId).ToArray());
        Assert.IsTrue(rows[0].IsAncestorGhost, "root is only a path");
        Assert.IsTrue(rows[1].IsAncestorGhost, "arena is only a path");
        Assert.IsFalse(rows[2].IsAncestorGhost, "player is the match");
        Assert.IsTrue(rows.All(row => row.IsExpanded), "search expands the path");
    }

    [TestMethod]
    public void Search_type_filter_excludes_other_types()
    {
        var model = BuildSample();

        var rows = model.Flatten(HierarchySearchQuery.Parse("t:camera"));

        CollectionAssert.AreEqual(
            new[] { "scene", "entity.camera" },
            rows.Select(row => row.EntityId).ToArray());
    }

    [TestMethod]
    public void Search_without_matches_returns_no_rows()
    {
        var model = BuildSample();

        var rows = model.Flatten(HierarchySearchQuery.Parse("does-not-exist"));

        Assert.AreEqual(0, rows.Count);
    }

    [TestMethod]
    public void Clearing_a_search_restores_the_expansion_snapshot()
    {
        var model = BuildSample();
        model.SetExpanded("entity.arena", true);
        var before = model.CaptureExpansion();

        // Search works on a temporary "expand the path" view...
        var searchRows = model.Flatten(HierarchySearchQuery.Parse("player"));
        Assert.AreEqual(3, searchRows.Count);

        // ...and clearing restores exactly what the user had open.
        model.RestoreExpansion(before);
        CollectionAssert.AreEquivalent(
            before.ExpandedIds.ToArray(),
            model.CaptureExpansion().ExpandedIds.ToArray());
        Assert.IsTrue(model.IsExpanded("entity.arena"));
        Assert.IsFalse(model.IsExpanded("entity.camera"));
    }

    [TestMethod]
    public void Expand_ancestors_reveals_an_external_selection()
    {
        var model = BuildSample();
        Assert.IsFalse(model.IsExpanded("entity.arena"));

        var changed = model.ExpandAncestors("entity.player");

        Assert.IsTrue(changed);
        Assert.IsTrue(model.IsExpanded("entity.arena"));
        Assert.IsTrue(model.Flatten().Any(row => row.EntityId == "entity.player"));
    }

    [TestMethod]
    public void Drop_zone_splits_the_row_into_25_50_25()
    {
        Assert.AreEqual(HierarchyDropZone.Before, HierarchyDrop.ZoneFor(0d, 24d));
        Assert.AreEqual(HierarchyDropZone.Before, HierarchyDrop.ZoneFor(5.9d, 24d));
        Assert.AreEqual(HierarchyDropZone.Inside, HierarchyDrop.ZoneFor(6d, 24d));
        Assert.AreEqual(HierarchyDropZone.Inside, HierarchyDrop.ZoneFor(12d, 24d));
        Assert.AreEqual(HierarchyDropZone.Inside, HierarchyDrop.ZoneFor(18d, 24d));
        Assert.AreEqual(HierarchyDropZone.After, HierarchyDrop.ZoneFor(18.1d, 24d));
        Assert.AreEqual(HierarchyDropZone.After, HierarchyDrop.ZoneFor(24d, 24d));
    }

    [TestMethod]
    public void Dropping_a_parent_into_its_own_descendant_is_rejected()
    {
        var model = BuildSample();
        var insideChild = new HierarchyDropTarget("entity.player", HierarchyDropZone.Inside);

        Assert.IsFalse(HierarchyDrop.CanDrop(model, "entity.arena", insideChild, out var reason));
        Assert.AreEqual("cycle", reason);

        // Sibling drops are fine.
        Assert.IsTrue(HierarchyDrop.CanDrop(
            model,
            "entity.arena",
            new HierarchyDropTarget("entity.camera", HierarchyDropZone.After),
            out _));

        // Self drops and root sources are rejected too.
        Assert.IsFalse(HierarchyDrop.CanDrop(
            model, "entity.arena", new HierarchyDropTarget("entity.arena", HierarchyDropZone.Inside), out var self));
        Assert.AreEqual("self-drop", self);
        Assert.IsFalse(HierarchyDrop.CanDrop(
            model, "scene", new HierarchyDropTarget("entity.arena", HierarchyDropZone.Inside), out var root));
        Assert.AreEqual("root-source", root);
    }

    [TestMethod]
    public void Drop_placement_resolves_sibling_indexes_and_inside_append()
    {
        var model = BuildSample();
        model.SetExpanded("entity.arena", true);

        var before = HierarchyDrop.Placement(
            model, new HierarchyDropTarget("entity.camera", HierarchyDropZone.Before));
        Assert.AreEqual("scene", before.ParentId);
        Assert.AreEqual(1, before.Index);

        var after = HierarchyDrop.Placement(
            model, new HierarchyDropTarget("entity.camera", HierarchyDropZone.After));
        Assert.AreEqual("scene", after.ParentId);
        Assert.AreEqual(2, after.Index);

        var inside = HierarchyDrop.Placement(
            model, new HierarchyDropTarget("entity.arena", HierarchyDropZone.Inside));
        Assert.AreEqual("entity.arena", inside.ParentId);
        Assert.AreEqual(int.MaxValue, inside.Index);
    }

    [TestMethod]
    public void Right_expands_then_enters_the_first_child()
    {
        var model = BuildSample();
        var rows = model.Flatten();
        // scene, arena, camera
        Assert.AreEqual(1, IndexOf(rows, "entity.arena"));

        var expand = HierarchyNavigation.Right(rows, 1);
        Assert.IsTrue(expand.Handled);
        Assert.AreEqual("entity.arena", expand.ExpandId);
        Assert.IsTrue(expand.Expanded);

        model.SetExpanded("entity.arena", true);
        rows = model.Flatten();
        var enter = HierarchyNavigation.Right(rows, 1);
        Assert.IsTrue(enter.Handled);
        Assert.IsNull(enter.ExpandId);
        Assert.AreEqual("entity.player", rows[enter.Index].EntityId);

        // A leaf consumes nothing.
        var leaf = HierarchyNavigation.Right(rows, IndexOf(rows, "entity.player"));
        Assert.IsFalse(leaf.Handled);
    }

    [TestMethod]
    public void Left_collapses_then_returns_to_the_parent()
    {
        var model = BuildSample();
        model.SetExpanded("entity.arena", true);
        var rows = model.Flatten();
        var arenaIndex = IndexOf(rows, "entity.arena");

        var collapse = HierarchyNavigation.Left(rows, arenaIndex);
        Assert.IsTrue(collapse.Handled);
        Assert.AreEqual("entity.arena", collapse.ExpandId);
        Assert.IsFalse(collapse.Expanded);

        var playerIndex = IndexOf(rows, "entity.player");
        var parent = HierarchyNavigation.Left(rows, playerIndex);
        Assert.IsTrue(parent.Handled);
        Assert.AreEqual(arenaIndex, parent.Index);

        // The root collapses instead of stepping out.
        var rootLeft = HierarchyNavigation.Left(rows, 0);
        Assert.IsTrue(rootLeft.Handled);
        Assert.AreEqual("scene", rootLeft.ExpandId);
    }

    [TestMethod]
    public void Range_and_toggle_preserve_row_order()
    {
        var model = BuildSample();
        model.SetExpanded("entity.arena", true);
        var rows = model.Flatten();

        var range = HierarchyNavigation.Range(rows, 1, 3);
        CollectionAssert.AreEqual(
            new[] { "entity.arena", "entity.player", "entity.enemy" },
            range.ToArray());

        var selection = new List<string> { "entity.arena", "entity.player" };
        CollectionAssert.AreEqual(
            new[] { "entity.arena" },
            HierarchyNavigation.Toggle(rows, selection, "entity.player").ToArray());
        CollectionAssert.AreEqual(
            new[] { "entity.arena", "entity.player", "entity.camera" },
            HierarchyNavigation.Toggle(rows, selection, "entity.camera").ToArray());
    }

    private static HierarchyProjection BuildSample()
    {
        var model = new HierarchyProjection();
        model.Upsert(Node("scene", "Sample Scene", null, 0, "Scene"));
        model.Upsert(Node("entity.arena", "Arena", "scene", 0));
        model.Upsert(Node("entity.player", "Player", "entity.arena", 0));
        model.Upsert(Node("entity.enemy", "Enemy", "entity.arena", 1));
        model.Upsert(Node("entity.camera", "Main Camera", "scene", 1, "Camera"));
        return model;
    }

    private static HierarchyNodeRecord Node(
        string id, string name, string? parent, int order, string type = "Entity")
        => new(id, name, type, parent, order);

    private static int IndexOf(IReadOnlyList<HierarchyEntry> rows, string id)
    {
        for (var i = 0; i < rows.Count; i++)
        {
            if (rows[i].EntityId == id)
                return i;
        }

        return -1;
    }
}
