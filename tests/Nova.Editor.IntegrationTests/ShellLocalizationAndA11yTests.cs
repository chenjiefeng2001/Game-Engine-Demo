using Avalonia.Automation;
using Avalonia.Automation.Peers;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.VisualTree;
using Nova.Editor.Services;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Views;
using Nova.Editor.Views.Docking;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Docking;
using Nova.UI.Core.Localization;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// WO4 shell gates: every user-visible chrome string resolves through the text
/// catalog, every status surface is an announced live region, and DevTools can
/// read the dock projection health without mutating it.
/// </summary>
[TestClass]
public sealed class ShellLocalizationAndA11yTests
{
    [TestMethod]
    public async Task Shell_chrome_headers_resolve_through_the_catalog()
    {
        using var fixture = new ShellFixture();
        await fixture.Shell.InitializeAsync();

        var menu = Require<Menu>(fixture.Shell.FindControl<Menu>("ShellMenu"));
        var top = menu.Items.OfType<MenuItem>().ToArray();

        // Automation strips the underscore accelerators, so the assertions use
        // the same normalization the real-process gates see.
        CollectionAssert.AreEqual(
            new[] { "File", "Edit", "Scene", "View", "Window", "Help" },
            top.Select(item => StripAccessKey((string)item.Header!)).ToArray());

        var file = top[0];
        var save = Require<MenuItem>(file.Items.OfType<MenuItem>().First());
        Assert.AreEqual("Save Scene", StripAccessKey((string)save.Header!));
        var fileItems = file.Items.OfType<MenuItem>().ToArray();
        Assert.AreEqual("Save Layout", StripAccessKey((string)fileItems[1].Header!));

        var view = top[3];
        var viewItems = view.Items.OfType<MenuItem>().ToArray();
        Assert.AreEqual("Game View (PiP)", StripAccessKey((string)viewItems[0].Header!));
        var hidden = Require<MenuItem>(fixture.Shell.FindControl<MenuItem>("HiddenPanelsMenu"));
        Assert.AreEqual("Hidden Panels", StripAccessKey((string)hidden.Header!));
        Assert.IsTrue(viewItems.Contains(hidden), "Hidden Panels must remain in the View menu");

        var diagnostics = Require<MenuItem>(fixture.Shell.FindControl<MenuItem>("DiagnosticsMenuItem"));
        Assert.AreEqual("Diagnostics", StripAccessKey((string)diagnostics.Header!));

        // The catalog is the single source: mutating its value changes the menu.
        Assert.AreEqual(
            NovaStrings.Get("shell.file"),
            (string)top[0].Header!);
    }

    [TestMethod]
    public async Task Window_menu_opens_plugins_and_agent_trace_requests()
    {
        using var fixture = new ShellFixture();
        await fixture.Shell.InitializeAsync();

        var menu = Require<Menu>(fixture.Shell.FindControl<Menu>("ShellMenu"));
        var window = menu.Items.OfType<MenuItem>().ElementAt(4);
        Assert.AreEqual("Window", StripAccessKey((string)window.Header!));
        var items = window.Items.OfType<MenuItem>().ToArray();
        Assert.AreEqual(2, items.Length);
        Assert.AreEqual("Plugins",
            StripAccessKey((string)items[0].Header!));
        Assert.AreEqual("Agent Trace",
            StripAccessKey((string)items[1].Header!));

        var plugins = 0;
        var agentTrace = 0;
        fixture.Shell.PluginsRequested += () => plugins++;
        fixture.Shell.AgentTraceRequested += () => agentTrace++;
        items[0].RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        items[1].RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        Assert.AreEqual(1, plugins);
        Assert.AreEqual(1, agentTrace);
    }

