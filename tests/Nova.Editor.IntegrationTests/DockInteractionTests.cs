using System.Reflection;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using Nova.Editor.Services;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Docking;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class DockInteractionTests
{
    private static readonly DockNodeId MainSplit = new("dock.main");
    private static readonly DockNodeId CenterSplit = new("dock.split.center");
    private static readonly DockNodeId BottomGroup = new("dock.tabs.bottom");
    private const int FivePanels = 5;

    [TestMethod]
    public void Splitter_drag_previews_without_commit_and_commits_once_on_release()
    {
        var viewModel = CreateViewModel();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);
        var stateChanges = 0;
        dock.StateChanged += (_, _) => stateChanges++;

        var grid = Require<Grid>(dock.FindNode(MainSplit));
        Layout(grid);
        var splitter = SplitterIn(grid);
        var generation = dock.Current!.Generation;
        var digest = dock.Tree.Digest;
        var views = SnapshotViews(dock);

        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        Assert.IsTrue(splitter.IsDragging);

        RaiseThumb(splitter, Thumb.DragDeltaEvent, new Vector(100, 0));

        Assert.AreEqual(GridUnitType.Pixel, grid.ColumnDefinitions[0].Width.GridUnitType);
        Assert.AreEqual(320d, grid.ColumnDefinitions[0].Width.Value, 0.001);
        Assert.AreEqual(680d, grid.ColumnDefinitions[1].Width.Value, 0.001);
        Assert.AreEqual(digest, dock.Tree.Digest);
        Assert.AreEqual(generation, dock.Current.Generation);
        Assert.AreEqual(0.22d, dock.Tree.FindSplit(MainSplit)!.FirstWeight, 1e-9);
        Assert.AreEqual(0, stateChanges);
        Assert.AreEqual(5, factory.Calls.Count);
        AssertViewsAreSame(dock, views);

        RaiseThumb(splitter, Thumb.DragCompletedEvent, new Vector(0, 0));

        Assert.IsFalse(splitter.IsDragging);
        Assert.AreEqual(generation + 1, dock.Current.Generation);
        Assert.AreEqual(1, stateChanges);
        Assert.AreEqual(0.32d, dock.Tree.FindSplit(MainSplit)!.FirstWeight, 1e-9);
        Assert.AreEqual(0.68d, dock.Tree.FindSplit(MainSplit)!.SecondWeight, 1e-9);
        Assert.AreEqual(dock.Tree.Digest, dock.Current.CommittedDigest);
        Assert.IsTrue(dock.Current.IsCurrent);

        var committed = Require<Grid>(dock.FindNode(MainSplit));
        // A split-weight-only commit is absorbed in place: the same grid and
        // the same thumb stay mounted, only the star weights move.
        Assert.AreSame(grid, committed);
        Assert.AreEqual(GridUnitType.Star, committed.ColumnDefinitions[0].Width.GridUnitType);
        Assert.AreEqual(0.32d, committed.ColumnDefinitions[0].Width.Value, 1e-6);
        Assert.AreEqual(0.68d, committed.ColumnDefinitions[1].Width.Value, 1e-6);
        Assert.AreSame(splitter, SplitterIn(committed));
        Assert.AreEqual(0.32d, splitter.ModelFirstWeight, 1e-9);
        Assert.AreEqual(0.68d, splitter.ModelSecondWeight, 1e-9);

        Assert.AreEqual(5, factory.Calls.Count);
        AssertViewsAreSame(dock, views);
        foreach (var view in views.Values)
            Assert.AreEqual(0, ((RecordingView)view).DisposeCount);
    }

    [TestMethod]
    public void Vertical_splitter_uses_row_geometry_and_matches_model_weights()
    {
        var viewModel = CreateViewModel();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);

        Layout(Require<Grid>(dock.FindNode(MainSplit)));
        var grid = Require<Grid>(dock.FindNode(CenterSplit));
        var splitter = SplitterIn(grid);
        Assert.AreEqual(0, Grid.GetRow(splitter));
        Assert.AreEqual(Avalonia.Layout.VerticalAlignment.Bottom, splitter.VerticalAlignment);
        Assert.AreEqual(6d, splitter.Bounds.Height, 0.001);

        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(splitter, Thumb.DragDeltaEvent, new Vector(0, 100));

        Assert.AreEqual(708d, grid.RowDefinitions[0].Height.Value, 0.001);
        Assert.AreEqual(92d, grid.RowDefinitions[1].Height.Value, 0.001);
        Assert.AreEqual(0.76d, dock.Tree.FindSplit(CenterSplit)!.FirstWeight, 1e-9);

        RaiseThumb(splitter, Thumb.DragCompletedEvent, new Vector(0, 0));

        Assert.AreEqual(0.885d, dock.Tree.FindSplit(CenterSplit)!.FirstWeight, 1e-9);
        Assert.AreEqual(0.115d, dock.Tree.FindSplit(CenterSplit)!.SecondWeight, 1e-9);
        var committed = Require<Grid>(dock.FindNode(CenterSplit));
        // A split-weight-only commit keeps the mounted grid and updates rows.
        Assert.AreSame(grid, committed);
        Assert.AreEqual(0.885d, committed.RowDefinitions[0].Height.Value, 1e-6);
        Assert.AreEqual(0.115d, committed.RowDefinitions[1].Height.Value, 1e-6);
        Assert.IsTrue(dock.Current!.IsCurrent);
        Assert.AreEqual(5, factory.Calls.Count);
    }

    [TestMethod]
    public void Splitter_cancel_restores_the_model_weights_without_commit()
    {
        var viewModel = CreateViewModel();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);
        var stateChanges = 0;
        dock.StateChanged += (_, _) => stateChanges++;

        var grid = Require<Grid>(dock.FindNode(MainSplit));
        Layout(grid);
        var splitter = SplitterIn(grid);
        var generation = dock.Current!.Generation;
        var digest = dock.Tree.Digest;

        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(splitter, Thumb.DragDeltaEvent, new Vector(100, 0));
        splitter.CancelDrag();

        Assert.IsFalse(splitter.IsDragging);
        Assert.AreEqual(GridUnitType.Star, grid.ColumnDefinitions[0].Width.GridUnitType);
        Assert.AreEqual(0.22d, grid.ColumnDefinitions[0].Width.Value, 1e-9);
        Assert.AreEqual(0.78d, grid.ColumnDefinitions[1].Width.Value, 1e-9);
        Assert.AreEqual(digest, dock.Tree.Digest);
        Assert.AreEqual(generation, dock.Current.Generation);
        Assert.AreEqual(0, stateChanges);
        Assert.AreEqual(5, factory.Calls.Count);
        Assert.IsFalse(splitter.CompleteDrag());
    }

    [TestMethod]
    public void Splitter_cancels_when_pointer_capture_is_lost()
    {
        var viewModel = CreateViewModel();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);
        var stateChanges = 0;
        dock.StateChanged += (_, _) => stateChanges++;

        var grid = Require<Grid>(dock.FindNode(MainSplit));
        Layout(grid);
        var splitter = SplitterIn(grid);
        var generation = dock.Current!.Generation;
        var digest = dock.Tree.Digest;

        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(splitter, Thumb.DragDeltaEvent, new Vector(100, 0));
        LoseCapture(splitter);

        Assert.IsFalse(splitter.IsDragging);
        Assert.AreEqual(GridUnitType.Star, grid.ColumnDefinitions[0].Width.GridUnitType);
        Assert.AreEqual(0.22d, grid.ColumnDefinitions[0].Width.Value, 1e-9);
        Assert.AreEqual(digest, dock.Tree.Digest);
        Assert.AreEqual(generation, dock.Current.Generation);
        Assert.AreEqual(0, stateChanges);
        Assert.AreEqual(5, factory.Calls.Count);
    }

    [TestMethod]
    public void Splitter_no_op_release_restores_the_visual_without_commit()
    {
        var viewModel = CreateViewModel();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);
        var stateChanges = 0;
        dock.StateChanged += (_, _) => stateChanges++;

        var grid = Require<Grid>(dock.FindNode(MainSplit));
        Layout(grid);
        var splitter = SplitterIn(grid);
        var generation = dock.Current!.Generation;
        var digest = dock.Tree.Digest;

        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(splitter, Thumb.DragCompletedEvent, new Vector(0, 0));

        Assert.IsFalse(splitter.IsDragging);
        Assert.AreEqual(GridUnitType.Star, grid.ColumnDefinitions[0].Width.GridUnitType);
        Assert.AreEqual(0.22d, grid.ColumnDefinitions[0].Width.Value, 1e-9);
        Assert.AreEqual(digest, dock.Tree.Digest);
        Assert.AreEqual(generation, dock.Current.Generation);
        Assert.AreEqual(0, stateChanges);
        Assert.AreEqual(5, factory.Calls.Count);
    }

    [TestMethod]
    public void Splitter_rejects_extents_below_the_minimum_pane_size()
    {
        var viewModel = CreateViewModel();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);
        var stateChanges = 0;
        dock.StateChanged += (_, _) => stateChanges++;

        var grid = Require<Grid>(dock.FindNode(MainSplit));
        Layout(grid, 50, 800);
        var splitter = SplitterIn(grid);
        var generation = dock.Current!.Generation;
        var digest = dock.Tree.Digest;

        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(splitter, Thumb.DragDeltaEvent, new Vector(5, 0));
        RaiseThumb(splitter, Thumb.DragCompletedEvent, new Vector(0, 0));

        Assert.AreEqual(GridUnitType.Star, grid.ColumnDefinitions[0].Width.GridUnitType);
        Assert.AreEqual(0.22d, grid.ColumnDefinitions[0].Width.Value, 1e-9);
        Assert.AreEqual(digest, dock.Tree.Digest);
        Assert.AreEqual(generation, dock.Current.Generation);
        Assert.AreEqual(0, stateChanges);
        Assert.AreEqual(5, factory.Calls.Count);
    }

    [TestMethod]
    public void Splitter_clamps_an_extreme_drag_to_the_minimum_pane_width()
    {
        var viewModel = CreateViewModel();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);

        var grid = Require<Grid>(dock.FindNode(MainSplit));
        Layout(grid);
        var splitter = SplitterIn(grid);

        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(splitter, Thumb.DragDeltaEvent, new Vector(-10_000, 0));

        Assert.AreEqual(32d, grid.ColumnDefinitions[0].Width.Value, 0.001);
        Assert.AreEqual(968d, grid.ColumnDefinitions[1].Width.Value, 0.001);

        RaiseThumb(splitter, Thumb.DragCompletedEvent, new Vector(0, 0));

        Assert.AreEqual(0.032d, dock.Tree.FindSplit(MainSplit)!.FirstWeight, 1e-9);
        Assert.AreEqual(0.968d, dock.Tree.FindSplit(MainSplit)!.SecondWeight, 1e-9);
        Assert.IsTrue(dock.Current!.IsCurrent);
        var committed = Require<Grid>(dock.FindNode(MainSplit));
        Assert.AreEqual(0.032d, committed.ColumnDefinitions[0].Width.Value, 1e-6);
    }

    [TestMethod]
    public void Splitter_commit_survives_one_visual_failure_with_a_single_model_update()
    {
        var viewModel = CreateViewModel();
        var interceptor = new TestInterceptor();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, interceptor, factory);
        var stateChanges = 0;
        dock.StateChanged += (_, _) => stateChanges++;

        var grid = Require<Grid>(dock.FindNode(MainSplit));
        Layout(grid);
        var splitter = SplitterIn(grid);
        var generation = dock.Current!.Generation;

        interceptor.FailNode = CenterSplit;
        interceptor.FailuresRemaining = 1;
        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(splitter, Thumb.DragDeltaEvent, new Vector(100, 0));
        RaiseThumb(splitter, Thumb.DragCompletedEvent, new Vector(0, 0));

        Assert.AreEqual(DockApplyStatus.Applied, dock.Current.Status);
        Assert.IsTrue(dock.Current.IsCurrent);
        Assert.AreEqual(generation + 2, dock.Current.Generation);
        Assert.AreEqual(1, stateChanges);
        Assert.AreEqual(0.32d, dock.Tree.FindSplit(MainSplit)!.FirstWeight, 1e-9);
        Assert.AreEqual(5, factory.Calls.Count);
        var committed = Require<Grid>(dock.FindNode(MainSplit));
        Assert.AreEqual(0.32d, committed.ColumnDefinitions[0].Width.Value, 1e-6);
        Assert.AreEqual(dock.Tree.Digest, dock.Current.CommittedDigest);
    }

    [TestMethod]
    public void Splitter_commit_degrades_on_persistent_failure_and_retry_restores_weights()
    {
        var viewModel = CreateViewModel();
        var interceptor = new TestInterceptor();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, interceptor, factory);

        var grid = Require<Grid>(dock.FindNode(MainSplit));
        Layout(grid);
        var splitter = SplitterIn(grid);
        var healthyGeneration = dock.Current!.Generation;

        interceptor.AlwaysFail = true;
        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(splitter, Thumb.DragDeltaEvent, new Vector(100, 0));
        RaiseThumb(splitter, Thumb.DragCompletedEvent, new Vector(0, 0));

        Assert.AreEqual(DockApplyStatus.Degraded, dock.Current!.Status);
        Assert.IsFalse(dock.Current.IsCurrent);
        Assert.AreEqual(healthyGeneration + 2, dock.Current.Generation);
        Assert.AreEqual(0.32d, dock.Tree.FindSplit(MainSplit)!.FirstWeight, 1e-9);
        Assert.AreEqual(5, factory.Calls.Count);

        Layout(grid);
        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(splitter, Thumb.DragDeltaEvent, new Vector(100, 0));
        RaiseThumb(splitter, Thumb.DragCompletedEvent, new Vector(0, 0));

        Assert.AreEqual(0.32d, dock.Tree.FindSplit(MainSplit)!.FirstWeight, 1e-9);
        Assert.AreEqual(healthyGeneration + 2, dock.Current.Generation);
        Assert.AreEqual(0.22d, grid.ColumnDefinitions[0].Width.Value, 1e-9);

        interceptor.AlwaysFail = false;
        var retry = dock.Retry();

        Assert.AreEqual(DockApplyStatus.Applied, retry.Status);
        Assert.IsTrue(retry.IsCurrent);
        Assert.AreEqual(dock.Tree.Digest, retry.CommittedDigest);
        Assert.AreEqual(5, factory.Calls.Count);
        var recovered = Require<Grid>(dock.FindNode(MainSplit));
        Assert.AreEqual(GridUnitType.Star, recovered.ColumnDefinitions[0].Width.GridUnitType);
        Assert.AreEqual(0.32d, recovered.ColumnDefinitions[0].Width.Value, 1e-6);
        Assert.AreEqual(0.68d, recovered.ColumnDefinitions[1].Width.Value, 1e-6);
    }

    [TestMethod]
    public void Stale_splitter_callbacks_cannot_change_the_committed_model()
    {
        var viewModel = CreateViewModel();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);

        var grid = Require<Grid>(dock.FindNode(MainSplit));
        Layout(grid);
        var staleSplitter = SplitterIn(grid);

        // A split-weight-only commit is absorbed in place, so it reuses the
        // mounted splitter. A structural commit is what produces a genuinely
        // stale visual: hiding and re-showing a tab rebuilds the tree.
        Assert.IsTrue(dock.HidePanel(DockPanelIds.Console).Success);
        Assert.IsTrue(dock.ShowPanel(DockPanelIds.Console).Success);
        Assert.IsTrue(dock.ResizeSplit(MainSplit, 1, 3).Success);
        var generation = dock.Current!.Generation;
        Assert.AreEqual(0.25d, dock.Tree.FindSplit(MainSplit)!.FirstWeight, 1e-9);
        Assert.AreEqual(0.75d, dock.Tree.FindSplit(MainSplit)!.SecondWeight, 1e-9);

        Layout(grid);
        RaiseThumb(staleSplitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(staleSplitter, Thumb.DragDeltaEvent, new Vector(100, 0));
        RaiseThumb(staleSplitter, Thumb.DragCompletedEvent, new Vector(0, 0));

        Assert.AreEqual(0.25d, dock.Tree.FindSplit(MainSplit)!.FirstWeight, 1e-9);
        Assert.AreEqual(0.75d, dock.Tree.FindSplit(MainSplit)!.SecondWeight, 1e-9);
        Assert.AreEqual(generation, dock.Current.Generation);
        Assert.IsTrue(dock.Current.IsCurrent);
        Assert.AreEqual(0.22d, grid.ColumnDefinitions[0].Width.Value, 1e-9);
        var current = Require<Grid>(dock.FindNode(MainSplit));
        Assert.AreEqual(0.25d, current.ColumnDefinitions[0].Width.Value, 1e-9);
        // Hide/show releases and re-creates the console view, so the factory
        // runs once more than the five initial panels.
        Assert.AreEqual(6, factory.Calls.Count);
    }

    [TestMethod]
    public void Panel_retry_refreshes_the_splitter_token()
    {
        var viewModel = CreateViewModel();
        var factory = new FlakyFactory(new EditorDockPanelFactory(viewModel))
        {
            FailOnce = DockPanelIds.Console,
        };
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);

        var grid = Require<Grid>(dock.FindNode(MainSplit));
        Layout(grid);
        var splitter = SplitterIn(grid);
        var generation = dock.Current!.Generation;
        CollectionAssert.AreEqual(
            new[] { DockPanelIds.Console },
            dock.Current.PanelFailures.ToArray());

        var retry = dock.Retry();

        Assert.AreEqual(DockApplyStatus.Applied, retry.Status);
        Assert.IsTrue(retry.IsCurrent);
        Assert.IsTrue(retry.Generation > generation);
        Assert.AreEqual(0, retry.PanelFailures.Count);
        Assert.AreSame(grid, dock.FindNode(MainSplit));
        Assert.AreSame(splitter, SplitterIn(grid));

        RaiseThumb(splitter, Thumb.DragStartedEvent, new Vector(0, 0));
        RaiseThumb(splitter, Thumb.DragDeltaEvent, new Vector(100, 0));
        RaiseThumb(splitter, Thumb.DragCompletedEvent, new Vector(0, 0));

        Assert.AreEqual(0.32d, dock.Tree.FindSplit(MainSplit)!.FirstWeight, 1e-9);
        Assert.AreEqual(retry.Generation + 1, dock.Current.Generation);
        Assert.IsTrue(dock.Current.IsCurrent);
        Assert.AreEqual(6, factory.Calls);
    }

    [TestMethod]
    public void Tab_selection_commits_once_and_rejected_stale_selection_rolls_back()
    {
        var viewModel = CreateViewModel();
        var factory = new RecordingFactory(new EditorDockPanelFactory(viewModel));
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);

        var initial = Require<TabControl>(dock.FindNode(BottomGroup));

        // Only a structural commit replaces the tab control; split weights are
        // absorbed in place. Hide/show is the structural commit that leaves the
        // captured control stale without touching the surviving panel views.
        // Assets (index 1) is hidden so the active Console tab stays in place.
        Assert.IsTrue(dock.HidePanel(DockPanelIds.Assets).Success);
        Assert.IsTrue(dock.ShowPanel(DockPanelIds.Assets).Success);
        Assert.IsTrue(dock.ResizeSplit(MainSplit, 1, 3).Success);
        var views = SnapshotViews(dock);
        var generation = dock.Current!.Generation;
        var stateChanges = 0;
        dock.StateChanged += (_, _) => stateChanges++;

        // The bottom strip is [Console, Assets]; Console (index 0) is active.
        initial.SelectedIndex = 1;

        Assert.AreEqual(0, initial.SelectedIndex);
        Assert.AreEqual(
            DockPanelIds.Console,
            dock.Tree.FindGroup(BottomGroup)!.ActivePanel);
        Assert.AreEqual(generation, dock.Current.Generation);
        Assert.AreEqual(0, stateChanges);

        var current = Require<TabControl>(dock.FindNode(BottomGroup));
        current.SelectedIndex = 1;

        Assert.AreEqual(
            DockPanelIds.Assets,
            dock.Tree.FindGroup(BottomGroup)!.ActivePanel);
        Assert.AreEqual(generation + 1, dock.Current.Generation);
        Assert.AreEqual(1, stateChanges);
        Assert.AreEqual(6, factory.Calls.Count);
        AssertViewsAreSame(dock, views);

        var committed = Require<TabControl>(dock.FindNode(BottomGroup));
        Assert.AreEqual(1, committed.SelectedIndex);

        // The accepted selection rebuilt the projection, so `current` is now a
        // stale control: its callback is rejected by token and it snaps back to
        // the index it was built with while the model keeps the Assets tab.
        current.SelectedIndex = 0;

        Assert.AreEqual(0, current.SelectedIndex);
        Assert.AreEqual(
            DockPanelIds.Assets,
            dock.Tree.FindGroup(BottomGroup)!.ActivePanel);
        Assert.AreEqual(generation + 1, dock.Current.Generation);
        Assert.AreEqual(1, stateChanges);
        AssertViewsAreSame(dock, views);
    }

    [TestMethod]
    public void Same_title_tabs_switch_by_instance_without_recreating_views()
    {
        var viewModel = CreateViewModel();
        var factory = new SameTitleFactory();
        using var dock = new EditorDockWorkspace(viewModel, panelFactory: factory);

        var tabs = Require<TabControl>(dock.FindNode(BottomGroup));
        Assert.AreEqual("Same title", HeaderAt(tabs, 0));
        Assert.AreEqual("Same title", HeaderAt(tabs, 1));
        Assert.AreEqual(DockPanelIds.Console, TagAt(tabs, 0));
        Assert.AreEqual(DockPanelIds.Assets, TagAt(tabs, 1));
        var console = Require<SameTitleView>(dock.FindPanel(DockPanelIds.Console));
        var assets = Require<SameTitleView>(dock.FindPanel(DockPanelIds.Assets));
        Assert.AreNotSame(console, assets);
        Assert.AreEqual(FivePanels, factory.Calls);

        tabs.SelectedIndex = 1;

        Assert.AreEqual(
            DockPanelIds.Assets,
            dock.Tree.FindGroup(BottomGroup)!.ActivePanel);
        Assert.AreSame(console, dock.FindPanel(DockPanelIds.Console));
        Assert.AreSame(assets, dock.FindPanel(DockPanelIds.Assets));
        Assert.AreEqual(FivePanels, factory.Calls);
        Assert.IsTrue(dock.Current!.IsCurrent);

        var refreshed = Require<TabControl>(dock.FindNode(BottomGroup));
        Assert.AreEqual(1, refreshed.SelectedIndex);
        Assert.AreEqual(DockPanelIds.Console, TagAt(refreshed, 0));
        Assert.AreEqual(DockPanelIds.Assets, TagAt(refreshed, 1));

        refreshed.SelectedIndex = 0;

        Assert.AreEqual(
            DockPanelIds.Console,
            dock.Tree.FindGroup(BottomGroup)!.ActivePanel);
        Assert.AreSame(console, dock.FindPanel(DockPanelIds.Console));
        Assert.AreSame(assets, dock.FindPanel(DockPanelIds.Assets));
        Assert.AreEqual(FivePanels, factory.Calls);
    }

    [TestMethod]
    public void On_demand_measurements_panel_opens_once_and_shares_the_scene_session()
    {
        var viewModel = CreateViewModel();
        using var dock = new EditorDockWorkspace(
            viewModel, panelFactory: new EditorDockPanelFactory(viewModel));

        Assert.IsFalse(dock.Workspace.TryLocatePanel(DockPanelIds.Measurements, out _),
            "the default layout stays at five panels until asked");
        Assert.AreEqual(FivePanels, dock.Workspace.MainRoot.EnumeratePanels().Count());

        var opened = dock.OpenPanel(DockPanelIds.Measurements);
        Assert.IsTrue(opened.Success, opened.Diagnostic);
        Assert.IsTrue(dock.Workspace.TryLocatePanel(DockPanelIds.Measurements, out _));

        var view = Require<MeasurementsPanelView>(dock.FindPanel(DockPanelIds.Measurements));
        Assert.AreSame(viewModel.Scene, view.DataContext,
            "the panel binds the same viewport session the scene view uses");
        Assert.AreEqual(
            Nova.UI.Core.Localization.NovaStrings.Get("panel.measurements.title"),
            view.Title);

        // Opening again is idempotent: same panel and the same live view.
        var reopened = dock.OpenPanel(DockPanelIds.Measurements);
        Assert.IsTrue(reopened.Success);
        Assert.AreSame(view, dock.FindPanel(DockPanelIds.Measurements));
        Assert.AreEqual(FivePanels + 1,
            dock.Workspace.MainRoot.EnumeratePanels().Count());
    }

    private static EditorShellViewModel CreateViewModel()
    {
        var path = Path.Combine(
            Path.GetTempPath(), $"nova-dock-interaction-{Guid.NewGuid():N}.json");
        return new EditorShellViewModel(EditorWorkspace.CreateSample(path));
    }

    private static void Layout(Control control, double width = 1000, double height = 800)
    {
        control.Measure(new Size(width, height));
        control.Arrange(new Rect(0, 0, width, height));
        Assert.AreEqual(width, control.Bounds.Width, 0.001);
        Assert.AreEqual(height, control.Bounds.Height, 0.001);
    }

    private static DockSplitterThumb SplitterIn(Grid grid)
        => grid.Children.OfType<DockSplitterThumb>().Single();

    private static void RaiseThumb(Thumb thumb, RoutedEvent routedEvent, Vector vector)
        => thumb.RaiseEvent(new VectorEventArgs
        {
            RoutedEvent = routedEvent,
            Vector = vector,
        });

    private static void LoseCapture(DockSplitterThumb splitter)
    {
        // Thumb only raises DragCompleted from capture loss while it holds a
        // pointer origin; seed that state to exercise the real framework path.
        var dragState = typeof(Thumb).GetField(
            "_lastPoint",
            BindingFlags.Instance | BindingFlags.NonPublic);
        Assert.IsNotNull(dragState);
        dragState.SetValue(splitter, (Point?)new Point(0, 0));

        var args = new PointerCaptureLostEventArgs(splitter, pointer: null!);
        var method = typeof(DockSplitterThumb).GetMethod(
            "OnPointerCaptureLost",
            BindingFlags.Instance | BindingFlags.NonPublic);
        Assert.IsNotNull(method);
        method.Invoke(splitter, new object[] { args });
    }

    private static Dictionary<PanelInstanceId, IDockPanelView> SnapshotViews(
        EditorDockWorkspace dock)
        => new()
        {
            [DockPanelIds.Hierarchy] = Require<IDockPanelView>(
                dock.FindPanel(DockPanelIds.Hierarchy)),
            [DockPanelIds.Scene] = Require<IDockPanelView>(
                dock.FindPanel(DockPanelIds.Scene)),
            [DockPanelIds.Inspector] = Require<IDockPanelView>(
                dock.FindPanel(DockPanelIds.Inspector)),
            [DockPanelIds.Console] = Require<IDockPanelView>(
                dock.FindPanel(DockPanelIds.Console)),
        };

    private static void AssertViewsAreSame(
        EditorDockWorkspace dock,
        Dictionary<PanelInstanceId, IDockPanelView> views)
    {
        foreach (var (panel, view) in views)
            Assert.AreSame(view, dock.FindPanel(panel), panel.ToString());
    }

    private static T Require<T>(object? value) where T : class
    {
        Assert.IsNotNull(value);
        Assert.IsInstanceOfType(value, typeof(T));
        return (T)value;
    }

    private static string? HeaderAt(TabControl tabs, int index)
        => (tabs.Items[index] as TabItem)?.Header as string;

    private static PanelInstanceId TagAt(TabControl tabs, int index)
    {
        var item = (TabItem)tabs.Items[index]!;
        Assert.IsNotNull(item.Tag);
        return (PanelInstanceId)item.Tag!;
    }

    private sealed class RecordingFactory : IDockPanelViewFactory
    {
        private readonly IDockPanelViewFactory _inner;

        public RecordingFactory(IDockPanelViewFactory inner) => _inner = inner;

        public List<PanelInstanceId> Calls { get; } = [];
        public List<RecordingView> Views { get; } = [];

        public bool CanCreate(PanelInstanceId instance) => _inner.CanCreate(instance);

        public IDockPanelView Create(PanelInstanceId instance)
        {
            Calls.Add(instance);
            var view = new RecordingView(_inner.Create(instance));
            Views.Add(view);
            return view;
        }
    }

    private sealed class RecordingView : IDockPanelView
    {
        private readonly IDockPanelView _inner;

        public RecordingView(IDockPanelView inner) => _inner = inner;

        public string Title => _inner.Title;

        public Control Content => _inner.Content;

        public int DisposeCount { get; private set; }

        public void Dispose()
        {
            DisposeCount++;
            _inner.Dispose();
        }
    }

    private sealed class FlakyFactory : IDockPanelViewFactory
    {
        private readonly IDockPanelViewFactory _inner;

        public FlakyFactory(IDockPanelViewFactory inner) => _inner = inner;

        public PanelInstanceId? FailOnce { get; set; }

        public int Calls { get; private set; }

        public bool CanCreate(PanelInstanceId instance) => _inner.CanCreate(instance);

        public IDockPanelView Create(PanelInstanceId instance)
        {
            Calls++;
            if (FailOnce == instance)
            {
                FailOnce = null;
                throw new InvalidOperationException("injected panel factory failure");
            }

            return _inner.Create(instance);
        }
    }

    private sealed class SameTitleFactory : IDockPanelViewFactory
    {
        public int Calls { get; private set; }

        public bool CanCreate(PanelInstanceId instance) => true;

        public IDockPanelView Create(PanelInstanceId instance)
        {
            Calls++;
            return new SameTitleView();
        }
    }

    private sealed class SameTitleView : IDockPanelView
    {
        public string Title => "Same title";

        public Control Content { get; } = new Border();

        public int DisposeCount { get; private set; }

        public void Dispose() => DisposeCount++;
    }

    private sealed class TestInterceptor : IDockNodeApplyInterceptor
    {
        public DockNodeId? FailNode { get; set; }
        public int FailuresRemaining { get; set; }
        public bool AlwaysFail { get; set; }

        public void OnApplying(DockNodeId node, DockApplyToken token)
        {
            if (!AlwaysFail && (FailNode != node || FailuresRemaining <= 0))
                return;

            if (!AlwaysFail)
                FailuresRemaining--;
            throw new InvalidOperationException("injected visual failure");
        }
    }
}
