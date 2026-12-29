using System.Collections.ObjectModel;
using System.Runtime.InteropServices;
using Nova.Editor.Native;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class ConsoleAuditFixTests
{
    [TestMethod]
    public void Engine_log_ABI_mirrors_keep_their_frozen_layout()
    {
        Assert.AreEqual(2392, Marshal.SizeOf<EditorBridgeApi.EngineLogRecordV1>());
        Assert.AreEqual(6520, Marshal.SizeOf<EditorBridgeApi.EngineLogRecordV2>());
        Assert.AreEqual(40, Marshal.SizeOf<EditorBridgeApi.EngineLogPollStatsV1>());
        Assert.AreEqual(76544, EditorBridgeApi.EngineLogPollBufferBytes);
        Assert.AreEqual(208640, EditorBridgeApi.EngineLogPollBufferV2Bytes);
        Assert.AreEqual(2392, Marshal.OffsetOf<EditorBridgeApi.EngineLogRecordV2>(
            nameof(EditorBridgeApi.EngineLogRecordV2.FrameId)).ToInt32());
        Assert.AreEqual(2424, Marshal.OffsetOf<EditorBridgeApi.EngineLogRecordV2>(
            nameof(EditorBridgeApi.EngineLogRecordV2.Stack)).ToInt32());
        Assert.AreEqual(0x08, EditorBridgeApi.EngineLogFlagStackTruncated);
    }

    [TestMethod]
    public void Remove_publishes_empty_state_and_drops_a_stale_selection()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            Entry("first", EditorLogLevel.Info),
        };
        var console = new ConsoleViewModel(source);
        console.SelectedEntry = console.Visible[0];
        var empties = new List<string>();
        console.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName == nameof(ConsoleViewModel.EmptyText))
                empties.Add(console.EmptyText);
        };

        source.RemoveAt(0);

        Assert.IsFalse(console.HasVisible);
        Assert.IsNull(console.SelectedEntry);
        Assert.AreEqual("No log entries", console.EmptyText);
        Assert.IsTrue(empties.Contains("No log entries"));
    }

    [TestMethod]
    public void Empty_text_tracks_the_search_filter()
    {
        var console = new ConsoleViewModel(new ObservableCollection<LogEntryViewModel>
        {
            Entry("alpha", EditorLogLevel.Info),
        });

        Assert.AreEqual(NovaStrings.Get("console.empty"), console.EmptyText);
        console.SearchText = "zzz";
        Assert.AreEqual(NovaStrings.Get("console.empty.filter"), console.EmptyText);
    }

    [TestMethod]
    public void Reset_on_clear_clears_pause_and_selection()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            Entry("ok", EditorLogLevel.Info),
        };
        var console = new ConsoleViewModel(source);
        console.SelectedEntry = console.Visible[0];
        source.Add(Entry("failed", EditorLogLevel.Error));
        Assert.IsTrue(console.IsPaused);

        console.ResetOnClear();

        Assert.IsFalse(console.IsPaused);
        Assert.IsNull(console.SelectedEntry);
    }

    [TestMethod]
    public void Detail_height_is_part_of_the_console_state()
    {
        var console = new ConsoleViewModel(new ObservableCollection<LogEntryViewModel>());
        Assert.AreEqual(64d, console.DetailHeight);
        console.DetailHeight = 120d;
        Assert.AreEqual(120d, console.DetailHeight);
    }

    [TestMethod]
    public void Log_entries_expose_one_level_classification_for_the_row_template()
    {
        var info = Entry("i", EditorLogLevel.Info);
        var warning = Entry("w", EditorLogLevel.Warning);
        var error = Entry("e", EditorLogLevel.Error);

        Assert.IsTrue(info.IsInfo);
        Assert.IsTrue(warning.IsWarning);
        Assert.IsTrue(error.IsError);
        Assert.IsFalse(info.IsError);
    }

    [TestMethod]
    public void Native_levels_map_onto_the_three_console_levels()
    {
        // Trace/Debug/Info -> Info, Warn -> Warning, Error/Critical -> Error.
        var viewModels = Path.Combine(
            FindRepositoryRoot() ?? throw new InvalidOperationException("no repo root"),
            "src", "Nova.Editor.Views", "ViewModels");
        var scriptSource = string.Join(Environment.NewLine,
            Directory.EnumerateFiles(viewModels, "EditorShellViewModel*.cs")
                .OrderBy(path => path, StringComparer.Ordinal)
                .Select(File.ReadAllText));

        StringAssert.Contains(scriptSource, "<= 2 => EditorLogLevel.Info");
        StringAssert.Contains(scriptSource, "3 => EditorLogLevel.Warning");
        StringAssert.Contains(scriptSource, "_ => EditorLogLevel.Error");
    }

    [TestMethod]
    public void Structured_entries_keep_category_source_and_verbosity()
    {
        var entry = new EditorLogEntry(
            DateTimeOffset.UnixEpoch,
            EditorLogLevel.Info,
            "frame",
            Category: "Renderer",
            Source: "Engine",
            IsVerbose: true);
        var row = new LogEntryViewModel(entry);

        Assert.AreEqual("Renderer", row.Category);
        Assert.AreEqual("Engine", row.Source);
        Assert.IsTrue(row.IsVerbose);
        Assert.IsTrue(row.IsInfo);
        StringAssert.Contains(row.Detail, "frame");
    }

    [TestMethod]
    public void Native_frame_context_and_stack_reach_the_row_and_detail()
    {
        var entry = new EditorLogEntry(
            DateTimeOffset.UnixEpoch,
            EditorLogLevel.Warning,
            "boom",
            Category: "Game",
            Source: "Player.cpp:9",
            FrameId: 7,
            ThreadId: 8,
            ContextId: 9,
            Stack: "#0 Player::Tick");
        var row = new LogEntryViewModel(entry);

        Assert.AreEqual(7UL, row.FrameId);
        Assert.AreEqual(8UL, row.ThreadId);
        Assert.AreEqual(9UL, row.ContextId);
        Assert.AreEqual("#9", row.ContextLabel);
        Assert.IsTrue(row.HasStack);
        StringAssert.Contains(row.DetailBody, "#0 Player::Tick");
        StringAssert.Contains(row.Detail, "#0 Player::Tick");
        StringAssert.Contains(row.Detail, "frame 7");
        StringAssert.Contains(row.Detail, "thread 8");
        StringAssert.Contains(row.Detail, "#9");

        var console = new ConsoleViewModel(
            new ObservableCollection<LogEntryViewModel> { row });
        console.SelectedEntry = row;
        StringAssert.Contains(console.DetailHeader, "frame 7");
        StringAssert.Contains(console.DetailHeader, "thread 8");
        StringAssert.Contains(console.DetailHeader, "#9");
    }

    [TestMethod]
    public void Verbose_rows_are_hidden_when_the_verbose_filter_is_off()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "trace", IsVerbose: true)),
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "managed")),
        };
        var console = new ConsoleViewModel(source);
        Assert.AreEqual(2, console.Visible.Count);

        console.ShowVerbose = false;

        Assert.AreEqual(1, console.Visible.Count);
        Assert.AreEqual("managed", console.Visible[0].Message);
        Assert.AreEqual(1, console.HiddenByFilterCount);
        Assert.IsTrue(console.HasHiddenEntries);
    }

    [TestMethod]
    public void Category_filter_trims_the_view_but_keeps_the_chip_totals()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Error, "boom", Category: "Renderer")),
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "ok", Category: "Editor")),
        };
        var console = new ConsoleViewModel(source);

        CollectionAssert.Contains(console.Categories.ToArray(), "Renderer");
        CollectionAssert.Contains(console.Categories.ToArray(), "Editor");
        Assert.AreEqual(NovaStrings.Get("console.category.all"), console.Categories[0]);

        console.SelectedCategory = "Renderer";

        Assert.AreEqual(1, console.Visible.Count);
        Assert.AreEqual("boom", console.Visible[0].Message);
        Assert.AreEqual(1, console.ErrorCount, "chips keep counting the bounded store");
        Assert.AreEqual(1, console.InfoCount);
        Assert.AreEqual(1, console.HiddenByFilterCount);
    }

    [TestMethod]
    public void Search_spans_message_category_and_source()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            new(new EditorLogEntry(
                DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "warmup",
                Category: "Renderer", Source: "Engine")),
        };
        var console = new ConsoleViewModel(source);

        console.SearchText = "renderer";
        Assert.AreEqual(1, console.Visible.Count, "category is searchable");

        console.SearchText = "engine";
        Assert.AreEqual(1, console.Visible.Count, "source is searchable");

        console.SearchText = "nothing";
        Assert.AreEqual(0, console.Visible.Count);
    }

    [TestMethod]
    public void Scroll_away_and_error_pause_are_independent()
    {
        var console = new ConsoleViewModel(new ObservableCollection<LogEntryViewModel>());
        Assert.IsFalse(console.IsPaused);

        console.IsUserScrolledAway = true;
        Assert.IsTrue(console.IsPaused);
        Assert.AreEqual(NovaStrings.Get("console.paused.reason.scroll"), console.PauseReasonText);

        console.JumpToLatestCommand.Execute(null);
        Assert.IsFalse(console.IsUserScrolledAway);
        Assert.IsFalse(console.IsPaused);
    }

    [TestMethod]
    public void Copy_produces_the_structured_header_and_body()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Error, "boom",
                Category: "Renderer", Source: "Engine")),
        };
        var console = new ConsoleViewModel(source);
        console.SelectedEntry = console.Visible[0];

        var text = console.BuildSelectedText();
        StringAssert.Contains(text, "[ERROR]");
        StringAssert.Contains(text, "[Renderer/Engine]");
        StringAssert.Contains(text, "boom");

        var all = console.BuildVisibleText();
        Assert.IsTrue(all.Length >= text.Length);
    }

    [TestMethod]
    public void Batch_notifications_keep_the_virtual_list_to_one_event()
    {
        var collection = new RangeObservableCollection<string>();
        var events = 0;
        collection.CollectionChanged += (_, _) => events++;

        collection.AddRange(new[] { "a", "b", "c" });
        Assert.AreEqual(1, events, "a batch is one ranged notification");
        Assert.AreEqual(3, collection.Count);

        collection.RemoveHeadRange(2);
        Assert.AreEqual(2, events, "a trim is one ranged notification");
        Assert.AreEqual("c", collection[0]);

        collection.ReplaceAll(new[] { "x", "y" });
        Assert.AreEqual(3, events, "a swap is one reset notification");
        Assert.AreEqual(2, collection.Count);
    }

    [TestMethod]
    public void Search_does_not_match_the_formatted_header()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Error, "boom")),
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "ready")),
        };
        var console = new ConsoleViewModel(source);

        // "error" exists in the formatted Detail header, but the search must be
        // about the message/category/source, not the presentation metadata.
        console.SearchText = "error";
        Assert.AreEqual(0, console.Visible.Count);
        Assert.AreEqual(2, console.HiddenByFilterCount);

        console.SearchText = "boom";
        Assert.AreEqual(1, console.Visible.Count);
        Assert.AreEqual("boom", console.Visible[0].Message);
    }

    [TestMethod]
    public void View_cap_eviction_clears_a_stale_selection()
    {
        var source = new ObservableCollection<LogEntryViewModel>();
        var console = new ConsoleViewModel(source, maximumEntries: 2);
        source.Add(Entry("first", EditorLogLevel.Info));
        console.SelectedEntry = console.Visible[0];
        source.Add(Entry("second", EditorLogLevel.Info));
        source.Add(Entry("third", EditorLogLevel.Info));

        Assert.AreEqual(2, console.Visible.Count);
        Assert.IsNull(console.SelectedEntry, "the selected row left the visible cap");
    }

    [TestMethod]
    public void Collapse_trim_promotes_the_next_duplicate()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            Entry("tick", EditorLogLevel.Info),
            Entry("tick", EditorLogLevel.Info),
            Entry("tick", EditorLogLevel.Info),
            Entry("other", EditorLogLevel.Info),
        };
        var console = new ConsoleViewModel(source) { CollapseRepeats = true };
        Assert.AreEqual(2, console.Visible.Count);
        Assert.AreEqual(3, console.Visible[0].RepeatCount);

        var promoted = source[1];
        source.RemoveAt(0);

        Assert.AreEqual(3, source.Count);
        Assert.AreEqual(2, console.Visible.Count);
        Assert.AreSame(promoted, console.Visible[0]);
        Assert.AreEqual(2, console.Visible[0].RepeatCount);
        Assert.AreEqual("other", console.Visible[1].Message);
    }

    [TestMethod]
    public void Removing_the_last_row_of_a_selected_category_returns_to_all()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Error, "boom", Category: "Renderer")),
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "ok", Category: "Editor")),
        };
        var console = new ConsoleViewModel(source);
        console.SelectedCategory = "Renderer";
        Assert.AreEqual(1, console.Visible.Count);

        source.RemoveAt(0);

        Assert.AreEqual(NovaStrings.Get("console.category.all"), console.SelectedCategory);
        Assert.AreEqual(1, console.Visible.Count);
        Assert.AreEqual("ok", console.Visible[0].Message);
    }

    [TestMethod]
    public void Truncation_flags_reach_the_row_and_detail()
    {
        var entry = new EditorLogEntry(
            DateTimeOffset.UnixEpoch,
            EditorLogLevel.Warning,
            "partial",
            Category: "Renderer",
            Source: "Engine",
            Flags: EditorLogFlags.MessageTruncated);
        var row = new LogEntryViewModel(entry);

        Assert.IsTrue(row.HasTruncation);
        Assert.IsTrue(row.HasMessageTruncation);
        Assert.IsFalse(row.HasCategoryTruncation);
        Assert.IsFalse(string.IsNullOrWhiteSpace(row.TruncationText));
        StringAssert.Contains(row.Detail, NovaStrings.Get("console.truncated"));
    }

    [TestMethod]
    public void User_pause_is_a_third_independent_pause_source()
    {
        var console = new ConsoleViewModel(new ObservableCollection<LogEntryViewModel>());
        console.IsPausedByUser = true;

        Assert.IsTrue(console.IsPaused);
        Assert.AreEqual(NovaStrings.Get("console.paused.reason.user"), console.PauseReasonText);
        console.JumpToLatestCommand.Execute(null);
        Assert.IsFalse(console.IsPausedByUser);
        Assert.IsFalse(console.IsPaused);
    }

    [TestMethod]
    public void Log_service_caps_managed_message_length_and_clears()
    {
        var log = new EditorLogService();
        log.Write(new EditorLogEntry(
            DateTimeOffset.UnixEpoch,
            EditorLogLevel.Info,
            new string('x', EditorLogService.MaxMessageChars + 10)));

        var stored = log.Snapshot()[0];
        Assert.AreEqual(EditorLogService.MaxMessageChars, stored.Message.Length);
        Assert.IsTrue(stored.Flags.HasFlag(EditorLogFlags.MessageTruncated));

        log.Clear();
        Assert.AreEqual(0, log.Snapshot().Count);
    }

    [TestMethod]
    public void Selection_survives_a_filter_rebuild_when_the_row_still_matches()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            Entry("first", EditorLogLevel.Info),
            Entry("second", EditorLogLevel.Info),
        };
        var console = new ConsoleViewModel(source);
        console.SelectedEntry = console.Visible[0];

        console.SearchText = "first";

        Assert.AreSame(console.Visible[0], console.SelectedEntry);
        Assert.IsTrue(console.HasSelection);
    }

    [TestMethod]
    public void Collapse_does_not_fold_across_categories_or_sources()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "tick",
                Category: "Renderer", Source: "Engine")),
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "tick",
                Category: "Editor", Source: "Editor")),
        };
        var console = new ConsoleViewModel(source) { CollapseRepeats = true };

        Assert.AreEqual(2, console.Visible.Count);
        Assert.AreEqual(1, console.Visible[0].RepeatCount);
        Assert.AreEqual(1, console.Visible[1].RepeatCount);
    }

    [TestMethod]
    public void Multi_category_selection_filters_the_union_and_all_clears()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Error, "boom", Category: "Renderer")),
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "ok", Category: "Editor")),
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "net", Category: "Network")),
        };
        var console = new ConsoleViewModel(source);
        var renderer = console.CategoryFilters.Single(option => option.Name == "Renderer");
        var editor = console.CategoryFilters.Single(option => option.Name == "Editor");

        renderer.IsSelected = true;
        editor.IsSelected = true;

        Assert.AreEqual(2, console.Visible.Count);
        Assert.AreEqual(2, console.SelectedCategoryCount);
        StringAssert.Contains(console.CategorySummary, "2");
        CollectionAssert.AreEquivalent(
            new[] { "boom", "ok" },
            console.Visible.Select(row => row.Message).ToArray());

        console.ShowAllCategoriesCommand.Execute(null);
        Assert.AreEqual(0, console.SelectedCategoryCount);
        Assert.AreEqual(NovaStrings.Get("console.category.all"), console.CategorySummary);
        Assert.AreEqual(3, console.Visible.Count);
    }

    [TestMethod]
    public void Exclude_and_regex_search_are_opt_in()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "boom keep")),
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "boom skip")),
            new(new EditorLogEntry(DateTimeOffset.UnixEpoch, EditorLogLevel.Info, "quiet")),
        };
        var console = new ConsoleViewModel(source);

        console.SearchText = "boom";
        console.ExcludeText = "skip";
        Assert.AreEqual(1, console.Visible.Count);
        Assert.AreEqual("boom keep", console.Visible[0].Message);

        console.SearchText = "^bo.m keep$";
        console.UseRegex = true;
        console.ExcludeText = string.Empty;
        Assert.AreEqual(1, console.Visible.Count);
        Assert.AreEqual("boom keep", console.Visible[0].Message);
    }

    [TestMethod]
    public void Console_state_round_trips_through_the_workspace_layout()
    {
        var state = new ConsoleState
        {
            SearchText = "boom",
            ExcludeText = "skip",
            ContextText = "#7",
            UseRegex = true,
            ClearOnPlay = true,
            DetailHeight = 120,
            ScrollOffset = 42,
            SelectedCategories = ["Renderer", "Editor"],
        };
        var layout = WorkspaceLayout.Default with { Console = state };
        var json = WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.AreEqual(LayoutFallbackKind.None, parsed.FallbackKind);
        Assert.IsNotNull(parsed.Layout.Console);
        Assert.AreEqual("boom", parsed.Layout.Console!.SearchText);
        Assert.AreEqual("skip", parsed.Layout.Console.ExcludeText);
        Assert.AreEqual("#7", parsed.Layout.Console.ContextText);
        Assert.IsTrue(parsed.Layout.Console.UseRegex);
        Assert.IsTrue(parsed.Layout.Console.ClearOnPlay);
        Assert.AreEqual(120, parsed.Layout.Console.DetailHeight);
        Assert.AreEqual(42, parsed.Layout.Console.ScrollOffset);
        CollectionAssert.AreEquivalent(
            new[] { "Renderer", "Editor" },
            parsed.Layout.Console.SelectedCategories);
    }

    [TestMethod]
    public void Source_location_parses_windows_and_relative_paths()
    {
        Assert.IsTrue(SourceLocation.TryParse(@"C:\src\file.cpp:42", out var windows));
        Assert.AreEqual(@"C:\src\file.cpp", windows.Path);
        Assert.AreEqual(42, windows.Line);

        Assert.IsTrue(SourceLocation.TryParse("relative/File.cs:7", out var relative));
        Assert.AreEqual("relative/File.cs", relative.Path);
        Assert.AreEqual(7, relative.Line);

        Assert.IsFalse(SourceLocation.TryParse("Editor", out _));
        Assert.IsFalse(SourceLocation.TryParse("file.cs:not-a-line", out _));
    }

    [TestMethod]
    public void Multi_selection_copies_every_selected_row()
    {
        var source = new ObservableCollection<LogEntryViewModel>
        {
            Entry("first", EditorLogLevel.Info),
            Entry("second", EditorLogLevel.Warning),
        };
        var console = new ConsoleViewModel(source);
        console.SetSelectedEntries(console.Visible.ToArray(), console.Visible[^1]);

        Assert.AreEqual(2, console.SelectedEntries.Count);
        Assert.AreSame(console.Visible[^1], console.SelectedEntry);
        var copy = console.BuildSelectedText();
        StringAssert.Contains(copy, "first");
        StringAssert.Contains(copy, "second");
    }

    private static LogEntryViewModel Entry(string message, EditorLogLevel level)
        => new(new EditorLogEntry(DateTimeOffset.UnixEpoch, level, message));

    private static string? FindRepositoryRoot()
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        while (directory is not null)
        {
            if (File.Exists(Path.Combine(directory.FullName, "Nova.sln")))
                return directory.FullName;
            directory = directory.Parent;
        }
        return null;
    }
}