    [TestMethod]
    public async Task Dock_context_menu_and_tab_headers_are_localized()
    {
        using var fixture = new ShellFixture();
        await fixture.Shell.InitializeAsync();
        var dock = Require<EditorDockWorkspace>(fixture.Shell.DockWorkspace);

        var tabs = Require<TabControl>(dock.FindNode(new DockNodeId("dock.tabs.bottom")));

        Assert.AreEqual("Inspector", NovaStrings.Get("panel.inspector.title"));
        Assert.AreEqual("Console", (string)((TabItem)tabs.Items[0]!).Header!);
        Assert.AreEqual("Assets", (string)((TabItem)tabs.Items[1]!).Header!);

        var consoleTab = Require<TabItem>(tabs.Items[0]);
        var menu = Require<ContextMenu>(consoleTab.ContextMenu);
        var headers = menu.Items.OfType<MenuItem>().Select(item => (string)item.Header!).ToArray();
        CollectionAssert.Contains(headers, NovaStrings.Get("dock.menu.hide"));
        CollectionAssert.Contains(headers, NovaStrings.Get("dock.menu.close"));
        CollectionAssert.Contains(headers, NovaStrings.Get("dock.menu.float"));
    }

    [TestMethod]
    public void Panel_views_report_localized_titles()
    {
        var viewModel = CreateViewModel();
        using var hierarchy = new HierarchyPanelView(viewModel);
        using var scene = new ScenePanelView(viewModel);
        using var inspector = new InspectorPanelView(viewModel);
        using var console = new ConsolePanelView(viewModel);
        using var assets = new AssetsPanelView(viewModel);

        Assert.AreEqual("Hierarchy", hierarchy.Title);
        Assert.AreEqual("Scene", scene.Title);
        Assert.AreEqual("Inspector", inspector.Title);
        Assert.AreEqual("Console", console.Title);
        Assert.AreEqual("Assets", assets.Title);

        Assert.AreEqual(NovaStrings.Get("panel.hierarchy.title"), hierarchy.Title);
        Assert.AreEqual(NovaStrings.Get("panel.scene.title"), scene.Title);
        Assert.AreEqual(NovaStrings.Get("panel.inspector.title"), inspector.Title);
        Assert.AreEqual(NovaStrings.Get("panel.console.title"), console.Title);
    }

    [TestMethod]
    public async Task Status_rows_are_named_polite_live_regions()
    {
        using var fixture = new ShellFixture();
        await fixture.Shell.InitializeAsync();

        var save = Require<TextBlock>(fixture.Shell.FindControl<TextBlock>("SaveStatusText"));
        var selection = Require<TextBlock>(fixture.Shell.FindControl<TextBlock>("StatusText"));
        var dock = Require<TextBlock>(fixture.Shell.FindControl<TextBlock>("DockDiagnosticText"));

        Assert.AreEqual(
            AutomationLiveSetting.Polite, AutomationProperties.GetLiveSetting(save));
        Assert.AreEqual(
            AutomationLiveSetting.Polite, AutomationProperties.GetLiveSetting(selection));
        Assert.AreEqual(
            AutomationLiveSetting.Polite, AutomationProperties.GetLiveSetting(dock));

        Assert.AreEqual("nova.status.message", AutomationProperties.GetAutomationId(save));
        Assert.AreEqual("nova.status.selection", AutomationProperties.GetAutomationId(selection));
        Assert.AreEqual("nova.status.dock", AutomationProperties.GetAutomationId(dock));

        Assert.AreEqual(NovaStrings.Get("shell.status.name"), AutomationProperties.GetName(save));
        Assert.AreEqual("nova.dock.root",
            AutomationProperties.GetAutomationId(
                Require<ContentControl>(fixture.Shell.FindControl<ContentControl>("DockRoot"))));
        Assert.AreEqual("nova.dock.retry",
            AutomationProperties.GetAutomationId(
                Require<Nova.UI.Controls.NovaButton>(
                    fixture.Shell.FindControl<Nova.UI.Controls.NovaButton>("DockRetryButton"))));
    }

    [TestMethod]
    public async Task Toolbar_buttons_carry_explicit_automation_names()
    {
        using var fixture = new ShellFixture();
        await fixture.Shell.InitializeAsync();

        var toolbar = Require<Border>(fixture.Shell.FindControl<Border>("ShellToolbar"));
        var buttons = toolbar.GetVisualDescendants().OfType<Button>().ToArray();

        // The toolbar mixes icon-only transport controls with the text-button
        // add control, so every button must carry an explicit automation name.
        Assert.IsTrue(buttons.Length >= 7, $"toolbar has only {buttons.Length} buttons");
        foreach (var button in buttons)
        {
            var name = AutomationProperties.GetName(button);
            Assert.IsFalse(
                string.IsNullOrWhiteSpace(name),
                $"toolbar button '{button.Name ?? button.GetType().Name}' has no automation name");
            if (button.Content is string content)
                Assert.AreEqual(content, name, $"'{content}' was not announced as its own name");
        }
    }

