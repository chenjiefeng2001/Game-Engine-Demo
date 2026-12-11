using Avalonia.Automation;
using Avalonia.Controls;
using Nova.Editor.Services;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.UI;
using Nova.UI.Core.Hierarchy;
using Nova.UI.Core.Tokens;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// Outliner contract: flattened projection, incremental refresh, context search
/// with ghost ancestors, 3-zone drops with cycle rejection, rename/move through
/// the undo stack and tree keyboard navigation.
/// </summary>
[TestClass]
public sealed class HierarchyPanelTests
{
    [TestMethod]
    public void Panel_projects_the_sample_scene_as_rows_with_a_24_dip_token_height()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;

        Assert.AreEqual(6, panel.TotalCount);
        CollectionAssert.AreEqual(
            new[] { "scene.root", "entity.arena", "entity.player", "entity.enemy", "entity.key-light", "entity.main-camera" },
            panel.Rows.Select(row => row.Id).ToArray());

        Assert.AreEqual(24d, NovaTokens.Dark.GetNumber(TokenKeys.OutlinerRowHeight), 1e-9);
        Assert.AreEqual(24d, HierarchyRowViewModel.RowHeight, 1e-9);
        Assert.AreEqual(1, panel.Rows[1].Depth);
        Assert.IsTrue(panel.Rows[0].IsExpanded, "the scene root starts expanded");
        Assert.IsFalse(panel.Rows[1].HasChildren);
    }

    [TestMethod]
    public void External_selection_selects_the_row_and_expands_ancestors()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;

        // Add a grandchild under Arena, then select it from "outside" (viewport).
        fixture.ViewModel.Workspace.Selection.Select(new UiId("entity.arena"));
        fixture.ViewModel.AddNodeCommand.Execute(null);
        var childId = fixture.ViewModel.Workspace.Selection.SelectedId!.Value.Value;
        Assert.IsTrue(panel.Rows.Any(row => row.Id == childId), "the new child is projected");

        fixture.ViewModel.Workspace.Selection.Select(new UiId("scene.root"));
        panel.Rows[1].IsExpanded = false; // simulate a user collapse

        fixture.ViewModel.Workspace.Selection.Select(new UiId(childId));

        Assert.AreEqual(childId, panel.PrimarySelection);
        var row = panel.Rows.Single(candidate => candidate.Id == childId);
        Assert.AreEqual(2, row.Depth);
        Assert.IsTrue(row.IsSelected);
    }

    [TestMethod]
    public void Invert_selection_flips_visible_rows_and_clears_the_workspace_when_empty()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var selection = fixture.ViewModel.Workspace.Selection;

        selection.Select(new UiId("entity.player"));
        panel.InvertSelection();

        var inverted = selection.SelectedIds.Select(id => id.Value).ToArray();
        CollectionAssert.AreEquivalent(
            new[]
        {
            "scene.root", "entity.arena", "entity.enemy",
            "entity.key-light", "entity.main-camera",
        }, inverted);
        Assert.IsFalse(selection.SelectedIds.Any(id => id.Value == "entity.player"));

        // A second inversion restores the single original selection.
        panel.InvertSelection();
        Assert.AreEqual("entity.player", selection.SelectedId!.Value.Value);
        Assert.AreEqual(1, selection.SelectedIds.Count);

        // Select-all followed by invert leaves nothing selected, and the
        // workspace must observe that clear instead of keeping stale ids.
        panel.SelectAll();
        Assert.AreEqual(panel.Rows.Count, selection.SelectedIds.Count);
        panel.InvertSelection();
        Assert.IsNull(selection.SelectedId);
        Assert.AreEqual(0, selection.SelectedIds.Count);
        Assert.IsFalse(panel.Rows.Any(row => row.IsSelected));
    }

    [TestMethod]
    public void SetActive_moves_only_the_primary_inside_a_multi_selection()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var selection = fixture.ViewModel.Workspace.Selection;

        panel.SetSelectionFromView(
            new[] { "entity.player", "entity.enemy" }, "entity.player");
        Assert.AreEqual("entity.player", panel.PrimarySelection);
        Assert.IsTrue(panel.Rows.Single(row => row.Id == "entity.player").IsActive);

        panel.SetActive("entity.enemy");

        Assert.AreEqual("entity.enemy", panel.PrimarySelection);
        Assert.AreEqual("entity.enemy", selection.SelectedId!.Value.Value);
        // Membership is preserved; only the active row changed.
        CollectionAssert.AreEquivalent(
            new[] { "entity.player", "entity.enemy" },
            selection.SelectedIds.Select(id => id.Value).ToArray());
        Assert.IsTrue(panel.Rows.Single(row => row.Id == "entity.enemy").IsActive);
        Assert.IsFalse(panel.Rows.Single(row => row.Id == "entity.player").IsActive);
        Assert.IsTrue(panel.Rows.Single(row => row.Id == "entity.player").IsSelected);
        Assert.AreEqual(
            1, panel.Rows.Count(row => row.IsActive),
            "a multi-selection has exactly one active row");

        // Re-activating the current active object changes nothing.
        panel.SetActive("entity.enemy");
        Assert.AreEqual("entity.enemy", panel.PrimarySelection);
        Assert.AreEqual(2, selection.SelectedIds.Count);
    }

    [TestMethod]
    public void SetActive_on_an_unselected_row_selects_only_it()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var selection = fixture.ViewModel.Workspace.Selection;

        panel.SetSelectionFromView(
            new[] { "entity.player", "entity.enemy" }, "entity.player");
        panel.SetActive("entity.arena");

        Assert.AreEqual("entity.arena", panel.PrimarySelection);
        Assert.AreEqual("entity.arena", selection.SelectedId!.Value.Value);
        Assert.AreEqual(1, selection.SelectedIds.Count);
        Assert.IsTrue(panel.Rows.Single(row => row.Id == "entity.arena").IsActive);
        Assert.AreEqual(1, panel.Rows.Count(row => row.IsActive));

        // Blank ids never invent a selection.
        panel.SetActive(" ");
        Assert.AreEqual("entity.arena", panel.PrimarySelection);
        Assert.AreEqual(1, selection.SelectedIds.Count);
    }

    [TestMethod]
    public void Panel_constructs_with_the_row_context_menu_template()
    {
        using var fixture = new Fixture();
        using var view = new HierarchyPanelView(fixture.ViewModel);

        Assert.IsNotNull(view.FindControl<ListBox>("HierarchyTree"));
    }

    [TestMethod]
    public void Incremental_upsert_does_not_rebuild_the_visible_rows()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var playerRow = panel.Rows.Single(row => row.Id == "entity.player");

        fixture.ViewModel.Workspace.RenameNode(new UiId("entity.player"), "Hero");

        var updated = panel.Rows.Single(row => row.Id == "entity.player");
        Assert.AreSame(playerRow, updated, "rows are reconciled by stable id");
        Assert.AreEqual("Hero", updated.Name);
        Assert.AreEqual(6, panel.Rows.Count);
    }

    [TestMethod]
    public void Search_shows_ghost_ancestors_and_restores_the_expansion_snapshot()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var before = panel.Rows.Select(row => row.Id).ToArray();

        panel.SearchText = "main t:camera";

        Assert.IsTrue(panel.HasSearch);
        CollectionAssert.AreEqual(
            new[] { "scene.root", "entity.main-camera" },
            panel.Rows.Select(row => row.Id).ToArray());
        Assert.IsTrue(panel.Rows[0].IsAncestorGhost);
        Assert.IsFalse(panel.Rows[1].IsAncestorGhost);

        panel.SearchText = string.Empty;

        Assert.IsFalse(panel.HasSearch);
        CollectionAssert.AreEqual(before, panel.Rows.Select(row => row.Id).ToArray());
    }

    [TestMethod]
    public void Search_that_leaves_one_match_selects_it()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;

        panel.SearchText = "key light";

        // The scene root is only a ghost path; exactly one node matched.
        Assert.AreEqual(1, panel.Rows.Count(row => !row.IsAncestorGhost));
        Assert.AreEqual(2, panel.VisibleCount);
        Assert.AreEqual("entity.key-light", panel.PrimarySelection);
    }

    [TestMethod]
    public void Three_zone_drop_reparents_through_the_undo_stack()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var document = fixture.ViewModel.Workspace.Document;

        var parent = panel.Drop("entity.player", "entity.arena", HierarchyDropZone.Inside);

        Assert.AreEqual("entity.arena", parent);
        Assert.AreSame(document.Find(new UiId("entity.arena")), document.Find(new UiId("entity.player"))!.Parent);

        fixture.ViewModel.Workspace.History.Undo();
        Assert.AreSame(document.Root, document.Find(new UiId("entity.player"))!.Parent);
    }

    [TestMethod]
    public void Dropping_a_parent_into_its_own_descendant_is_rejected()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;

        fixture.ViewModel.Workspace.Selection.Select(new UiId("entity.arena"));
        fixture.ViewModel.AddNodeCommand.Execute(null);
        var childId = fixture.ViewModel.Workspace.Selection.SelectedId!.Value.Value;
        var document = fixture.ViewModel.Workspace.Document;
        var before = document.Find(new UiId(childId))!.Parent;

        Assert.IsFalse(panel.CanDrop("entity.arena", childId, HierarchyDropZone.Inside));
        Assert.IsNull(panel.Drop("entity.arena", childId, HierarchyDropZone.Inside));
        Assert.AreSame(before, document.Find(new UiId(childId))!.Parent);
    }

    [TestMethod]
    public void Delete_selection_goes_through_history_and_restores_on_undo()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var document = fixture.ViewModel.Workspace.Document;

        panel.SelectOnly("entity.player");
        panel.DeleteSelection();

        Assert.IsFalse(document.Contains(new UiId("entity.player")));
        Assert.IsFalse(panel.Rows.Any(row => row.Id == "entity.player"));

        fixture.ViewModel.Workspace.History.Undo();
        Assert.IsTrue(document.Contains(new UiId("entity.player")));
        Assert.IsTrue(panel.Rows.Any(row => row.Id == "entity.player"));
    }

    [TestMethod]
    public void Inline_rename_commits_through_history()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var row = panel.Rows.Single(candidate => candidate.Id == "entity.enemy");

        panel.BeginRename(row);
        Assert.IsTrue(row.IsEditing);
        Assert.AreEqual("Enemy", row.EditName);

        row.EditName = "Boss";
        Assert.IsTrue(panel.CommitRename(row));
        Assert.IsFalse(row.IsEditing);
        Assert.AreEqual("Boss", fixture.ViewModel.Workspace.Document.Find(new UiId("entity.enemy"))!.Name);

        fixture.ViewModel.Workspace.History.Undo();
        Assert.AreEqual("Enemy", panel.Rows.Single(candidate => candidate.Id == "entity.enemy").Name);
    }

    [TestMethod]
    public void Tree_keys_expand_enter_and_return_to_the_parent()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;

        fixture.ViewModel.Workspace.Selection.Select(new UiId("entity.arena"));
        fixture.ViewModel.AddNodeCommand.Execute(null);
        var childId = fixture.ViewModel.Workspace.Selection.SelectedId!.Value.Value;

        var arenaIndex = panel.IndexOf("entity.arena");
        var childRow = panel.Rows.Single(row => row.Id == childId);
        childRow.IsExpanded = false;

        // ← collapses Arena (expanded by the selection sync), → expands it again.
        var collapsed = panel.CollapseOrParent(panel.IndexOf("entity.arena"));
        Assert.AreEqual(arenaIndex, collapsed);
        Assert.IsFalse(panel.Rows[arenaIndex].IsExpanded);

        var expanded = panel.ExpandOrEnter(arenaIndex);
        Assert.IsTrue(panel.Rows[arenaIndex].IsExpanded);
        Assert.AreEqual(arenaIndex, expanded, "expanding keeps the selection on the parent");

        var entered = panel.ExpandOrEnter(arenaIndex);
        Assert.AreEqual(childId, panel.Rows[entered].Id, "→ then enters the first child");
        Assert.AreEqual(arenaIndex, panel.CollapseOrParent(entered), "← returns to the parent row");
    }

    [TestMethod]
    public void Editor_only_eye_and_lock_are_filters_not_document_state()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var row = panel.Rows.Single(candidate => candidate.Id == "entity.key-light");

        panel.ToggleVisibility(row);
        Assert.IsTrue(panel.IsHidden("entity.key-light"));
        Assert.IsFalse(row.IsVisible);
        Assert.IsTrue(row.RowOpacity < 1d);
        Assert.AreEqual("entity.key-light", fixture.ViewModel.Workspace.Document.Find(new UiId("entity.key-light"))!.Id.Value);

        // The flag is real projection state: a fresh panel reads it back.
        using (var second = new HierarchyPanelViewModel(fixture.ViewModel))
        {
            Assert.IsTrue(second.IsHidden("entity.key-light"));
            Assert.IsFalse(second.Rows.Single(candidate => candidate.Id == "entity.key-light").IsVisible);
        }

        panel.ToggleVisibility(row);
        Assert.IsTrue(row.IsVisible);

        panel.ToggleLock(row);
        Assert.IsTrue(row.IsLocked);
        Assert.IsTrue(fixture.ViewModel.Workspace.UiState.Get(
            new UiId(HierarchyUiKeys.LockUiId("entity.key-light")),
            HierarchyUiKeys.ValueKey) is true);
        panel.ToggleLock(row);
        Assert.IsFalse(row.IsLocked);
    }

    [TestMethod]
    public void Rows_expose_dynamic_automation_names_with_depth_and_expansion()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var root = panel.Rows[0];

        Assert.AreEqual(
            "Sample Scene, Scene, depth 0, expanded",
            root.AutomationName);

        var leaf = panel.Rows.Single(row => row.Id == "entity.main-camera");
        Assert.AreEqual("Main Camera, Camera, depth 1", leaf.AutomationName);
    }

    [TestMethod]
    public void Row_affordances_publish_stateful_screen_reader_labels()
    {
        using var fixture = new Fixture();
        var panel = fixture.ViewModel.Hierarchy;
        var root = panel.Rows[0];

        Assert.AreEqual("Collapse", root.ExpandToolTip);
        Assert.AreEqual("Hide in outliner", root.EyeToolTip);
        Assert.AreEqual("Lock drag", root.LockToolTip);
        Assert.AreEqual("Sample Scene, Scene, depth 0, expanded", root.AutomationName);

        root.IsExpanded = false;
        Assert.AreEqual("Expand", root.ExpandToolTip);
        Assert.AreEqual("Sample Scene, Scene, depth 0, collapsed", root.AutomationName);

        root.IsVisible = false;
        Assert.AreEqual("Show in outliner", root.EyeToolTip);

        root.IsLocked = true;
        Assert.AreEqual("Unlock drag", root.LockToolTip);
    }

    [TestMethod]
    public void Panel_view_hosts_the_multi_column_outliner()
    {
        using var fixture = new Fixture();
        using var view = new HierarchyPanelView(fixture.ViewModel);

        var tree = view.FindControl<ListBox>("HierarchyTree");
        Assert.IsNotNull(tree);
        Assert.AreEqual("nova.hierarchy.tree", AutomationProperties.GetAutomationId(tree));
        Assert.AreEqual(SelectionMode.Multiple, tree.SelectionMode);
        Assert.IsNotNull(tree.ItemsPanel);
        Assert.IsInstanceOfType(tree.ItemsPanel!.Build(), typeof(VirtualizingStackPanel));

        var search = view.FindControl<Nova.UI.Controls.NovaTextField>("HierarchySearchBox");
        Assert.IsNotNull(search);
        Assert.AreEqual("nova.hierarchy.tree", AutomationProperties.GetAutomationId(tree));

        var footer = view.FindControl<TextBlock>("HierarchyFooterText");
        Assert.IsNotNull(footer);
        Assert.IsTrue(footer.Text!.Contains("6 total", StringComparison.Ordinal));
    }



    private sealed class Fixture : IDisposable
    {
        public Fixture()
        {
            var path = Path.Combine(
                Path.GetTempPath(), $"nova-hierarchy-{Guid.NewGuid():N}.json");
            ViewModel = new EditorShellViewModel(EditorWorkspace.CreateSample(path));
        }

        public EditorShellViewModel ViewModel { get; }

        public void Dispose() => ViewModel.Hierarchy.Dispose();
    }
}
