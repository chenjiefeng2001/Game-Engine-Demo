using System.Collections.Specialized;
using System.ComponentModel;
using System.IO;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using Avalonia.VisualTree;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Avalonia;
using Nova.UI.Avalonia.Docking;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Docking;

public partial class ConsolePanelView : UserControl, IDockPanelView
{
    private bool _disposed;
    private bool _scrollPosted;
    private double _detailHeight = 64d;
    private ScrollViewer? _scrollViewer;
    private DispatcherTimer? _searchDebounce;
    private bool _restoringScroll;
    private bool _syncingSelection;

    public ConsolePanelView() => InitializeComponent();

    public ConsolePanelView(EditorShellViewModel viewModel) : this()
    {
        ViewModel = viewModel;
        DataContext = viewModel;

        NovaAutomation.SetName(ConsoleLogList, "panel.console.title");
        NovaAutomation.SetHelpText(ConsoleLogList, "panel.console.help");
        NovaAutomation.SetAutomationId(ConsoleLogList, "nova.console.log");
        NovaAutomation.SetAutomationId(ClearConsoleButton, "nova.console.clear");
        NovaAutomation.SetName(ClearConsoleButton, "console.clear");
        NovaAutomation.SetAutomationId(ConsoleSearchBox, "nova.console.search");
        NovaAutomation.SetName(ConsoleSearchBox, "console.search.watermark");
        NovaAutomation.SetAutomationId(AutoScrollToggle, "nova.console.auto-scroll");
        NovaAutomation.SetName(AutoScrollToggle, "console.auto-scroll");
        NovaAutomation.SetAutomationId(ConsoleClearSearchButton, "nova.console.search.clear");
        NovaAutomation.SetName(ConsoleClearSearchButton, "console.search.clear");
        NovaAutomation.SetAutomationId(ConsoleExcludeBox, "nova.console.exclude");
        NovaAutomation.SetName(ConsoleExcludeBox, "console.search.exclude.watermark");
        NovaAutomation.SetAutomationId(RegexConsoleToggle, "nova.console.regex");
        NovaAutomation.SetName(RegexConsoleToggle, "console.regex");
        NovaAutomation.SetAutomationId(ConsoleContextBox, "nova.console.context");
        NovaAutomation.SetName(ConsoleContextBox, "console.context.watermark");
        NovaAutomation.SetAutomationId(ConsoleCategoryBox, "nova.console.category");
        NovaAutomation.SetName(ConsoleCategoryBox, "console.category.name");
        NovaAutomation.SetAutomationId(InfoChipButton, "nova.console.info");
        NovaAutomation.SetName(InfoChipButton, "console.chip.info.name");
        NovaAutomation.SetAutomationId(WarningChipButton, "nova.console.warning");
        NovaAutomation.SetName(WarningChipButton, "console.chip.warning.name");
        NovaAutomation.SetAutomationId(ErrorChipButton, "nova.console.error");
        NovaAutomation.SetName(ErrorChipButton, "console.chip.error.name");
        NovaAutomation.SetAutomationId(ConsoleCopySelectedButton, "nova.console.copy.selected");
        NovaAutomation.SetName(ConsoleCopySelectedButton, "console.copy.selected");
        NovaAutomation.SetAutomationId(ConsoleOpenSourceButton, "nova.console.open-source");
        NovaAutomation.SetName(ConsoleOpenSourceButton, "console.open-source");
        NovaAutomation.SetAutomationId(CopyVisibleButton, "nova.console.copy.visible");
        NovaAutomation.SetName(CopyVisibleButton, "console.copy.visible");
        NovaAutomation.SetAutomationId(SaveConsoleButton, "nova.console.save");
        NovaAutomation.SetName(SaveConsoleButton, "console.save");
        NovaAutomation.SetAutomationId(ConsoleClearFiltersButton, "nova.console.clear-filters");
        NovaAutomation.SetName(ConsoleClearFiltersButton, "console.clear-filters");
        NovaAutomation.SetAutomationId(ConsoleJumpButton, "nova.console.jump");
        NovaAutomation.SetName(ConsoleJumpButton, "console.jump.latest");
        NovaAutomation.SetAutomationId(ConsolePauseReason, "nova.console.pause.reason");
        NovaAutomation.SetAutomationId(ConsoleDetailText, "nova.console.detail");
        NovaAutomation.SetAutomationId(ConsoleDetailToggle, "nova.console.detail.toggle");
        NovaAutomation.SetName(ConsoleDetailToggle, "console.detail");
        NovaAutomation.SetLiveSetting(ConsoleLogList, AutomationLiveSetting.Polite);
        NovaAutomation.SetAutomationId(CollapseConsoleToggle, "nova.console.collapse");
        NovaAutomation.SetName(CollapseConsoleToggle, "console.collapse");
        NovaAutomation.SetAutomationId(ErrorPauseToggle, "nova.console.error-pause");
        NovaAutomation.SetName(ErrorPauseToggle, "console.error-pause");
        NovaAutomation.SetAutomationId(ClearOnPlayToggle, "nova.console.clear-on-play");
        NovaAutomation.SetName(ClearOnPlayToggle, "console.clear-on-play");
        NovaAutomation.SetAutomationId(VerboseConsoleToggle, "nova.console.verbose");
        NovaAutomation.SetName(VerboseConsoleToggle, "console.verbose");
        NovaAutomation.SetAutomationId(ConsoleDetailSplitter, "nova.console.splitter");
        NovaAutomation.SetAutomationId(ConsoleColumnHeader, "nova.console.columns");
        NovaAutomation.SetAutomationId(ConsoleTimeColumnThumb, "nova.console.column.time.splitter");
        NovaAutomation.SetName(ConsoleTimeColumnThumb, "console.column.time");
        NovaAutomation.SetHelpText(ConsoleTimeColumnThumb, "console.column.resize");
        NovaAutomation.SetAutomationId(ConsoleCategoryColumnThumb, "nova.console.column.category.splitter");
        NovaAutomation.SetName(ConsoleCategoryColumnThumb, "console.column.category");
        NovaAutomation.SetHelpText(ConsoleCategoryColumnThumb, "console.column.resize");
        NovaAutomation.SetAutomationId(ConsoleSourceButton, "nova.console.source");
        NovaAutomation.SetName(ConsoleSourceButton, "console.source");
        NovaAutomation.SetAutomationId(ConsoleSourceList, "nova.console.source.list");
        NovaAutomation.SetName(ConsoleSourceList, "console.source");
        NovaAutomation.SetAutomationId(ConsoleSourceEndpointBox, "nova.console.source.endpoint");
        NovaAutomation.SetName(ConsoleSourceEndpointBox, "console.source.endpoint");
        NovaAutomation.SetAutomationId(ConsoleConnectSourceButton, "nova.console.source.connect");
        NovaAutomation.SetName(ConsoleConnectSourceButton, "console.source.connect");
        NovaAutomation.SetAutomationId(ConsoleDisconnectSourceButton, "nova.console.source.disconnect");
        NovaAutomation.SetName(ConsoleDisconnectSourceButton, "console.source.disconnect");
        NovaAutomation.SetAutomationId(ConsoleTailToggle, "nova.console.tail");
        NovaAutomation.SetName(ConsoleTailToggle, "console.tail");

        _detailHeight = viewModel.Console.DetailHeight;
        viewModel.Console.Visible.CollectionChanged += OnVisibleChanged;
        viewModel.Console.CopyTextRequested += OnCopyTextRequested;
        viewModel.Console.PropertyChanged += OnConsolePropertyChanged;
        ConsoleLogList.AttachedToVisualTree += OnLogListAttached;
        ConsoleLogList.ContainerPrepared += OnLogContainerPrepared;

        _searchDebounce = new DispatcherTimer(
            TimeSpan.FromMilliseconds(200),
            DispatcherPriority.Background,
            (_, _) => CommitSearchDraft());
        ConsoleSearchBox.TextChanged += OnSearchTextChanged;
        ConsoleSearchBox.TextCommitted += OnSearchCommitted;
        ConsoleExcludeBox.TextChanged += OnSearchTextChanged;
        ConsoleExcludeBox.TextCommitted += OnSearchCommitted;
    }