    [TestMethod]
    public async Task Panel_surfaces_expose_stable_automation_ids()
    {
        using var fixture = new ShellFixture();
        await fixture.Shell.InitializeAsync();
        var dock = Require<EditorDockWorkspace>(fixture.Shell.DockWorkspace);

        var hierarchy = Require<HierarchyPanelView>(dock.FindPanel(DockPanelIds.Hierarchy));
        var inspector = Require<InspectorPanelView>(dock.FindPanel(DockPanelIds.Inspector));
        var console = Require<ConsolePanelView>(dock.FindPanel(DockPanelIds.Console));

        var tree = Require<ListBox>(hierarchy.FindControl<ListBox>("HierarchyTree"));
        Assert.AreEqual("nova.hierarchy.tree", AutomationProperties.GetAutomationId(tree));
        Assert.AreEqual(SelectionMode.Multiple, tree.SelectionMode);

        var header = Require<TextBlock>(inspector.FindControl<TextBlock>("InspectorHeaderText"));
        Assert.AreEqual("nova.inspector.header", AutomationProperties.GetAutomationId(header));
        Assert.AreEqual(AutomationLiveSetting.Polite, AutomationProperties.GetLiveSetting(header));

        var log = Require<Nova.UI.Controls.NovaListView>(
            console.FindControl<Nova.UI.Controls.NovaListView>("ConsoleLogList"));
        Assert.AreEqual("nova.console.log", AutomationProperties.GetAutomationId(log));
        Assert.AreEqual(AutomationLiveSetting.Polite, AutomationProperties.GetLiveSetting(log));
    }

    [TestMethod]
    public async Task DevTools_writes_a_reproducible_dock_report_to_the_console()
    {
        using var fixture = new ShellFixture();
        await fixture.Shell.InitializeAsync();
        var dock = Require<EditorDockWorkspace>(fixture.Shell.DockWorkspace);
        var save = Require<TextBlock>(fixture.Shell.FindControl<TextBlock>("SaveStatusText"));
        var diagnostic = Require<TextBlock>(fixture.Shell.FindControl<TextBlock>("DockDiagnosticText"));

        var before = fixture.ViewModel.Workspace.Log.Snapshot().Count;
        fixture.ViewModel.ShowDiagnosticsCommand.Execute(null);
        var after = fixture.ViewModel.Workspace.Log.Snapshot();

        Assert.IsTrue(after.Count > before, "DevTools wrote nothing to the console");
        var lines = after.Skip(before).Select(entry => entry.Message).ToArray();
        Assert.AreEqual("editor.diagnostics", lines[0]);
        Assert.IsTrue(
            lines.Contains($"dock.revision = {dock.Revision}", StringComparer.Ordinal),
            "the report must carry the committed revision");
        Assert.IsTrue(
            lines.Contains($"dock.digest = {dock.Digest}", StringComparer.Ordinal),
            "the report must carry the committed workspace digest");
        Assert.IsTrue(lines.Any(line => line.StartsWith("projection.generation = ", StringComparison.Ordinal)),
            "the report must carry the projection generation");
        Assert.IsTrue(lines.Any(line => line.StartsWith("projection.status = ", StringComparison.Ordinal)));
        Assert.IsTrue(lines.Any(line => line.StartsWith("theme.id = ", StringComparison.Ordinal)));

        Assert.AreEqual(
            NovaStrings.Format("devtools.lines", lines.Length), save.Text);
        Assert.IsTrue(diagnostic.IsVisible);
        Assert.AreEqual(
            NovaStrings.Format("devtools.reported", lines.Length), diagnostic.Text);
    }

