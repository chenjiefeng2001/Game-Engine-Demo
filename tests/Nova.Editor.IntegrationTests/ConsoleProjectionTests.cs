using System.Collections.ObjectModel;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Views.ViewModels;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class ConsoleProjectionTests
{
    private static LogEntryViewModel Entry(EditorLogLevel level, string message)
        => new(new EditorLogEntry(new DateTimeOffset(2026, 11, 23, 12, 0, 0, TimeSpan.Zero), level, message));

    [TestMethod]
    public void Counts_and_chips_follow_the_source_levels()
    {
        var source = new ObservableCollection<LogEntryViewModel>();
        var console = new ConsoleViewModel(source);

        source.Add(Entry(EditorLogLevel.Info, "ready"));
        source.Add(Entry(EditorLogLevel.Warning, "slow"));
        source.Add(Entry(EditorLogLevel.Error, "boom"));

        Assert.AreEqual(1, console.InfoCount);
        Assert.AreEqual(1, console.WarningCount);
        Assert.AreEqual(1, console.ErrorCount);
        Assert.AreEqual("Info 1", console.InfoChip);
        Assert.AreEqual("Warn 1", console.WarningChip);
        Assert.AreEqual("Error 1", console.ErrorChip);
        Assert.AreEqual(3, console.Visible.Count);
    }

    [TestMethod]
    public void Level_chips_filter_without_touching_the_store()
    {
        var source = new ObservableCollection<LogEntryViewModel>();
        var console = new ConsoleViewModel(source);
        source.Add(Entry(EditorLogLevel.Info, "ready"));
        source.Add(Entry(EditorLogLevel.Warning, "slow"));
        source.Add(Entry(EditorLogLevel.Error, "boom"));

        console.ToggleLevel(EditorLogLevel.Warning);

        Assert.IsFalse(console.ShowWarning);
        CollectionAssert.AreEqual(
            new[] { "ready", "boom" },
            console.Visible.Select(entry => entry.Message).ToArray());
        Assert.AreEqual(3, source.Count, "the bounded store is untouched by filters");

        console.ToggleLevel(EditorLogLevel.Warning);
        Assert.AreEqual(3, console.Visible.Count, "re-enabling the chip restores the row");
    }

    [TestMethod]
    public void Search_is_case_insensitive_and_spans_messages()
    {
        var source = new ObservableCollection<LogEntryViewModel>();
        var console = new ConsoleViewModel(source);
        source.Add(Entry(EditorLogLevel.Info, "Viewport frames attached"));
        source.Add(Entry(EditorLogLevel.Error, "layout file corrupt"));

        console.SearchText = "VIEWPORT";

        Assert.AreEqual(1, console.Visible.Count);
        Assert.AreEqual("Viewport frames attached", console.Visible[0].Message);
    }

    [TestMethod]
    public void Consecutive_duplicates_collapse_into_a_repeat_count()
    {
        var source = new ObservableCollection<LogEntryViewModel>();
        var console = new ConsoleViewModel(source) { CollapseRepeats = true };

        source.Add(Entry(EditorLogLevel.Info, "tick"));
        source.Add(Entry(EditorLogLevel.Info, "tick"));
        source.Add(Entry(EditorLogLevel.Info, "other"));

        Assert.AreEqual(2, console.Visible.Count);
        Assert.AreEqual(2, console.Visible[0].RepeatCount);
        StringAssert.Contains(console.Visible[0].DisplayText, "(x2)");
        Assert.AreEqual("other", console.Visible[1].Message);
    }

    [TestMethod]
    public void Error_pause_stops_the_follow_and_resume_clears_it()
    {
        var source = new ObservableCollection<LogEntryViewModel>();
        var console = new ConsoleViewModel(source);

        Assert.IsFalse(console.IsPaused);
        source.Add(Entry(EditorLogLevel.Error, "boom"));
        Assert.IsTrue(console.IsPaused, "an error pauses following new output");

        console.Resume();
        Assert.IsFalse(console.IsPaused);

        console.ErrorPause = false;
        source.Add(Entry(EditorLogLevel.Error, "boom again"));
        Assert.IsFalse(console.IsPaused, "the pause only applies while Error Pause is on");
    }

    [TestMethod]
    public void Selection_exposes_the_detailed_entry_and_survives_appends()
    {
        var source = new ObservableCollection<LogEntryViewModel>();
        var console = new ConsoleViewModel(source);
        var first = Entry(EditorLogLevel.Info, "first");
        source.Add(first);

        console.SelectedEntry = first;
        Assert.IsTrue(console.HasSelection);
        StringAssert.Contains(console.DetailText, "first");
        StringAssert.Contains(console.DetailText, "INFO");

        source.Add(Entry(EditorLogLevel.Warning, "second"));

        Assert.AreSame(first, console.Visible[0], "appends do not rebuild the view");
        Assert.AreSame(first, console.SelectedEntry);
    }
}