    public EditorShellViewModel? ViewModel { get; }

    public string Title => NovaStrings.Get("panel.console.title");

    Control IDockPanelView.Content => this;

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        ConsoleLogList.AttachedToVisualTree -= OnLogListAttached;
        ConsoleLogList.ContainerPrepared -= OnLogContainerPrepared;
        ConsoleSearchBox.TextChanged -= OnSearchTextChanged;
        ConsoleSearchBox.TextCommitted -= OnSearchCommitted;
        ConsoleExcludeBox.TextChanged -= OnSearchTextChanged;
        ConsoleExcludeBox.TextCommitted -= OnSearchCommitted;
        _searchDebounce?.Stop();
        _searchDebounce = null;
        DetachScrollViewer();
        if (ViewModel is { } viewModel)
        {
            viewModel.Console.Visible.CollectionChanged -= OnVisibleChanged;
            viewModel.Console.CopyTextRequested -= OnCopyTextRequested;
            viewModel.Console.PropertyChanged -= OnConsolePropertyChanged;
        }
        DataContext = null;
    }

    private void OnLogListAttached(object? sender, VisualTreeAttachmentEventArgs e)
    {
        DetachScrollViewer();
        _scrollViewer = ConsoleLogList
            .GetVisualDescendants()
            .OfType<ScrollViewer>()
            .FirstOrDefault();
        if (_scrollViewer is null)
            return;
        _scrollViewer.ScrollChanged += OnScrollChanged;
        RestoreScrollPosition();
    }

    private void RestoreScrollPosition()
    {
        if (_scrollViewer is null || ViewModel is not { } viewModel)
            return;

        var saved = viewModel.Console.ScrollOffset;
        if (saved <= 0d)
            return;

        _restoringScroll = true;
        Dispatcher.UIThread.Post(() =>
        {
            _restoringScroll = false;
            if (_disposed || _scrollViewer is null || ViewModel is not { } vm)
                return;

            var max = Math.Max(0d, _scrollViewer.Extent.Height - _scrollViewer.Viewport.Height);
            if (max <= 0d)
                return;

            var offset = Math.Min(saved, max);
            _scrollViewer.Offset = new Vector(0d, offset);
            if (offset < max - 2d)
                vm.Console.IsUserScrolledAway = true;
        });
    }

    /// <summary>
    /// A console row is a micro-grid of visual cells, so the item container is
    /// the only UIA element that should carry the row sentence. Without this the
    /// container name falls back to the view-model type name.
    /// </summary>
    private void OnLogContainerPrepared(object? sender, ContainerPreparedEventArgs e)
    {
        if (e.Container.DataContext is LogEntryViewModel entry)
            AutomationProperties.SetName(e.Container, entry.AccessibleText);
    }

    private void DetachScrollViewer()
    {
        if (_scrollViewer is null)
            return;
        _scrollViewer.ScrollChanged -= OnScrollChanged;
        _scrollViewer = null;
    }

    /// <summary>
    /// Distances the reader from the tail are treated as an opt-out from
    /// auto-follow; only the tail (or the Jump button) re-arms it.
    /// </summary>
    private void OnScrollChanged(object? sender, ScrollChangedEventArgs e)
    {
        if (_disposed || _restoringScroll || ViewModel is not { } viewModel || _scrollViewer is null)
            return;

        var offsetY = _scrollViewer.Offset.Y;
        viewModel.Console.ScrollOffset = offsetY;
        var tail = _scrollViewer.Extent.Height - _scrollViewer.Viewport.Height;
        if (tail <= 0d)
        {
            if (viewModel.Console.IsUserScrolledAway)
                viewModel.Console.IsUserScrolledAway = false;
            return;
        }

        if (offsetY >= tail - 2d)
        {
            // Reaching the tail re-arms following, but not while our own
            // coalesced ScrollIntoView is still in flight.
            if (!_scrollPosted && viewModel.Console.IsUserScrolledAway)
                viewModel.Console.IsUserScrolledAway = false;
            return;
        }

        // Only an upward gesture is a deliberate read-away; content growth,
        // filter resets and our own coalesced ScrollIntoView must never animate
        // the viewport into a paused state.
        if (e.OffsetDelta.Y < 0d
            && !_scrollPosted
            && Math.Abs(e.ExtentDelta.Y) < 0.5d
            && Math.Abs(e.ViewportDelta.Y) < 0.5d
            && !viewModel.Console.IsUserScrolledAway)
        {
            viewModel.Console.IsUserScrolledAway = true;
        }
    }

    private async void OnCopyTextRequested(string text)
    {
        try
        {
            var clipboard = TopLevel.GetTopLevel(this)?.Clipboard;
            if (clipboard is not null)
                await clipboard.SetTextAsync(text);
        }
        catch
        {
            // Clipboard access can fail on a locked-down desktop; a copy must
            // never take the console down with an unobserved task exception.
        }
    }

    private void OnSearchTextChanged(object? sender, TextChangedEventArgs e)
        => RestartSearchDebounce();

    private void OnSearchCommitted(object? sender, string text)
        => CommitSearchDraft();

    private void RestartSearchDebounce()
    {
        if (_disposed || _searchDebounce is null)
            return;
        _searchDebounce.Stop();
        _searchDebounce.Start();
    }

    private void CommitSearchDraft()
    {
        _searchDebounce?.Stop();
        if (_disposed || ViewModel is not { } viewModel)
            return;
        if (!string.Equals(
                viewModel.Console.SearchText,
                viewModel.Console.SearchDraft,
                StringComparison.Ordinal))
        {
            viewModel.Console.SearchText = viewModel.Console.SearchDraft;
        }
        if (!string.Equals(
                viewModel.Console.ExcludeText,
                viewModel.Console.ExcludeDraft,
                StringComparison.Ordinal))
        {
            viewModel.Console.ExcludeText = viewModel.Console.ExcludeDraft;
        }
    }

    private void OnLogDoubleTapped(object? sender, TappedEventArgs e)
    {
        if (ViewModel is not { } viewModel || !viewModel.Console.HasSelection)
            return;
        viewModel.Console.ShowDetail = true;
        e.Handled = true;
    }

    private void OnLogSelectionChanged(object? sender, SelectionChangedEventArgs e)
    {
        if (_syncingSelection || ViewModel is not { } viewModel)
            return;

        var selected = ConsoleLogList.SelectedItems?
            .OfType<LogEntryViewModel>()
            .ToArray() ?? [];
        viewModel.Console.SetSelectedEntries(
            selected,
            ConsoleLogList.SelectedItem as LogEntryViewModel);
    }

    private void SyncListSelectionToModel()
    {
        if (_syncingSelection || ViewModel is not { } viewModel)
            return;

        _syncingSelection = true;
        try
        {
            if (ConsoleLogList.SelectedItems is { } selected)
            {
                selected.Clear();
                foreach (var entry in viewModel.Console.SelectedEntries)
                    selected.Add(entry);
            }
        }
        finally
        {
            _syncingSelection = false;
        }
    }

    private async void OnSaveConsoleClick(object? sender, RoutedEventArgs e)
    {
        if (_disposed || ViewModel is not { } viewModel)
            return;

        try
        {
            var storage = TopLevel.GetTopLevel(this)?.StorageProvider;
            if (storage is null)
                return;

            var file = await storage.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = NovaStrings.Get("console.save.title"),
                SuggestedFileName = "nova-console.txt",
                FileTypeChoices =
                [
                    new FilePickerFileType(NovaStrings.Get("console.save.file-type"))
                    {
                        Patterns = ["*.txt", "*.log"],
                    },
                ],
            });
            if (file is null)
                return;

            await using var stream = await file.OpenWriteAsync();
            await using var writer = new StreamWriter(stream);
            await writer.WriteAsync(viewModel.Console.BuildVisibleText());
            viewModel.StatusText = NovaStrings.Get("console.save.done");
        }
        catch (Exception ex)
        {
            viewModel.StatusText = NovaStrings.Format("console.save.failed", ex.Message);
        }
    }

    private void OnConsolePropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName != nameof(ConsoleViewModel.IsPaused))
            return;
        if (ViewModel is { } viewModel && !viewModel.Console.IsPaused)
            ScrollToLast();
    }

    private void OnInfoChipClick(object? sender, RoutedEventArgs e)
        => ViewModel?.Console.ToggleLevel(EditorLogLevel.Info);

    private void OnWarningChipClick(object? sender, RoutedEventArgs e)
        => ViewModel?.Console.ToggleLevel(EditorLogLevel.Warning);

    private void OnErrorChipClick(object? sender, RoutedEventArgs e)
        => ViewModel?.Console.ToggleLevel(EditorLogLevel.Error);

    private void OnLogKeyDown(object? sender, KeyEventArgs e)
    {
        if (e.Key != Key.C || !e.KeyModifiers.HasFlag(KeyModifiers.Control))
            return;
        var detail = ViewModel?.Console.BuildSelectedText();
        if (string.IsNullOrEmpty(detail)) return;
        OnCopyTextRequested(detail);
        e.Handled = true;
    }

    private void OnDetailToggleClick(object? sender, RoutedEventArgs e)
    {
        if (ViewModel is { } viewModel)
            viewModel.Console.ShowDetail = !viewModel.Console.ShowDetail;
    }

    private void OnTimeColumnDragDelta(object? sender, VectorEventArgs e)
    {
        if (ViewModel is { } viewModel)
            viewModel.Console.TimeColumnWidth += e.Vector.X;
    }

    private void OnCategoryColumnDragDelta(object? sender, VectorEventArgs e)
    {
        if (ViewModel is { } viewModel)
            viewModel.Console.CategoryColumnWidth += e.Vector.X;
    }

    private void OnDetailDragStarted(object? sender, VectorEventArgs e)
        => _detailHeight = ViewModel?.Console.DetailHeight ?? ConsoleDetailPane.Bounds.Height;

    private void OnDetailDragDelta(object? sender, VectorEventArgs e)
    {
        _detailHeight = Math.Clamp(_detailHeight - e.Vector.Y, 28d, 220d);
        // The pane height is bound TwoWay to Console.DetailHeight, so writing
        // the model both resizes the pane now and restores it after redock.
        if (ViewModel is { } viewModel)
            viewModel.Console.DetailHeight = _detailHeight;
        else
            ConsoleDetailPane.Height = _detailHeight;
    }

    private void OnVisibleChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (ViewModel is not { } viewModel)
            return;

        if (e.Action == NotifyCollectionChangedAction.Remove)
        {
            SyncListSelectionToModel();
            return;
        }

        if (viewModel.Console.IsPaused)
            return;

        // A batch append is one ranged Add; a filter/search change is one Reset.
        // Both land at the newest row only when the reader has not opted out.
        // A collapse repair may insert at the head; that is not new output.
        if (e.Action == NotifyCollectionChangedAction.Add)
        {
            if (e.NewItems is null
                || e.NewStartingIndex < 0
                || e.NewStartingIndex + e.NewItems.Count < viewModel.Console.Visible.Count)
            {
                return;
            }
        }
        else if (e.Action is not (NotifyCollectionChangedAction.Reset
            or NotifyCollectionChangedAction.Replace))
        {
            return;
        }

        if (e.Action is NotifyCollectionChangedAction.Reset
            or NotifyCollectionChangedAction.Replace)
        {
            SyncListSelectionToModel();
        }
        ScrollToLast();
    }

    private void ScrollToLast()
    {
        if (_scrollPosted || ViewModel is not { } viewModel || viewModel.Console.IsPaused)
            return;
        if (viewModel.Console.Visible.Count == 0) return;

        // A rebuild can add hundreds of entries; coalesce them into one scroll
        // after the virtualizer has realized the new containers.
        _scrollPosted = true;
        Dispatcher.UIThread.Post(() =>
        {
            _scrollPosted = false;
            if (_disposed || ViewModel is not { } vm) return;
            if (vm.Console.Visible.Count > 0)
                ConsoleLogList.ScrollIntoView(vm.Console.Visible[^1]);
        });
    }
}