    [TestMethod]
    public async Task DevTools_report_reflects_a_real_dock_commit()
    {
        using var fixture = new ShellFixture();
        await fixture.Shell.InitializeAsync();
        var dock = Require<EditorDockWorkspace>(fixture.Shell.DockWorkspace);

        var first = fixture.ViewModel.Workspace.CaptureDiagnostics();
        Assert.AreEqual(dock.Revision, first.DockRevision);
        Assert.AreEqual("Applied", first.ProjectionStatus);
        Assert.IsTrue(first.IsProjectionCurrent);

        dock.HidePanel(DockPanelIds.Console);
        var second = fixture.ViewModel.Workspace.CaptureDiagnostics();

        Assert.IsTrue(second.DockRevision > first.DockRevision, "a hide is a new commit");
        Assert.AreEqual(1, second.HiddenPanelCount);
        Assert.AreEqual(dock.Digest, second.DockDigest);
        Assert.IsFalse(second.IsDegraded);
        Assert.AreEqual(first.LogEntryCount, second.LogEntryCount,
            "capturing diagnostics must not write to the log");
    }

    [TestMethod]
    public void Diagnostics_without_a_dock_still_reports_the_workspace()
    {
        var viewModel = CreateViewModel();
        var report = viewModel.Workspace.CaptureDiagnostics();

        Assert.AreEqual("Unavailable", report.ProjectionStatus);
        Assert.AreEqual(0, report.DockRevision);
        Assert.IsFalse(report.IsProjectionCurrent);
        Assert.AreEqual(viewModel.Workspace.Theme.Current.Id, report.ThemeId);
        Assert.IsFalse(report.IsDegraded);
    }

    [TestMethod]
    public void Diagnostics_report_text_has_one_line_per_field_and_a_stable_order()
    {
        var report = new EditorDiagnosticsReport
        {
            DockRevision = 7,
            DockDigest = "abc123",
            ProjectionGeneration = 3,
            ProjectionStatus = EditorDiagnosticsReport.DegradedStatus,
            IsProjectionCurrent = false,
            DegradedHostCount = 1,
            UnresolvedPanelCount = 2,
            HiddenPanelCount = 1,
            FloatRootCount = 1,
            ThemeId = "nova.dark",
            PersistenceSuppressed = true,
            HasUnsavedLayout = true,
            UndoDepth = 4,
            RedoDepth = 2,
            LogEntryCount = 9,
        };

        var lines = report.ToLines();
        var raw = report.ToText().Replace("\r\n", "\n")
            .Split('\n', StringSplitOptions.RemoveEmptyEntries)
            .Select(line => line.Trim())
            .ToArray();

        Assert.AreEqual("editor.diagnostics", lines[0]);
        Assert.AreEqual(lines.Count, lines.Distinct(StringComparer.Ordinal).Count(),
            "every field must be its own line");
        // ToLines is the trimmed projection of ToText: same order, same count,
        // one field per line — that is what makes two reports diffable.
        Assert.AreEqual(raw.Length, lines.Count, "ToLines dropped a field");
        for (var i = 0; i < lines.Count; i++)
            Assert.AreEqual(raw[i], lines[i], $"line {i} drifted");
        Assert.IsTrue(lines.Contains("projection.status = Degraded", StringComparer.Ordinal));
        Assert.IsTrue(lines.Contains("hosts.degraded = 1", StringComparer.Ordinal));
        Assert.IsTrue(
            lines.Contains("layout.persistence-suppressed = true", StringComparer.Ordinal));
        Assert.IsTrue(report.IsDegraded);
        StringAssert.Contains(report.ToSummary(), "Degraded · rev 7 · gen 3");
    }

    private static string StripAccessKey(string header)
        => header.Replace("_", string.Empty, StringComparison.Ordinal);

    private static EditorShellViewModel CreateViewModel()
    {
        var path = Path.Combine(
            Path.GetTempPath(), $"nova-wo4-shell-{Guid.NewGuid():N}.json");
        return new EditorShellViewModel(EditorWorkspace.CreateSample(path));
    }

    private static T Require<T>(object? value) where T : class
    {
        Assert.IsNotNull(value);
        Assert.IsInstanceOfType(value, typeof(T));
        return (T)value;
    }

    private sealed class ShellFixture : IDisposable
    {
        public ShellFixture()
        {
            ViewModel = CreateViewModel();
            Shell = new EditorShellView(
                ViewModel, null, new EditorDockPanelFactory(ViewModel));
        }

        public EditorShellViewModel ViewModel { get; }

        public EditorShellView Shell { get; }

        public void Dispose() => Shell.DockWorkspace?.Dispose();
    }
}
